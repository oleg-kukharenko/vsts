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
)

// Handler holds shared state for HTTP handlers.
type Handler struct {
	exportsDir     string
	staticDir      string
	formatPassword string // password required to format storage disk
}

// Subdirectory constants within exportsDir.
const (
	SubdirVideoExport    = "video_export"
	SubdirIncidentReports = "incident_reports"
	SubdirIncidentVideo  = "incident_video"
)

// New creates a Handler with the given directories.
func New(exportsDir, staticDir, formatPassword string) *Handler {
	// Ensure subdirectories exist
	for _, sub := range []string{SubdirVideoExport, SubdirIncidentReports, SubdirIncidentVideo} {
		os.MkdirAll(filepath.Join(exportsDir, sub), 0755)
	}
	return &Handler{
		exportsDir:     exportsDir,
		staticDir:      staticDir,
		formatPassword: formatPassword,
	}
}

func (h *Handler) videoExportDir() string    { return filepath.Join(h.exportsDir, SubdirVideoExport) }
func (h *Handler) incidentReportsDir() string { return filepath.Join(h.exportsDir, SubdirIncidentReports) }
func (h *Handler) incidentVideoDir() string  { return filepath.Join(h.exportsDir, SubdirIncidentVideo) }

// Index serves static/index.html (GET /).
func (h *Handler) Index(w http.ResponseWriter, r *http.Request) {
	if r.URL.Path != "/" {
		http.NotFound(w, r)
		return
	}
	w.Header().Set("Cache-Control", "no-cache, must-revalidate")
	http.ServeFile(w, r, filepath.Join(h.staticDir, "index.html"))
}

// DrmMonitor serves static/drm.html (GET /drm).
func (h *Handler) DrmMonitor(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Cache-Control", "no-cache, must-revalidate")
	http.ServeFile(w, r, filepath.Join(h.staticDir, "drm.html"))
}

// ExportFile is the JSON representation of an exported video file.
type ExportFile struct {
	Name      string  `json:"name"`
	SizeBytes int64   `json:"size_bytes"`
	SizeMB    float64 `json:"size_mb"`
	Mtime     int64   `json:"mtime"`
}

// ListExports returns JSON list of .mkv files sorted by mtime desc (GET /api/exports).
func (h *Handler) ListExports(w http.ResponseWriter, r *http.Request) {
	entries, err := os.ReadDir(h.videoExportDir())
	if err != nil {
		writeJSON(w, http.StatusOK, []ExportFile{})
		return
	}

	var files []ExportFile
	for _, e := range entries {
		if e.IsDir() || !strings.HasSuffix(strings.ToLower(e.Name()), ".mkv") {
			continue
		}
		info, err := e.Info()
		if err != nil {
			continue
		}
		files = append(files, ExportFile{
			Name:      e.Name(),
			SizeBytes: info.Size(),
			SizeMB:    math.Round(float64(info.Size())/1048576.0*10) / 10,
			Mtime:     info.ModTime().Unix(),
		})
	}

	// Sort by modification time descending (newest first)
	sort.Slice(files, func(i, j int) bool {
		return files[i].Mtime > files[j].Mtime
	})

	if files == nil {
		files = []ExportFile{}
	}

	writeJSON(w, http.StatusOK, files)
}

// DownloadExport sends a file as attachment (GET /exports/{filename}).
// filename may include subdir, e.g. "video_export/cam1_xxx.mkv".
func (h *Handler) DownloadExport(w http.ResponseWriter, r *http.Request) {
	filename := r.PathValue("filename")
	// Clean the path and ensure it doesn't escape exportsDir
	cleaned := filepath.Clean(filename)
	target := filepath.Join(h.exportsDir, cleaned)
	// Path traversal protection
	if !strings.HasPrefix(target, h.exportsDir) {
		http.NotFound(w, r)
		return
	}

	if _, err := os.Stat(target); os.IsNotExist(err) {
		http.NotFound(w, r)
		return
	}

	baseName := filepath.Base(cleaned)
	w.Header().Set("Content-Disposition", fmt.Sprintf("attachment; filename=%q", baseName))
	http.ServeFile(w, r, target)
}

// DeleteExport removes an export file (DELETE /api/exports/{filename}).
// Requires X-Requested-With header (CSRF protection, same as Flask).
func (h *Handler) DeleteExport(w http.ResponseWriter, r *http.Request) {
	// CSRF protection: require X-Requested-With header
	if r.Header.Get("X-Requested-With") == "" {
		writeJSON(w, http.StatusForbidden, map[string]string{
			"error": "missing X-Requested-With header",
		})
		return
	}

	filename := r.PathValue("filename")
	safeName := filepath.Base(filename)
	target := filepath.Join(h.videoExportDir(), safeName)

	if _, err := os.Stat(target); os.IsNotExist(err) {
		writeJSON(w, http.StatusNotFound, map[string]string{
			"error": "not found",
		})
		return
	}

	if err := os.Remove(target); err != nil {
		log.Printf("Failed to delete %s: %v", target, err)
		writeJSON(w, http.StatusInternalServerError, map[string]string{
			"error": "delete failed",
		})
		return
	}

	writeJSON(w, http.StatusOK, map[string]string{
		"deleted": safeName,
	})
}

// AppVersion returns app version info from version.json (GET /api/app/version).
// Replaces __BASE_URL__ placeholder with the actual server URL.
func (h *Handler) AppVersion(w http.ResponseWriter, r *http.Request) {
	versionFile := filepath.Join(h.staticDir, "..", "app", "version.json")
	data, err := os.ReadFile(versionFile)
	if err != nil {
		writeJSON(w, http.StatusNotFound, map[string]string{
			"error": "no app version available",
		})
		return
	}
	baseURL := resolveBaseURL(r)
	result := strings.ReplaceAll(string(data), "__BASE_URL__", baseURL)
	w.Header().Set("Content-Type", "application/json")
	w.Write([]byte(result))
}

// AppManifest serves manifest.plist for iOS OTA install (GET /app/manifest.plist).
// Replaces __BASE_URL__ with actual server URL so iOS can find the IPA.
func (h *Handler) AppManifest(w http.ResponseWriter, r *http.Request) {
	plistFile := filepath.Join(h.staticDir, "..", "app", "manifest.plist")
	data, err := os.ReadFile(plistFile)
	if err != nil {
		http.NotFound(w, r)
		return
	}
	baseURL := resolveBaseURL(r)
	result := strings.ReplaceAll(string(data), "__BASE_URL__", baseURL)
	w.Header().Set("Content-Type", "application/xml")
	w.Write([]byte(result))
}

// AppDir returns the path to the app directory for serving APK/IPA files.
func (h *Handler) AppDir() string {
	return filepath.Join(h.staticDir, "..", "app")
}

// resolveBaseURL builds the scheme+host from the request (respects X-Forwarded headers from nginx).
func resolveBaseURL(r *http.Request) string {
	scheme := "https"
	if proto := r.Header.Get("X-Forwarded-Proto"); proto != "" {
		// Only accept known protocols
		if proto != "https" && proto != "http" {
			proto = "https"
		}
		scheme = proto
	} else if r.TLS == nil {
		scheme = "http"
	}
	host := r.Header.Get("X-Forwarded-Host")
	if host == "" {
		host = r.Host
	}
	return scheme + "://" + host
}

func writeJSON(w http.ResponseWriter, status int, data interface{}) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(status)
	json.NewEncoder(w).Encode(data)
}
