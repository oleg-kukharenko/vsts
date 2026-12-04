# Passenger counting

A prototype that counts people boarding and leaving through a door from a
ceiling-mounted depth camera. It runs only on synthetic depth data from its
own emulator, which also provides the ground truth. No real depth camera has
been connected, so its accuracy on real data is unknown.

Programs (`src/cpp/`):

- `emitter_depth` (`depth_emitter/`) — renders a synthetic depth stream of a
  bus door area with passengers, adds sensor noise, and serves frames with
  ground truth over TCP (port 8574) and shared memory.
- `passenger_counter` (`count/`) — reads the stream, counts, compares with
  the ground truth, publishes `counting/state` over MQTT and registers with
  the resource manager.
- `depth_viewer` — shows the raw stream.

The scenario engine starts both programs when a resource-manager scenario
starts; they can also be run by hand (below).

## Input

| | |
|---|---|
| Frame | 640 × 480, 16-bit depth in millimetres, 15 fps |
| Camera model | the emulator uses an orthographic projection over 2000 × 2400 mm, camera 2200 mm above the floor, looking down |
| Transport | TCP: 12-byte header (`"DPTH"`, message type, size); a configuration message once per connection, then depth frames with a ground-truth record, and IMU samples at 200 Hz |

The target hardware in the specification is an Intel RealSense D457; its
pinhole model is in the code but not used by the emulator.

## Pipeline

The pipeline runs only while the doors are open (from the ground truth, or
from the resource manager's bus context when there is none). Closing the doors
clears all tracks.

1. **Foreground.** A fixed depth band: pixels between 200 mm and 1200 mm from
   the camera (heads and shoulders above about 1 m from the floor), then a
   separable erode (radius 1) and dilate (radius 2). There is no learned
   background model.
2. **Blobs.** Connected components (union-find, 8-connectivity) of 40 to
   25 000 pixels; the centroid is weighted by 1/d², so the head, the part
   nearest the camera, dominates.
3. **Tracking.** Greedy nearest-neighbour matching against each track's
   predicted position, within 300 mm, with a size-ratio gate (0.5–2.0) and a
   depth term in the cost; position and velocity are smoothed. A track
   survives 15 missed frames.
4. **Line crossing.** The counting line is the door threshold (y = 0). A
   track counts as boarding when it started more than 150 mm on the outside,
   is now more than 150 mm on the inside, is at least 12 frames old, moves
   inward fast enough, and its blob is at least 80 pixels; leaving is the
   reverse.
5. **Validation.** Each frame's counts are compared with the ground truth.

## Synthetic scene

| | |
|---|---|
| Door | 1200 × 500 mm; two handrail poles and two door frames as fixed obstacles |
| Passengers | adults: height 1650–1750 mm, head 250–260 mm, walking 0.15–0.35 m/s; children: height 1500–1600 mm, faster (the standalone emulator uses adults only) |
| Flow | named flow scenarios (`rush_hour`, `morning_peak`, `evening_normal`, `light_traffic`, `group_boarding`) or the four resource-manager routes (`--drm-scenario 1`…`4`), each a sequence of stops with doors opening and closing |
| Noise | Gaussian depth noise σ = 2 mm + 1.5 mm per metre; 1 mm temporal jitter; stereo shadows at depth edges; mixed pixels at edges; dropouts by surface (floor 0.5 %, body 3 %, shoulders 4 %, heads 12 %, ×2.5 at edges). The noise is deterministic for a given frame number. |
| Ground truth | the emulator counts a passenger when the simulated position crosses the line in the direction of travel; each frame carries up to 64 passenger records |

## Accuracy measure

```
accuracy = 1 − (|counted in − true in| + |counted out − true out|) / (true in + true out)
```

The counter prints it, with the detection rate (share of visible ground-truth
passengers that have a blob within 400 mm) and the false-positive rate, when
it exits.

## Measured

Three 20-minute resource-manager routes, the emulator and the counter running
side by side in a container (4 CPUs), December 2026:

| Route | Ground truth in / out | Counted in / out | Accuracy | Detection rate | False positives |
|---|---|---|---|---|---|
| 1 City Route | 32 / 32 | 29 / 32 | 95.3 % | 100 % | 0 % |
| 2 Incident at Stop | 35 / 34 | 33 / 33 | 95.7 % | 100 % | 0 % |
| 3 Rush Hour | 47 / 47 | 43 / 46 | 94.7 % | 100 % | 0 % |

Errors are almost all missed boardings (2–4 per route): every blob is found,
but some boarding tracks do not satisfy the crossing rule (age, margin or
speed) before they leave the frame.

The counter used 14.2–14.4 MB of resident memory and 35–46 s of CPU time per
20-minute route (3–4 % of one core on average; the pipeline runs only while
the doors are open, and the emulator produces 15 frames per second the whole
time).

To repeat:

```bash
./build/emitter_depth --drm-scenario 1 --no-viewer --no-shm &
./build/passenger_counter --headless --no-mqtt --no-drm
# stop the counter with Ctrl+C after the scenario (20 minutes): it prints the report
```

## Not verified

- Any real depth camera, real people, real lighting and real occlusions.
- Children, wheelchairs, prams, luggage, people standing in the doorway: the
  emulator does not produce them in the standalone runs.
- Per-frame processing time: the counter has no timing instrumentation; the
  CPU figures above are from `ps`.
- The specification's figures (about 95.8 % accuracy, 7 ms per frame, 15 MB
  memory) were targets and estimates; the numbers above replace them.
