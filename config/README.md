# config/

| File | Read by | Notes |
|---|---|---|
| `system.yaml` | daemon, export, emulators, scripts | cameras, storage, telemetry rates, black-box thresholds, logging. Another file: `TL_CONFIG=/path/system.yaml` |
| `network.env.example` | dashboard server, tunnel, autostart, `deploy.sh` | copy to `network.env` (git-ignored), edit, install as `/etc/telemetry/network.env` |

Things to know about `system.yaml`:

- `storage.device` is written to directly and its contents are destroyed.
  The default, `/dev/telemetry-storage`, exists only after you create it
  (udev rule or loop image, see [docs/deployment.md](../docs/deployment.md#5-prepare-storage));
  it can also be an image file.
- The number of entries in `cameras.streams` is the number of cameras; the
  storage layout depends on it, so changing it requires formatting.
- Each stream's `codec` must match the clip the camera emulator plays
  (`scripts/make_demo_media.sh` reads the file and generates matching clips).
- The production section for a Jetson (UART GNSS, `can0`, IIO sensors, LTE
  modem) is present but commented out and has not been tested.

The format password for the dashboard is not stored here; set
`FORMAT_PASSWORD` in the dashboard server's environment.
