# IPC protocols

Two Unix-domain stream sockets connect the processes on the recorder:

| Socket | Server | Clients |
|---|---|---|
| `/tmp/telemetry_daemon.sock` | `telemetry_poc` | `video_export`, `video_export_gui`, `mqtt_export_service`, `event_query`, `incident_report`, `test_telemetry_daemon_client` |
| `/tmp/drm.sock` (`DRM_SOCKET` overrides) | `drm_manager` | `mqtt_export_service`, `passenger_counter`, `drm_ctl` |

Both use native little-endian structures. The daemon socket is created with
mode 0600: every client runs as the recorder user, and some commands
(`FORMAT_STORAGE`, `SHUTDOWN_DAEMON`) are not authenticated. The path is fixed
in the server (`command_server.c`); the C++ client reads
`network.command_socket` from `system.yaml`, other clients use the fixed path
or `TL_DAEMON_SOCKET`.

## Daemon socket

### Framing

A request is a 32-byte header followed by `data_size` bytes of payload. The
whole request must arrive in one `recv()` of at most 4096 bytes, so clients
send header and payload in one `write()`. A connection may carry several
requests; the daemon closes it after an export, `FORMAT_STORAGE` or
`SHUTDOWN_DAEMON`.

**Request header** (`command_header_t`, `src/c/include/command_server.h`):

| Offset | Field | Type | Value |
|---|---|---|---|
| 0 | `magic` | u32 | `0x54454C45` ("TELE") |
| 4 | `version` | u16 | 1 |
| 6 | `command` | u16 | see below |
| 8 | `data_size` | u32 | payload length |
| 12 | padding | 4 bytes | zero |
| 16 | `timestamp` | u64 | ms, not checked |
| 24 | `checksum` | u32 | djb2 over the 32 header bytes with this field zero |
| 28 | padding | 4 bytes | zero |

djb2: `h = 5381; for each byte c: h = h * 33 + c` (32-bit). The padding is
part of the checksum, so clients must zero it. A wrong magic, version or
checksum closes the connection without a reply.

**Response header** (48 bytes): the request header copied as received
(32 bytes), then `result_code` (u16), padding (2), `response_size` (u32),
`reserved` (u32), padding (4). `response_size` bytes of payload follow.

### Result codes

Errors are negative integers in the daemon (`src/c/include/errors.h`) and are
sent as `uint16_t`, so the value on the wire is `65536 + code`. A client that
widens the field without sign extension sees, for example, 65528 for −8.

| Code | Name | On the wire |
|---|---|---|
| 0 | `SUCCESS` | 0 |
| −1 | `ERROR_INVALID_PARAMETER` (also the generic `ERROR`) | 65535 |
| −2 | `ERROR_OUT_OF_MEMORY` | 65534 |
| −3 | `ERROR_MEMORY_ALLOC` | 65533 |
| −4 | `ERROR_NOT_IMPLEMENTED` (unknown command) | 65532 |
| −5 | `ERROR_TIMEOUT` | 65531 |
| −6 | `ERROR_BUFFER_TOO_SMALL` | 65530 |
| −7 | `ERROR_INVALID_TIMESTAMP` | 65529 |
| −8 | `ERROR_FILE_NOT_FOUND` | 65528 |
| −9 | `ERROR_INVALID_DATA` | 65527 |
| −10 | `ERROR_NOT_AVAILABLE` | 65526 |
| −11 | `ERROR_NETWORK` | 65525 |
| −12 | `ERROR_SYSTEM` | 65524 |
| −100, −101 | configuration read / invalid | 65436, 65435 |
| −200 … −208 | device open, size, I/O, audio errors, `ERROR_TRY_AGAIN` (−207) | 65336 … 65328 |
| −300 … −310 | storage: init, not ready, I/O, full, corrupt, seek, read, write, sync, format, chunks not found | 65236 … 65226 |
| −320, −321 | thread create, timeline not initialised | 65216, 65215 |
| −400 … −404 | camera init, not found, invalid state, invalid camera, too many cameras | 65136 … 65132 |

**65528 in an export log** is `ERROR_FILE_NOT_FOUND`: the daemon found no
chunks of the camera in the requested window (`export_manager.c`, "No cameras
exported in requested interval"). Usually the window is outside what was
recorded, or before the recorder started.

### Commands

Sizes are in bytes. "packed" structures have no padding.

| Command | Value | Request payload | Response payload |
|---|---|---|---|
| `GET_STATUS` | 0x0001 | — | `system_status_t` (32) |
| `GET_STORAGE_INFO` | 0x0002 | — | `storage_info_t` (32): total, used, free, … |
| `GET_HEALTH` | 0x0003 | — | `system_health_report_t` (8): per-subsystem health 0–2 |
| `EXPORT_VIDEO` | 0x0004 | packed: u32 camera mask, u64 start ms, u64 end ms, char path[256]; optional u32 flags (bit 0: no sidecar files) | — (result code) |
| `EXPORT_TELEMETRY` | 0x0101 | 296: u8 gps, sensors, can; 5 padding; u64 start, end; char path[256]; char format[16] | — |
| `EXPORT_COMBINED` | 0x0102 | as `EXPORT_TELEMETRY` (cameras 1–20) | — |
| `START_MAINTENANCE`, `STOP_MAINTENANCE` | 0x0200, 0x0201 | — | — (no effect yet) |
| `FORMAT_STORAGE` | 0x0300 | — | —; on success the daemon exits (`SIGTERM` to itself) |
| `SYSTEM_CHECK` | 0x0301 | — | u8: 1 = OK |
| `SET_SYNC_CONFIG` | 0x0310 | packed 8: u8 mode (0 fsync, 1 fdatasync, 2 off), 3 reserved, u32 interval ms | — |
| `GET_SYNC_CONFIG` | 0x0311 | — | same 8 bytes |
| `GET_TIMELINE_SLICE` | 0x0312 | packed 20: u16 stream, u16 reserved, u64 t0 ms, u64 t1 ms (inclusive) | packed 12: u16 stream count (1), u16 reserved, u32 bytes per stream, u32 total; then 2-bit states |
| `GET_TIMELINE_SLICE_MULTI` | 0x0313 | packed 20: u16 N (1–64), u16 reserved, u64 t0, u64 t1; then N × u16 stream | 12-byte header, then N × bytes per stream |
| `GET_TIMELINE_INFO` | 0x0314 | — | packed 48: u64 base time, u64 total slots, u32 slot ms, u16 streams, u16 reserved, u64 write slot, u64 epoch, u64 last data time |
| `TL_EXPORT_SLICE` | 0x0315 | packed 20: u16 camera (0–29), u16 reserved, u64 t0 (inclusive), u64 t1 (exclusive); duration a multiple of 10 ms, at most `TL_EXPORT_MAX_MS` (default 10 min) | packed 32: u64 t0, u64 t1, u32 slot ms, u32 slots, u32 mask bytes, u32 flags; then three bit masks (video, audio, telemetry), 1 bit per slot, set where the state is `DATA` |
| `SHUTDOWN_DAEMON` | 0x0400 | — | —; then the daemon exits |
| `GET_LIVE_TELEMETRY` | 0x0500 | — | `live_telemetry_snapshot_t` (248): latest GPS, sensors, CAN, RSSI |
| `GET_DATA_COUNTERS` | 0x0600 | — | `data_counters_t` (296): bytes and records per second, frames written and dropped |
| `GET_TELEMETRY_RANGE` | 0x0601 | packed 20: u64 t0, u64 t1, u8 gps, sensors, can, reserved | packed 40: u64 t0, t1; u32 counts (gps, sensors, can) and record sizes (72, 88, 40); then the records |
| `GET_INDEX_STATS` | 0x0700 | — | `index_stats_resp_t` (636) |
| `REBUILD_INDEX` | 0x0701 | — | — (result code); rebuilds the index from the video area |
| `EVENT_MANUAL_TRIGGER` | 0x0800 | — | — |
| `GET_EVENT_LIST` | 0x0801 | — | i32: number of stored black-box events (up to 20) |
| `READ_EVENT_BLOCK` | 0x0802 | i32 block index | 20-byte event header, then 32-byte samples |

The structures are defined in `src/c/include/common.h` and mirrored for C++
in `src/cpp/include/telemetry_protocol.hpp`, with `static_assert` checks on
the sizes.

### Example

`scripts/` has no IPC client in shell; the smallest client is
`src/c/tools/event_query.c` (about 240 lines). In Python:

```python
import socket, struct, time

def djb2(b):
    h = 5381
    for c in b:
        h = (h * 33 + c) & 0xFFFFFFFF
    return h

def request(cmd, payload=b""):
    hdr = struct.pack("<IHHI4xQI4x", 0x54454C45, 1, cmd, len(payload),
                      int(time.time() * 1000), 0)
    hdr = hdr[:24] + struct.pack("<I", djb2(hdr)) + hdr[28:]
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect("/tmp/telemetry_daemon.sock")
    s.sendall(hdr + payload)
    resp = s.recv(48)
    code, size = struct.unpack_from("<H2xI", resp, 32)
    body = b""
    while len(body) < size:
        body += s.recv(size - len(body))
    return code, body

code, body = request(0x0801)              # GET_EVENT_LIST
print(code, struct.unpack("<i", body)[0])
```

## Resource-manager socket

One request per connection; the server answers and closes. Payloads up to
64 KiB.

**Header** (packed, 16 bytes, both directions): u32 magic `0x44524D00`
("DRM\0"), u8 version (2), u8 command in requests / status in responses,
u16 flags (0), u32 payload size, u32 sequence number (echoed).

Status: 0 OK, 1 ERROR, 2 NOT_FOUND, 3 FULL, 4 INVALID, 5 DENIED.

| Command | Value | Request | Response |
|---|---|---|---|
| `GET_STATE` | 0x01 | — | uptime, registered and active process counts, priority changes, incidents, bus context |
| `GET_PROCESSES` | 0x03 | — | u16 count, u16 reserved, then one record per process |
| `GET_CONTEXT` | 0x04 | — | bus context (40 bytes): doors, motion, speed, incident, at stop, acceleration |
| `TRIGGER_INCIDENT` | 0x10 | u8 severity (1–4), u8 source, u16 reserved, char description[128] | — |
| `RESOLVE_INCIDENT` | 0x11 | — | — |
| `REGISTER` | 0x20 | i32 PID (0 = simulated), char name[64], u8 priority, u8 flags, u16 reserved | u8 status, u8 assigned priority, u16 reserved, char scope[128] |
| `UNREGISTER` | 0x21 | char name[64] | — |
| `HEARTBEAT` | 0x22 | i32 PID, u64 time ms, f32 CPU %, u64 RSS | — |
| `SET_PRIORITY` | 0x30 | char name[64], u8 priority, 3 reserved, u32 duration s | — |
| `FORCE_CONTEXT` | 0x32 | bus context | — |

`GET_METRICS` (0x02), `UPDATE_CONTEXT` (0x15) and `RELOAD_CONFIG` (0x31) are
defined in `drm_protocol.h` but answered with `INVALID`. `drm_ctl` covers all
implemented commands from the shell:

```bash
./build/drm_ctl status
./build/drm_ctl ps
./build/drm_ctl set-priority export background
./build/drm_ctl force-context 1 0 0      # doors open, stopped, 0 km/h
```
