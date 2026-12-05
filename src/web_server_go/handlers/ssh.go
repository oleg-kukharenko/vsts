package handlers

import (
	"context"
	"crypto/subtle"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"log"
	"net/http"
	"os"
	"os/exec"
	"strconv"
	"strings"
	"sync"
	"time"

	"golang.org/x/crypto/ssh"
	"golang.org/x/crypto/ssh/knownhosts"
)

// SSH connection config.
// Go server connects to stand via the autossh reverse tunnel — the port is the
// single source of truth in config/network.env (STAND_TUNNEL_PORT), loaded
// by systemd via EnvironmentFile= in telemetry-go.service. The variable is
// required at startup so a missing/typo'd config fails loud at boot rather
// than silently SSH'ing to the wrong port and timing out for every user.

func getEnvOrDefault(key, def string) string {
	if v := os.Getenv(key); v != "" {
		return v
	}
	return def
}

func getEnvOrDefaultInt(key string, def int) int {
	if v := os.Getenv(key); v != "" {
		if n, err := strconv.Atoi(v); err == nil {
			return n
		}
	}
	return def
}

var (
	sshHost    = getEnvOrDefault("STAND_SSH_HOST", "127.0.0.1")
	sshPort    = standPort()
	sshUser    = getEnvOrDefault("STAND_SSH_USER", "vsts")
	sshWorkDir = getEnvOrDefault("STAND_WORK_DIR", "/home/vsts/vsts")
	sshTimeout = 10 * time.Second
)

// standLocal: the dashboard server runs on the recorder itself (single-machine
// setup, demo). Commands run directly through bash instead of over SSH, so
// neither sshd nor a key is needed. Enable with STAND_LOCAL=1.
var standLocal = os.Getenv("STAND_LOCAL") == "1"

func standPort() int {
	if standLocal {
		return 0
	}
	return mustGetEnvInt("STAND_TUNNEL_PORT")
}

// runLocal runs command through bash in the recorder's work directory and
// returns its combined output, or an error after timeout.
func runLocal(command string, timeout time.Duration) (string, error) {
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	cmd := exec.CommandContext(ctx, "bash", "-c", command)
	cmd.Dir = sshWorkDir
	out, err := cmd.CombinedOutput()
	if ctx.Err() == context.DeadlineExceeded {
		return string(out), fmt.Errorf("command timed out after %s", timeout)
	}
	return string(out), err
}

func mustGetEnvInt(key string) int {
	raw := os.Getenv(key)
	if raw == "" {
		log.Fatalf("required env %s not set — check config/network.env and telemetry-go.service EnvironmentFile=", key)
	}
	n, err := strconv.Atoi(raw)
	if err != nil {
		log.Fatalf("env %s=%q is not an integer: %v", key, raw, err)
	}
	return n
}

// sshKeyPEM is loaded at startup from the key file.
var sshKeyPEM []byte

// InitSSH loads the SSH private key from file. Called from main.
func InitSSH(keyPath string) error {
	data, err := os.ReadFile(keyPath)
	if err != nil {
		return fmt.Errorf("read SSH key %s: %w", keyPath, err)
	}
	sshKeyPEM = data
	log.Printf("SSH key loaded from %s (%d bytes)", keyPath, len(data))
	return nil
}

var processes = []struct {
	Name string
	Cmd  string
	Sudo bool
	Auto bool // Start on system start; false = managed by DRM scenarios
}{
	// Skipped when CAMERA_EMULATOR_HOST is set in the stand's network.env:
	// the cameras then come from another machine (two-machine stand).
	{"emitter_video_gui", `[ -z "$(. /etc/telemetry/network.env 2>/dev/null; echo "$CAMERA_EMULATOR_HOST")" ] && QT_QPA_PLATFORM=offscreen setsid ./build/emitter_video_gui --all-on </dev/null >/dev/null 2>&1 &`, false, true},
	{"emitter_telemetry", "setsid ./build/emitter_telemetry </dev/null >/dev/null 2>&1 &", false, true},
	{"emitter_depth", "setsid ./build/emitter_depth --no-viewer </dev/null >/dev/null 2>&1 &", false, false},
	{"telemetry_poc", "setsid ./build/telemetry_poc --foreground </dev/null >logs/daemon.log 2>&1 &", false, true},
	{"drm_manager", "setsid ./build/drm_manager </dev/null >/dev/null 2>&1 &", false, true},
	// Publishes to the recorder's own LOCALHOST, exactly like
	// scripts/telemetry-autostart.sh: with a separate dashboard server,
	// ssh-tunnel.service forwards that port to the server broker's localhost
	// listener. The bridge has no TLS and no auth, so it must never dial a
	// broker across the internet directly. An earlier version of this command
	// pointed at the server's public address: everything started except
	// telemetry, and the dashboard showed "Connected, 0 msg/s". The port comes
	// from the recorder's /etc/telemetry/network.env (STAND_MQTT_PORT).
	{"mqtt_export_service", "{ [ -f /etc/telemetry/network.env ] && . /etc/telemetry/network.env; }; MQTT_HOST=${MQTT_BROKER:-localhost} MQTT_PORT=${STAND_MQTT_PORT:-1884} TL_BURN_SUBS=1 setsid ./build/mqtt_export_service </dev/null >logs/mqtt_export.log 2>&1 &", false, true},
	{"passenger_counter", "setsid ./build/passenger_counter </dev/null >/dev/null 2>&1 &", false, false},
}

// Mutex to prevent concurrent system operations.
var sshMu sync.Mutex

// ProcessInfo is the JSON representation of a process status.
type ProcessInfo struct {
	Name    string `json:"name"`
	Running bool   `json:"running"`
}

// ActionInfo describes an action taken on a process.
type ActionInfo struct {
	Name   string `json:"name"`
	Action string `json:"action"` // "started", "stopped", "already_running", "already_stopped"
}

// SystemStatusResponse is the JSON response for system control endpoints.
type SystemStatusResponse struct {
	State     string        `json:"state"`
	Processes []ProcessInfo `json:"processes"`
	Running   int           `json:"running"`
	Total     int           `json:"total"`
	Actions   []ActionInfo  `json:"actions,omitempty"`
	Error     string        `json:"error,omitempty"`
}

func sshEnabled() bool {
	return standLocal || len(sshKeyPEM) > 0
}

// SystemStatus checks which processes are running (GET /api/system/status).
func (h *Handler) SystemStatus(w http.ResponseWriter, r *http.Request) {
	if !sshEnabled() {
		writeJSON(w, http.StatusOK, SystemStatusResponse{
			State: "error",
			Error: "SSH not configured (start server with --ssh-key)",
			Total: len(processes),
		})
		return
	}
	procs, err := checkProcesses()
	if err != nil {
		writeJSON(w, http.StatusOK, SystemStatusResponse{
			State: "error",
			Error: err.Error(),
			Total: len(processes),
		})
		return
	}

	running := 0
	for _, p := range procs {
		if p.Running {
			running++
		}
	}

	state := "stopped"
	if running > 0 {
		state = "running"
	}

	writeJSON(w, http.StatusOK, SystemStatusResponse{
		State:     state,
		Processes: procs,
		Running:   running,
		Total:     len(processes),
	})
}

// SystemStart starts missing processes (POST /api/system/start).
func (h *Handler) SystemStart(w http.ResponseWriter, r *http.Request) {
	if !sshEnabled() {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{
			"error": "SSH not configured",
		})
		return
	}
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{
			"error": "missing X-Requested-With header",
		})
		return
	}

	if !sshMu.TryLock() {
		writeJSON(w, http.StatusConflict, map[string]string{
			"error": "another operation is in progress",
		})
		return
	}
	defer sshMu.Unlock()

	// Verify SSH tunnel reaches the actual stand
	if err := verifyStand(); err != nil {
		log.Printf("Start rejected: %v", err)
		writeJSON(w, http.StatusOK, SystemStatusResponse{
			State: "error",
			Error: err.Error(),
			Total: len(processes),
		})
		return
	}

	// Check current state
	procs, err := checkProcesses()
	if err != nil {
		writeJSON(w, http.StatusOK, SystemStatusResponse{
			State: "error",
			Error: err.Error(),
			Total: len(processes),
		})
		return
	}

	// Build set of already running and track actions
	runningSet := make(map[string]bool)
	for _, p := range procs {
		if p.Running {
			runningSet[p.Name] = true
		}
	}

	var actions []ActionInfo
	var cmds []string

	// Clean up stale sockets/locks before starting (may be owned by root from previous run)
	anyToStart := false
	for _, p := range processes {
		if p.Auto && !runningSet[p.Name] {
			anyToStart = true
			break
		}
	}
	if anyToStart {
		cmds = append(cmds, "sudo rm -f /tmp/drm.sock /tmp/telemetry_daemon.sock /tmp/telemetry_poc.lock /tmp/telemetry_gps.fifo /tmp/telemetry_sensors.json /tmp/telemetry_rssi.json /tmp/drm_bus_context.json /tmp/drm_depth_active 2>/dev/null; true;")
	}

	// Start in dependency order:
	//   Phase 1: emitters (create FIFOs, vcan, sensor files)
	//   Phase 2: daemon  (needs FIFOs/vcan ready — wait 2s after emitters)
	//   Phase 3: drm_manager + mqtt_export (need daemon socket)
	phase1 := []string{"emitter_video_gui", "emitter_telemetry"}
	phase2 := []string{"telemetry_poc"}
	// phase3: everything else with Auto=true

	inPhase := func(name string, phase []string) bool {
		for _, n := range phase {
			if n == name {
				return true
			}
		}
		return false
	}

	var cmdsPhase1, cmdsPhase2, cmdsPhase3 []string
	for _, p := range processes {
		if !p.Auto {
			continue
		}
		if runningSet[p.Name] {
			actions = append(actions, ActionInfo{Name: p.Name, Action: "already_running"})
			continue
		}
		cmd := "cd " + sshWorkDir + " && " + p.Cmd
		switch {
		case inPhase(p.Name, phase1):
			cmdsPhase1 = append(cmdsPhase1, cmd)
		case inPhase(p.Name, phase2):
			cmdsPhase2 = append(cmdsPhase2, cmd)
		default:
			cmdsPhase3 = append(cmdsPhase3, cmd)
		}
		actions = append(actions, ActionInfo{Name: p.Name, Action: "started"})
	}

	// Execute phases as separate SSH calls with Go-side sleeps between them.
	// Each runSSH has a 5s timeout, so we can't combine phases with long sleeps.

	// Phase 0: cleanup
	if len(cmds) > 0 {
		if err := runSSH(strings.Join(cmds, " ")); err != nil {
			log.Printf("SSH cleanup error: %v", err)
		}
	}

	// Phase 1: emitters (create FIFOs, vcan, sensor files)
	if len(cmdsPhase1) > 0 {
		script := strings.Join(cmdsPhase1, " sleep 0.3; ")
		if err := runSSH(script); err != nil {
			log.Printf("SSH phase1 (emitters) error: %v", err)
		}
	}

	// Wait for emitters to create FIFOs/vcan (matches telemetry-autostart.sh)
	if len(cmdsPhase2) > 0 && len(cmdsPhase1) > 0 {
		time.Sleep(3 * time.Second)
	}

	// Phase 2: daemon
	if len(cmdsPhase2) > 0 {
		script := strings.Join(cmdsPhase2, " ")
		if err := runSSH(script); err != nil {
			log.Printf("SSH phase2 (daemon) error: %v", err)
		}
	}

	// Wait for daemon socket
	if len(cmdsPhase3) > 0 && len(cmdsPhase2) > 0 {
		time.Sleep(2 * time.Second)
	}

	// Phase 3: drm_manager + mqtt_export
	if len(cmdsPhase3) > 0 {
		script := strings.Join(cmdsPhase3, " sleep 0.3; ")
		if err := runSSH(script); err != nil {
			log.Printf("SSH phase3 (services) error: %v", err)
		}
	}

	// Final settle time
	time.Sleep(1 * time.Second)

	// Re-check status
	procs, err = checkProcesses()
	if err != nil {
		writeJSON(w, http.StatusOK, SystemStatusResponse{
			State:   "error",
			Error:   err.Error(),
			Total:   len(processes),
			Actions: actions,
		})
		return
	}

	running := 0
	for _, p := range procs {
		if p.Running {
			running++
		}
	}

	state := "stopped"
	if running > 0 {
		state = "running"
	}

	writeJSON(w, http.StatusOK, SystemStatusResponse{
		State:     state,
		Processes: procs,
		Running:   running,
		Total:     len(processes),
		Actions:   actions,
	})
}

// SystemStop stops all processes (POST /api/system/stop).
func (h *Handler) SystemStop(w http.ResponseWriter, r *http.Request) {
	if !sshEnabled() {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{
			"error": "SSH not configured",
		})
		return
	}
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{
			"error": "missing X-Requested-With header",
		})
		return
	}

	if !sshMu.TryLock() {
		writeJSON(w, http.StatusConflict, map[string]string{
			"error": "another operation is in progress",
		})
		return
	}
	defer sshMu.Unlock()

	// Verify SSH tunnel reaches the actual stand
	if err := verifyStand(); err != nil {
		log.Printf("Stop rejected: %v", err)
		writeJSON(w, http.StatusOK, SystemStatusResponse{
			State: "error",
			Error: err.Error(),
			Total: len(processes),
		})
		return
	}

	// Check what's running before stopping
	beforeProcs, _ := checkProcesses()
	beforeSet := make(map[string]bool)
	for _, p := range beforeProcs {
		if p.Running {
			beforeSet[p.Name] = true
		}
	}

	// Kill in reverse order. Processes run as the recorder user — no sudo needed.
	// Bracket trick [b]uild prevents pkill from matching the shell running this script.
	var kills []string
	for i := len(processes) - 1; i >= 0; i-- {
		p := processes[i]
		kills = append(kills, fmt.Sprintf("pkill -9 -f '[b]uild/%s'", p.Name))
		if !p.Auto {
			// DRM-managed processes may be spawned without ./build/ prefix
			kills = append(kills, fmt.Sprintf("killall -9 %s 2>/dev/null", p.Name))
		}
	}
	// Also kill zombie bash shells from previous Start commands
	kills = append(kills, "pkill -9 -f '[s]etsid ./build/emitter'")
	// Stop systemd service so it doesn't interfere
	kills = append(kills, "sudo systemctl stop telemetry 2>/dev/null; true")
	// Clean up stale sockets and lock files so processes can restart cleanly.
	kills = append(kills, "rm -f /tmp/drm.sock /tmp/telemetry_daemon.sock /tmp/telemetry_poc.lock /tmp/drm_bus_context.json /tmp/drm_depth_active 2>/dev/null")

	script := strings.Join(kills, "; ")
	if _, err := runSSHOutput(script); err != nil {
		// kill returns non-zero if no process matched — that's fine
		log.Printf("SSH stop (may be ok): %v", err)
	}

	time.Sleep(1 * time.Second)

	// Build actions list
	var actions []ActionInfo
	for _, p := range processes {
		if beforeSet[p.Name] {
			actions = append(actions, ActionInfo{Name: p.Name, Action: "stopped"})
		} else {
			actions = append(actions, ActionInfo{Name: p.Name, Action: "already_stopped"})
		}
	}

	// Re-check status
	procs, err := checkProcesses()
	if err != nil {
		writeJSON(w, http.StatusOK, SystemStatusResponse{
			State:   "error",
			Error:   err.Error(),
			Total:   len(processes),
			Actions: actions,
		})
		return
	}

	running := 0
	for _, p := range procs {
		if p.Running {
			running++
		}
	}

	state := "stopped"
	if running > 0 {
		state = "running"
	}

	writeJSON(w, http.StatusOK, SystemStatusResponse{
		State:     state,
		Processes: procs,
		Running:   running,
		Total:     len(processes),
		Actions:   actions,
	})
}

// DiskStatus checks if the storage disk has a valid superblock (GET /api/system/disk-status).
// Returns {"status":"valid"}, {"status":"invalid","reason":"..."}, or {"status":"error","error":"..."}.
func (h *Handler) DiskStatus(w http.ResponseWriter, r *http.Request) {
	if !sshEnabled() {
		writeJSON(w, http.StatusOK, map[string]string{"status": "error", "error": "SSH not configured"})
		return
	}

	// Read the first 16 bytes of the storage device and convert to hex.
	// The superblock magic is "TELESTORAGE_V1\0" at offset 0.
	// Read storage.device from the recorder's active configuration ($TL_CONFIG
	// or config/system.yaml): the udev symlink on a real recorder, an image
	// file in the demo. Never a kernel name such as /dev/sda: a USB stick that
	// re-enumerates comes back as sdb, and reading a missing /dev/sda made the
	// dashboard offer to FORMAT a perfectly valid disk.
	const readMagic = `cd ` + "%s" + ` && dev=$(awk -F'"' '/^storage:/{s=1} s && /^  device:/{print $2; exit}' "${TL_CONFIG:-config/system.yaml}") && ` +
		`dd if="${dev:-/dev/telemetry-storage}" bs=16 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n'`
	out, err := runSSHOutput(fmt.Sprintf(readMagic, sshWorkDir))
	if err != nil {
		log.Printf("[DISK-STATUS] SSH error: %v", err)
		writeJSON(w, http.StatusOK, map[string]string{"status": "error", "error": "cannot read disk"})
		return
	}

	hexStr := strings.TrimSpace(out)
	if len(hexStr) < 2 {
		writeJSON(w, http.StatusOK, map[string]string{
			"status": "invalid",
			"reason": "Storage disk requires formatting",
		})
		return
	}

	// Decode hex and check for TELESTORAGE_V1 magic
	raw, err := hex.DecodeString(hexStr)
	if err != nil {
		writeJSON(w, http.StatusOK, map[string]string{
			"status": "invalid",
			"reason": "Storage disk requires formatting",
		})
		return
	}

	magic := "TELESTORAGE_V1"
	if len(raw) >= len(magic) && string(raw[:len(magic)]) == magic {
		writeJSON(w, http.StatusOK, map[string]string{"status": "valid"})
	} else {
		writeJSON(w, http.StatusOK, map[string]string{
			"status": "invalid",
			"reason": "Storage disk requires formatting",
		})
	}
}

// FormatStorage stops the daemon, runs it with TELEMETRY_FORMAT_STORAGE=1 to format the disk,
// then restarts the full system (POST /api/system/format-storage).
// Requires JSON body: {"password":"..."}.
func (h *Handler) FormatStorage(w http.ResponseWriter, r *http.Request) {
	if !IsOwner(r) {
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "owner only"})
		return
	}
	if !sshEnabled() {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{"error": "SSH not configured"})
		return
	}
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "missing X-Requested-With header"})
		return
	}

	// Parse and validate password
	var body struct {
		Password string `json:"password"`
	}
	if err := json.NewDecoder(r.Body).Decode(&body); err != nil {
		writeJSON(w, http.StatusBadRequest, map[string]string{"error": "invalid request body"})
		return
	}
	if h.formatPassword == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "format_disabled"})
		return
	}
	if subtle.ConstantTimeCompare([]byte(body.Password), []byte(h.formatPassword)) != 1 {
		log.Printf("[FORMAT] Wrong password attempt")
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "wrong_password"})
		return
	}

	if !sshMu.TryLock() {
		writeJSON(w, http.StatusConflict, map[string]string{"error": "another operation is in progress"})
		return
	}
	defer sshMu.Unlock()

	log.Println("[FORMAT] Stopping all processes...")

	// 1. Stop everything
	var kills []string
	for i := len(processes) - 1; i >= 0; i-- {
		kills = append(kills, fmt.Sprintf("pkill -9 -f '[b]uild/%s'", processes[i].Name))
	}
	kills = append(kills, "rm -f /tmp/drm.sock /tmp/telemetry_daemon.sock /tmp/telemetry_poc.lock 2>/dev/null")
	runSSH(strings.Join(kills, "; "))
	time.Sleep(2 * time.Second)

	// 2. Run daemon with TELEMETRY_FORMAT_STORAGE=1 in background — it formats then continues running
	log.Println("[FORMAT] Starting daemon with TELEMETRY_FORMAT_STORAGE=1...")
	formatCmd := "cd " + sshWorkDir + " && TELEMETRY_FORMAT_STORAGE=1 setsid ./build/telemetry_poc --foreground </dev/null >logs/daemon_format.log 2>&1 &"
	if err := runSSH(formatCmd); err != nil {
		log.Printf("[FORMAT] Format start error: %v", err)
		writeJSON(w, http.StatusInternalServerError, map[string]string{
			"error": "failed to start format: " + err.Error(),
		})
		return
	}

	// Wait for daemon to initialize and format
	time.Sleep(5 * time.Second)

	// Read format log
	out, _ := runSSHOutput("cd " + sshWorkDir + " && tail -30 logs/daemon_format.log")
	log.Printf("[FORMAT] Format output:\n%s", out)

	// Kill the format daemon — we'll let user press Start for full system
	runSSH("pkill -9 -f '[b]uild/telemetry_poc'; rm -f /tmp/telemetry_daemon.sock /tmp/telemetry_poc.lock 2>/dev/null")
	time.Sleep(1 * time.Second)

	writeJSON(w, http.StatusOK, map[string]string{
		"status": "formatted",
		"output": out,
	})
}

// CameraToggle toggles a camera on/off via Unix socket on stand (POST /api/camera/{id}/toggle).
func (h *Handler) CameraToggle(w http.ResponseWriter, r *http.Request) {
	if !sshEnabled() {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{
			"error": "SSH not configured",
		})
		return
	}
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{
			"error": "missing X-Requested-With header",
		})
		return
	}

	idStr := r.PathValue("id")
	var camId int
	if _, err := fmt.Sscanf(idStr, "%d", &camId); err != nil || camId < 1 || camId > 20 {
		writeJSON(w, http.StatusBadRequest, map[string]string{
			"error": "invalid camera id (1-20)",
		})
		return
	}

	payload := fmt.Sprintf(`{"cmd":"toggle_cam","camera_id":%d}`, camId)
	cmd := fmt.Sprintf(
		`echo '%s' | socat - UNIX-CONNECT:/tmp/emitter_control.sock 2>/dev/null || `+
			`python3 -c "import socket; s=socket.socket(socket.AF_UNIX); s.connect('/tmp/emitter_control.sock'); s.send(b'%s\n'); s.close()"`,
		payload, payload,
	)

	out, err := runSSHOutput(cmd)
	if err != nil {
		log.Printf("Camera toggle SSH error (cam %d): %v output: %s", camId, err, out)
		writeJSON(w, http.StatusOK, map[string]any{
			"camera_id": camId,
			"status":    "error",
			"error":     "toggle failed",
		})
		return
	}

	writeJSON(w, http.StatusOK, map[string]any{
		"camera_id": camId,
		"status":    "toggled",
	})
}

func (h *Handler) CameraAllOn(w http.ResponseWriter, r *http.Request) {
	cameraBulk(w, r, "all_on")
}

func (h *Handler) CameraAllOff(w http.ResponseWriter, r *http.Request) {
	cameraBulk(w, r, "all_off")
}

// DepthToggle toggles the standalone emitter_depth process (POST /api/depth/toggle).
func (h *Handler) DepthToggle(w http.ResponseWriter, r *http.Request) {
	if !sshEnabled() {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{"error": "SSH not configured"})
		return
	}
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "missing X-Requested-With header"})
		return
	}

	// Check if emitter_depth is running
	out, _ := runSSHOutput("pidof emitter_depth > /dev/null 2>&1 && echo running || echo stopped")
	running := strings.TrimSpace(out) == "running"

	if running {
		// Stop it
		if _, err := runSSHOutput("killall -9 emitter_depth"); err != nil {
			log.Printf("Depth stop error: %v", err)
		}
		writeJSON(w, http.StatusOK, map[string]string{"status": "stopped"})
	} else {
		// Start it
		cmd := "cd " + sshWorkDir + " && setsid ./build/emitter_depth --no-viewer </dev/null >/dev/null 2>&1 &"
		if err := runSSH(cmd); err != nil {
			log.Printf("Depth start error: %v", err)
			writeJSON(w, http.StatusOK, map[string]string{"status": "error", "error": "toggle failed"})
			return
		}
		writeJSON(w, http.StatusOK, map[string]string{"status": "started"})
	}
}

func cameraBulk(w http.ResponseWriter, r *http.Request, cmd string) {
	if !sshEnabled() {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{"error": "SSH not configured"})
		return
	}
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "missing X-Requested-With header"})
		return
	}

	allowed := map[string]bool{"all_on": true, "all_off": true, "on": true, "off": true}
	if !allowed[cmd] {
		writeJSON(w, http.StatusBadRequest, map[string]any{"error": "invalid command"})
		return
	}

	payload := fmt.Sprintf(`{"cmd":"%s"}`, cmd)
	sshCmd := fmt.Sprintf(
		`echo '%s' | socat - UNIX-CONNECT:/tmp/emitter_control.sock 2>/dev/null || `+
			`python3 -c "import socket; s=socket.socket(socket.AF_UNIX); s.connect('/tmp/emitter_control.sock'); s.send(b'%s\n'); s.close()"`,
		payload, payload,
	)

	out, err := runSSHOutput(sshCmd)
	if err != nil {
		log.Printf("Camera %s SSH error: %v output: %s", cmd, err, out)
		writeJSON(w, http.StatusOK, map[string]string{"status": "error", "error": "toggle failed"})
		return
	}

	writeJSON(w, http.StatusOK, map[string]string{"status": cmd})
}

// --- SSH internals ---

func sshConfig() (*ssh.ClientConfig, error) {
	signer, err := ssh.ParsePrivateKey(sshKeyPEM)
	if err != nil {
		return nil, fmt.Errorf("parse SSH key: %w", err)
	}
	// The recorder is reached through the reverse tunnel on localhost. Set
	// STAND_KNOWN_HOSTS to a known_hosts file with the recorder's host key
	// (ssh-keyscan -p $STAND_TUNNEL_PORT 127.0.0.1) to verify it; without it
	// any host key is accepted, which is acceptable only while the tunnel
	// port is reachable from the server itself and nothing else.
	hostKeyCB := ssh.InsecureIgnoreHostKey() //nolint:gosec — see comment above
	if f := os.Getenv("STAND_KNOWN_HOSTS"); f != "" {
		cb, err := knownhosts.New(f)
		if err != nil {
			return nil, fmt.Errorf("STAND_KNOWN_HOSTS: %w", err)
		}
		hostKeyCB = cb
	}
	return &ssh.ClientConfig{
		User:            sshUser,
		Auth:            []ssh.AuthMethod{ssh.PublicKeys(signer)},
		HostKeyCallback: hostKeyCB,
		Timeout:         sshTimeout,
	}, nil
}

func runSSH(command string) error {
	if standLocal {
		// Same contract as over SSH: give the script a few seconds, then
		// move on while its background processes keep running.
		cmd := exec.Command("bash", "-c", command)
		cmd.Dir = sshWorkDir
		if err := cmd.Start(); err != nil {
			return err
		}
		done := make(chan error, 1)
		go func() { done <- cmd.Wait() }()
		select {
		case err := <-done:
			return err
		case <-time.After(5 * time.Second):
			return nil
		}
	}
	cfg, err := sshConfig()
	if err != nil {
		return err
	}

	addr := fmt.Sprintf("%s:%d", sshHost, sshPort)
	client, err := ssh.Dial("tcp", addr, cfg)
	if err != nil {
		return fmt.Errorf("SSH dial %s: %w", addr, err)
	}
	defer client.Close()

	session, err := client.NewSession()
	if err != nil {
		return fmt.Errorf("SSH session: %w", err)
	}
	defer session.Close()

	// Use Start + Wait with timeout: background processes keep SSH channel
	// open, so we give the script a few seconds then move on.
	if err := session.Start(command); err != nil {
		return err
	}
	done := make(chan error, 1)
	go func() { done <- session.Wait() }()
	select {
	case err := <-done:
		return err
	case <-time.After(5 * time.Second):
		return nil // script still running but bg processes started
	}
}

func runSSHOutput(command string) (string, error) {
	if standLocal {
		return runLocal(command, 15*time.Second)
	}
	cfg, err := sshConfig()
	if err != nil {
		return "", err
	}

	addr := fmt.Sprintf("%s:%d", sshHost, sshPort)
	client, err := ssh.Dial("tcp", addr, cfg)
	if err != nil {
		return "", fmt.Errorf("SSH dial %s: %w", addr, err)
	}
	defer client.Close()

	session, err := client.NewSession()
	if err != nil {
		return "", fmt.Errorf("SSH session: %w", err)
	}
	defer session.Close()

	// Run with timeout to prevent hanging on sudo prompts etc.
	type result struct {
		out []byte
		err error
	}
	ch := make(chan result, 1)
	go func() {
		o, e := session.CombinedOutput(command)
		ch <- result{o, e}
	}()
	select {
	case r := <-ch:
		return string(r.out), r.err
	case <-time.After(15 * time.Second):
		session.Close()
		return "", fmt.Errorf("SSH command timed out after 15s")
	}
}

// verifyStand checks that SSH reached the recorder named in STAND_HOSTNAME,
// not some other machine that happens to listen on the tunnel port. It
// refuses to run commands if STAND_HOSTNAME is unset: start, stop and format
// act on processes and on a raw disk, so the target must be named explicitly.
var expectedStandHostname = os.Getenv("STAND_HOSTNAME")

func verifyStand() error {
	if standLocal {
		return nil // same machine: nothing to verify
	}
	if expectedStandHostname == "" {
		return fmt.Errorf("STAND_HOSTNAME not set — refusing to run commands on an unverified host")
	}
	out, err := runSSHOutput("hostname")
	if err != nil {
		return fmt.Errorf("cannot reach stand: %w", err)
	}
	got := strings.TrimSpace(out)
	if got != expectedStandHostname {
		return fmt.Errorf("SSH tunnel reached '%s' instead of stand '%s' — refusing to execute", got, expectedStandHostname)
	}
	return nil
}

func checkProcesses() ([]ProcessInfo, error) {
	// Use pidof to check each process. pidof matches by executable name.
	// Check ALL processes (Auto + DRM-managed) so status accurately reflects reality.
	var checks []string
	for i, p := range processes {
		probe := fmt.Sprintf("pidof %s > /dev/null 2>&1", p.Name)
		if p.Name == "emitter_video_gui" {
			// Two-machine stand: the emulator runs on CAMERA_EMULATOR_HOST
			// (set in the stand's network.env). It counts as running when
			// its first RTSP port answers.
			probe = `{ ` + probe + ` || { CAMERA_EMULATOR_HOST=$(. /etc/telemetry/network.env 2>/dev/null; echo "$CAMERA_EMULATOR_HOST"); ` +
				`[ -n "$CAMERA_EMULATOR_HOST" ] && timeout 1 bash -c "</dev/tcp/$CAMERA_EMULATOR_HOST/8554" 2>/dev/null; }; }`
		}
		checks = append(checks,
			fmt.Sprintf(`%s && echo "%d:1" || echo "%d:0"`, probe, i, i))
	}
	// Prepend hostname check so we can verify we're on the right machine
	script := "hostname; " + strings.Join(checks, "; ")

	out, _ := runSSHOutput(script)

	lines := strings.Split(strings.TrimSpace(out), "\n")
	if len(lines) == 0 || (len(lines) == 1 && lines[0] == "") {
		return nil, fmt.Errorf("SSH: empty response (stand unreachable?)")
	}

	// First line is hostname — verify it's the stand
	gotHost := strings.TrimSpace(lines[0])
	if !standLocal && gotHost != expectedStandHostname {
		return nil, fmt.Errorf("SSH tunnel reached '%s' instead of stand '%s'", gotHost, expectedStandHostname)
	}
	lines = lines[1:] // skip hostname line

	indexMap := make(map[int]bool)
	for _, line := range lines {
		parts := strings.SplitN(line, ":", 2)
		if len(parts) == 2 {
			idx := 0
			fmt.Sscanf(parts[0], "%d", &idx)
			indexMap[idx] = parts[1] == "1"
		}
	}

	var result []ProcessInfo
	for i, p := range processes {
		result = append(result, ProcessInfo{
			Name:    p.Name,
			Running: indexMap[i],
		})
	}
	return result, nil
}
