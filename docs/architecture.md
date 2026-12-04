# Architecture

VSTS is a set of separate processes on the recorder plus a dashboard server.
They talk over Unix sockets, files in `/tmp`, TCP and MQTT. This document
lists them, shows how data moves, and explains the main design choices.

## Processes

| Process | Language | Role | Talks to |
|---|---|---|---|
| `telemetry_poc` | C | recorder daemon: capture, synchronisation, storage, timeline, black box, IPC server | cameras (RTSP via `gst-launch-1.0`), GPS FIFO, SocketCAN, JSON files, ALSA, storage device |
| `emitter_video_gui` | C++/Qt, GStreamer | camera emulator: one RTSP server per camera, looping `camN.ts` | daemon's RTSP clients |
| `emitter_telemetry` | C++ | GPS (UBX over a FIFO), J1939 CAN (`vcan0`), IMU and environment (JSON file), cellular signal (JSON file) | daemon |
| `emitter_depth` | C++ | synthetic depth camera with ground truth, TCP 8574 | `passenger_counter` |
| `passenger_counter` | C++ | depth pipeline: foreground, blobs, tracking, line crossing | depth emulator, MQTT, resource manager |
| `drm_manager` | C | resource manager, cgroups v2 | IPC clients |
| `mqtt_export_service` | C | MQTT bridge: live telemetry, export requests, scenario engine, process monitor | daemon IPC, resource-manager IPC, Mosquitto |
| `video_export` | C++ | export of a time range to MKV with overlay | daemon IPC, `ffmpeg` |
| `event_query`, `incident_report` | C | black-box events, incident CSV | daemon IPC |
| `telemetry_web_server` | Go | dashboard: HTTP API, static frontend, MQTT WebSocket proxy, system control | Mosquitto, recorder (local shell or SSH) |
| Mosquitto | — | broker, 127.0.0.1:1884 (MQTT) and :9001 (WebSocket) | |

Start order (`scripts/telemetry-autostart.sh`): emulators, then the daemon
after 2 s, then the resource manager and the MQTT bridge after 5 s. The depth
emulator and the passenger counter are started by the scenario engine when a
scenario needs them.

## Data flow

```mermaid
flowchart TB
    subgraph ingest["Ingest (one thread or process per source)"]
        R1["gst-launch-1.0 per camera<br/>rtspsrc protocols=tcp ! depay ! parse"]
        R2["UBX parser (GPS FIFO)"]
        R3["SocketCAN reader<br/>9 PGN filters"]
        R4["sensors JSON / IIO"]
        R5["ALSA capture"]
    end
    R1 -- "Annex-B over TCP 10000+N" --> T["stamp with daemon clock<br/>on arrival"]
    R2 --> T
    R3 --> T
    R4 --> T
    R5 --> T
    T --> Q["data_synchronizer<br/>per-type ring queues"]
    Q --> W["raw_storage writer<br/>one pwritev per chunk"]
    W --> V[("video ring")]
    W --> TL[("telemetry rings<br/>GPS · sensors · CAN")]
    W --> AU[("audio ring")]
    W --> TIM[("timeline<br/>2 bits × 34 streams × 10 ms")]
    W --> IDX["in-memory index<br/>checkpoints A/B/C"]
    R4 --> EV["event recorder<br/>30 s ring"]
    EV --> EB[("event blocks")]
```

Export reads the same structures through the IPC socket:

1. `TL_EXPORT_SLICE` returns, for `[t0, t1)`, which 10 ms slots have video,
   audio and telemetry.
2. `GET_TELEMETRY_RANGE` returns the GPS, sensor and CAN records of the
   window.
3. `EXPORT_VIDEO` writes the camera's chunks of the window to a temporary
   directory as an elementary stream.
4. `video_export` decodes, draws the telemetry and a clock on each frame,
   fills missing slots with "NO SIGNAL" frames, and encodes (MJPEG in-process
   with libjpeg-turbo, or H.264/H.265 through the `ffmpeg` program), then
   writes MKV.

## Design choices

### Align streams when they arrive, not when they are exported

Every record gets the daemon's wall-clock time when it is received. Video
chunks carry the time of the `recv()` that delivered them; RTP timestamps and
the GNSS time of week are ignored. All streams then live on one time axis,
and the 10 ms timeline can say for any slot which streams have data. An
export is a range query on that axis; there is no clock matching at export
time and no per-camera timestamp translation.

The alternative was to keep each source's own clock and align at export.
That needs a model of every clock's offset and drift, and it fails exactly
when it matters (a camera rebooted, GNSS lost fix). The price of arrival
stamping is that network and buffering jitter becomes timestamp jitter, tens
of milliseconds on a local network.

### Raw block device instead of a file system

A file system on an SD card or USB stick in a vehicle has to survive power
loss mid-write, and journaling adds writes on slow flash. The daemon
instead pre-computes a layout and writes into fixed areas: rings for video,
telemetry and audio, a superblock with two CRC-protected copies, three index
checkpoints and the timeline. After a power loss the newer superblock copy
and an index rebuild from the video area restore the state; there is no
file-system check. The price: no tools can read the device except the daemon,
and the layout must be recomputed (formatted) when the number of cameras
changes. Details: [storage-format.md](storage-format.md).

### "No data" is not "data lost"

The timeline has two kinds of empty: `EMPTY` (nothing was recorded, the
recorder was off) and `GAP` (the recorder ran and expected the stream, but it
did not arrive). A heartbeat writes `GAP` for every stream that has been
silent for a second. An incident review can then tell "camera 3 was offline
from 14:02 to 14:05" from "the system was off".

### Priorities per process, not one global mode

The first resource manager had four global states. A bus changes situation
every minute (stop, doors, moving, incident), and processes need different
treatment at the same moment, so the second version gives every process its
own priority, enforced through cgroups v2. See
[resource-manager.md](resource-manager.md).

### Separate processes

Capture, storage, export, MQTT, counting and resource management are separate
binaries. A crash in the exporter or the MQTT bridge does not stop
recording, each process can be placed in its own cgroup, and the recorder
keeps running with no network. The cost is the IPC protocol
([ipc-protocol.md](ipc-protocol.md)) and more moving parts at start-up.

## Two machines

```
 recorder (bus)                                    server
 telemetry_poc, emulators,          SSH            Mosquitto :1884, :9001
 mqtt_export_service ──▶ :1884 ═══ -L 1884 ══════▶ telemetry_web_server :5001
 sshd :22 ◀════════════════════════ -R 2223 ═════  nginx :443 ◀── browser, app
```

The recorder opens one SSH connection to the server (autossh). Through it the
MQTT bridge publishes to the server's broker as if it were local, and the
dashboard server reaches the recorder's sshd to start and stop processes,
read events and check the disk. The recorder needs no public address and no
open port. Step-by-step setup: [deployment.md](deployment.md).

## Where things are configured

| What | Where |
|---|---|
| Cameras, storage, telemetry rates, black-box thresholds, logging | `config/system.yaml` (`TL_CONFIG` for another file) |
| Hosts, tunnel, access code, owner addresses, export upload | `config/network.env` → `/etc/telemetry/network.env` |
| Device ID for MQTT | `MQTT_DEVICE_ID` (default: host name) |
| Export destination | `EXPORT_LOCAL_DIR`, `EXPORT_UPLOAD_*` |
| Dashboard | command-line flags and `STAND_*`, `VSTS_GATE_CODE`, `OWNER_IP`, `FORMAT_PASSWORD` |
