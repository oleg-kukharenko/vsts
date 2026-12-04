package handlers

import (
	"net"
	"net/http"
	"strings"
)

// ownerIPs may format storage and bypass the access gate. Loopback is always
// included so that a browser on the dashboard host itself has full control.
// Add more with --owner-ip or the OWNER_IP environment variable.
var ownerIPs = map[string]bool{
	"127.0.0.1": true,
	"::1":       true,
}

// SetOwnerIP adds an IP to the owner allowlist at startup.
func SetOwnerIP(ip string) {
	if ip != "" {
		ownerIPs[ip] = true
	}
}

// IsOwner reports whether the request comes from an owner IP.
func IsOwner(r *http.Request) bool {
	return ownerIPs[extractIP(r)]
}

// AuthCheck returns {"owner": true/false} so the client can show owner controls.
func (h *Handler) AuthCheck(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Content-Type", "application/json")
	if IsOwner(r) {
		w.Write([]byte(`{"owner":true}`))
	} else {
		w.Write([]byte(`{"owner":false}`))
	}
}

// extractIP returns the client IP.
//
// Forwarding headers are trusted only when the TCP peer is loopback, i.e. the
// request came through a reverse proxy on this host (nginx sets X-Real-IP to
// the address it accepted the connection from). From any other peer the
// headers are ignored: a client could otherwise claim an owner IP by sending
// X-Forwarded-For itself.
func extractIP(r *http.Request) string {
	peer, _, err := net.SplitHostPort(r.RemoteAddr)
	if err != nil {
		peer = r.RemoteAddr
	}
	if ip := net.ParseIP(peer); ip != nil && ip.IsLoopback() {
		if xri := strings.TrimSpace(r.Header.Get("X-Real-IP")); xri != "" {
			return xri
		}
	}
	return peer
}
