# src/cpp — export, emulators, passenger counting

| Path | Executable | What |
|---|---|---|
| `core/video_export*.cpp`, `core/tl_export_tlmjpeg.cpp`, `core/tl_ffmpeg_decoder.cpp`, `core/telemetry_client.cpp` | `video_export`, `video_export_gui` | export of a time range to MKV with GPS, CAN and IMU on the frame |
| `core/emitter_video_gui.cpp` | `emitter_video_gui` | camera emulator: GStreamer RTSP server per camera; `--all-on`, `--media-dir`, `--bind`, `--public-host` |
| `core/emitter_telemetry.cpp` | `emitter_telemetry` | GPS (UBX), J1939 CAN on `vcan0`, IMU and environment, cellular signal |
| `depth_emitter/` | `emitter_depth` | synthetic depth camera: bus scene, passengers, noise model, ground truth, TCP 8574 |
| `depth_viewer/` | `depth_viewer` | SDL viewer for the depth stream |
| `count/` | `passenger_counter` | foreground, blobs, tracking, line crossing, validation against ground truth |
| `include/telemetry_protocol.hpp` | — | C++ mirror of the daemon's IPC structures |

Build: `ninja -C build` (needs FFmpeg, libjpeg-turbo, GStreamer RTSP server,
Qt 6 Widgets, SDL2). `video_export_gui` and `emitter_video_gui` are skipped
when Qt 6 is missing.

Check: `./scripts/demo_export.sh` while the demo runs; for counting see
[docs/passenger-counting.md](../../docs/passenger-counting.md).

`video_export tl-mjpeg --cam 0 --start-ms … --end-ms … --out x.mkv --codec h265`
exports camera 1 (zero-based); `TL_H265_FAST=1` uses a VAAPI encoder;
`--codec mjpeg` encodes in-process without `ffmpeg` encoders.
