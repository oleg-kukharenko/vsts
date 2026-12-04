# MQTT topics

All topics start with `telemetry/<device_id>/`. The device ID is
`MQTT_DEVICE_ID` from the environment of `mqtt_export_service` (default: the
host name). Clients subscribe to `telemetry/+/#` and pick the device from the
first messages.

Publishers:

- `mqtt_export_service` (`src/c/mqtt_export/`) — telemetry, exports, the
  resource manager, scenarios; it connects to `MQTT_HOST:MQTT_PORT`
  (default `localhost:1884`).
- `passenger_counter` — counting state.

Subscribers: the browser dashboard (`static/js/dashboard.js`, `drm.js`), the
mobile app (`mobile/lib/core/constants/mqtt_topics.dart`) and
`mqtt_export_service` itself for requests. The Go server has no MQTT client;
it only proxies the browser's WebSocket at `/telemetry/ws` to Mosquitto.

No message is retained. JSON payloads longer than 128 bytes are
zlib-compressed when that makes them smaller; a consumer recognises this by
the first byte `0x78` and inflates (the dashboard uses pako). Export and
counting messages are always plain JSON.

## Telemetry (QoS 0)

| Topic | Interval | Payload |
|---|---|---|
| `status` | 2 s | `uptime` (s), `free_space_mb`, `active_cameras`, `total_errors`, `system_health` (0 OK, 1 warning, 2 critical), `maintenance_mode`, `camera_active_mask`, `depth_active` |
| `health` | 5 s | per-subsystem health (`storage_health`, `memory_health`, `cpu_health`, `network_health`, `temperature_health`, `gpu_health`, `overall_health`), `cpu_usage_pct`, `cpu_cores`, `gpu_usage_pct`, `ram_total_bytes`, `ram_used_bytes` |
| `storage` | 10 s | `total_size`, `used_size`, `free_size` (bytes) |
| `counters` | 5 s | `video_bytes_per_sec`, `audio_bytes_per_sec`, `gps_records_per_sec`, `video_frames_written`, `video_frames_dropped` |
| `gps` | 200 ms (when there is a fix) | `timestamp` (ms), `latitude`, `longitude` (degrees), `altitude` (m), `speed` (km/h), `course` (degrees), `h_accuracy` (m), `fix_type` (0 none, 2 2D, 3 3D, 4 GNSS + dead reckoning), `satellites` |
| `sensors` | 200 ms | `timestamp`, `acceleration_x/y/z` (m/s²), `gyro_x/y/z` (deg/s), `temperature` (°C), `humidity` (%), `pressure` (hPa) |
| `can` | 200 ms | **binary**, 40 bytes little-endian, see below |
| `rssi` | 200 ms | `rssi_dbm` (0 = unknown), `signal_bars` (0–5), `csq` (0–31, 99 = unknown) |

`can` payload (`can_data_t`, `src/c/include/common.h`):

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | `timestamp_ms` (low 32 bits of epoch ms) |
| 4 | f32 | `speed_kmh` (CCVS, SPN 84) |
| 8 | f32 | `rpm` (EEC1, SPN 190) |
| 12 | f32 | `throttle_pct` (EEC2, SPN 91) |
| 16 | f32 | `brake_pct` (EBC1, SPN 521) |
| 20 | f32 | `fuel_pct` (DD, SPN 96) |
| 24 | f32 | `coolant_temp_c` (ET1, SPN 110) |
| 28 | f32 | `oil_temp_c` (ET1, SPN 175) |
| 32 | f32 | `steering_angle_deg` (VDC2, SPN 1807) |
| 36 | u8 | `turn_signals` (bit 0 left, bit 1 right) |
| 37 | u8 | `door_status` (SPN 3411) |
| 38 | u16 | `valid_mask` (which fields were received) |

## Video export (QoS 1)

| Topic | Direction | Payload |
|---|---|---|
| `export/request` | client → service | `request_id` (string), `camera_id` (0–19, zero-based), `start_ms`, `end_ms` (epoch ms), `codec` (`h265` default, `h264`, `mjpeg`), `crf` (default 36), `output_prefix` (default `cam`), `incident_time` (epoch s, optional), `upload` (object, optional: `{"path": "video_export/"}` or `{"path": "incident_video/"}`) |
| `export/status` | service → clients | `request_id`, `status` (`queued`, `accepted`, `exporting`, `uploading`), `progress_pct` (0, 0, 10, 60) |
| `export/result` | service → clients | success: `request_id`, `status: "completed"`, `file_name`, `file_size_bytes`, `duration_sec`, `export_time_sec`; failure: `request_id`, `status: "error"`, `error` |

The service runs one export at a time and queues up to 8 more. It starts
`video_export tl-mjpeg` with a timeout of ten times the requested duration
(at least 120 s, at most 30 min). Where the file goes is decided only by the
service's environment, never by the request:

- `EXPORT_UPLOAD_HOST` set and the request has `upload`: SFTP/scp to
  `EXPORT_UPLOAD_USER@EXPORT_UPLOAD_HOST:EXPORT_UPLOAD_DIR/<subdirectory>/`
  with the key `EXPORT_UPLOAD_KEY`;
- `EXPORT_LOCAL_DIR` set: moved to `$EXPORT_LOCAL_DIR/video_export/` or
  `incident_video/` (chosen by `output_prefix`);
- otherwise: left in `TL_EXPORT_TMP_DIR` (default `logs/`).

The dashboard waits 3 minutes for a result before it reports a timeout.

## Resource manager and scenarios (QoS 1)

| Topic | Interval | Payload |
|---|---|---|
| `drm/state` | 500 ms | `uptime_sec`, `registered_procs`, `active_procs`, `priority_changes`, `incident_count`, `context` {`doors_open`, `motion_state` (0 stopped, 1 moving, 2 braking), `speed_kmh`, `incident_active`, `incident_severity`, `at_stop`, `accel_peak_g`} |
| `drm/processes` | 500 ms | `processes`: [{`name`, `pid`, `priority` (name), `priority_num`, `target_priority`, `cpu_pct`, `gpu_pct`, `mem_mb`, `io_mbps`, `cpu_quota`, `cpu_weight`}], plus a `system` row |
| `drm/log` | on event | `timestamp` (ms), `message` |
| `drm/scenario` | 1 s while a scenario runs, and at start and stop | `scenario_id`, `name`, `elapsed_sec`, `total_sec`, `running`, `accident_triggered` (when set) |
| `drm/scenario/start` | client → service | `{"scenario_id": 1}` … `4` |
| `drm/scenario/stop` | client → service | `{}` |

`accel_peak_g` carries the longitudinal acceleration computed from the
scenario's speed changes, in m/s², despite its name. For the simulated
processes, `cpu_pct`, `gpu_pct` and `mem_mb` are budget figures, not
measurements; see [resource-manager.md](resource-manager.md#simulated-processes).

## Passenger counting (QoS 1)

`counting/state`, about 15 times per second while the counter runs (doors
open):

| Field | Meaning |
|---|---|
| `timestamp_us`, `frame_number` | of the depth frame |
| `total_in`, `total_out`, `salon_count` | counted; `salon_count` starts from the emulator's initial load |
| `gt_total_in`, `gt_total_out`, `gt_salon_count` | ground truth from the emulator |
| `detection_rate`, `accuracy` | percent |
| `blob_count`, `track_count`, `in_error`, `out_error`, `fps` | diagnostics |
| `error_ids` | display IDs of tracks counted wrongly |
| `tracks` | [{`id`, `x`, `y` (mm), `c` (counted), `d` (0 unknown, 1 in, 2 out), `s` (pixels)}] |

`mqtt_export_service` relays `counting/state` from any device ID to its own.
When a scenario stops it publishes one message with all counters at zero.

## Camera switches

The dashboard switches emulated cameras through the dashboard server, which
writes `{"cmd":"toggle_cam","camera_id":N}` to the emulator's control socket
`/tmp/emitter_control.sock`. `mqtt_export_service` also accepts
`camera/toggle` with the same payload and forwards it there; no client
publishes it at present.
