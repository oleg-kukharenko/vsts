# Resource manager

`drm_manager` (dynamic resource manager, `src/c/drm/`) puts the recorder's
processes into cgroups v2 groups and gives each one of eight priorities. A
priority is a set of limits: CPU quota and weight, or a freeze. The idea is that on a bus with one computer, recording must never
stall, while counting, payment checks, pose detection or exports get the CPU
only when the situation needs them (doors open, an incident, the bus parked).

This document describes what the code does. The design in
[ENG_DRM_SPECIFICATION.md](../ENG_DRM_SPECIFICATION.md) goes further; the
differences are listed at the end.

## Priorities

| Value | Name | `cpu.max` (per 100 ms) | `cpu.weight` | Memory budget (not enforced) |
|---|---|---|---|---|
| 0 | `FROZEN` | — | — | `cgroup.freeze = 1` |
| 1 | `IDLE` | 10 ms (0.1 core) | 10 | 200 MB |
| 2 | `BACKGROUND` | no cap | 20 | 1.5 GB |
| 3 | `LOW` | no cap | 50 | 1.5 GB |
| 4 | `MEDIUM` | 100 ms | 100 | 1.5 GB |
| 5 | `HIGH` | 150 ms | 200 | 1.5 GB |
| 6 | `CRITICAL` | 300 ms | 400 | 2 GB |
| 7 | `ALWAYS_ON` | 150 ms | 500 | 2 GB |

(`src/c/drm/drm_manager.c`, one table for all processes.) `BACKGROUND` and
`LOW` have no hard CPU cap: when the CPU is busy their low weight makes them
yield to everything above, and when it is idle they use it. With a hard cap
of half a core (and the memory limit described below), a one-minute export
on a machine without a GPU had not finished after 17 minutes. Swap is
disabled per group (`memory.swap.max = 0`).

Memory is not limited. The memory column is a budget: it is what the
dashboard shows for the simulated processes and what the accounting adds up.
Two earlier versions enforced it. As `memory.max` (a hard limit) it got an
export of 720p video, which needs 1–2 GB, killed by the OOM killer at `LOW`
(512 MB then); as `memory.high` (a soft limit) the export was not killed but
spent its time in memory reclaim and nearly stopped. A recorder should
rather slow an export down by CPU weight than lose it.

Leaving `FROZEN` thaws the group first and then writes the limits. If writing
a cgroup file fails, the manager falls back to `SIGSTOP`/`SIGCONT` and
`setpriority()` (nice −15 for `ALWAYS_ON` to 19 for `IDLE`).

## cgroup layout

```
/sys/fs/cgroup/
└── telemetry.slice/            controllers: cpu memory
    ├── daemon.scope            telemetry_poc           ALWAYS_ON
    ├── emitter.scope           emitter_telemetry       ALWAYS_ON
    ├── video_emu.scope         emitter_video_gui       ALWAYS_ON
    ├── drm.scope               drm_manager             ALWAYS_ON
    ├── mqtt.scope              mqtt_export_service     HIGH
    ├── depth_emu.scope         emitter_depth           LOW
    ├── counting.scope          passenger_counter       LOW
    └── export.scope            video_export            LOW
```

`mqtt_export_service` scans `/proc` every 500 ms and registers the known
processes it finds with their default priority (`drm_mqtt_publisher.c`).
Processes also register themselves (`passenger_counter` does) over the IPC
socket `/tmp/drm.sock`, see [ipc-protocol.md](ipc-protocol.md).

The manager needs to create `telemetry.slice` and write cgroup files:

- under systemd: `Delegate=cpu memory pids` in the service unit
  (`deploy/systemd/telemetry.service`) hands the subtree to the service user;
- without systemd delegation: `setcap cap_dac_override,cap_kill+ep
  build/drm_manager` (what `scripts/demo.sh` does);
- in a container: cgroups v2 does not allow enabling controllers in a group
  that has processes of its own, and in a container all processes start in
  the root group. `deploy/docker/entrypoint.sh` moves them to a leaf group
  first (needs `--privileged`).

`scripts/stop_system.sh` and `scripts/demo_stop.sh` thaw all groups before
stopping processes (a frozen process does not handle `SIGTERM`), and
`demo_stop.sh` removes the empty groups. `drm_manager` itself does not thaw or
remove groups when it exits.

## What changes priorities

1. **Scenarios.** `mqtt_export_service` contains four scripted 20-minute
   scenarios (`drm_scenario_engine.c`): City Route, Incident at Stop, Rush
   Hour, Road Accident. They are started from the dashboard's DRM page or the
   app (MQTT `drm/scenario/start`). Each is a timeline of events: bus context
   (doors, motion, speed, at stop, acceleration), priority changes and
   incidents. A typical stop: braking, doors open → counting and payment
   `HIGH`; doors closed → counting `LOW`, payment `IDLE`. Incidents raise the
   incident and pose processes to `HIGH` or `CRITICAL`; resolving them starts
   a report and lowers them again. The scenario also starts the depth emulator
   and the passenger counter and, in Road Accident, a real `incident_report`
   from the black-box data.
2. **Pose rule.** While no incident is active, the scenario engine sets pose
   to `MEDIUM` when the bus moves with doors closed and to `IDLE` when it
   stands with doors open.
3. **CPU-load throttling.** Every 500 ms the manager sums the CPU use of all
   groups. Above 90 % of all cores it lowers the lowest-priority process that
   is not `ALWAYS_ON` by one level (not below `IDLE`); below 70 % it restores
   throttled processes one level at a time, with a cool-down of three polls.
4. **By hand:** `drm_ctl set-priority <name> <priority>`,
   `drm_ctl force-context <doors> <motion> <speed>`, `drm_ctl incident <1-4>`,
   `drm_ctl resolve`.

## Simulated processes

The payment, pose and incident processes stand for machine-learning workloads
that do not exist in this repository. They are registered without a PID, so
no cgroup limits apply to them; the MQTT publisher reports a CPU, memory and
GPU figure for each from a fixed table per priority (for example 220 % CPU
and 4.5 GB at `CRITICAL`, 1 % and 120 MB at `IDLE`) and caps the total at 7.5
of 8 cores. The dashboard shows these figures next to the real processes, so
the effect of a scenario on a full system can be seen; they are budgets, not
measurements. The model names on the dashboard (MobileNetV3-Lite for payment,
HRNet for incident analysis, as in the specification) are labels; no model
is loaded.

## Measured

In the Docker demo (4 cores, 8 GB):

| | Time |
|---|---|
| `drm_ctl set-priority` until the new `cpu.max` is in the cgroup | 2.3–3.5 ms (5 runs; includes starting `drm_ctl`) |
| `drm_ctl set-priority … frozen` until `cgroup.events` reports `frozen 1` | 3 ms |

The commands:

```bash
t0=$(date +%s%N); ./build/drm_ctl set-priority depth_emu medium
until grep -q '^100000 ' /sys/fs/cgroup/telemetry.slice/depth_emu.scope/cpu.max; do :; done
echo $(( ($(date +%s%N) - t0) / 1000 )) us
```

This is the time from a decision to the limit being in force. The time from a
physical event (a door opening) to a decision is not measured: the manager
does not read vehicle signals itself (see below).

## History: from four states to priorities

The first version had one global state for the whole system: `NORMAL`,
`INCIDENT`, `OVERLOAD`, `RECOVERY`. It failed on real bus timelines: "normal"
covers both a stop with doors open and a motorway; processes need different
treatment at the same moment; a five-minute route produces 15–20 changes, and
every combination (an incident at a stop, an incident while moving) needs its
own state. Version 2 gives every process its own priority and changes them
independently.

## Not implemented (compared with the specification)

- **The rule engine.** The specification derives priorities from the bus
  context (doors, motion, speed, acceleration, incident) with time windows.
  In the code, `drm_manager` only stores the context it is given
  (`FORCE_CONTEXT`); `UPDATE_CONTEXT` from the daemon is declared but not
  handled, and the daemon does not connect to the manager. Priorities follow
  the scenario timelines instead.
- Latency targets from the specification (doors < 100 ms, hard braking
  < 50 ms) are targets; nothing measures them end to end.
- Per-process profiles (different limits for the same priority), the YAML
  configuration section, `RELOAD_CONFIG`, `GET_METRICS`, and the MQTT topics
  `drm/metrics`, `drm/camera_policy`, `drm/trigger_incident`,
  `drm/resolve_incident`, `drm/simulate_context`.
- `SIGUSR1` notification of a process about its new priority.
- The specification's acceleration thresholds (2 g, 3 g, 5 g) are not used by
  the manager. The black box in the daemon has its own thresholds (0.6 g,
  1.0 g), see [storage-format.md](storage-format.md#black-box-event-area).
