# Passenger Counting System -- Technical Specification

**Version:** 1.0
**Date:** 2026-02-18
**Implementation language:** C++17
**Target platform:** x86_64 (development), NVIDIA Jetson Orin NX (production)

---

## Table of Contents

1. System Overview
2. Architecture
3. Depth Emitter (Data Source)
4. Counting Pipeline
5. Ground Truth Validation
6. MQTT Integration
7. DRM Integration
8. SDL Visualization
9. Build System
10. Configuration
11. Performance Characteristics
12. Future: Hybrid ML + Rules Architecture

---

## 1. System Overview

The passenger counting system counts people entering and exiting a bus using an
overhead depth camera. It consists of two main components:

1. **Depth Emitter** (`src/cpp/depth_emitter/`) -- Synthetic depth camera
   simulator generating realistic D457-compatible depth frames with ground truth
   passenger data
2. **Passenger Counter** (`src/cpp/count/`) -- Real-time depth stream processor
   that detects and counts passengers crossing door thresholds

The system runs as:

- `emitter_depth`        -- standalone depth simulator with SDL viewer
- `passenger_counter`    -- standalone counter with SDL viewer + optional MQTT
- Both embedded in `emitter_video_gui` -- Qt6 GUI combining video + depth +
  counting (via `DepthEmitterEngine` facade)

**Key metrics:**

| Metric                | Value                                    |
| --------------------- | ---------------------------------------- |
| Resolution            | 640 x 480 depth @ 15 FPS                 |
| IMU rate              | 200 Hz                                   |
| Camera mount height   | 2200 mm (overhead, looking down)         |
| Counting accuracy     | ~95.8% on simulated route scenarios      |
| Processing per frame  | < 67 ms headless (~7 ms typical)         |

---

## 2. Architecture

### 2.1. System Data Flow

```
[Depth Emitter] --TCP:8574--> [Passenger Counter]
| --------------------- |
| DMSG_CONFIG (once)    |
| DMSG_DEPTH  (15 fps)  |
| DMSG_IMU    (200 Hz)  |
| +--> [SDL Viewer]     |
| +--> [MQTT Publisher] |
| +--> [DRM Client]     |
| --------------------- |
     +--> [Shared Memory]
     +--> [SDL Viewer (emitter)]
```

### 2.2. Pipeline Stages

```
Depth Frame (640 x 480 uint16_t)
|
    v
+-------------------------------------------------------------+
| 1. Foreground Detection                                     |
|    Depth thresholding + separable morphology                |
|    Output: 640 x 480 binary mask (255 = foreground)         |
+-------------------------------------------------------------+
| 2. Blob Detection (Union-Find)                              |
|    Connected component labeling (8-connected)               |
|    Depth-weighted centroids (weight = 1/depth^2)            |
|    Output: Blob list + label map                            |
+-------------------------------------------------------------+
| 3. Centroid Tracking (Greedy Matching)                      |
|    Size gating + spatial matching in world coordinates      |
|    Position/velocity EMA smoothing                          |
|    Output: Track list with persistent IDs                   |
+-------------------------------------------------------------+
| 4. Line Crossing Detection (Hysteresis)                     |
|    Counting line at y=0 with +/-100mm margin                |
|    Direction: IN (exterior -> interior), OUT (reverse)      |
|    Output: CrossingEvents (IN/OUT)                          |
+-------------------------------------------------------------+
| 5. Ground Truth Validation                                  |
|    Spatial matching against emitter GT                      |
|    Detection rate, false positives, counting error          |
|    Output: ValidationMetrics                                |
+-------------------------------------------------------------+
|
    v
[MQTT] telemetry/{device}/counting/state  (every 1s)
[DRM]  heartbeat (every 2s), state poll (every 5s)
```

---

## 3. Depth Emitter (Data Source)

### 3.1. TCP Protocol

**Generic message header (12 bytes, packed):**

| Field         | Type     | Offset | Value / Description                  |
| ------------- | -------- | ------ | ------------------------------------ |
| magic         | uint32_t | 0      | 0x44505448 ("DPTH")                  |
| msg_type      | uint32_t | 4      | CONFIG=1, DEPTH=2, IMU=3             |
| payload_bytes | uint32_t | 8      | Size of following payload in bytes   |

**Port:** 8574 (TCP), defined as `DEPTH_PROTO_PORT`.

**CONFIG message (sent once per connection):**

| Field            | Type      | Default  | Description                       |
| ---------------- | --------- | -------- | --------------------------------- |
| version          | uint32_t  | 2        | DEPTH_PROTO_VERSION               |
| width            | uint32_t  | 640      | Frame width in pixels             |
| height           | uint32_t  | 480      | Frame height in pixels            |
| fps              | float     | 15.0     | Target frame rate                 |
| fx               | float     | 337.0    | Focal length X (pixels)           |
| fy               | float     | 433.0    | Focal length Y (pixels)           |
| cx               | float     | 320.0    | Principal point X                 |
| cy               | float     | 240.0    | Principal point Y (adjusted)      |
| k1, k2, k3       | float     | 0.0      | Radial distortion (Brown-Conrady) |
| p1, p2           | float     | 0.0      | Tangential distortion             |
| depth_scale      | float     | 0.001    | Depth units (mm)                  |
| baseline_mm      | float     | 50.0     | Stereo baseline (D457)            |
| min_depth_mm     | float     | 200.0    | Minimum reliable depth            |
| max_depth_mm     | float     | 10000.0  | Maximum reliable depth            |
| mount_height_mm  | float     | 2200.0   | Camera height above floor         |
| mount_pitch_rad  | float     | -pi/2    | Pitch angle (looking down)        |
| ortho_scale_x    | float     | varies   | Orthographic px/mm X (0 = persp)  |
| ortho_scale_y    | float     | varies   | Orthographic px/mm Y (0 = persp)  |
| reserved         | uint8[24] | 0        | Padding for future use            |

**DEPTH message (per frame):**

| Field          | Type       | Size          | Description                 |
| -------------- | ---------- | ------------- | --------------------------- |
| frame_number   | uint32_t   | 4 bytes       | Monotonic counter           |
| timestamp_us   | uint64_t   | 8 bytes       | Microseconds since epoch    |
| depth_bytes    | uint32_t   | 4 bytes       | W*H*2 = 614400              |
| gt_bytes       | uint32_t   | 4 bytes       | sizeof(GroundTruthFrame)    |
| depth_data     | uint16_t[] | 614400 bytes  | 640 x 480 depth map         |
| gt_data        | struct     | gt_bytes      | Ground truth frame          |

**IMU message (200 Hz):**

| Field          | Type     | Description                            |
| -------------- | -------- | -------------------------------------- |
| timestamp_us   | uint64_t | Microseconds since epoch               |
| accel_x        | float    | m/s^2 (camera frame: X=right)          |
| accel_y        | float    | m/s^2 (camera frame: Y=down)           |
| accel_z        | float    | m/s^2 (camera frame: Z=forward)        |
| gyro_x         | float    | rad/s                                  |
| gyro_y         | float    | rad/s                                  |
| gyro_z         | float    | rad/s                                  |
| temperature_c  | float    | Sensor temperature                     |

### 3.2. Ground Truth Frame

| Field           | Type     | Description                              |
| --------------- | -------- | ---------------------------------------- |
| magic           | uint32_t | 0x47545246 ("GTRF")                      |
| frame_number    | uint32_t | Matches depth frame                      |
| timestamp_us    | uint64_t | Matches depth frame                      |
| passenger_count | uint32_t | Active passengers in frame               |
| total_in        | uint32_t | Cumulative entries                       |
| total_out       | uint32_t | Cumulative exits                         |
| salon_count     | int32_t  | total_in - total_out                     |
| current_stop    | uint8_t  | 1-based stop number (0 = traveling)      |
| total_stops     | uint8_t  | Route total stops (0 = not route mode)   |
| route_phase     | uint8_t  | 0 = traveling, 1 = at_stop               |
| reserved2       | uint8_t  | Padding                                  |

**Per-passenger ground truth (max 64, array follows header):**

| Field          | Type     | Description                              |
| -------------- | -------- | ---------------------------------------- |
| id             | uint32_t | Unique persistent ID                     |
| x_mm           | float    | Center X on floor plane                  |
| y_mm           | float    | Center Y on floor plane                  |
| head_depth_mm  | float    | Depth of head from camera                |
| speed_ms       | float    | Current speed (m/s)                      |
| heading_rad    | float    | Movement direction                       |
| direction      | uint8_t  | 0 = IN, 1 = OUT                          |
| is_child       | uint8_t  | 0 = adult, 1 = child                     |
| crossed_line   | uint8_t  | 1 = crossed door threshold this frame    |
| has_infant     | uint8_t  | 1 = carrying infant on arms              |

### 3.3. Scene Model

| Parameter          | Value       | Description                             |
| ------------------ | ----------- | --------------------------------------- |
| Camera height      | 2200 mm     | Above floor                             |
| Camera FOV         | 87 x 58 deg | Horizontal x vertical                   |
| Door width         | 1200 mm     | Single door                             |
| Door depth         | 500 mm      | Vestibule depth                         |
| Door center Y      | -100 mm     | Toward exterior                         |
| Counting line Y    | 0 mm        | Door threshold                          |
| Exterior spawn     | y = -1200   | Passengers appear from outside          |
| Interior despawn   | y = 1200    | Passengers disappear inside             |
| Platform width     | 2000 mm     | Physical width (fills camera frame)     |
| Platform depth     | 1500 mm     | Physical depth                          |

**Static obstacles:**

| Obstacle     | Position           | Size / Radius | Height  |
| ------------ | ------------------ | ------------- | ------- |
| Pole (left)  | x=-500, y=300      | r=25 mm       | 2000 mm |
| Pole (right) | x=+500, y=300      | r=25 mm       | 2000 mm |
| Door frame L | x=-650, y=-100     | 50 x 500 mm   | 2100 mm |
| Door frame R | x=+650, y=-100     | 50 x 500 mm   | 2100 mm |

Passage between poles = 950 mm (fits 2 passengers abreast).
Gap between pole and door frame = 125 mm (impassable).

### 3.4. Passenger Model

**Adult parameters:**

| Parameter        | Min    | Max    | Unit   |
| ---------------- | ------ | ------ | ------ |
| Head diameter    | 250    | 260    | mm     |
| Shoulder width   | 400    | 500    | mm     |
| Shoulder depth   | 300    | 350    | mm     |
| Height           | 1650   | 1750   | mm     |
| Walk speed       | 0.15   | 0.35   | m/s    |
| Head bob amp     | 10     | 20     | mm     |
| Head bob freq    | 1.5    | 2.5    | Hz     |

**Child parameters (teenager-size):**

| Parameter        | Min    | Max    | Unit   |
| ---------------- | ------ | ------ | ------ |
| Head diameter    | 230    | 245    | mm     |
| Shoulder width   | 280    | 350    | mm     |
| Height           | 1500   | 1600   | mm     |
| Walk speed       | 0.3    | 0.6    | m/s    |

**Special passengers:**

- Child probability: configurable (0 for default DRM routes, 15% typical)
- Infant probability: configurable (0 for default DRM routes, 6% typical)
- Infant: carried on adult's arms, head radius ~40-50 mm, held at 1100-1400 mm

### 3.5. Route System

Two operating modes:

1. **Continuous flow** -- time-varying in/out rates (passengers per minute)
2. **Route mode** -- realistic bus route with discrete stops

**Route stop structure:**

```cpp
struct RouteStop {
    int   pax_out;       // passengers exiting at this stop
    int   pax_in;        // passengers entering at this stop
    float dwell_sec;     // max door-open time
    float group_prob;    // group probability for entering passengers
    float travel_sec;    // travel time BEFORE this stop (0 = use default)
};
```

**Default route (10 stops):**

| Stop | Out | In  | Salon After | Dwell (s) |
| ---- | --- | --- | ----------- | --------- |
| 1    | 0   | 12  | 12          | 55        |
| 2    | 1   | 12  | 23          | 60        |
| 3    | 2   | 10  | 31          | 55        |
| 4    | 2   | 12  | 41          | 60        |
| 5    | 3   | 11  | 49 (peak)   | 60        |
| 6    | 8   | 5   | 46          | 55        |
| 7    | 12  | 3   | 37          | 55        |
| 8    | 14  | 1   | 24          | 50        |
| 9    | 12  | 0   | 12          | 45        |
| 10   | 12  | 0   | 0 (term.)   | 50        |

**DRM-synchronized routes** (20-minute scenarios matching DRM dashboard):

- City Route  -- 8 stops, peak salon 26
- Incident    -- 10 stops, peak salon 23
- Rush Hour   -- 14 stops, peak salon 48

**Crowd dynamics:**

- Anticipatory avoidance steering (lateral dodge)
- Hard collision resolution (crowd dynamics)
- Obstacle avoidance (poles, door frames)
- Speed reduction in crowded zones
- Minimum spacing: configurable (600 mm for DRM routes, 350 mm typical)

### 3.6. Depth Rendering

The emitter renders passengers as:

- **Head:** sphere projected to Z-buffer (primary detection target, material
  `MAT_HEAD`)
- **Shoulders:** ellipsoid below head (secondary blob, material
  `MAT_SHOULDER`)
- **Body:** not rendered from overhead (occluded by head/shoulders)

Material types tracked per pixel for body-aware noise:

| Material     | Enum Value | Dropout Rate | Description               |
| ------------ | ---------- | ------------ | ------------------------- |
| MAT_FLOOR    | 0          | 0.5%         | Floor / static scene      |
| MAT_OBSTACLE | 1          | 1.0%         | Poles, door frames, cabin |
| MAT_HEAD     | 2          | 12.0%        | Hair absorbs IR           |
| MAT_SHOULDER | 3          | 4.0%         | Clothing varies           |
| MAT_BODY     | 4          | 3.0%         | Torso / clothing          |

**Noise model (D457-compatible):**

| Noise Type             | Parameters                                |
| ---------------------- | ----------------------------------------- |
| Gaussian depth noise   | sigma = 2.0 + 1.5 * depth_m               |
| Temporal jitter        | 1.0 mm random per frame                   |
| Zero-pixel dropout     | Material-dependent (see table above)      |
| Stereo occlusion       | baseline=50mm, shadow_prob=0.85           |
| Edge mixed pixels      | prob=0.3 at depth discontinuities >50mm   |
| Edge noise             | sigma=8.0 mm at boundaries                |

### 3.7. Projection Mode

The emitter uses **orthographic projection** by default:

```
ortho_scale_x = frame_width  / platform_width_mm
ortho_scale_y = frame_height / (interior_y_max - exterior_y_min)
```

This maps the entire floor area directly to the image plane, eliminating
perspective distortion. The counting pipeline supports both perspective and
orthographic modes transparently.

### 3.8. Output Interfaces

| Interface      | Description                               |
| -------------- | ----------------------------------------- |
| TCP server     | Port 8574, streaming CONFIG + DEPTH + IMU |
| Shared memory  | Double-buffered SHM (lock-free)           |
| SDL viewer     | Optional depth visualization              |

**Shared memory segments:**

| SHM Name                  | Contents                               |
| ------------------------- | -------------------------------------- |
| /depth_emitter_frame      | DepthFrameHeader + 2 x 614400B frames  |
| /depth_emitter_gt         | 2 x GroundTruthFrame (double-buffered) |

### 3.9. Bus Motion / IMU Simulation

The `BusMotion` class simulates realistic bus vibration for IMU output:

| Phase         | Description                                |
| ------------- | ------------------------------------------ |
| ARRIVING      | Braking, approaching stop                  |
| DOOR_OPENING  | Doors opening, suspension settling         |
| DOOR_OPEN     | Passengers boarding/exiting (main phase)   |
| DOOR_CLOSING  | Doors closing                              |
| DEPARTING     | Accelerating away from stop                |
| CRUISING      | Steady speed between stops                 |

Features: engine vibration harmonics (700 RPM idle), suspension spring model
(damping=8.0, stiffness=40.0), passenger loading effects, random road vibration.

---

## 4. Counting Pipeline

### 4.1. Foreground Detection

**Class:** `ForegroundDetector` (foreground.hpp / foreground.cpp)

**Configuration:**

| Parameter      | Header Default | Runtime Value | Description                |
| -------------- | -------------- | ------------- | -------------------------- |
| max_depth_mm   | 2100           | cam_h - 1000  | Exclude floor/background   |
| min_depth_mm   | 200            | 200           | Below this = sensor noise  |
| erode_radius   | 1              | 1             | Remove noise dots          |
| dilate_radius  | 2              | 2             | Fill D457 dropout holes    |

At runtime with camera height 2200 mm: `max_depth_mm = 2200 - 1000 = 1200`.

**Algorithm:**

1. **Thresholding:** For each pixel:
   `mask[i] = (depth > min_depth && depth < max_depth) ? 255 : 0`

2. **Separable erosion:** O(W*H) via 1D sliding window counters
   - Horizontal pass: window of (2*radius+1) pixels
   - Vertical pass: same approach over columns
   - Output = 255 only if ALL pixels in box window are non-zero

3. **Separable dilation:** Same O(W*H) approach
   - Output = 255 if ANY pixel in box window is non-zero
   - Fills D457 sensor dropout holes in heads

**Critical design decision:**

```
max_depth = camera_height - 1000 mm = 1200 mm
```

This excludes body regions (~1800 mm depth from camera) which cause blob
merging. From overhead at 2200 mm, heads at depth 450-550 mm appear as compact,
non-overlapping blobs. Only the head and upper shoulder layer is retained.

### 4.2. Blob Detection

**Class:** `BlobDetector` (blob_detector.hpp / blob_detector.cpp)

**Configuration:**

| Parameter    | Header Default | Runtime Value | Description             |
| ------------ | -------------- | ------------- | ----------------------- |
| min_pixels   | 80             | 40            | Reject noise blobs      |
| max_pixels   | 20000          | 25000         | Reject merged blobs     |

**Blob structure:**

```cpp
struct Blob {
    int   label;                        // unique per frame (1+)
    int   pixel_count;                  // pixels in blob
    float centroid_u, centroid_v;        // depth-weighted pixel coords
    float mean_depth_mm;                // average depth
    int   bbox_x, bbox_y, bbox_w, bbox_h;  // bounding box
};
```

**Algorithm: Two-pass Union-Find**

1. **Pass 1 -- Connectivity:** 8-connected neighbors
   - For each foreground pixel, union with: left, top, top-left, top-right
   - Union-Find with path compression and union by rank
   - Path halving in find(): `parent[x] = parent[parent[x]]`
   - Amortized O(alpha(n)) per operation

2. **Pass 2 -- Properties:**
   - **Depth-weighted centroids:** weight = 1,000,000 / depth^2
     - Closer pixels (head top) contribute more
     - Stable during partial occlusion
   - Mean depth, bounding box computation
   - Size filtering: reject if pixel_count < min_pixels or > max_pixels
   - Label map for visualization (maps each pixel to its blob label)

### 4.3. Centroid Tracking

**Class:** `CentroidTracker` (centroid_tracker.hpp / centroid_tracker.cpp)

**Configuration:**

| Parameter          | Header Default | Runtime Value | Description             |
| ------------------ | -------------- | ------------- | ----------------------- |
| max_match_dist_mm  | 400            | 300           | Max blob-track distance |
| max_miss_frames    | 20             | 15            | Remove after N misses   |
| velocity_ema       | 0.3            | 0.3           | Velocity smoothing      |
| position_ema       | 0.5            | 0.5           | Position smoothing      |
| fps                | 15.0           | 15.0          | For dt calculation      |

**Track structure:**

```cpp
struct Track {
    uint32_t id;                      // persistent ID (monotonic)
    float    x_mm, y_mm;             // current world position
    float    prev_x_mm, prev_y_mm;   // previous frame position
    float    start_y_mm;             // Y at creation (for counting)
    float    vx_ms, vy_ms;           // velocity (m/s, EMA-smoothed)
    float    mean_depth_mm;
    float    pixel_u, pixel_v;       // last pixel position
    int      age;                    // frames since creation
    int      miss_count;             // consecutive misses
    int      pixel_count;            // last blob size
    bool     counted;                // crossed counting line
    uint8_t  direction;              // 0=unknown, 1=IN, 2=OUT
};
```

**Algorithm: Greedy Matching with Size Gating**

1. **Coordinate conversion** (pixel -> world):
   - Perspective: `world_mm = (pixel - center) * depth / focal_length`
   - Orthographic: `world_mm = (pixel - center) / ortho_scale`

2. **Build candidate matches:**
   For each blob-track pair:
   - **Size gating:** reject if pixel_count ratio > 2.0 or < 0.5
     (prevents tracks locking onto merged blobs)
   - **Spatial matching:** predict position = current + velocity * dt
   - Euclidean distance in world coordinates between blob and predicted
     position
   - Reject if distance >= max_match_dist_mm
   - **Depth penalty:** cost = spatial_dist + 0.5 * |depth_diff|

3. **Greedy assignment:** sort candidates by cost ascending, assign
   lowest-cost first, skip already-matched blobs or tracks

4. **Update matched tracks:**
   - Position EMA: alpha = 1.0 for first 2 frames (converge fast),
     0.5 otherwise
   - Jump detection: if displacement > 200 mm, reset velocity to zero
   - Velocity EMA: alpha = 0.3 (normal update when no jump)

5. **Create new tracks** from unmatched blobs (age=1, velocity=0)

6. **Predict unmatched tracks** (coast along velocity * dt)

7. **Prune:** remove if miss_count > max_miss_frames

### 4.4. Line Crossing Detection

**Class:** `LineCounter` (line_counter.hpp / line_counter.cpp)

**Constants (compile-time):**

| Constant            | Value   | Description                         |
| ------------------- | ------- | ----------------------------------- |
| MARGIN_MM           | 100.0   | Hysteresis margin (both sides)      |
| MIN_AGE             | 12      | ~0.8s @ 15 fps                      |
| MIN_VY_MS           | 0.04    | Minimum velocity (m/s)              |
| MIN_VY_RELAXED      | 0.01    | Relaxed threshold if large disp     |
| LARGE_DISP_MM       | 300.0   | Displacement to relax vy check      |
| MAX_MISS_FOR_COUNT  | 3       | Allow count during brief occlusion  |

**Algorithm:**

For each track:

1. Skip if: age < 12, already counted, miss_count > 3
2. Compute displacement: `disp = |y - start_y|`
3. Velocity threshold selection:
   - `disp > 300 mm` -> vy_thresh = 0.01 (strong position evidence)
   - otherwise       -> vy_thresh = 0.04
4. **IN crossing:**
   `start_y < (line - 100) AND y > (line + 100) AND vy > vy_thresh`
5. **OUT crossing:**
   `start_y > (line + 100) AND y < (line - 100) AND vy < -vy_thresh`
6. On crossing: set `counted = true`, set direction, increment total_in or
   total_out

**Counter state:**

```cpp
struct CounterStats {
    uint32_t total_in       = 0;
    uint32_t total_out      = 0;
    int32_t  initial_salon  = 0;  // from GT or config on first frame

    int32_t salon_count() const {
        return initial_salon + (int32_t)total_in - (int32_t)total_out;
    }
};
```

**Crossing event structure:**

```cpp
struct CrossingEvent {
    uint32_t track_id;
    uint8_t  direction;  // 1=IN, 2=OUT
    float    x_mm, y_mm;
};
```

---

## 5. Ground Truth Validation

**Class:** `GtValidator` (gt_validator.hpp / gt_validator.cpp)

**Metrics:**

| Metric               | Formula                                            |        |     |         |                      |
| -------------------- | -------------------------------------------------- | ------ | --- | ------- | -------------------- |
| Detection rate       | total_matched / total_gt_passengers                |        |     |         |                      |
| False positive rate  | total_unmatched_blobs / total_detected             |        |     |         |                      |
| Counting accuracy    | 1 - (                                              | in_err | +   | out_err | ) / (gt_in + gt_out) |

**Algorithm:**

1. **Visibility check:** Project each GT passenger head onto camera frame.
   Only count passengers whose projection falls within frame boundaries
   with a 20-pixel margin. Supports both perspective and orthographic modes.

2. **Match visible GT passengers to nearest blob:**
   - Convert blob centroid to world coordinates
   - Compute Euclidean distance in world coordinates
   - Match threshold: < 400 mm

3. **Count unmatched blobs as false positives:**
   - For each blob, find nearest GT passenger
   - If nearest distance >= 400 mm, count as false positive

4. **Compare cumulative in/out counts** against GT totals each frame.

---

## 6. MQTT Integration

**Class:** `CountMqttPublisher` (count_mqtt.hpp / count_mqtt.cpp)

**Compile-time guard:** `HAVE_MQTT` (enabled when libmosquitto is found by
CMake)

**Environment variables:**

| Variable        | Default    | Description                 |
| --------------- | ---------- | --------------------------- |
| MQTT_HOST       | localhost  | Broker address              |
| MQTT_PORT       | 1883       | Broker port                 |
| MQTT_DEVICE_ID  | hostname   | Device identifier           |

**Topics:**

| Topic                                     | Interval | QoS | Content             |
| ----------------------------------------- | -------- | --- | ------------------- |
| telemetry/{id}/counting/state             | 1s       | 1   | Full counting state |
| telemetry/{id}/counting/events            | on event | 1   | Crossing events     |

**JSON payload (state):**

```json
{
  "timestamp_us": 1234567890,
  "frame_number": 100,
  "total_in": 15,
  "total_out": 8,
  "salon_count": 7,
  "gt_total_in": 15,
  "gt_total_out": 8,
  "gt_salon_count": 7,
  "detection_rate": 0.950,
  "accuracy": 95.8,
  "blob_count": 12,
  "track_count": 10,
  "in_error": 0,
  "out_error": 0,
  "fps": 15.0
}
```

Note: the `accuracy` field is published as a percentage (multiplied by 100).

**JSON payload (event):**

```json
{
  "event": "IN",
  "track_id": 42,
  "total_in": 16,
  "total_out": 8,
  "salon_count": 8
}
```

---

## 7. DRM Integration

The passenger counter registers with the DRM (Dynamic Resource Manager) system.

| Feature              | Description                              |
| -------------------- | ---------------------------------------- |
| Process name         | "counting"                               |
| Default priority     | PROC_PRIO_LOW                            |
| Socket               | /tmp/drm.sock (or DRM_SOCKET env)        |
| Heartbeat            | Every ~30 frames (~2 seconds)            |
| State poll           | Every ~75 frames (~5 seconds)            |
| Priority signal      | SIGUSR1 on DRM priority change           |

**Heartbeat payload:**

- CPU percentage (from /proc/self/stat, utime + stime)
- RSS in bytes (from /proc/self/status VmRSS)

**State poll retrieves:**

- Bus context: doors_open, at_stop, incident_active, incident_severity,
  motion_state, speed_kmh
- Process info: current_priority, cpu_quota_us, cpu_weight

**Idle mode:**

- When doors are closed (bus traveling), skip the heavy pipeline stages
  (foreground detection, blob detection, tracking)
- Clear all stale tracks to prevent noise accumulation during travel
- Resume processing when doors open
- Door state comes from GT (simulation) or DRM bus context (production)

---

## 8. SDL Visualization

**Class:** `CountViewer` (count_viewer.hpp / count_viewer.cpp)

**Window:** 640 x 480 pixels scaled by configurable factor (default 1.5x).

**Visual elements:**

1. **Depth colormap** -- Turbo palette (blue=far, green=mid, red=close).
   Range: 300-2500 mm.

2. **Blob overlay** -- Foreground pixels tinted by cluster color.
   8-color palette with 50% alpha blending.

3. **Track centroids** -- Circles (radius 5px) with track IDs.
   Colors: white=uncounted, green=IN, blue=OUT.
   Hidden when miss_count > 3.

4. **Counting line** -- Yellow horizontal line (3 pixels wide) at door
   threshold pixel row.

5. **Stats panel** (top-left) -- IN count (green), OUT count (blue),
   GT counts (white), detection rate percentage.

6. **DRM panel** (right side, starting at x=531) -- Three sections:
   - DRM: priority label, CPU quota, CPU weight, observed CPU%, RSS
   - OBS: FPS, blob count, track count, IN/OUT/salon, detection%,
     accuracy%
   - BUS: stop N/total, door state (OPEN/SHUT), motion state, incident

7. **Window title** -- Running summary with all metrics and frame count.

**Built-in 3x5 bitmap font** (rendered at 2x scale = 6x10 pixels per glyph).
Supports: A-Z, 0-9, colon, plus, minus, percent, dot, slash.

---

## 9. Build System

**CMake targets (from src/cpp/count/CMakeLists.txt):**

| Target             | Type       | Dependencies               | Description           |
| ------------------ | ---------- | -------------------------- | --------------------- |
| count_lib          | STATIC     | Threads                    | Core counting library |
| passenger_counter  | EXECUTABLE | count_lib, SDL2, Mosquitto | Full counter with UI  |

**CMake targets (from src/cpp/depth_emitter/CMakeLists.txt):**

| Target             | Type       | Dependencies              | Description           |
| ------------------ | ---------- | ------------------------- | --------------------- |
| depth_emitter_lib  | STATIC     | Threads, rt               | Core emitter library  |
| emitter_depth      | EXECUTABLE | depth_emitter_lib, SDL2   | Emitter with viewer   |

**Architecture-specific optimizations:**

| Architecture | Flags                                |
| ------------ | ------------------------------------ |
| x86_64       | -O3 -march=znver1 -mavx2 -mfma       |
| aarch64      | -O3                                  |

**MQTT support:** Optional. CMake searches for libmosquitto at configure time.
If found, `HAVE_MQTT=1` is defined and count_mqtt.cpp is compiled. If not found,
passenger_counter builds without MQTT support.

**Build commands:**

```bash
cd ~/telemetry_poc/build
cmake .. && make passenger_counter emitter_depth

# Specific targets:
cmake --build . --target count_lib
cmake --build . --target passenger_counter
cmake --build . --target emitter_depth
cmake --build . --target emitter_video_gui   # Qt GUI with embedded counting
```

---

## 10. Configuration

### 10.1. Depth Emitter Configuration

```
emitter_depth [OPTIONS]
  --scenario NAME      Flow scenario name (default: rush_hour)
  --drm-scenario N     DRM scenario: 1=City, 2=Incident, 3=Rush Hour, 4=Accident
  --no-viewer          Disable SDL viewer
  --no-shm             Disable shared memory output
  --port N             TCP listen port (default: 8574)
  --scale N            SDL window scale factor (default: 1.5)
```

Available flow scenarios: rush_hour (route mode), morning_peak, evening_normal,
light_traffic, group_boarding.

### 10.2. Passenger Counter Configuration

```
passenger_counter [OPTIONS]
  --host ADDR          Emitter TCP host (default: 127.0.0.1)
  --port N             Emitter TCP port (default: 8574)
  --scale N            SDL window scale factor (default: 1.5)
  --headless           No SDL viewer
  --no-mqtt            Disable MQTT publishing
  --no-drm             Disable DRM integration
  --drm-socket PATH    DRM Unix socket path (default: /tmp/drm.sock)
```

Environment variable `DRM_SOCKET` overrides `--drm-socket` if set.

### 10.3. Pipeline Parameters (Runtime Defaults)

These values are set in `passenger_counter.cpp::main()` and override the
header defaults:

| Stage              | Parameter          | Value   | Tuning Notes                   |
| ------------------ | ------------------ | ------- | ------------------------------ |
| Foreground         | max_depth_mm       | h-1000  | camera_height - 1000           |
| Foreground         | min_depth_mm       | 200     | Sensor noise floor             |
| Foreground         | erode_radius       | 1       | Noise removal                  |
| Foreground         | dilate_radius      | 2       | Fill D457 dropouts             |
| Blob               | min_pixels         | 40      | Head-only, smaller blobs       |
| Blob               | max_pixels         | 25000   | Head+shoulder at depth 600mm   |
| Tracker            | max_match_dist_mm  | 300     | Tighter = fewer ID swaps       |
| Tracker            | max_miss_frames    | 15      | ~1s @ 15 fps                   |
| Tracker            | velocity_ema       | 0.3     | Smooth velocity                |
| Tracker            | position_ema       | 0.5     | 50% old + 50% new              |
| Counter            | margin_mm          | 100     | Hysteresis zone                |
| Counter            | min_age            | 12      | ~0.8s filter                   |
| Counter            | min_vy_ms          | 0.04    | Velocity threshold             |
| Counter            | min_vy_relaxed     | 0.01    | Relaxed for large displacement |

---

## 11. Performance Characteristics

### 11.1. Current Accuracy

| Metric                | Value   | Notes                             |
| --------------------- | ------- | --------------------------------- |
| Detection rate        | ~95%    | On simulated scenarios            |
| Counting accuracy     | ~95.8%  | Tested on route scenarios         |
| False positive rate   | <2%     | Noise blobs filtered by size      |
| In/out error          | +/-1-2  | Over 20-minute route              |

### 11.2. Performance Budget

| Stage                | Time      | Description                       |
| -------------------- | --------- | --------------------------------- |
| Foreground           | ~2 ms     | Threshold + separable morphology  |
| Blob detection       | ~3 ms     | Union-Find + properties           |
| Tracking             | ~1 ms     | Greedy matching                   |
| Line counting        | <0.1 ms   | Simple threshold checks           |
| GT validation        | ~1 ms     | Spatial matching                  |
| SDL rendering        | ~5 ms     | If viewer enabled                 |
| **Total (headless)** | **~7 ms** | Well within 67 ms budget          |

### 11.3. Resource Usage

| Resource           | Value      | Notes                            |
| ------------------ | ---------- | -------------------------------- |
| CPU usage          | ~5-10%     | Single core on x86_64            |
| Memory (RSS)       | ~15 MB     | Headless mode                    |
| Network bandwidth  | ~9 MB/s    | 640*480*2 bytes * 15 fps         |
| MQTT bandwidth     | ~500 B/s   | 1 JSON message per second        |

### 11.4. Frame Skip Mechanism

The passenger counter includes a TCP buffer drain mechanism: after processing
each frame, it polls the socket for additional queued frames and skips to the
latest (up to 30 frames). This prevents falling behind and CPU overload when
the processing pipeline temporarily stalls.

---

## 12. Future: Hybrid ML + Rules Architecture

The current geometric pipeline will be extended with ML components for
production deployment on NVIDIA Jetson Orin:

| Component            | Current              | Future (Phase 1)              |
| -------------------- | -------------------- | ----------------------------- |
| Person detection     | Foreground + blobs   | YOLOv8n-pose (TensorRT INT8)  |
| Uniform recognition  | None                 | EfficientNet-B0 (4 classes)   |
| Depth estimation     | Direct from sensor   | StereoNet (stereo matching)   |
| Tracking             | Centroid greedy      | Kalman filter (multi-zone)    |
| Clustering           | Union-Find (2D)      | DBSCAN 3D (CUDA)              |
| Counting logic       | Hysteresis line      | Hybrid rules + ML fusion      |
| Processing time      | ~7 ms (CPU)          | ~38.5 ms (GPU, full pipeline) |
| Zones                | 1 door               | 7 zones per bus               |
| Target accuracy      | ~95.8%               | >98.3%                        |

See `Video_TR1_V_3.md` for the complete Phase 1 technical specification.

---

## Source Files Reference

### Depth Emitter (`src/cpp/depth_emitter/`)

| File                               | Purpose                               |
| ---------------------------------- | ------------------------------------- |
| include/depth_protocol.hpp         | TCP protocol, message structures      |
| include/ground_truth.hpp           | Ground truth frame format + SHM       |
| include/scene.hpp                  | Static scene geometry + obstacles     |
| include/passenger.hpp              | Passenger body model, parameters      |
| include/passenger_manager.hpp      | Spawn/despawn, route model, dynamics  |
| include/trajectory.hpp             | Waypoint path generation              |
| include/depth_emitter_engine.hpp   | Thread-safe engine facade for GUI     |
| include/depth_emitter_defaults.hpp | Default configs, routes, intrinsics   |
| include/depth_renderer.hpp         | Z-buffer renderer + material types    |
| include/noise_model.hpp            | D457 sensor noise simulation          |
| include/math_utils.hpp             | Vec2/Vec3, PinholeCamera, lerp/clamp  |
| include/shm_output.hpp             | POSIX SHM double-buffer output        |
| include/tcp_server.hpp             | Non-blocking TCP broadcast server     |
| include/sdl_viewer.hpp             | SDL depth visualization               |
| include/bus_motion.hpp             | Bus vibration / IMU simulation        |
| code/depth_renderer.cpp            | Passenger -> Z-buffer rendering       |
| code/scene.cpp                     | Static geometry rendering             |
| code/passenger.cpp                 | Parameter generation                  |
| code/passenger_manager.cpp         | Simulation tick, crowd dynamics       |
| code/trajectory.cpp                | Waypoint path generation              |
| code/noise_model.cpp               | Noise passes (gaussian, stereo, edge) |
| code/tcp_server.cpp                | TCP frame streaming                   |
| code/shm_output.cpp                | Shared memory double-buffer           |
| code/ground_truth.cpp              | GT SHM output                         |
| code/bus_motion.cpp                | Bus phase state machine + IMU         |
| code/sdl_viewer.cpp                | SDL depth visualization               |
| code/depth_emitter_engine.cpp      | Engine thread main loop               |
| code/emitter_depth.cpp             | Standalone emitter main()             |

### Passenger Counter (`src/cpp/count/`)

| File                              | Purpose                               |
| --------------------------------- | ------------------------------------- |
| include/depth_client.hpp          | TCP protocol client                   |
| include/foreground.hpp            | Depth thresholding + morphology       |
| include/blob_detector.hpp         | Union-Find connected components       |
| include/centroid_tracker.hpp      | Multi-frame centroid tracking         |
| include/line_counter.hpp          | Hysteresis line crossing detection    |
| include/gt_validator.hpp          | Ground truth comparison metrics       |
| include/count_viewer.hpp          | SDL visualization + DRM overlay       |
| include/count_mqtt.hpp            | MQTT state/event publishing           |
| code/depth_client.cpp             | TCP connect, frame receive            |
| code/foreground.cpp               | Separable threshold + morphology      |
| code/blob_detector.cpp            | Union-Find + depth-weighted centroids |
| code/centroid_tracker.cpp         | Greedy matching + EMA smoothing       |
| code/line_counter.cpp             | Hysteresis crossing logic             |
| code/gt_validator.cpp             | Visibility check + spatial matching   |
| code/count_viewer.cpp             | SDL rendering + bitmap font           |
| code/count_mqtt.cpp               | Mosquitto MQTT client                 |
| code/passenger_counter.cpp        | Main loop, pipeline orchestration     |
