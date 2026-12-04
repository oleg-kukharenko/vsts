# src/c/core — recorder daemon

`telemetry_poc`: captures cameras and telemetry, stamps everything with one
clock, writes it to the raw storage device, maintains the timeline and the
black box, and serves the IPC socket.

| File | What |
|---|---|
| `main.c` | start-up order, main loop (sensors, CAN, audio, periodic sync, device check) |
| `camera_capture.c`, `rtp_receiver.c`, `camera_state.c` | one `gst-launch-1.0` RTSP client per camera, TCP receiver of the Annex-B stream, availability checks |
| `process_incoming_data.c` | GPS (UBX), sensors (JSON or IIO), CAN snapshots, audio (ALSA) |
| `can_reader.c`, `can_signals.c` | SocketCAN reader with nine J1939 filters, signal decoding |
| `data_synchronizer.c` | per-type queues between capture and storage |
| `raw_storage.c`, `superblock.c`, `storage_manager.c` | storage layout, writes, index, checkpoints, timeline, re-attachment |
| `event_recorder.c` | black box |
| `command_server.c`, `export_manager.c` | IPC server, export of chunks to files |
| `telemetry_config.c` | `system.yaml` parsing and automatic sizing |
| `power_recovery.c`, `system_monitor.c`, `system_log.c`, `logger.c` | unsafe-shutdown marker, health, logs |

Build: `ninja -C build telemetry_poc`. Check: `ctest --test-dir build`
(timeline self-test), `scripts/test_integration.sh` (daemon with emulators).

Design and formats: [docs/architecture.md](../../../docs/architecture.md),
[docs/storage-format.md](../../../docs/storage-format.md),
[docs/ipc-protocol.md](../../../docs/ipc-protocol.md).
