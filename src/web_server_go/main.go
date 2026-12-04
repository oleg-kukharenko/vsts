package main

import (
	"context"
	"flag"
	"log"
	"net/http"
	"net/http/httputil"
	"net/url"
	"os"
	"os/signal"
	"strings"
	"syscall"
	"time"

	"telemetry_web_server/handlers"
)

func main() {
	host := flag.String("host", "127.0.0.1", "Listen address")
	port := flag.String("port", "5000", "Listen port")
	exportsDir := flag.String("exports", "", "Exports directory (default: ./exports)")
	staticDir := flag.String("static", "", "Static files directory (default: ./static)")
	sshKey := flag.String("ssh-key", "", "Path to SSH private key for system control")
	formatPwd := flag.String("format-password", "", "Password for formatting storage from the dashboard (or FORMAT_PASSWORD env; empty disables formatting)")
	mqttWS := flag.String("mqtt-ws", "", "Proxy /telemetry/ws to this MQTT WebSocket URL, e.g. http://127.0.0.1:9001 (use when no nginx is in front)")
	ownerIP := flag.String("owner-ip", "", "Owner IPs, comma-separated (or OWNER_IP env); loopback is always an owner")
	flag.Parse()

	// Format password: flag > env. No default: without one, formatting from
	// the dashboard is refused (format locally with TELEMETRY_FORMAT_STORAGE=1).
	fmtPwd := *formatPwd
	if fmtPwd == "" {
		fmtPwd = os.Getenv("FORMAT_PASSWORD")
	}

	// Owner IPs: may format storage and bypass the access gate
	if *ownerIP != "" {
		for _, ip := range strings.Split(*ownerIP, ",") {
			handlers.SetOwnerIP(strings.TrimSpace(ip))
		}
	}
	if envIPs := os.Getenv("OWNER_IP"); envIPs != "" {
		for _, ip := range strings.Split(envIPs, ",") {
			handlers.SetOwnerIP(strings.TrimSpace(ip))
		}
	}

	if handlers.GateEnabled() {
		log.Println("Access gate enabled (VSTS_GATE_CODE set)")
	} else {
		log.Println("Access gate disabled: VSTS_GATE_CODE not set. Do not expose this server publicly.")
	}

	// Resolve directories relative to executable
	if *exportsDir == "" {
		*exportsDir = "exports"
	}
	if *staticDir == "" {
		*staticDir = "static"
	}

	// Ensure exports directory exists
	if err := os.MkdirAll(*exportsDir, 0755); err != nil {
		log.Fatalf("Cannot create exports dir %s: %v", *exportsDir, err)
	}

	// Load SSH key for system control (optional)
	if *sshKey != "" {
		if err := handlers.InitSSH(*sshKey); err != nil {
			log.Printf("WARNING: SSH system control disabled: %v", err)
		}
	} else if os.Getenv("STAND_LOCAL") == "1" {
		log.Println("STAND_LOCAL=1: system control runs on this machine without SSH")
	} else {
		log.Println("No --ssh-key provided, system control disabled")
	}

	// Setup routes
	mux := http.NewServeMux()

	h := handlers.New(*exportsDir, *staticDir, fmtPwd)
	mux.HandleFunc("GET /", h.Index)
	mux.Handle("GET /drm", http.RedirectHandler("/", http.StatusMovedPermanently)) // the monitor is a tab of the dashboard
	mux.HandleFunc("GET /robots.txt", func(w http.ResponseWriter, r *http.Request) {
		http.ServeFile(w, r, *staticDir+"/robots.txt")
	})
	mux.HandleFunc("GET /api/exports", h.ListExports)
	mux.HandleFunc("GET /exports/{filename...}", h.DownloadExport)
	mux.HandleFunc("DELETE /api/exports/{filename...}", h.DeleteExport)
	mux.Handle("GET /static/", http.StripPrefix("/static/", http.FileServer(http.Dir(*staticDir))))
	mux.HandleFunc("GET /api/app/version", h.AppVersion)
	mux.HandleFunc("GET /app/manifest.plist", h.AppManifest)
	mux.Handle("GET /app/", http.StripPrefix("/app/", http.FileServer(http.Dir(h.AppDir()))))
	mux.HandleFunc("GET /api/system/status", h.SystemStatus)
	mux.HandleFunc("POST /api/system/start", h.SystemStart)
	mux.HandleFunc("POST /api/system/stop", h.SystemStop)
	mux.HandleFunc("GET /api/system/disk-status", h.DiskStatus)
	mux.HandleFunc("POST /api/system/format-storage", h.FormatStorage)
	mux.HandleFunc("POST /api/camera/{id}/toggle", h.CameraToggle)
	mux.HandleFunc("POST /api/camera/all/on", h.CameraAllOn)
	mux.HandleFunc("POST /api/camera/all/off", h.CameraAllOff)
	mux.HandleFunc("POST /api/depth/toggle", h.DepthToggle)

	// Event recorder / black box report API
	mux.HandleFunc("GET /api/events", h.GetEventList)
	mux.HandleFunc("GET /api/events/briefs", h.GetEventBriefs)
	mux.HandleFunc("GET /api/events/{index}", h.GetEventBlock)
	mux.HandleFunc("GET /api/events/{index}/excel", h.ExportEventExcel)
	mux.HandleFunc("POST /api/events/{index}/save", h.SaveEventReport)
	mux.HandleFunc("GET /api/event-reports", h.ListEventReports)
	mux.HandleFunc("DELETE /api/event-reports/{filename...}", h.DeleteEventReport)
	mux.HandleFunc("GET /api/incident-videos", h.ListIncidentVideos)
	mux.HandleFunc("DELETE /api/incident-videos/{filename...}", h.DeleteIncidentVideo)

	// MQTT over WebSocket for the browser, when no nginx does this
	if *mqttWS != "" {
		target, err := url.Parse(*mqttWS)
		if err != nil {
			log.Fatalf("bad --mqtt-ws %q: %v", *mqttWS, err)
		}
		proxy := httputil.NewSingleHostReverseProxy(target)
		proxy.FlushInterval = -1
		// WebSocket upgrade is a GET. The server's read and write timeouts
		// stay on the connection after the upgrade and would cut the MQTT
		// session after 15 s; clear them for this route.
		mux.Handle("GET /telemetry/ws", http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			rc := http.NewResponseController(w)
			_ = rc.SetReadDeadline(time.Time{})
			_ = rc.SetWriteDeadline(time.Time{})
			proxy.ServeHTTP(w, r)
		}))
		log.Printf("Proxying /telemetry/ws to %s", *mqttWS)
	}

	// Auth check (client determines if owner controls should be shown)
	mux.HandleFunc("GET /api/auth/check", h.AuthCheck)

	// Access gate login (active only when VSTS_GATE_CODE is set)
	mux.HandleFunc("POST /auth/login", h.GateLogin)

	addr := *host + ":" + *port
	srv := &http.Server{
		Addr:         addr,
		Handler:      handlers.AuthGateMiddleware(mux),
		ReadTimeout:  15 * time.Second,
		WriteTimeout: 120 * time.Second,
		IdleTimeout:  120 * time.Second,
	}

	// Graceful shutdown
	done := make(chan os.Signal, 1)
	signal.Notify(done, os.Interrupt, syscall.SIGTERM)

	go func() {
		log.Printf("Telemetry Web Server listening on http://%s", addr)
		if err := srv.ListenAndServe(); err != nil && err != http.ErrServerClosed {
			log.Fatalf("Server error: %v", err)
		}
	}()

	<-done
	log.Println("Shutting down...")

	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()

	if err := srv.Shutdown(ctx); err != nil {
		log.Fatalf("Shutdown error: %v", err)
	}
	log.Println("Server stopped")
}
