# FAQ

## General

**Has this run on a bus?**
No. Everything runs on an x86-64 bench with emulated cameras, GPS, IMU, CAN
bus and depth camera. The target board (Jetson Orin NX) has not been used.

**What is real and what is simulated?**
Real: the recorder daemon, storage format, timeline, black box, export,
resource manager with cgroups, MQTT bridge, dashboard and app, and the
passenger-counting pipeline. Simulated: all data sources, the
machine-learning processes the resource manager schedules (payment, pose,
incident analysis are budgets, not models), and the bus situations
(scripted scenarios).

**Why "DRM"?**
Dynamic resource manager. It has nothing to do with digital rights
management.

## Demo

**Why does the demo need sudo?**
For three things: creating the `vcan0` virtual CAN interface, bringing it up,
and giving `drm_manager` the `cap_dac_override` and `cap_kill` capabilities so
it can write cgroup files and signal processes. Each call is printed before it
runs. The Docker image needs `--privileged` for the same reasons.

**Can I run it without root?**
Run the recorder as a systemd service with `Delegate=cpu memory pids`
(`deploy/systemd/telemetry.service`) and create `vcan0` at boot; then no
process needs root or capabilities. For a quick try, the Docker image keeps
everything inside a container.

**Can the demo damage my machine?**
The daemon writes only to the image file in `demo-data/`. The resource
manager changes cgroups and can freeze processes it manages; it manages only
processes it registered, but run it in a VM or a container if in doubt.
`./scripts/demo_stop.sh` thaws and removes the groups.

**Does the demo use my real disk?**
No. `demo.sh` writes a copy of `config/system.yaml` with `storage.device`
pointing to `demo-data/storage.img`.

**Why is `demo-data/` not allowed on tmpfs?**
The storage image would live in RAM, and a few GB of recording would compete
with the processes for memory. Use ext4 or xfs.

**The export says the daemon has recorded only N seconds.**
`demo_export.sh` exports the minute that ended 90 s ago, so the recorder must
have run for at least 2.5 minutes.

**Why is an export slow while a scenario runs?**
The resource manager runs exports at `LOW` priority: they get CPU only when
recording and the processes a scenario raises do not need it. Without
contention, a one-minute 720p export takes about 13 s on 4 cores without
VAAPI.

**I have no VAAPI GPU.**
The export falls back to the CPU path (libx265 through `ffmpeg`). With VAAPI
(`/dev/dri/renderD128`) and `TL_H265_FAST=1` it encodes on the GPU.

**The resource manager logs `Device or resource busy`.**
cgroups v2 does not allow enabling controllers in a group that has processes
of its own. This happens in containers, where every process starts in the
root group. The Docker image's entry point moves processes into a leaf group
first; in your own container do the same, or run under systemd with
delegation.

**`modprobe vcan` fails.**
On cloud and some minimal kernels the module is in a separate package:
`sudo apt install linux-modules-extra-$(uname -r)`. In a container the module
must be loaded on the host.

## Build

| Symptom | Fix |
|---|---|
| `Package 'yaml-0.1' not found` | `sudo apt install libyaml-dev` |
| `Could NOT find PkgConfig` or missing `.pc` files | install the packages from [deployment.md section 2](deployment.md#2-install-packages) |
| `video_export_gui` and `emitter_video_gui` are not built | Qt 6 not found: `sudo apt install qt6-base-dev` |
| `go: go.mod requires go >= 1.26` | install Go from go.dev, Ubuntu's is older |
| Build stops at `drm_manager` asking for a password | fixed: the post-build `setcap` now uses `sudo -n`; run `sudo setcap` by hand |
| `Illegal instruction` in `video_export` | built with `-DVSTS_NATIVE_OPT=ON` on a CPU without AVX2; rebuild without it |
| GStreamer element `rtspsrc` / `h265parse` missing at run time | `sudo apt install gstreamer1.0-plugins-good gstreamer1.0-plugins-bad` |

## Storage

**Can I use a USB stick?**
Yes, a dedicated one: the daemon erases it. Bind it by serial number with the
udev rule in `scripts/99-telemetry-storage.rules`, so that no other disk can
take its place. Measure its sustained write speed first; 20 cameras at
1.5 Mbit/s need about 4 MB/s, with headroom for exports. The bench used a
58 GB stick writing about 25 MB/s.

**Why not ext4 and files?**
See [architecture.md](architecture.md#raw-block-device-instead-of-a-file-system).

**What happens on power loss?**
The newer of two superblock copies is used, and if the index checkpoint is
older than the last storage update the index is rebuilt by scanning the
video area. Data written in the last second before the loss may be missing.
See [storage-format.md](storage-format.md#recovery-after-a-power-loss).

**The stick dropped off USB and came back as another device.**
The daemon follows the udev symlink and switches to the new device node
within about 2 s, after checking that it carries its own superblock.

**I changed the number of cameras and the daemon refuses to start.**
The layout depends on the number of cameras. Format again
(`TELEMETRY_FORMAT_STORAGE=1`); the old recording is lost.

## Licences

**Is the project GPL because of FFmpeg?**
The source is Apache-2.0. The export tools link the system FFmpeg libraries
and call the `ffmpeg` program; Ubuntu builds FFmpeg with GPL components such
as libx264 and libx265. A binary you build against it and distribute falls
under the GPL. The repository distributes no binaries.

**Can I use the H.264/H.265 recording commercially?**
The codecs may require patent licences for commercial use; check for your
case.

**Can I use the OpenStreetMap tiles?**
The public tile servers are for light use. For a fleet, use your own tile
server or a commercial provider and change the URL in
`src/web_server_go/static/js/dashboard.js` and
`mobile/lib/features/map/screens/map_screen.dart`.
