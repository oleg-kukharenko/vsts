# Testing

What is tested, how, and what is not.

## Automated

| Test | Command | Covers | Time |
|---|---|---|---|
| Timeline self-test | `ctest --test-dir build` (`tl_selftest offline …`) | writes a synthetic DATA/GAP pattern into a timeline region in a file and reads it back: layout, slot mapping, 2-bit states | < 1 s |
| Go checks | `cd src/web_server_go && gofmt -l . && go vet ./... && go test ./...` | formatting and static checks; there are no Go unit tests | seconds |
| Integration | `./scripts/test_integration.sh` | see below | about 4 min after the build |
| Secret scan | `gitleaks git --redact .` | history and tree | seconds |
| App analysis | `cd mobile && flutter analyze` | static analysis of the Flutter app; `flutter test` has one widget test | 1 min |

`make test` runs the first two, `make test-integration` the third.

### Integration test

`scripts/test_integration.sh` starts the demo with 2 emulated cameras and a
1 GB storage image, lets it record for 130 s, and checks:

1. the dashboard API reports the system as running;
2. the storage image has a valid superblock (`/api/system/disk-status`);
3. 20 MQTT messages arrive on the broker;
4. the resource manager answers `drm_ctl ps`;
5. an export of 20 s of camera 1 produces an MKV of at least 15 s;
6. after `kill -9` of the daemon and a restart, the same 20 s export again
   without "NO SIGNAL" frames (the index is rebuilt instead of loaded from
   the stale start-up checkpoint);
7. after a clean stop (`SIGTERM`) and a restart, the index loads from its
   checkpoint instead of being rebuilt.

It needs what the demo needs, including `sudo` for `vcan0` and `setcap`. In a
container: `docker run --rm --privileged --init vsts-demo ./scripts/test_integration.sh`.

Result on the bench (Docker, 4 CPUs, 8 GB): 6 of 6 checks in three
consecutive runs. An earlier version failed check 6 when a camera reconnect
gap fell inside the export window; the check now allows up to 20 % of frames
without video, while the defect it guards against gives 100 %.

## Measurements and how they were taken

| Number | Method |
|---|---|
| Clean clone to running dashboard: 238 s | `time ./scripts/demo.sh` in a fresh `ubuntu:24.04` container with the packages pre-installed, 4 cameras, 30-minute clips |
| Docker demo start: 102 s | container start to "Container running" in `docker logs`, 4 cameras, 10-minute clips |
| Recording load: about 16 % of one core, 296 MiB | `ps` over all VSTS processes after 3 minutes of recording, 4 cameras |
| Export: 60 s of 720p in 13 s (CPU) and 4.2 s (VAAPI) | `video_export tl-mjpeg` over the same minute while the Road Accident scenario ran; CPU path libx265, VAAPI path `h264_vaapi` on Intel UHD Graphics with the free iHD driver (it has no HEVC encoder, so H.265 falls back to the CPU) |
| Priority change in 2.3–3.5 ms, freeze in 3 ms | `drm_ctl set-priority` and a busy loop on `cpu.max` / `cgroup.events`, see [resource-manager.md](resource-manager.md#measured) |
| Storage sizing for 29 GB | the formula in `telemetry_config.c` applied to 29 × 10⁹ bytes and the shipped configuration, see [storage-format.md](storage-format.md#sizing); the daemon prints the same figures for a real device on start |
| Passenger counting | 20-minute resource-manager routes, see [passenger-counting.md](passenger-counting.md#measured) |

The build itself with `-Wall -Wextra` gives about 200 warnings, mostly unused
functions and variables, missing field initialisers and sign comparisons; CI
reports the count but does not fail on it.

## Not covered by CI

| What | Why | How to check by hand |
|---|---|---|
| VAAPI fast export path | GitHub runners have no GPU | `TL_H265_FAST=1 ./scripts/demo_export.sh` on a machine with `/dev/dri/renderD128` |
| Freeze and limits of the resource manager under load | needs a writable cgroup tree; the CI job runs it but does not measure | the commands in [resource-manager.md](resource-manager.md#measured) |
| Qt programs (`emitter_video_gui` window, `video_export_gui`) | no display | run them on a desktop; the demo uses the emulator with `--all-on` and `QT_QPA_PLATFORM=offscreen` |
| CAN, when the runner kernel has no `vcan` | kernel module | the integration job is skipped with a warning |
| Real hardware: cameras, GNSS, IMU, CAN bus, depth camera, Jetson | not available | not tested |
| Passenger counting accuracy | 20 minutes per route | the commands in [passenger-counting.md](passenger-counting.md#measured) |
| Power loss on a real USB stick | needs pulling power | the integration test covers a killed daemon, not a torn write |
| Mobile app on a device | no device in CI | `flutter build apk` and install |
