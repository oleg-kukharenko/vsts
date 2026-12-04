# VSTS — on-board telemetry and video recorder for city buses

[![CI](https://github.com/oleg-kukharenko/vsts/actions/workflows/ci.yml/badge.svg)](https://github.com/oleg-kukharenko/vsts/actions/workflows/ci.yml)

VSTS (Vehicle Smart Telemetry System) records up to 20 camera streams, GPS,
an IMU, J1939 CAN data and audio on a bus, onto a raw block device with a
shared 10 ms timeline, and exports any time range as one video file with the
telemetry drawn on the frames. A resource manager built on cgroups v2 decides
which on-board processes get CPU and memory, and a web dashboard and a mobile
app show the vehicle live.

**Status: MVP.** Everything runs on an x86-64 bench with emulated cameras,
GPS, IMU, CAN bus and depth camera. It has not been installed on a bus and has
not been run on the target Jetson board. See [Limitations](#limitations).

> **Safety.** The recorder writes directly to a block device and destroys
> everything on it. Point `storage.device` only at a dedicated device or at an
> image file. The demo uses an image file. The resource manager changes
> cgroups and can freeze processes: run it in a VM, a container or on a
> machine you can spare.

## Contents

- [What it does](#what-it-does)
- [Architecture](#architecture)
- [Technology](#technology)
- [Hardware](#hardware)
- [Quick start](#quick-start)
- [Measured on the bench](#measured-on-the-bench)
- [Repository layout](#repository-layout)
- [Documentation](#documentation)
- [Limitations](#limitations)
- [License](#license)
- [Support](#support)

## What it does

- **Recording.** The daemon (`telemetry_poc`, C) pulls each camera over RTSP
  (H.264 or H.265, without re-encoding) and reads GPS (UBX), the IMU,
  SocketCAN (nine J1939 PGNs) and ALSA audio. Every stream is stamped with the
  daemon's clock on arrival and written to its own area of a raw block device.
- **One timeline for all streams.** A 10 ms slot grid records, per stream,
  whether a slot has data, is a gap (the stream was expected but nothing
  arrived), or was never recorded. Exports and the dashboard use it to find
  data and to show gaps honestly.
- **Crash-safe layout.** Two alternating superblock copies with CRC32, three
  rotating index checkpoints (A/B/C), automatic sizing of all areas from the
  device size. See [docs/storage-format.md](docs/storage-format.md).
- **Black box.** An event recorder keeps 30 s of IMU and speed samples in
  memory and saves 30 s before and 20 s after a collision (1.0 g), hard
  braking or acceleration (0.6 g) or a rollover (30°).
- **Export.** `video_export` cuts any time range of a camera into an MKV with
  GPS, CAN and IMU values on the frame; with a VAAPI encoder it uses a faster
  path.
- **Resource manager.** `drm_manager` places processes in cgroups v2 scopes
  and applies one of eight priorities (CPU quota and weight, or freeze). In this version priorities are set by scripted scenarios, by an
  automatic rule for the pose process, by CPU-load throttling and by hand
  (`drm_ctl`); see [docs/resource-manager.md](docs/resource-manager.md).
- **Passenger counting (prototype).** A depth-camera pipeline counts people
  crossing the door line; it is validated only against a synthetic depth
  emulator with ground truth.
- **Dashboard and app.** A Go server with a browser dashboard (map, gauges,
  charts, export, incident reports, resource-manager monitor) and a Flutter
  app read live data over MQTT.

![Dashboard: system status, GPS map, IMU charts, J1939 CAN gauges, video export](docs/img/dashboard.jpg)

*The dashboard during the Road Accident scenario (emulated sources).*

![Resource manager tab: bus context, scenario, incident reports, processes with priorities](docs/img/drm.jpg)

*The resource-manager tab: priorities, real and simulated processes, black-box report.*

![Exported frame with GPS, IMU and CAN values on the frame](docs/img/export_frame.jpg)

*A frame of an export: synthetic camera image with the telemetry of the same moment.*

## Architecture

```mermaid
flowchart LR
    subgraph sources["Sources (emulated on the bench)"]
        CAM["Cameras<br/>emitter_video_gui<br/>RTSP 8554+"]
        TEL["GPS / IMU / CAN<br/>emitter_telemetry<br/>FIFO, JSON, vcan0"]
        DEP["Depth camera<br/>emitter_depth<br/>TCP 8574"]
    end

    subgraph recorder["Recorder"]
        D["telemetry_poc<br/>daemon (C)"]
        S[("Raw block device<br/>superblock, index A/B/C,<br/>timeline, video, telemetry,<br/>audio, event blocks")]
        X["video_export<br/>(C++)"]
        M["mqtt_export_service<br/>(C)"]
        R["drm_manager<br/>cgroups v2"]
        P["passenger_counter<br/>(C++)"]
    end

    subgraph server["Dashboard server"]
        B["Mosquitto<br/>1884, 9001 (WS)"]
        G["telemetry_web_server<br/>(Go)"]
    end

    U["Browser"]
    A["Mobile app<br/>(Flutter)"]

    CAM -- RTSP/TCP --> D
    TEL --> D
    DEP --> P
    D --> S
    X -- "IPC: /tmp/telemetry_daemon.sock" --> D
    M -- IPC --> D
    M -- "IPC: /tmp/drm.sock" --> R
    P -- IPC --> R
    M -- MQTT --> B
    P -- MQTT --> B
    B -- WebSocket --> G
    G --> U
    G --> A
```

On one machine everything runs locally. In a two-machine setup the recorder
keeps an SSH connection to the dashboard server that forwards MQTT and lets
the server start and stop the recorder; see
[docs/deployment.md](docs/deployment.md) and
[docs/architecture.md](docs/architecture.md).

## Technology

| Part | Language and libraries |
|---|---|
| Daemon, MQTT bridge, resource manager, tools | C11, pthreads, libyaml, ALSA, SocketCAN, libmosquitto, zlib, cJSON (vendored), cgroups v2 |
| Export, emulators, passenger counter | C++17, FFmpeg (libav* for decoding, the `ffmpeg` program for encoding), libjpeg-turbo, GStreamer RTSP server, Qt 6 Widgets, SDL2 |
| Dashboard server | Go 1.26, `golang.org/x/crypto/ssh`, excelize |
| Dashboard frontend | JavaScript, Bootstrap, Leaflet (OpenStreetMap tiles), Chart.js, MQTT.js |
| Mobile app | Flutter / Dart, Riverpod, flutter_map, mqtt_client |
| Broker, deployment | Mosquitto, systemd, nginx, autossh |
| Build | CMake + Ninja, Go modules |

## Hardware

| | Used for | CPU | RAM | Storage |
|---|---|---|---|---|
| Development bench | everything in this repository, 20 emulated cameras | Intel Core i7-10510U (4 cores, 8 threads) | 16 GB | 58 GB USB stick as the raw device (about 25 MB/s write) |
| Demo, minimum checked | `scripts/demo.sh` with 4 cameras | 4 cores x86-64 | 8 GB | 10 GB free on ext4 or xfs (image file and clips) |
| Target (not tested) | on the bus | NVIDIA Jetson Orin NX 16 GB | 16 GB | dedicated industrial SD card or SSD |

The bench recorder needs no GPU. An Intel or AMD GPU with VAAPI makes
exports faster. The target also expects an Intel RealSense D457 depth camera
for counting, a u-blox GNSS receiver, an IMU on IIO and a CAN interface; the
configuration for them is in `config/system.yaml` (commented out), but none of
this hardware has been connected.

## Quick start

On Ubuntu 24.04 x86-64 with the packages from
[docs/deployment.md, section 2](docs/deployment.md#2-install-packages) and Go 1.26
from go.dev:

```bash
git clone https://github.com/oleg-kukharenko/vsts.git && cd vsts
./scripts/demo.sh            # build, generate clips, format an image, start
./scripts/demo_export.sh     # after 3 minutes: one minute of camera 1 to MKV
./scripts/demo_stop.sh       # stop; --clean also deletes demo-data/
```

Open http://127.0.0.1:5001/. The map, gauges and charts fill within a minute;
the DRM tab starts the scripted scenarios. `sudo` is used for three things
only: creating `vcan0`, bringing it up, and `setcap` on `drm_manager`.

Or in Docker (no packages on the host; `--privileged` is needed for `vcan0`
and cgroups):

```bash
docker build -f deploy/docker/Dockerfile -t vsts-demo .
docker run -d --name vsts --privileged --init -p 127.0.0.1:5001:5001 vsts-demo
```

See [deploy/docker/README.md](deploy/docker/README.md). A two-machine
installation is described in [docs/deployment.md](docs/deployment.md).

## Measured on the bench

Numbers from runs in December 2026 on the development bench (Intel Core
i7-10510U, 16 GB); the method is in [docs/testing.md](docs/testing.md).

| What | Result | Conditions |
|---|---|---|
| Clean clone to running dashboard | 238 s (build 100 s, clips 127 s) | `demo.sh`, 4 cameras, container with 4 CPUs and 8 GB |
| Demo start from a built Docker image | 102 s, most of it generating clips | 4 cameras, 10-minute clips |
| Recording load, 4 cameras | about 16 % of one core, 296 MiB for all processes | demo, emulated sources |
| Export, CPU path | 60 s of 720p video in 13 s | libx265, container with 4 CPUs, resource manager active, scenario running |
| Export, VAAPI path | 60 s of 720p video in 4.2 s (14× real time) | `h264_vaapi`, Intel UHD Graphics (i7-10510U), free iHD driver |
| Passenger counting, synthetic | 94.7–95.7 % accuracy, 14 MB RSS, 3–4 % of one core | three 20-minute routes with ground truth; see [docs/passenger-counting.md](docs/passenger-counting.md) |
| Integration test | 6 of 6 checks pass, including export after `kill -9` | `scripts/test_integration.sh` in Docker |
| Priority change applied to the cgroup | 2.3–3.5 ms from `drm_ctl` to `cpu.max` | includes starting `drm_ctl` |
| Freeze of a process group | 3 ms to `cgroup.freeze` = frozen | same |
| Storage sizing, 29 GB device | 1 h 58 min of video, index 759 MB, timeline 290 MB | 20 cameras at 1.5 Mbit/s; computed by the sizing code |

## Repository layout

| Path | What |
|---|---|
| [src/c/core/](src/c/core/) | the recorder daemon: capture, synchronisation, raw storage, timeline, IPC |
| [src/c/mqtt_export/](src/c/mqtt_export/) | MQTT bridge: live telemetry, export requests, resource-manager scenarios |
| [src/c/drm/](src/c/drm/) | resource manager and `drm_ctl` |
| [src/c/tools/](src/c/tools/) | `event_query`, `incident_report` (black-box data) |
| [src/c/tests/](src/c/tests/) | `tl_selftest` (timeline), an SDL status monitor for the daemon |
| [src/cpp/](src/cpp/) | export, camera and telemetry emulators, depth emulator and viewer, passenger counter |
| [src/web_server_go/](src/web_server_go/) | dashboard server and browser frontend |
| [mobile/](mobile/) | Flutter app |
| [config/](config/) | `system.yaml` and `network.env.example` |
| [deploy/](deploy/) | Docker demo, Mosquitto, nginx and systemd examples |
| [scripts/](scripts/) | demo, tests, installation, deployment |
| [docs/](docs/) | design and operation documents |

## Documentation

- [docs/architecture.md](docs/architecture.md) — processes, data flow, how streams are aligned
- [docs/storage-format.md](docs/storage-format.md) — on-disk layout, sizing, index, timeline, black box
- [docs/resource-manager.md](docs/resource-manager.md) — priorities, cgroups, scenarios, what is not implemented
- [docs/passenger-counting.md](docs/passenger-counting.md) — pipeline, synthetic scene, validation
- [docs/ipc-protocol.md](docs/ipc-protocol.md) — daemon and resource-manager sockets
- [docs/mqtt-topics.md](docs/mqtt-topics.md) — topics and payloads
- [docs/deployment.md](docs/deployment.md) — one or two machines, step by step
- [docs/testing.md](docs/testing.md), [docs/development.md](docs/development.md), [docs/faq.md](docs/faq.md)
- [ENG_DRM_SPECIFICATION.md](ENG_DRM_SPECIFICATION.md), [ENG_COUNTING_SPECIFICATION.md](ENG_COUNTING_SPECIFICATION.md) — design specifications; they describe more than is implemented, the docs above say what is

## Limitations

- All sources are emulated. No real camera, GNSS receiver, IMU, CAN bus or
  depth camera has been connected, and the system has not run on a bus or on
  a Jetson.
- The resource manager's rule engine from the specification (priorities
  derived from doors, speed and acceleration) is not implemented; scenarios
  set priorities on a fixed timeline. The machine-learning processes
  (payment, pose, incident) are simulated budgets, not models.
- Passenger counting is checked only on synthetic depth data from its own
  emulator. Accuracy on real data is unknown.
- The recorder uses buffered writes with periodic `fdatasync`, not `O_DIRECT`.
  After a power loss the index is rebuilt by scanning the written area; data
  overwritten after a wrap-around is not re-indexed.
- The per-slot IDR bitmap is reserved in the timeline but not filled yet.
- MQTT between the recorder and the broker has no TLS or passwords; in a
  two-machine setup it goes through the SSH tunnel, and the broker listens on
  loopback only.
- H.264 and H.265 may require patent licences for commercial use.
- The dashboard uses the public OpenStreetMap tile servers, which are not for
  production load; use your own tile server.

## License

Apache License 2.0, see [LICENSE](LICENSE) and [NOTICE](NOTICE). Third-party
components and their licences are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

The export tools link the system FFmpeg libraries and call the `ffmpeg`
program. Ubuntu's FFmpeg is built with GPL components (for example libx264 and
libx265), so binaries you build and distribute against it fall under the GPL.
The source code in this repository stays under Apache-2.0. No binaries are
distributed.

## Support

Questions and paid work: [SUPPORT.md](SUPPORT.md). Security issues:
[SECURITY.md](SECURITY.md).

- Upwork: https://www.upwork.com/freelancers/~01b961457b9b5559b1
- Email: info@starflow.team
