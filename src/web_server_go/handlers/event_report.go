package handlers

import (
	"encoding/json"
	"fmt"
	"log"
	"math"
	"net/http"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"time"
)

// ── SSH-proxied event queries ──
// event_query runs on the stand, queries daemon IPC locally, returns JSON.

func eventQuerySSH(args string) (string, error) {
	if !sshEnabled() {
		return "", fmt.Errorf("SSH not configured")
	}
	cmd := fmt.Sprintf("cd %s && ./build/event_query %s", sshWorkDir, args)
	return runSSHOutput(cmd)
}

// ── JSON response types ──

type eventListResponse struct {
	Count int `json:"count"`
}

type eventBrief struct {
	Index          int    `json:"index"`
	TriggerType    string `json:"trigger_type"`
	Severity       int    `json:"severity"`
	TriggerWallSec uint32 `json:"trigger_wall_sec"`
	TriggerTimeMs  uint32 `json:"trigger_time_ms"`
}

type eventDetailJSON struct {
	TriggerType    string       `json:"trigger_type"`
	Severity       int          `json:"severity"`
	PreSamples     int          `json:"pre_samples"`
	PostSamples    int          `json:"post_samples"`
	SampleRateHz   int          `json:"sample_rate_hz"`
	TriggerTimeMs  uint32       `json:"trigger_time_ms"`
	TriggerWallSec uint32       `json:"trigger_wall_sec"`
	DurationSec    float64      `json:"duration_sec"`
	PreSeconds     int          `json:"pre_seconds"`
	PostSeconds    int          `json:"post_seconds"`
	Samples        []sampleJSON `json:"samples"`
}

type sampleJSON struct {
	TimestampMs uint32  `json:"t"`
	SpeedMph    float32 `json:"speed"`
	AccelX      float32 `json:"ax"`
	AccelY      float32 `json:"ay"`
	AccelZ      float32 `json:"az"`
	GyroX       float32 `json:"gx"`
	GyroY       float32 `json:"gy"`
	GyroZ       float32 `json:"gz"`
}

// eventFilename generates a filename using wall clock time of the incident.
func eventFilename(evt *eventDetailJSON, blockIdx int) string {
	if evt.TriggerWallSec > 0 {
		t := time.Unix(int64(evt.TriggerWallSec), 0)
		return fmt.Sprintf("event_%d_%s_%s.xlsx", blockIdx, evt.TriggerType,
			t.Format("02012006_150405"))
	}
	// Fallback for old events without wall clock
	t := time.Now()
	return fmt.Sprintf("event_%d_%s_%s.xlsx", blockIdx, evt.TriggerType,
		t.Format("02012006_150405"))
}

// ── HTTP Handlers ──

// GetEventList returns the number of recorded events (GET /api/events).
func (h *Handler) GetEventList(w http.ResponseWriter, r *http.Request) {
	out, err := eventQuerySSH("list")
	if err != nil {
		log.Printf("GetEventList SSH error: %v", err)
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{
			"error": "stand unavailable: " + err.Error(),
		})
		return
	}

	out = strings.TrimSpace(out)
	// event_query outputs JSON directly
	var resp eventListResponse
	if err := json.Unmarshal([]byte(out), &resp); err != nil {
		log.Printf("GetEventList parse error: %v (raw: %s)", err, out)
		writeJSON(w, http.StatusInternalServerError, map[string]string{
			"error": "parse error",
		})
		return
	}

	writeJSON(w, http.StatusOK, resp)
}

// GetEventBriefs returns brief info for all events (GET /api/events/briefs).
func (h *Handler) GetEventBriefs(w http.ResponseWriter, r *http.Request) {
	out, err := eventQuerySSH("briefs")
	if err != nil {
		log.Printf("GetEventBriefs SSH error: %v", err)
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{
			"error": "stand unavailable: " + err.Error(),
		})
		return
	}

	out = strings.TrimSpace(out)
	var briefs []eventBrief
	if err := json.Unmarshal([]byte(out), &briefs); err != nil {
		log.Printf("GetEventBriefs parse error: %v (raw: %.200s)", err, out)
		writeJSON(w, http.StatusInternalServerError, map[string]string{
			"error": "parse error",
		})
		return
	}

	writeJSON(w, http.StatusOK, briefs)
}

// GetEventBlock returns event data as JSON (GET /api/events/{index}).
func (h *Handler) GetEventBlock(w http.ResponseWriter, r *http.Request) {
	indexStr := r.PathValue("index")
	var blockIdx int
	if _, err := fmt.Sscanf(indexStr, "%d", &blockIdx); err != nil {
		writeJSON(w, http.StatusBadRequest, map[string]string{"error": "invalid index"})
		return
	}

	out, err := eventQuerySSH(fmt.Sprintf("read %d", blockIdx))
	if err != nil {
		log.Printf("GetEventBlock SSH error: %v", err)
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{
			"error": "stand error: " + err.Error(),
		})
		return
	}

	out = strings.TrimSpace(out)
	// Validate it's JSON and forward
	var parsed eventDetailJSON
	if err := json.Unmarshal([]byte(out), &parsed); err != nil {
		log.Printf("GetEventBlock parse error: %v (raw: %.200s)", err, out)
		writeJSON(w, http.StatusInternalServerError, map[string]string{
			"error": "parse error",
		})
		return
	}

	writeJSON(w, http.StatusOK, parsed)
}

// ExportEventExcel generates and serves an XLSX file with charts (GET /api/events/{index}/excel).
func (h *Handler) ExportEventExcel(w http.ResponseWriter, r *http.Request) {
	indexStr := r.PathValue("index")
	var blockIdx int
	if _, err := fmt.Sscanf(indexStr, "%d", &blockIdx); err != nil {
		writeJSON(w, http.StatusBadRequest, map[string]string{"error": "invalid index"})
		return
	}

	out, err := eventQuerySSH(fmt.Sprintf("read %d", blockIdx))
	if err != nil {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{
			"error": "stand error: " + err.Error(),
		})
		return
	}

	out = strings.TrimSpace(out)
	var parsed eventDetailJSON
	if err := json.Unmarshal([]byte(out), &parsed); err != nil {
		writeJSON(w, http.StatusInternalServerError, map[string]string{"error": "parse error"})
		return
	}

	xlsx, err := buildEventXLSX(&parsed, blockIdx)
	if err != nil {
		log.Printf("ExportEventExcel: build error: %v", err)
		writeJSON(w, http.StatusInternalServerError, map[string]string{"error": "xlsx error"})
		return
	}

	filename := eventFilename(&parsed, blockIdx)

	// Save to incident_reports subdir so it appears in report list
	savePath := filepath.Join(h.incidentReportsDir(), filename)
	if err := xlsx.SaveAs(savePath); err != nil {
		log.Printf("ExportEventExcel: save to %s error: %v", savePath, err)
	} else {
		h.cleanupOldReports(5)
	}

	w.Header().Set("Content-Disposition", fmt.Sprintf("attachment; filename=%q", filename))
	w.Header().Set("Content-Type", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet")
	if err := xlsx.Write(w); err != nil {
		log.Printf("ExportEventExcel: write error: %v", err)
	}
	xlsx.Close()
}

// ListEventReports lists saved event report files (GET /api/event-reports).
func (h *Handler) ListEventReports(w http.ResponseWriter, r *http.Request) {
	entries, err := os.ReadDir(h.incidentReportsDir())
	if err != nil {
		writeJSON(w, http.StatusOK, []ExportFile{})
		return
	}

	var files []ExportFile
	for _, e := range entries {
		if e.IsDir() {
			continue
		}
		name := e.Name()
		info, err := e.Info()
		if err != nil {
			continue
		}
		files = append(files, ExportFile{
			Name:      name,
			SizeBytes: info.Size(),
			SizeMB:    math.Round(float64(info.Size())/1048576.0*10) / 10,
			Mtime:     info.ModTime().Unix(),
		})
	}

	if files == nil {
		files = []ExportFile{}
	}

	// Sort by mtime descending (newest first)
	sort.Slice(files, func(i, j int) bool {
		return files[i].Mtime > files[j].Mtime
	})

	writeJSON(w, http.StatusOK, files)
}

// DeleteEventReport deletes a saved event report (DELETE /api/event-reports/{filename}).
func (h *Handler) DeleteEventReport(w http.ResponseWriter, r *http.Request) {
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "missing X-Requested-With"})
		return
	}

	filename := r.PathValue("filename")
	safeName := filepath.Base(filename)

	target := filepath.Join(h.incidentReportsDir(), safeName)
	if _, err := os.Stat(target); os.IsNotExist(err) {
		writeJSON(w, http.StatusNotFound, map[string]string{"error": "not found"})
		return
	}

	if err := os.Remove(target); err != nil {
		writeJSON(w, http.StatusInternalServerError, map[string]string{"error": "delete failed"})
		return
	}

	writeJSON(w, http.StatusOK, map[string]string{"deleted": safeName})
}

// SaveEventReport saves XLSX to server without downloading (POST /api/events/{index}/save).
func (h *Handler) SaveEventReport(w http.ResponseWriter, r *http.Request) {
	indexStr := r.PathValue("index")
	var blockIdx int
	if _, err := fmt.Sscanf(indexStr, "%d", &blockIdx); err != nil {
		writeJSON(w, http.StatusBadRequest, map[string]string{"error": "invalid index"})
		return
	}

	out, err := eventQuerySSH(fmt.Sprintf("read %d", blockIdx))
	if err != nil {
		writeJSON(w, http.StatusServiceUnavailable, map[string]string{"error": "stand error: " + err.Error()})
		return
	}

	var parsed eventDetailJSON
	if err := json.Unmarshal([]byte(strings.TrimSpace(out)), &parsed); err != nil {
		writeJSON(w, http.StatusInternalServerError, map[string]string{"error": "parse error"})
		return
	}

	xlsx, err := buildEventXLSX(&parsed, blockIdx)
	if err != nil {
		writeJSON(w, http.StatusInternalServerError, map[string]string{"error": "xlsx error"})
		return
	}

	filename := eventFilename(&parsed, blockIdx)
	savePath := filepath.Join(h.incidentReportsDir(), filename)
	if err := xlsx.SaveAs(savePath); err != nil {
		xlsx.Close()
		writeJSON(w, http.StatusInternalServerError, map[string]string{"error": "save error"})
		return
	}
	xlsx.Close()
	h.cleanupOldReports(5)

	writeJSON(w, http.StatusOK, map[string]string{"saved": filename})
}

// ListIncidentVideos lists incident video files (GET /api/incident-videos).
// Files are uploaded to incident_video subdir via SCP by mqtt_export_service.
func (h *Handler) ListIncidentVideos(w http.ResponseWriter, r *http.Request) {
	entries, err := os.ReadDir(h.incidentVideoDir())
	if err != nil {
		writeJSON(w, http.StatusOK, []ExportFile{})
		return
	}

	var files []ExportFile
	for _, e := range entries {
		if e.IsDir() {
			continue
		}
		name := e.Name()
		info, err := e.Info()
		if err != nil {
			continue
		}
		files = append(files, ExportFile{
			Name:      name,
			SizeBytes: info.Size(),
			SizeMB:    math.Round(float64(info.Size())/1048576.0*10) / 10,
			Mtime:     info.ModTime().Unix(),
		})
	}

	if files == nil {
		files = []ExportFile{}
	}

	sort.Slice(files, func(i, j int) bool {
		return files[i].Mtime > files[j].Mtime
	})

	writeJSON(w, http.StatusOK, files)
}

// DeleteIncidentVideo deletes an incident video (DELETE /api/incident-videos/{filename}).
func (h *Handler) DeleteIncidentVideo(w http.ResponseWriter, r *http.Request) {
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{"error": "missing X-Requested-With"})
		return
	}

	safeName := filepath.Base(r.PathValue("filename"))

	target := filepath.Join(h.incidentVideoDir(), safeName)
	if _, err := os.Stat(target); os.IsNotExist(err) {
		writeJSON(w, http.StatusNotFound, map[string]string{"error": "not found"})
		return
	}

	if err := os.Remove(target); err != nil {
		writeJSON(w, http.StatusInternalServerError, map[string]string{"error": "delete failed"})
		return
	}

	writeJSON(w, http.StatusOK, map[string]string{"deleted": safeName})
}


// cleanupOldReports keeps only the last maxKeep event report files, deleting oldest.
func (h *Handler) cleanupOldReports(maxKeep int) {
	dir := h.incidentReportsDir()
	entries, err := os.ReadDir(dir)
	if err != nil {
		return
	}

	var reports []os.DirEntry
	for _, e := range entries {
		if !e.IsDir() {
			reports = append(reports, e)
		}
	}

	if len(reports) <= maxKeep {
		return
	}

	// Sort by mod time ascending (oldest first)
	sort.Slice(reports, func(i, j int) bool {
		ii, _ := reports[i].Info()
		jj, _ := reports[j].Info()
		return ii.ModTime().Before(jj.ModTime())
	})

	for i := 0; i < len(reports)-maxKeep; i++ {
		path := filepath.Join(dir, reports[i].Name())
		if err := os.Remove(path); err != nil {
			log.Printf("cleanupOldReports: failed to remove %s: %v", path, err)
		}
	}
}
