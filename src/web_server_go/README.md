# src/web_server_go — dashboard server

`telemetry_web_server` (Go, no cgo) serves the browser dashboard
(`static/`), an HTTP API, the exports directory and the app distribution page,
and proxies the browser's MQTT WebSocket (`/telemetry/ws`) to Mosquitto.
System control (start, stop, events, disk status, camera switches) runs on
the recorder through SSH, or in a local shell with `STAND_LOCAL=1`.

| File | What |
|---|---|
| `main.go` | flags, routes, WebSocket proxy, access gate |
| `handlers/auth_gate.go`, `handlers/owner.go` | access code (`VSTS_GATE_CODE`), owner addresses (`OWNER_IP`) |
| `handlers/ssh.go` | recorder control over SSH or locally |
| `handlers/event_report.go`, `handlers/event_xlsx.go` | black-box events as JSON and XLSX |
| `handlers/handlers.go` | exports, incident videos, reports, app version |
| `static/` | dashboard (`index.html`, `js/dashboard.js`); the resource-manager monitor is a tab of it (`js/drm.js`) |

Build: `CGO_ENABLED=0 go build -o ../../build/telemetry_web_server .`
Check: `go vet ./...`; run with
`STAND_LOCAL=1 ../../build/telemetry_web_server --port 5001 --mqtt-ws http://127.0.0.1:9001`
and open http://127.0.0.1:5001/.

Flags: `--host` (default 127.0.0.1), `--port`, `--exports`, `--static`,
`--ssh-key`, `--mqtt-ws`, `--owner-ip`, `--format-password`. Environment:
see [docs/deployment.md](../../docs/deployment.md#92-dashboard-server).
