# deploy/

Configuration examples for an installation. Addresses are placeholders
(`example.org`, `192.0.2.0/24`).

| Path | What | Installed as |
|---|---|---|
| [docker/](docker/README.md) | the one-machine demo in a container | — |
| `mosquitto/vsts.conf`, `mosquitto/acl.vsts` | broker listeners on 127.0.0.1:1884 (MQTT) and :9001 (WebSocket), ACL `telemetry/#` | `/etc/mosquitto/conf.d/vsts.conf`, `/etc/mosquitto/acl.vsts` |
| `nginx/vsts.conf` | reverse proxy to the dashboard server, including the WebSocket | `/etc/nginx/sites-available/vsts` |
| `systemd/telemetry.service` | recorder: all processes, with cgroup delegation | `/etc/systemd/system/` on the recorder |
| `systemd/telemetry-go.service` | dashboard server as an unprivileged user | `/etc/systemd/system/` on the server |

More units are in [scripts/](../scripts/README.md) (`ssh-tunnel.service`,
`telemetry-loop-storage.service`). The procedure is in
[docs/deployment.md](../docs/deployment.md).
