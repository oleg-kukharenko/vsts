# Deployment guide

This guide installs VSTS from source on one or two x86-64 machines running
Ubuntu 24.04 LTS. Every data source is emulated: 2 to 20 virtual cameras stream
looped video files, and a telemetry emulator produces GPS, J1939 CAN, IMU and
cellular signal data. No Jetson and no vehicle hardware are needed.

For a quick look, `./scripts/demo.sh` (or `make demo`, or the Docker image in
[deploy/docker/](../deploy/docker/README.md)) does steps 3 to 9 of the
single-machine setup for you with 4 cameras and an image file as storage. This
guide is the manual path: use it to understand what runs where, to run 20
cameras, or to split the system across machines.

> **Warning: the daemon writes directly to a block device and destroys its
> contents.** Point `storage.device` only at a dedicated USB drive, at the
> loop image created in step 5, or at an image file. Never at a disk that
> holds data.
>
> **The resource manager (`drm_manager`) changes cgroups and can freeze
> processes.** Run it on a dedicated machine or in a VM.

## Contents

1. [Topologies](#1-topologies)
2. [Install packages](#2-install-packages)
3. [Build](#3-build)
4. [Prepare camera clips](#4-prepare-camera-clips)
5. [Prepare storage](#5-prepare-storage)
6. [Configure](#6-configure)
7. [Set up permissions](#7-set-up-permissions)
8. [Start the recorder](#8-start-the-recorder)
9. [Set up the dashboard](#9-set-up-the-dashboard)
10. [Verify](#10-verify)
11. [Two machines: cameras on a separate host](#11-two-machines-cameras-on-a-separate-host)
12. [Two machines: dashboard on a separate server](#12-two-machines-dashboard-on-a-separate-server)
13. [Start on boot](#13-start-on-boot)
14. [Stop and clean up](#14-stop-and-clean-up)
15. [Troubleshooting](#15-troubleshooting)

## 1. Topologies

All processes and how video reaches the storage:

```
 camera emulator                         recorder
 ───────────────                         ────────
 emitter_video_gui                       gst-launch-1.0 (one per camera,
   RTSP server per camera   ── RTSP ──▶    started by the daemon)
   cam1.ts … camN.ts         RTP/TCP        rtspsrc ! depay ! parse
   looped from disk          :8554+N-1      ! tcpclientsink ──▶ telemetry_poc
                                                            127.0.0.1:10000+N-1
                                                                   │
 emitter_telemetry ── GPS FIFO, vcan0, JSON files ────────────────▶│
                                                                   ▼
                                                     raw block storage
 mqtt_export_service ── unix sockets ──▶ telemetry_poc, drm_manager
 passenger_counter   ── unix socket  ──▶ drm_manager
        │
        ▼ MQTT :1884
 Mosquitto :9001 (WebSocket) ◀── telemetry_web_server :5001 ◀── nginx :80/443 ◀── browser, app
 telemetry_web_server ── SSH, or local shell on one machine ──▶ recorder
                         (start/stop, events, disk status, camera switches)
```

Each virtual camera is an RTSP server that packetises an MPEG-TS file as RTP
(H.264 or H.265) and loops it. For each camera the daemon starts a
`gst-launch-1.0` client that pulls the stream with RTP interleaved in the RTSP
TCP connection, strips RTP and pushes the Annex-B elementary stream to the
daemon's per-camera TCP port. The daemon indexes and writes it to raw storage.

Supported layouts:

| Layout | Machine 1 | Machine 2 |
|---|---|---|
| Single machine (sections 2–10) | everything | — |
| Cameras on a separate host (section 11) | camera emulator | recorder, broker, dashboard |
| Dashboard on a separate server (section 12) | recorder and emulators | broker, dashboard, nginx |

The telemetry emulator must run on the recorder: it talks to the daemon
through a FIFO, `vcan0` and files in `/tmp`.

### Ports

| Port | Protocol | Listens on | Used by |
|---|---|---|---|
| 8554 … 8554+N-1 | RTSP, RTP interleaved over TCP | camera emulator | daemon's RTSP clients |
| 10000 … 10000+N-1 | TCP, H.264/H.265 Annex-B | recorder, 127.0.0.1 | RTSP clients → daemon |
| 1884 | MQTT | broker host, 127.0.0.1 | `mqtt_export_service` |
| 9001 | MQTT over WebSocket | broker host, 127.0.0.1 | dashboard server (`--mqtt-ws`), which serves it to the browser and the app at `/telemetry/ws` |
| 5001 | HTTP and WebSocket | dashboard host, 127.0.0.1 | nginx → browser, mobile app |
| 8574 | TCP, depth frames | recorder | depth emulator → passenger counter |
| 80 / 443 | HTTP(S) | dashboard host | browser |
| 22 | SSH | recorder | dashboard server (system control, two-machine setup only) |

Unix sockets on the recorder: `/tmp/telemetry_daemon.sock` (daemon IPC),
`/tmp/drm.sock` (resource manager), `/tmp/emitter_control.sock` (camera
emulator switches).

### Hardware

| | Minimum | Tested |
|---|---|---|
| CPU | 4 cores x86-64 | Intel Core i7-10510U (4 cores, 8 threads, laptop) |
| RAM | 8 GB | 16 GB |
| Disk for the build and clips | 15 GB free | |
| Storage for recording | 4 GB loop image or a dedicated USB drive | 58 GB USB 3.0 drive |

Recording bandwidth is the sum of camera bitrates: 20 cameras × 1.5 Mbit/s is
about 3.75 MB/s of sustained writes, before index and telemetry. Many SD cards
and cheap USB sticks cannot sustain this; see
[section 4.4](#44-bitrate-and-storage-speed).

## 2. Install packages

```bash
sudo apt update
sudo apt install -y \
    build-essential cmake ninja-build pkg-config git \
    libavformat-dev libavcodec-dev libavutil-dev libswscale-dev \
    libturbojpeg0-dev libasound2-dev libsdl2-dev libsdl2-ttf-dev zlib1g-dev libyaml-dev \
    libmosquitto-dev \
    qt6-base-dev \
    libgstreamer1.0-dev libgstrtspserver-1.0-dev libgstreamer-plugins-base1.0-dev \
    gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-plugins-good \
    gstreamer1.0-plugins-bad \
    ffmpeg can-utils mosquitto mosquitto-clients \
    iproute2 kmod libcap2-bin procps psmisc bc curl
```

This list was checked by building and running the demo on a clean
`ubuntu:24.04` image (see `deploy/docker/Dockerfile`). Add `nginx` on the
dashboard host and `autossh` on a recorder that uses the two-machine setup.

- `gstreamer1.0-plugins-good` provides `rtspsrc` and the RTP payloaders,
  `gstreamer1.0-plugins-bad` provides `h265parse` and the MPEG-TS demuxer.
- On a camera-emulator-only host (section 11) you need the Qt6 and GStreamer
  packages plus `ffmpeg`; the rest is optional.

Go: the dashboard server needs Go 1.26 (`src/web_server_go/go.mod`). Ubuntu
24.04 ships an older version, so install it from go.dev:

```bash
GO_VERSION=1.26.3
curl -fsSLO https://go.dev/dl/go${GO_VERSION}.linux-amd64.tar.gz
sudo rm -rf /usr/local/go && sudo tar -C /usr/local -xzf go${GO_VERSION}.linux-amd64.tar.gz
echo 'export PATH=$PATH:/usr/local/go/bin' >> ~/.profile && . ~/.profile
go version
```

Check that the kernel uses cgroups v2 and has the `vcan` module:

```bash
stat -fc %T /sys/fs/cgroup      # must print: cgroup2fs
modinfo vcan >/dev/null && echo vcan ok
```

On Ubuntu cloud images `vcan` is in a separate package:
`sudo apt install linux-modules-extra-$(uname -r)`.

## 3. Build

```bash
git clone https://github.com/oleg-kukharenko/vsts.git ~/vsts
cd ~/vsts
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build
```

The build produces these executables in `build/`:

| Executable | Role |
|---|---|
| `telemetry_poc` | recording daemon |
| `emitter_video_gui` | camera emulator (Qt window, or headless with `--all-on`) |
| `emitter_telemetry` | GPS, CAN, IMU and RSSI emulator |
| `emitter_depth` | depth sensor emulator (started by the resource manager) |
| `passenger_counter` | passenger counting (started by the resource manager) |
| `drm_manager`, `drm_ctl` | resource manager and its CLI |
| `mqtt_export_service` | MQTT bridge and export requests |
| `video_export`, `video_export_gui` | export of a fragment to MKV with telemetry overlay |
| `event_query`, `incident_report` | event list and incident reports |
| `depth_viewer` | viewer for the depth emulator stream |
| `tl_selftest` | offline timeline test (`ctest`) |
| `test_telemetry_daemon_client` | SDL window with live daemon status (not an automated test) |
| `telemetry_web_server` | dashboard server (also built by `go build`, below) |

Dashboard server:

```bash
cd ~/vsts/src/web_server_go
CGO_ENABLED=0 go build -o ../../build/telemetry_web_server .
```

## 4. Prepare camera clips

The camera emulator reads one file per camera, `cam1.ts` … `cam20.ts`, from its
media directory (default `src/media/`, change with `--media-dir`). The files are
not in the repository; you generate them.

### 4.1. Format requirements

| Property | Requirement | Why |
|---|---|---|
| Container | MPEG-TS (`.ts`) | the emulator pipeline is `filesrc ! tsdemux` |
| Video codec | H.264 or H.265, **as set for this camera in `config/system.yaml`** (`cameras.streams[].codec`) | the daemon's RTSP client uses the matching depayloader |
| Default codec layout | odd camera IDs H.265, even IDs H.264 | matches the shipped `system.yaml` |
| Resolution, frame rate | as in `system.yaml` (default 1280×720, 15 fps) | export and the dashboard assume the configured values |
| Keyframe interval | 1–2 s (`-g 15` … `-g 30` at 15 fps) | export starts at a keyframe; longer GOPs make exports start late |
| B-frames | none (`-bf 0`) | keeps the stream simple for the depayloader and the index |
| Audio | none | audio is captured separately (ALSA) |
| Duration | 1 hour or more | see 4.3 |
| Bitrate | as in `system.yaml` (default 1.5 Mbit/s) or lower | see 4.4 |

### 4.2. Option A: synthetic test clips (recommended)

`scripts/make_demo_media.sh` generates clips from the FFmpeg `testsrc2`
pattern with the camera number, codec and a clock on every frame. Codec,
resolution, frame rate and bitrate of each camera come from
`config/system.yaml`:

```bash
cd ~/vsts
CAMERAS=20 DURATION=3600 ./scripts/make_demo_media.sh
ls -lh src/media/
```

Without the script, one camera by hand (camera 1, H.265):

```bash
mkdir -p src/media
ffmpeg -f lavfi -i "testsrc2=size=1280x720:rate=15" -t 600 \
  -vf "drawtext=text='CAM 1  %{pts\:hms}':x=20:y=20:fontsize=36:fontcolor=white:box=1:boxcolor=black@0.5" \
  -c:v libx265 -preset fast -b:v 1500k -x265-params "keyint=15:min-keyint=15:bframes=0" \
  -f mpegts /tmp/cam1_10min.ts
# loop the 10-minute segment to one hour without re-encoding
ffmpeg -stream_loop 5 -i /tmp/cam1_10min.ts -c copy -f mpegts src/media/cam1.ts
```

For an H.264 camera (even IDs) use
`-c:v libx264 -preset fast -b:v 1500k -g 15 -bf 0`.

Encoding the 10-minute segment once and looping it with `-c copy` is much
faster than encoding a full hour.

### 4.3. Option B: your own clips

`src/Video_samples/prepare_media.sh` converts your own clips into looped
streams with the right codec, size, frame rate and keyframe interval per
camera:

```bash
# source clips named cam1.mp4 … cam20.mp4
SOURCE_DIR=/path/to/clips DURATION=3600 PARALLEL=4 \
  ./src/Video_samples/prepare_media.sh
```

| Variable | Default | Meaning |
|---|---|---|
| `SOURCE_DIR` | `src/Video_samples` | where `cam{N}.mp4` are read from |
| `DURATION` | 3600 | output length in seconds |
| `BITRATE` | per camera from the script table (1.5M) | override for all cameras, e.g. `700k` |
| `PARALLEL` | 4 | simultaneous encodes |

The script encodes each source once and stream-copies it up to `DURATION`.
Short source clips are fine: a 20-second clip becomes a one-hour loop.

Use only footage you have the right to use. Recordings of people, vehicle
number plates or recognisable places are personal data in many jurisdictions.

Why one hour: when a file ends, the emulator closes the RTSP session and the
daemon reconnects (after 2 s). With short files this shows up as a short gap
every few minutes. One-hour files make this a rare event.

### 4.4. Bitrate and storage speed

Measure the sustained write speed of the storage device before choosing the
number of cameras and their bitrate:

```bash
# DESTROYS DATA on the device. Use only the dedicated recording drive.
sudo dd if=/dev/zero of=/dev/sdX bs=1M count=500 oflag=direct status=progress
```

| Cameras × bitrate | Video write rate | Needs a device with at least |
|---|---|---|
| 4 × 1.5 Mbit/s | 0.75 MB/s | 2 MB/s |
| 20 × 0.7 Mbit/s | 1.75 MB/s | 4 MB/s |
| 20 × 1.5 Mbit/s | 3.75 MB/s | 8 MB/s |

Keep at least 2× headroom: exports read from the same device while recording
continues. On a too-slow device the daemon's write queue grows and cameras
show gaps.

## 5. Prepare storage

The daemon opens `storage.device` from `config/system.yaml` (default
`/dev/telemetry-storage`, a stable symlink) and sizes the whole layout from the
device size. Choose one of the two options.

### 5.1. Option A: loop image (no spare drive needed)

```bash
sudo ./scripts/setup_loop_storage.sh
ls -lL /dev/telemetry-storage
```

This creates a sparse image (`/var/lib/telemetry/raw_storage.img`, 28.65 GiB
apparent size, only written blocks use space), attaches it as a loop device and
points `/dev/telemetry-storage` at it. Put the image on ext4 or xfs, not tmpfs.
The loop device does not survive a reboot; section 13 installs a unit that
re-attaches it.

### 5.2. Option B: dedicated USB drive

Bind the drive by its serial number so that no other drive can ever be
mistaken for it:

```bash
udevadm info -q property -n /dev/sdX | grep -E '^ID_(VENDOR|MODEL|SERIAL_SHORT)='
```

Add a line with that serial to `scripts/99-telemetry-storage.rules`:

```
SUBSYSTEM=="block", ENV{DEVTYPE}=="disk", ENV{ID_SERIAL_SHORT}=="<serial>", SYMLINK+="telemetry-storage"
```

Install the rule and check the symlink:

```bash
sudo cp scripts/99-telemetry-storage.rules /etc/udev/rules.d/
sudo udevadm control --reload && sudo udevadm trigger --subsystem-match=block
ls -l /dev/telemetry-storage
```

Unmount the drive if the desktop mounted it, and remove its file system
signatures so that the desktop stops mounting it:

```bash
sudo umount /dev/sdX?* 2>/dev/null; sudo wipefs -a /dev/sdX
```

If the drive drops off the USB bus and comes back as a different device, the
daemon follows the symlink and resumes recording within about 2 seconds.

### 5.3. Format

The first start with `TELEMETRY_FORMAT_STORAGE=1` writes the superblock,
index, timeline and the rest of the layout:

```bash
cd ~/vsts && mkdir -p logs
TELEMETRY_FORMAT_STORAGE=1 ./build/telemetry_poc --foreground   # wait for
# "Storage initialized successfully", then press Ctrl+C
head -3 logs/system.log
```

The first lines show the detected size and the computed layout, for example
`Auto-sized: 20 cameras, video=26.23 GiB (7511 sec)` for the loop image.
Changing the number of cameras later requires formatting again.

Instead of a block device, `storage.device` may also name an ordinary file on
ext4 or xfs (this is what the demo does): create it with
`fallocate -l 4G /path/storage.img` and format as above.

## 6. Configure

### 6.1. `config/system.yaml`

The shipped file works for a single machine with 20 cameras. Things you may
change:

| Key | Default | Change when |
|---|---|---|
| `cameras.streams` | 20 entries | fewer cameras: delete entries from the end, then format again |
| `cameras.streams[].codec` | odd h265, even h264 | must match the clips (4.1) |
| `cameras.emitter_host` | `127.0.0.1` | camera emulator on another host (section 11) |
| `cameras.base_port` | 8554 | port clash |
| `storage.device` | `/dev/telemetry-storage` | never point at a disk with data |
| `network.rtp_base_port` | 10000 | port clash on the recorder |
| `audio.device_primary` | `plughw:1,0` | your capture device (`arecord -l`); without a microphone the daemon records no audio and keeps running |
| `logging.level` | `INFO` | `DEBUG` for diagnosis (large logs) |

Use another file with `TL_CONFIG=/path/to/system.yaml`.

### 6.2. `config/network.env`

```bash
cp config/network.env.example config/network.env
sudo mkdir -p /etc/telemetry && sudo cp config/network.env /etc/telemetry/network.env
```

For a single machine the defaults are right. The variables matter for
section 12.

## 7. Set up permissions

The daemon and emulators run as an ordinary user. Root is needed once for the
following:

```bash
# virtual CAN bus for the J1939 emulator
sudo ./scripts/setup_vcan.sh

# the resource manager writes cgroup files and signals processes
sudo setcap cap_dac_override,cap_kill+ep build/drm_manager

# raw storage access for the daemon (USB drive or loop device)
sudo usermod -aG disk "$USER"      # log out and in again afterwards
```

Rebuilding `drm_manager` removes the capabilities; repeat the `setcap` line
after every rebuild.

`drm_manager` creates and manages `/sys/fs/cgroup/telemetry.slice/`. When the
recorder runs as a systemd service (section 13), the unit sets
`Delegate=cpu memory pids` so that no extra privileges are needed for the
cgroup tree.

## 8. Start the recorder

`scripts/telemetry-autostart.sh` starts everything in the right order:
emulators first, the daemon 2 s later, then the resource manager and the MQTT
bridge.

```bash
cd ~/vsts
./scripts/telemetry-autostart.sh
```

The same by hand, useful to see each step:

```bash
cd ~/vsts && mkdir -p logs
setsid ./build/emitter_telemetry > logs/emitter_telemetry.log 2>&1 &
QT_QPA_PLATFORM=offscreen setsid ./build/emitter_video_gui --all-on \
    > logs/emitter_video.log 2>&1 &
sleep 2
setsid ./build/telemetry_poc --foreground > logs/daemon.log 2>&1 &
sleep 5
setsid ./build/drm_manager > logs/drm_manager.log 2>&1 &
MQTT_HOST=localhost MQTT_PORT=1884 setsid ./build/mqtt_export_service \
    > logs/mqtt_export.log 2>&1 &
```

Without `--all-on` and `QT_QPA_PLATFORM=offscreen`, `emitter_video_gui` opens a
window where each camera can be switched on and off; the media directory and
the listen address can also be set there.

`emitter_depth` and `passenger_counter` are not started here: the resource
manager starts them when a scenario needs them.

## 9. Set up the dashboard

### 9.1. Mosquitto

```bash
sudo cp deploy/mosquitto/vsts.conf /etc/mosquitto/conf.d/vsts.conf
sudo cp deploy/mosquitto/acl.vsts /etc/mosquitto/acl.vsts
sudo chown root:mosquitto /etc/mosquitto/acl.vsts && sudo chmod 640 /etc/mosquitto/acl.vsts
sudo systemctl restart mosquitto
```

The example opens two listeners on 127.0.0.1 only: 1884 (MQTT, for
`mqtt_export_service`) and 9001 (WebSocket, for nginx). Anonymous access is
allowed because nothing outside the host can reach them; the ACL limits clients
to `telemetry/#`. Do not bind these listeners to a public address:
`mqtt_export_service` supports neither TLS nor passwords.

### 9.2. Dashboard server

On one machine the dashboard server runs the recorder's control commands
(start, stop, events, disk status, camera switches) in a local shell; set
`STAND_LOCAL=1`. In the two-machine setup it uses SSH instead (section 12).

```bash
cd ~/vsts/src/web_server_go
STAND_LOCAL=1 STAND_WORK_DIR="$HOME/vsts" \
../../build/telemetry_web_server --host 127.0.0.1 --port 5001 \
    --mqtt-ws http://127.0.0.1:9001
```

`--mqtt-ws` makes the server proxy the browser's MQTT WebSocket
(`/telemetry/ws`) to Mosquitto, behind the access gate.

| Variable | Meaning |
|---|---|
| `STAND_LOCAL` | `1` = run control commands locally, no SSH |
| `STAND_WORK_DIR` | the repository path on the recorder |
| `STAND_SSH_HOST`, `STAND_TUNNEL_PORT` | (SSH mode) where the recorder's sshd is reachable from the dashboard server |
| `STAND_SSH_USER` | (SSH mode) the user who runs the recorder |
| `STAND_HOSTNAME` | (SSH mode) the recorder's host name; commands are refused if SSH lands on another host |
| `STAND_KNOWN_HOSTS` | (SSH mode) known_hosts file with the recorder's host key; empty = key not checked |
| `VSTS_GATE_CODE` | access code for the dashboard and the app; unset = no access gate (local use only) |
| `OWNER_IP` | addresses that may format storage and bypass the gate; loopback always may |
| `FORMAT_PASSWORD` | password for formatting storage from the dashboard; unset = formatting from the dashboard disabled |

For a systemd unit, see `deploy/systemd/telemetry-go.service`.

### 9.3. nginx

nginx is optional on one machine (open `http://127.0.0.1:5001/` directly). For
access from other devices, put it in front of the dashboard server:

```bash
sudo cp deploy/nginx/vsts.conf /etc/nginx/sites-available/vsts
sudo ln -sf /etc/nginx/sites-available/vsts /etc/nginx/sites-enabled/vsts
sudo rm -f /etc/nginx/sites-enabled/default
sudo nginx -t && sudo systemctl reload nginx
```

The example sends everything, including the WebSocket upgrade for
`/telemetry/ws`, to the dashboard server on 127.0.0.1:5001. Do not route
`/telemetry/ws` to Mosquitto directly: that would bypass the access gate.

On a public server use HTTPS (for example certbot) and set `VSTS_GATE_CODE`.

Open the dashboard. Within a minute the map, gauges and charts update and the
camera tiles show live state.

## 10. Verify

| Check | Command | Expected |
|---|---|---|
| Processes | `pgrep -a -x 'telemetry_poc\|emitter_telemet\|emitter_video_g\|drm_manager\|mqtt_export_ser'` | 5 processes |
| Camera streams | `ffplay -rtsp_transport tcp rtsp://127.0.0.1:8554/stream` | camera 1 plays |
| Cameras in the daemon | `grep 'active cameras' logs/system.log \| tail -1` | `N active cameras` |
| Writes to storage | `cat /sys/block/$(basename $(readlink -f /dev/telemetry-storage))/stat` twice, 10 s apart | field 7 (sectors written) grows |
| CAN | `candump -n 5 vcan0` | J1939 frames |
| MQTT | `mosquitto_sub -h 127.0.0.1 -p 1884 -t 'telemetry/#' -F '%t' -C 50 \| sort \| uniq -c` | `gps`, `can`, `sensors`, `rssi`, `status`, `drm/state` … |
| Dashboard | `curl -s http://127.0.0.1:5001/api/system/disk-status` | `{"status":"valid"}` |

Export one minute of camera 1 to MKV with the telemetry overlay. Use a window
that ended at least 90 s ago and lies inside what has been recorded (this is
what `scripts/demo_export.sh` does):

```bash
END=$(( $(date +%s%3N) - 90000 )); START=$(( END - 60000 ))
TL_H265_FAST=1 ./build/video_export tl-mjpeg --cam 0 --start-ms $START --end-ms $END \
    --out exports/cam1.mkv --codec h265 --output-fps 15 --chunk-ms 5000
```

`--cam` is zero-based: `--cam 0` is camera 1. `TL_H265_FAST=1` needs a VAAPI
encoder; without one, leave it out and the CPU path (libx265) is used. The
dashboard's export button runs the same tool through `mqtt_export_service`.

## 11. Two machines: cameras on a separate host

Use this to take the video encoding load off the recorder, or to test the
recorder against cameras on a real network, as on a bus.

```
 host A: cameras            LAN             host B: recorder + dashboard
 emitter_video_gui ── RTSP, RTP/TCP :8554… ──▶ telemetry_poc and everything else
```

The examples use 192.0.2.11 for host A and 192.0.2.12 for host B.

**Host A (cameras):**

1. Install the Qt6, GStreamer and FFmpeg packages from section 2, clone and
   build (section 3; only `emitter_video_gui` is needed).
2. Prepare the clips (section 4).
3. Start the emulator listening on the LAN address:

   ```bash
   cd ~/vsts
   QT_QPA_PLATFORM=offscreen ./build/emitter_video_gui --all-on \
       --media-dir ~/vsts/src/media --bind 0.0.0.0 --public-host 192.0.2.11
   ```

4. Open the RTSP ports to host B only:

   ```bash
   sudo ufw allow from 192.0.2.12 to any port 8554:8573 proto tcp
   ```

**Host B (recorder):**

1. Do sections 2, 3, 5–7 and 9 as for a single machine. Skip section 4: host B
   needs no clips.
2. In `config/system.yaml` set `cameras.emitter_host: "192.0.2.11"`.
3. Check that host B reaches a camera:

   ```bash
   ffprobe -rtsp_transport tcp rtsp://192.0.2.11:8554/stream
   ```

4. Add `CAMERA_EMULATOR_HOST=192.0.2.11` to `/etc/telemetry/network.env`.
   `telemetry-autostart.sh` and the dashboard's Start button then do not
   start a local camera emulator (`NO_VIDEO_EMITTER=1` does the same for a
   one-off run of the script). The dashboard counts the emulator as running
   while host A answers on port 8554, and the resource view marks it
   `remote` and leaves it out of the process count.
5. The dashboard switches cameras through the emulator's control socket,
   `/tmp/emitter_control.sock`, which exists only on host A. To make the
   camera buttons work, forward it to host B over SSH (key login from host
   B to host A is required):

   ```bash
   ssh -N -o ExitOnForwardFailure=yes -o StreamLocalBindUnlink=yes \
       -L /tmp/emitter_control.sock:/tmp/emitter_control.sock 192.0.2.11
   ```

   Run it as a systemd service with `Restart=always` to keep it up.

Because RTP travels inside the RTSP TCP connection, only TCP ports
8554…8554+N-1 on host A have to be reachable; no UDP ports are needed. The
codec of each camera in host B's `system.yaml` must match the clip on host A.

Real IP cameras work the same way: give each stream its own URL in
`system.yaml` and leave out the emulator:

```yaml
- { id: 1, name: "Front", rtsp_url: "rtsp://192.0.2.101:554/stream",
    codec: h265, fps: 15, bitrate: "2M", width: 1920, height: 1080 }
```

## 12. Two machines: dashboard on a separate server

This mirrors the target setup, where the recorder sits on the bus behind a
cellular link and the dashboard runs on a server.

```
 recorder (bus)                                    server
 telemetry_poc, emulators,          SSH            Mosquitto :1884, :9001
 mqtt_export_service ──▶ :1884 ═══ -L 1884 ══════▶ telemetry_web_server :5001
 sshd :22 ◀════════════════════════ -R 2223 ═════  nginx :443
 exports ─────────────────────── SFTP ───────────▶ /var/www/telemetry/exports
```

One SSH connection, opened by the recorder, carries both directions:

- `-L 1884`: the MQTT bridge publishes to `localhost:1884` on the recorder and
  the messages arrive at the server's localhost broker. Telemetry never
  crosses the internet in clear text, and the bridge needs neither TLS nor a
  password.
- `-R 2223`: the dashboard server reaches the recorder's sshd at
  `localhost:2223` for system control, even though the recorder has no public
  address.

The examples use `server.example.org` for the server.

**Server:**

1. Install `mosquitto`, `nginx` and Go; build `telemetry_web_server`
   (section 3, Go part only).
2. Mosquitto and nginx as in 9.1 and 9.3, with HTTPS.
3. Create a user for the tunnel. It may forward ports and upload exports over
   SFTP, nothing else:

   ```bash
   sudo adduser --disabled-password --gecos '' vststunnel
   sudo useradd --system --home /var/www/telemetry-go vsts     # runs the dashboard
   sudo mkdir -p /var/www/telemetry/exports/{video_export,incident_video,incident_reports}
   sudo chown -R vsts:vsts /var/www/telemetry/exports
   sudo chmod -R 2775 /var/www/telemetry/exports
   sudo usermod -aG vsts vststunnel
   ```

   In `/etc/ssh/sshd_config`, then `sudo systemctl reload ssh`:

   ```
   Match User vststunnel
       AllowTcpForwarding yes
       GatewayPorts no
       X11Forwarding no
       PermitTTY no
       ForceCommand internal-sftp
   ```

   `ForceCommand` does not affect port forwarding (the tunnel runs no
   command), and `scp` on Ubuntu 24.04 uses SFTP, so uploads work.

4. Install the dashboard server as a service: copy the binary and
   `src/web_server_go/static/` to `/var/www/telemetry-go/`, link
   `/var/www/telemetry-go/exports` to `/var/www/telemetry/exports`, put
   `config/network.env` (edited, see below) at `/etc/telemetry/network.env`
   and install `deploy/systemd/telemetry-go.service`. Set
   `STAND_SSH_HOST=127.0.0.1`, `STAND_TUNNEL_PORT=2223`, the recorder's user,
   path and host name, `VSTS_GATE_CODE` and `OWNER_IP`. Create the SSH key
   the server uses for the recorder:

   ```bash
   sudo ssh-keygen -t ed25519 -N '' -f /etc/telemetry/ssh_key
   sudo chown root:vsts /etc/telemetry/ssh_key && sudo chmod 640 /etc/telemetry/ssh_key
   ```

   `scripts/deploy.sh` automates the copying once `config/network.env` is
   filled in.

**Recorder:**

1. Sections 2–8 as for a single machine; no Mosquitto, nginx or dashboard.
2. Create the tunnel key and install it for `vststunnel` on the server:

   ```bash
   ssh-keygen -t ed25519 -N '' -f ~/.ssh/vps_tunnel
   ssh-copy-id -i ~/.ssh/vps_tunnel.pub vststunnel@server.example.org
   ```

3. Allow the dashboard server's key (`/etc/telemetry/ssh_key.pub` from the
   server) in the recorder user's `~/.ssh/authorized_keys`, and install
   `scripts/telemetry-sudoers` (section 7) so that the few root commands the
   dashboard sends work without a password. Then, on the server, record the
   recorder's host key once the tunnel is up (step 6):

   ```bash
   ssh-keyscan -p 2223 127.0.0.1 | sudo tee /etc/telemetry/known_hosts
   ```

4. Set the server in `/etc/telemetry/network.env`:

   ```
   VPS_HOST=server.example.org
   TUNNEL_USER=vststunnel
   STAND_TUNNEL_PORT=2223
   STAND_MQTT_PORT=1884
   ```

5. Tell the MQTT bridge where to upload exports. The destination is set
   only here, on the recorder; export requests from the dashboard or the app
   choose just the subdirectory (`video_export/` or `incident_video/`). In
   `/etc/telemetry/network.env` (read by `telemetry-autostart.sh`):

   ```
   EXPORT_UPLOAD_HOST=server.example.org
   EXPORT_UPLOAD_USER=vststunnel
   EXPORT_UPLOAD_KEY=/home/vsts/.ssh/vps_tunnel
   EXPORT_UPLOAD_DIR=/var/www/telemetry/exports/
   ```

   The upload is a separate SFTP connection to the server's sshd with the
   tunnel key, not a forward of the tunnel. With `EXPORT_UPLOAD_HOST` empty,
   exports stay on the recorder (`EXPORT_LOCAL_DIR`, or the export directory
   `logs/`).

6. Install and start the tunnel:

   ```bash
   sudo apt install -y autossh
   sudo cp scripts/ssh-tunnel.service /etc/systemd/system/
   # edit User= and the key path in the unit; the server user comes from
   # TUNNEL_USER in /etc/telemetry/network.env
   sudo systemctl daemon-reload && sudo systemctl enable --now ssh-tunnel
   systemctl status ssh-tunnel
   ```

`ExitOnForwardFailure` makes the tunnel restart instead of running with one
forward missing. `mqtt_export_service` reconnects by itself when the tunnel
comes back.

## 13. Start on boot

On the recorder:

```bash
sudo cp deploy/systemd/telemetry.service /etc/systemd/system/
# edit User=, Group= and the paths
sudo cp scripts/telemetry-loop-storage.service /etc/systemd/system/   # only with the loop image
sudo systemctl daemon-reload
sudo systemctl enable telemetry-loop-storage telemetry
```

The unit runs `telemetry-autostart.sh` as your user with
`Delegate=cpu memory pids`, which hands the cgroup subtree to the resource
manager. The loop storage unit starts first and does nothing if a USB drive is
present.

## 14. Stop and clean up

```bash
./scripts/stop_system.sh      # thaws frozen cgroups first, then stops everything
```

(The demo has its own `./scripts/demo_stop.sh`, which also removes the cgroups
and stops its Mosquitto and dashboard.)

Then, to remove what the setup created:

```bash
sudo ./scripts/setup_loop_storage.sh --detach
sudo rm /var/lib/telemetry/raw_storage.img
sudo ip link delete vcan0
sudo rmdir /sys/fs/cgroup/telemetry.slice/*.scope /sys/fs/cgroup/telemetry.slice 2>/dev/null
```

## 15. Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `Failed to open storage device: Permission denied`, daemon exits | no `/dev/telemetry-storage`, or the user is not in `disk` | section 5; `groups` must list `disk` |
| Dashboard asks to format a disk that worked before | the drive was replaced or lost its layout | check `logs/system.log` for `Superblock magic mismatch`; format only if the drive is the right one |
| A camera tile stays grey | no clip for it, or the codec in `system.yaml` does not match the clip | `ls src/media/`; `ffprobe src/media/camN.ts` |
| Regular gaps in a camera's recording | clips too short, or storage too slow | 4.3, 4.4 |
| `Camera N: RTSP client exited (failure K in a row)` | the camera or the emulator closed the stream | the daemon retries after 2 s, doubling up to 2 min; check `logs/rtsp_cam_N.log` |
| `vcan0` missing | `vcan` module not loaded | `sudo ./scripts/setup_vcan.sh`; on cloud kernels install `linux-modules-extra` |
| Resource manager logs `Permission denied` on cgroup files | capabilities lost after a rebuild | repeat the `setcap` line from section 7 |
| Dashboard shows "Connected" but 0 msg/s | the MQTT bridge cannot reach the broker | `tail logs/mqtt_export.log`; with section 12 check `systemctl status ssh-tunnel` |
| Dashboard actions return 503 | the dashboard server cannot SSH to the recorder | check `STAND_*` variables, the key, and that sshd runs; on one machine set `STAND_LOCAL=1` |
| Dashboard: "cannot read disk" | the configured `storage.device` is not readable by the dashboard's user | check `ls -lL` of the device, the `disk` group |
| Export fails or is all "NO SIGNAL" | the window is outside what was recorded | export a window that ended at least 90 s ago, after the recorder had run for a while |
| Resource manager: `Device or resource busy` when enabling controllers | cgroups v2 "no internal processes" rule, typically in a container | use the Docker image's entry point (it moves processes into a leaf cgroup), or run under systemd with `Delegate=` |
| No audio | no capture device at `plughw:1,0` | set `audio.device_primary`; recording continues without audio |
| `Illegal instruction` in `video_export` | built with `-DVSTS_NATIVE_OPT=ON` on a CPU without AVX2 | rebuild without the option (it is off by default) |

