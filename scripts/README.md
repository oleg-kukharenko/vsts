# scripts/

Shell scripts for the demo, tests, a real installation and deployment.

## Demo and tests (one machine, no hardware)

| Script | What it does |
|---|---|
| `demo.sh` | Builds everything, generates camera clips, creates and formats a storage image in `demo-data/`, starts all processes and the dashboard on `127.0.0.1:5001`. |
| `demo_export.sh` | Exports one minute of a camera from the running demo to MKV with the telemetry overlay. |
| `demo_stop.sh` | Stops the demo, thaws and removes the cgroups; `--clean` deletes `demo-data/`. |
| `make_demo_media.sh` | Generates `src/media/camN.ts` from the FFmpeg `testsrc2` pattern, matching codec, resolution and bitrate in `config/system.yaml`. |
| `test_integration.sh` | Runs the demo with 2 cameras and checks the API, storage, MQTT, the resource manager and an export. |

`demo.sh` and `test_integration.sh` call `sudo` for three things only: creating
`vcan0`, bringing it up, and `setcap` on `drm_manager`. Each call is printed
before it runs.

## Installation on a recorder

| Script | What it does |
|---|---|
| `telemetry-autostart.sh` | Starts emulators, daemon, resource manager and MQTT bridge in order; used by `deploy/systemd/telemetry.service`. |
| `stop_system.sh` | Thaws frozen cgroups and stops all processes. |
| `setup_vcan.sh` | Creates `vcan0` (run as root after each boot). |
| `setup_loop_storage.sh`, `telemetry-loop-storage.service` | File-backed loop device as `/dev/telemetry-storage` when no dedicated stick is attached. |
| `99-telemetry-storage.rules` | udev rule template: symlink a dedicated USB stick, by serial number, to `/dev/telemetry-storage`. |
| `fix_drm_permissions.sh` | Adds the recorder user to `render` and `video` and enables cgroup delegation in `telemetry.service`. |
| `telemetry-sudoers` | sudoers fragment for the commands the dashboard runs on the recorder. |
| `ssh-tunnel.service` | autossh tunnel from the recorder to the dashboard server (two-machine setup). |

## Deployment

| Script | What it does |
|---|---|
| `deploy.sh` | Builds and copies binaries to a recorder and a dashboard server named in `config/network.env`. |
| `bump_mobile_version.sh` | Increments the version in `mobile/pubspec.yaml`. |

See [docs/deployment.md](../docs/deployment.md) for the full procedure.
