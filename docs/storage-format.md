# Storage format

The daemon (`telemetry_poc`) writes to one raw block device or image file,
named by `storage.device` in `config/system.yaml`. There is no file system:
the daemon computes a fixed layout from the device size, records it in a
superblock, and writes each kind of data into its own area. This document
describes the format as implemented in `src/c/core/raw_storage.c`,
`superblock.c` and `telemetry_config.c` (storage version 5).

All integers are little-endian. A sector is 512 bytes.

## Layout

```
┌────────────┬─────────┬─────────┬─────────┬──────────┬────────────┬──────────────────────┬────────┬────────┬───────┐
│ superblock │ index A │ index B │ index C │ timeline │   video    │ telemetry            │ audio  │ syslog │ event │
│ 1024 sect. │         │         │         │  1 %     │            │ GPS | sensors | CAN  │        │ 25 MB  │ 20 blk│
└────────────┴─────────┴─────────┴─────────┴──────────┴────────────┴──────────────────────┴────────┴────────┴───────┘
```

| Area | Size | Content |
|---|---|---|
| Superblock | `storage.superblock_sectors` (1024 sectors, 512 KiB) | two copies of the superblock |
| Index A, B, C | video sectors / `storage.index_divisor` (35), split in three equal parts | three rotating checkpoints of the per-camera chunk index |
| Timeline | `storage.timeline_pct` (1 %) of the device | 2-bit state per stream per 10 ms slot, plus a reserved IDR bitmap |
| Video | computed, see [Sizing](#sizing) | video chunks of all cameras, one ring |
| Telemetry | computed | fixed-size records: GPS 72 B, sensors 88 B, CAN 40 B, each in its own ring |
| Audio | computed from the video duration | audio chunks |
| System log | `storage.syslog_mb` (25 MB) | daemon events |
| Event | 626 sectors (20 × 16 020 B) | black-box blocks |

The areas are contiguous and aligned to 512 bytes. A few sectors at the end of
the device may stay unused.

## Superblock

`superblock_t` is 1168 bytes (`src/c/include/superblock.h`). Two copies are
stored at byte offsets 0 and 1168. Each write increments a generation counter,
recomputes a CRC32 (polynomial 0xEDB88320, computed over the whole structure
with the CRC field set to zero) and writes the copy with index
`generation % 2`, followed by `fsync`. On start the daemon reads both copies
and uses the valid one with the higher generation, so a write interrupted by
a power loss leaves the previous copy intact.

| Offset | Field | Notes |
|---|---|---|
| 0 | `magic` | `"TELESTORAGE_V1"`, NUL-padded to 16 bytes |
| 16 | `version` | 5 |
| 20 | `sector_size` | 512 |
| 24 | `total_sectors` | device size in sectors |
| 32 | `superblock_sectors`, 40 `index_table_sectors`, 56 `data_start_sector`, 64 `data_sectors` | layout |
| 72 | `max_cameras`, `camera_count`, `camera_ids[30]` | cameras |
| 104 | per-camera counters (chunks, bytes written, bytes read) | 30 × 24 bytes |
| 824 | `created_time`, `last_modified` | milliseconds since the epoch |
| 864 | `circular_buffer`, `auto_recovery`, `min_free_space_gb` | flags |
| 872 | `camera_codecs[30]` | 0 = H.264, 1 = H.265, 2 = unknown |
| 904–1096 | record counts, first and last timestamps, write positions and wrap-around counts for video, audio, GPS, sensors and CAN | |
| 1104 | `reserved[64]` | bytes 0–3 CRC32, 4–7 generation, 16–23 last maintenance time, 24–55 offsets of the video, telemetry, audio and system-log areas |

Validation on start checks the magic, version, sector size, non-zero sizes
and the CRC, then compares the stored layout with the layout computed from
the current configuration. Any difference (another device size, another
number of cameras) stops the daemon with a message to format again.

### Formatting

`TELEMETRY_FORMAT_STORAGE=1 ./build/telemetry_poc --foreground` (or the
`FORMAT_STORAGE` IPC command) writes a new superblock and initialises the
timeline. The data areas are not wiped; old data becomes unreachable because
the index and write positions start from zero. The daemon never formats on its
own: a device without a valid superblock is refused.

## Sizing

With `storage.auto_size: true` the daemon reads the device size (`BLKGETSIZE64`
for a block device, the file size for an image) and splits it so that video,
telemetry and audio cover the same duration. From `telemetry_config.c`:

```
fixed     = superblock + syslog + event + timeline          (timeline = 1 % of the device)
pool      = total − fixed
V         = sum of camera bitrates / 8                      bytes per second
T         = gps_rate_hz × 72 + sensors_rate_hz × 88 + can_rate_hz × 40
A         = sample_rate × channels × 2                      (PCM)
D         = index_divisor (35)
video     = pool × D × V / ((D + 1) × V + D × (T + A))
index     = video / D
duration  = video / V
telemetry = duration × T,  audio = duration × A
```

Example: a 29 GB device (29 × 10⁹ bytes), the shipped configuration
(20 cameras at 1.5 Mbit/s, telemetry at 10 Hz, 48 kHz stereo audio):

| | 20 cameras | 4 cameras |
|---|---|---|
| Video area | 26.55 GB | 22.28 GB |
| Recording duration | 1 h 58 min | 8 h 15 min |
| Index (three checkpoints together) | 759 MB | 637 MB |
| Timeline | 290 MB | 290 MB |
| Audio | 1.36 GB | 5.70 GB |
| Telemetry | 14 MB | 59 MB |

The daemon prints the result on start, for example
`Auto-sized: 4 cameras, video=3.06 GiB (4376 sec)` for a 4 GiB image.

## Video chunks

Each write of a camera's data is one chunk: a 48-byte header followed by the
H.264 or H.265 Annex-B data as received, padded to a whole sector. Header and
data are written with one `pwritev` call.

| Offset | Field |
|---|---|
| 0 | `camera_id` (u8) |
| 8 | `start_timestamp`, 16 `end_timestamp` (u64, ms since the epoch) |
| 24 | `data_offset` (u64, bytes from the device start) |
| 32 | `data_size` (u32) |
| 36 | `codec` (u8) |
| 40 | `checksum` (u32, djb2 of the data) |
| 44 | `flags` (u8) |

The header has no magic number. A scanner recognises a header by plausible
values (camera below 30, timestamps after 2020, offsets inside the video
area).

All cameras share one ring. When the next chunk does not fit before the end of
the video area, the write position returns to the start and the wrap-around
counter increments; the oldest chunks are overwritten. Telemetry and audio
rings behave the same way while `circular_buffer` is set.

Writes are buffered (no `O_DIRECT`). The daemon calls `fdatasync` at most once
per `storage.sync_interval_ms` (1 s) when something changed, and then saves the
superblock with the new write positions.

## Index checkpoints A, B, C

The daemon keeps the per-camera chunk index (camera, start, end, offset) in
memory and adds every chunk as it is written, so new data can be exported at
once. Copies of the whole index are saved to the three index slots:

- after an index rebuild at start-up,
- at a clean shutdown (after the last superblock write, so that the next
  start loads it).

Exports read the in-memory index and do not save a checkpoint: with a large
device the index is hundreds of megabytes, and a USB stick writes it in
minutes.

Each checkpoint has a 32-byte header (`'IXCP'`, version 1, sequence number,
time saved, payload size, djb2 checksum of the payload). The slot is
`sequence % 3`, so the three copies rotate A, B, C; a write torn by a power
loss damages at most one of them.

The in-memory index is shared between the configured cameras: each gets
`(one checkpoint slot − 64 KiB) / (number of cameras × 48 bytes)` entries.
With the sizing above (index = video / 35) and 1.5 Mbit/s per camera this
covers the whole video area as long as a camera produces fewer than about
37 chunks per second; the emulated cameras produce about 24. A camera that
writes smaller, more frequent chunks fills its part sooner; then the oldest
entries are dropped and that video can no longer be exported, although it is
still on the device.

On start the daemon reads all three and takes the valid one with the highest
sequence number, unless it is older than the superblock's `last_modified`
time by more than 5 s. That happens after a power loss or a crash: chunks
written after the checkpoint would be missing. In that case, and when no valid
checkpoint exists, the daemon rebuilds the index by scanning the written part
of the video area chunk by chunk.

The scan covers the area from its start to the current write position. Data
from before the last wrap-around (between the write position and the end of
the area) is not re-indexed.

## Timeline

The timeline records, for each of 34 streams and each 10 ms slot, what
happened:

| Value | State | Meaning |
|---|---|---|
| 0 | `EMPTY` | nothing recorded: the daemon was not running, or the slot is not yet reached |
| 1 | `DATA` | data of this stream covers the slot |
| 2 | `GAP` | the daemon was running and expected the stream, but nothing arrived |
| 3 | reserved | |

Streams: video 0–29 (cameras 1–30), audio 30, CAN 31, GPS 32, sensors 33.

The state of slot *s* and stream *k* is two bits at bit position
`(s × 34 + k) × 2` of the state array, least significant bits first. The
region starts with a 92-byte header (`"TIMELINE"`, slot size, number of
streams, number of slots, base time, write slot, epoch), followed by the state
array and an IDR bitmap (one bit per camera per slot). The IDR bitmap is
reserved and zeroed but not filled in this version.

The timeline is a ring in time: slot *s* covers
`[base_time + s × 10 ms, base_time + (s + 1) × 10 ms)`. When time reaches the
end of the window, the base moves forward and the freed slots are cleared to
`EMPTY`. For a 29 GB device the window is about 66 hours, longer than the
video retention, so a `DATA` slot does not guarantee that the video is still
on the device.

How the states are written:

- **Video**: each chunk marks `DATA` over its time range. A hole of more than
  one slot between two chunks of a camera is marked `GAP`.
- **Audio, GPS, sensors, CAN**: each record marks `DATA` at its arrival time,
  filling back to the previous record if it was less than 2 s earlier.
- **Heartbeat**: once per sync interval, every stream that has been silent for
  at least `export.heartbeat_gap_ms` (1 s) gets `GAP` up to the current time.

This distinguishes "the camera was offline while the recorder ran" (`GAP`)
from "the recorder was off" (`EMPTY`). Exports draw a "NO SIGNAL" frame for
both; gaps shorter than 0.5 s are merged into the surrounding video.

### Why one timeline

Every stream is stamped with the daemon's clock when it arrives (RTP
timestamps and the GNSS time of week are not used for alignment). All streams
therefore share one time base, and an export of `[t0, t1)` asks the timeline
and each area for the same range; there is no matching of clocks at export
time. The cost: arrival jitter (network, buffering) becomes timestamp jitter,
and the per-stream offset correction in `data_synchronizer.c` is a stub (all
offsets are zero).

## Black box (event area)

`src/c/core/event_recorder.c` keeps the last 30 s of samples in memory,
one sample per sensor reading (`telemetry.sensors_rate_hz`, 10 Hz):

| Offset | Field (32-byte sample) |
|---|---|
| 0 | `timestamp_ms` (u32, low 32 bits of epoch ms) |
| 4 | `speed_mph` (f32; from CAN CCVS km/h × 0.621371) |
| 8 | `accel_x`, `accel_y`, `accel_z` (f32, m/s²) |
| 20 | `gyro_x`, `gyro_y`, `gyro_z` (f32, deg/s) |

Triggers, checked in this order, first match wins (`config/system.yaml`,
`event_recorder` section):

| Trigger | Condition | Default |
|---|---|---|
| Collision | magnitude of (ax, ay, az − g) above `collision_g` | 1.0 g |
| Hard braking | ax below −`brake_g` | 0.6 g |
| Hard acceleration | ax above `accel_g` | 0.6 g |
| Rollover | roll angle (complementary filter, 98 % gyro) above `rollover_deg` | 30° |

After a trigger the recorder keeps sampling for 20 s and writes a block: a
20-byte header (`"EVT\0"`, trigger type, severity 0–255, sample counts,
sample rate, trigger time) and up to 300 pre-trigger and 200 post-trigger
samples. There are 20 block slots; new events overwrite the oldest. Triggers
closer than `debounce_ms` (30 s) to the previous one are ignored. The
`EVENT_MANUAL_TRIGGER` IPC command triggers by hand.

These thresholds are separate from anything in the resource manager; see
[resource-manager.md](resource-manager.md).

## Device re-attachment

A USB stick can drop off the bus and come back under another device name. The
daemon opens `storage.device` through a stable udev symlink
(`scripts/99-telemetry-storage.rules`, matched by serial number) and checks it
every 2 s. If the symlink points to a different device node, the daemon opens
it, checks the magic at byte 0 and the size against the superblock, and swaps
the new descriptor in with `dup2`. A device with another size or without the
magic is refused and never written to. While the device is missing, writes
fail and the system monitor reports storage as critical.

## Recovery after a power loss

- The superblock: the newer valid copy of the two is used.
- The index: a checkpoint older than the superblock is ignored and the index is
  rebuilt from the video area (see above).
- The timeline: a quick consistency check runs after an unsafe shutdown,
  detected by a marker file (`TELEMETRY_RECOVERY_MARKER`, default
  `/var/run/telemetry_recovery.marker`).
- Chunk payloads carry a djb2 checksum. The full scan that would verify them
  after a power loss (`raw_storage_recover`) exists but is not run at
  start-up, because it reads the whole written area.

`scripts/test_integration.sh` checks the index recovery: it kills the daemon
with `SIGKILL`, restarts it and exports the same window again.
