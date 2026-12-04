package handlers

import (
	"crypto/rand"
	"crypto/subtle"
	"encoding/hex"
	"net/http"
	"os"
	"strings"
	"sync"
	"time"
)

// --- Access gate: login page with a single access code ---
//
// The gate is enabled only when VSTS_GATE_CODE is set. Without it the
// dashboard is open to anyone who can reach it, which is meant for local use
// behind 127.0.0.1. Owner IPs bypass the gate. Mobile and API clients send the
// code as the Basic Auth password or in the X-Access-Code header. Browsers get
// a login page and, after the right code, a session cookie for 30 days.

var (
	gateSessions   = make(map[string]time.Time) // cookie value -> expiry
	gateSessionsMu sync.Mutex
	gateCookieName = "vsts_gate"
	gateTTL        = 30 * 24 * time.Hour
)

// gateCode returns the access code from VSTS_GATE_CODE; empty disables the gate.
func gateCode() string {
	return os.Getenv("VSTS_GATE_CODE")
}

// GateEnabled reports whether an access code is configured.
func GateEnabled() bool {
	return gateCode() != ""
}

func gateNewSession() string {
	b := make([]byte, 16)
	rand.Read(b)
	token := hex.EncodeToString(b)
	gateSessionsMu.Lock()
	gateSessions[token] = time.Now().Add(gateTTL)
	gateSessionsMu.Unlock()
	return token
}

func gateValidSession(token string) bool {
	if token == "" {
		return false
	}
	gateSessionsMu.Lock()
	defer gateSessionsMu.Unlock()
	exp, ok := gateSessions[token]
	if !ok || time.Now().After(exp) {
		delete(gateSessions, token)
		return false
	}
	return true
}

func codeMatches(got string) bool {
	expected := gateCode()
	if expected == "" || got == "" {
		return false
	}
	return subtle.ConstantTimeCompare([]byte(got), []byte(expected)) == 1
}

// checkBasicAuth: mobile/API clients send the access code as the Basic Auth
// password. The user part is ignored.
func checkBasicAuth(r *http.Request) bool {
	_, pass, ok := r.BasicAuth()
	return ok && codeMatches(pass)
}

// checkCodeHeader: alternative for clients, "X-Access-Code: <code>".
func checkCodeHeader(r *http.Request) bool {
	return codeMatches(r.Header.Get("X-Access-Code"))
}

func requestIsHTTPS(r *http.Request) bool {
	return r.TLS != nil || strings.EqualFold(r.Header.Get("X-Forwarded-Proto"), "https")
}

// AuthGateMiddleware protects the dashboard behind the access-code gate.
// Order: gate disabled -> always-open paths -> owner IP -> header/Basic Auth
// -> session cookie -> login page.
func AuthGateMiddleware(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if !GateEnabled() {
			next.ServeHTTP(w, r)
			return
		}
		path := r.URL.Path
		// /telemetry/ws is deliberately NOT open: it carries live telemetry
		// and accepts export and scenario commands. Browsers send the gate
		// cookie on the WebSocket upgrade, the app sends Basic Auth.
		if strings.HasPrefix(path, "/app/") ||
			strings.HasPrefix(path, "/exports/") ||
			path == "/auth/login" ||
			path == "/robots.txt" {
			next.ServeHTTP(w, r)
			return
		}
		if IsOwner(r) || checkBasicAuth(r) || checkCodeHeader(r) {
			next.ServeHTTP(w, r)
			return
		}
		if c, err := r.Cookie(gateCookieName); err == nil && gateValidSession(c.Value) {
			next.ServeHTTP(w, r)
			return
		}
		// Login page for page loads; 401 for API requests.
		if strings.Contains(r.Header.Get("Accept"), "text/html") || path == "/" {
			serveGatePage(w, false)
			return
		}
		http.Error(w, "Unauthorized", http.StatusUnauthorized)
	})
}

// GateLogin validates the code and sets a session cookie.
func (h *Handler) GateLogin(w http.ResponseWriter, r *http.Request) {
	if !GateEnabled() {
		http.Redirect(w, r, "/", http.StatusFound)
		return
	}
	if err := r.ParseForm(); err != nil {
		http.Error(w, "bad form", http.StatusBadRequest)
		return
	}
	if !codeMatches(r.FormValue("code")) {
		serveGatePage(w, true)
		return
	}
	http.SetCookie(w, &http.Cookie{
		Name:     gateCookieName,
		Value:    gateNewSession(),
		Path:     "/",
		Expires:  time.Now().Add(gateTTL),
		HttpOnly: true,
		Secure:   requestIsHTTPS(r),
		SameSite: http.SameSiteLaxMode,
	})
	http.Redirect(w, r, "/", http.StatusFound)
}

func serveGatePage(w http.ResponseWriter, badCode bool) {
	w.Header().Set("Content-Type", "text/html; charset=utf-8")
	page := gatePageHTML
	if badCode {
		w.WriteHeader(http.StatusUnauthorized)
		page = strings.Replace(page, `id="gate-error" hidden`, `id="gate-error"`, 1)
	} else {
		w.WriteHeader(http.StatusOK)
	}
	w.Write([]byte(page))
}

// gatePageHTML is the login page shown when the gate is enabled.
const gatePageHTML = `<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="robots" content="noindex,nofollow">
<title>VSTS</title>
<style>
body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;
  background:#0d1117;color:#e6edf3;font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
.gate{width:100%;max-width:320px;padding:32px 24px;background:#161b22;border:1px solid #30363d;border-radius:12px}
h1{margin:0 0 4px;font-size:1.4rem;text-align:center}
p{margin:0 0 20px;color:#8b949e;font-size:.9rem;text-align:center}
.gate-form{display:flex;flex-direction:column;gap:12px}
.gate-input{padding:10px 12px;border-radius:8px;border:1px solid #30363d;background:#0d1117;color:#e6edf3;font-size:1rem}
.gate-submit{padding:10px;border:0;border-radius:8px;background:#1f6feb;color:#fff;font-size:1rem;cursor:pointer}
.gate-error{color:#ff7b72;font-size:.85rem;text-align:center}
</style>
</head>
<body>
<div class="gate">
<h1>VSTS</h1>
<p>On-board telemetry and video dashboard</p>
<form class="gate-form" method="POST" action="/auth/login" autocomplete="off">
<label for="gate-code" style="font-size:.85rem;color:#8b949e">Access code</label>
<input class="gate-input" type="password" id="gate-code" name="code" autocomplete="off" autofocus required>
<button class="gate-submit" type="submit">Enter</button>
<div class="gate-error" id="gate-error" hidden>Invalid code</div>
</form>
</div>
</body>
</html>
`
