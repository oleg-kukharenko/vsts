# DRM — Dynamic Resource Manager

## Specification v2.0

**Platform:** NVIDIA Jetson Orin 16GB
**Language:** Pure C (C11)
**Date:** 2026-02-15
**Changes v2.0:** Transition from global FSM (4 states) to per-process priority scheduler

---

## 1. Purpose

DRM (Dynamic Resource Manager) — the central resource dispatcher for the onboard
video surveillance system of public transport. Dynamically reallocates CPU, RAM and GPU
between processes depending on the current bus context (doors, motion, incidents).

### 1.1 Problem

A single Jetson Orin 16GB simultaneously runs:

| Subsystem                   | Description                          | Source                |
| --------------------------- | ------------------------------------ | --------------------- |
| Recording up to 30 IP cameras | RTSP reception + H.265 storage     | Daemon (TR-3 §4)      |
| Passenger counting          | 4 ML models TensorRT + 3D sensors ¹  | Phase 1 (TR-1)        |
| Payment validation          | Validation + ML classification       | Phase 2 (TR-2)        |
| Incident documentation      | Behavior analysis + report generation| Phase 3 (TR-3)        |
| Pose/behavior recognition   | Cabin monitoring                     | Phase 3 (TR-3)        |
| Video export                | FFmpeg VAAPI encoding                | MQTT export           |
| Telemetry + MQTT            | GPS/sensors/CAN publishing           | mqtt_telemetry_bridge |
| Report generation           | Creation and delivery                | All phases            |

¹ **PoC:** In the current implementation, counting is a real `passenger_counter` process
(depth blob tracking + centroid tracker, 100% accuracy), no ML/GPU. CPU ~5-10%,
RAM ~50-100 MB. ML version with TensorRT + DLA0 — on Jetson Orin in Phase 3.

In a real bus the context changes constantly: stops every 2-5 minutes,
door opening/closing, boarding/alighting passengers, payment checks, transitions
between decks (double-decker), hard braking, cabin incidents. Each event
requires resource reallocation within milliseconds.

### 1.2 Why not a global FSM

In v1.0 an FSM with 4 global states (NORMAL/INCIDENT/OVERLOAD/RECOVERY) was used.
Problems:
- "NORMAL" state is too coarse: a stop with open doors ≠ highway driving
- Processes change priority **independently** from each other
- 15-20 priority changes in 5 minutes — a global FSM cannot cope
- Combinatorial explosion: incident during a stop ≠ incident while moving

**Solution v2.0:** each process has its own dynamic priority.
DRM is a **scheduler**, not a finite state machine.

### 1.3 Target metrics (from TR-3, acceptance criteria)

| Metric                      | Threshold             | Description                             |
| --------------------------- | --------------------- | --------------------------------------- |
| Process priority change     | < 100 ms              | From trigger to cgroup application      |
| Memory (all processes)      | < 12 GB               | Up to 30 cameras + all subsystems       |
| GPU during incident         | < 85%                 | After incident_analyzer priority raise  |
| Export recovery             | < 5 sec               | After freeze removal                    |
| Uptime                      | > 99%                 | 24-hour test under load                 |
| Memory leaks                | < 50 MB / 24h         | RSS monitoring every 10s                |
| DRM overhead                | < 1% CPU, < 10 MB RSS | Own resource consumption                |
| Incident cycle              | < 5 sec               | From trigger to completed report        |

---

## 2. Architecture

### 2.1 Overview

```
┌──────────────────────────────────────────────────────────────────────┐
│                        Jetson Orin 16 GB                             │
│                                                                      │
│  ┌──────────────────────────────────────────────────────────────┐    │
│  │                 drm_manager (scheduler)                      │    │
│  │                                                              │    │
│  │  ┌──────────┐  ┌───────────┐  ┌───────────┐  ┌────────────┐  │    │
│  │  │ Monitor  │  │  Context  │  │  cgroups  │  │  IPC srv   │  │    │
│  │  │ (procfs  │→ │  Engine   │→ │ controller│  │ Unix sock  │  │    │
│  │  │  sysfs)  │  │ (rules +  │  │ per-proc  │  │ /tmp/drm.  │  │    │
│  │  │ 500ms    │  │  priority │  │ scopes    │  │  sock      │  │    │
│  │  └──────────┘  │  table)   │  └───────────┘  └─────┬──────┘  │    │
│  │                └───────────┘                       │         │    │
│  └────────────────────────────────────────────────────┼─────────┘    │
│                                                       │              │
│         ┌─────────────────────────────────────────────┘              │
│         │ Unix socket IPC + SIGUSR1 (notifications)                  │
│         │                                                            │
│  ┌──────┼───────────────────────────────────────────────────────┐    │
│  │      │  /sys/fs/cgroup/telemetry.slice/                      │    │
│  │      │                                                       │    │
│  │  ┌───▼──── recording.scope ─────────────────────────────┐    │    │
│  │  │  telemetry_daemon: ALWAYS_ON                         │    │    │
│  │  │  cpu.weight=500, cpu.max=inherited                   │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── counting.scope ──────────────────────────────────┐    │    │
│  │  │  passenger_counter (PoC) / counting_service (prod)   │    │    │
│  │  │  priority IDLE↔CRITICAL, cpu.max=dynamic             │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── payment.scope ───────────────────────────────────┐    │    │
│  │  │  payment_validator: priority IDLE↔HIGH               │    │    │
│  │  │  cpu.max=dynamic, gpu=DLA1                           │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── incident.scope ──────────────────────────────────┐    │    │
│  │  │  incident_analyzer: priority IDLE↔CRITICAL           │    │    │
│  │  │  cpu.max=dynamic, gpu=CUDA%                          │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── pose.scope ──────────────────────────────────────┐    │    │
│  │  │  pose_behavior: priority BACKGROUND↔HIGH             │    │    │
│  │  │  cpu.max=dynamic, gpu=CUDA%                          │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── export.scope ────────────────────────────────────┐    │    │
│  │  │  video_export: priority FROZEN↔MEDIUM                │    │    │
│  │  │  cpu.max=dynamic, cpu.weight=low                     │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── report.scope ────────────────────────────────────┐    │    │
│  │  │  report_generator: priority IDLE↔MEDIUM              │    │    │
│  │  │  cpu.max=dynamic                                     │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── emitter.scope ───────────────────────────────────┐    │    │
│  │  │  emitter_video + emitter_telemetry (PoC)             │    │    │
│  │  │  cpu.max=dynamic, cpu.weight=low                     │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  │                                                              │    │
│  │  ┌──── system.scope ────────────────────────────────────┐    │    │
│  │  │  drm_manager: fixed                                  │    │    │
│  │  │  cpu.max=50000/100000 (0.5 core), memory.max=256MB   │    │    │
│  │  └──────────────────────────────────────────────────────┘    │    │
│  └──────────────────────────────────────────────────────────────┘    │
└──────────────────────────────────────────────────────────────────────┘
```

### 2.2 DRM Manager Components

| Component              | Description                                          | Frequency              |
| ---------------------- | ---------------------------------------------------- | ---------------------- |
| **Monitor**            | Reads /proc, /sys — CPU, RAM, GPU, temperature       | Every 500 ms           |
| **Context Engine**     | Retrieves bus context (doors, motion, IMU)           | On events + 500ms      |
| **Rules Engine**       | Determines target priority for each process          | On context change      |
| **cgroups Controller** | Writes cpu.max/memory.max/freeze to per-process scope| On priority change     |
| **IPC Server**         | Unix socket for registration, heartbeat, commands    | Asynchronous (epoll)   |
| **MQTT Reporter**      | Publishes metrics and priorities                     | Every 2s               |
| **Watchdog**           | Monitors processes, restarts on crash                | Every 1s               |

---

## 3. Per-process priority model

### 3.1 Priority levels

```c
typedef enum {
    PROC_PRIO_FROZEN     = 0,  /* cgroup.freeze=1, complete halt */
    PROC_PRIO_IDLE       = 1,  /* Minimal resources, ready to activate */
    PROC_PRIO_BACKGROUND = 2,  /* Runs on leftover resources */
    PROC_PRIO_LOW        = 3,  /* Reduced priority */
    PROC_PRIO_MEDIUM     = 4,  /* Standard operating mode */
    PROC_PRIO_HIGH       = 5,  /* Elevated, preempts MEDIUM and below */
    PROC_PRIO_CRITICAL   = 6,  /* Maximum resources, preempts all */
    PROC_PRIO_ALWAYS_ON  = 7,  /* Fixed, never reduced (recording) */
} proc_priority_t;
```

### 3.2 Process table

```c
#define DRM_MAX_PROCESSES 12

typedef struct {
    char     name[64];           /* "recording", "counting", ... */
    pid_t    pid;                /* Process PID (0 = not running) */
    uint8_t  current_priority;   /* proc_priority_t */
    uint8_t  target_priority;    /* target priority (from rules engine) */
    char     cgroup_scope[128];  /* "/sys/fs/cgroup/telemetry.slice/recording.scope" */

    /* Resource profile for each priority */
    drm_resource_profile_t profiles[8];  /* index = proc_priority_t */

    /* Observable metrics (updated each tick) */
    float    cpu_usage_pct;      /* current CPU% */
    uint64_t mem_current_bytes;  /* current RSS */
    float    gpu_usage_pct;      /* current GPU% (from NVML or heartbeat) */
    uint64_t last_heartbeat_ms;  /* last heartbeat timestamp */

    /* Flags */
    uint8_t  registered;         /* 1 = process registered */
    uint8_t  always_on;          /* 1 = priority never drops below current */
    uint8_t  has_camera_policy;  /* 1 = this process manages cameras */
} drm_process_t;
```

### 3.3 Resource profile

```c
typedef struct {
    /* CPU */
    uint32_t cpu_quota_us;    /* cpu.max quota (microseconds). 0 = process frozen */
    uint32_t cpu_period_us;   /* cpu.max period (usually 100000 = 100ms) */
    uint16_t cpu_weight;      /* cpu.weight (1-10000) */

    /* Memory */
    uint64_t memory_max;      /* memory.max (bytes). 0 = unlimited */

    /* GPU (informational, applied via CUDA MPS env) */
    uint8_t  cuda_mps_pct;    /* CUDA_MPS_ACTIVE_THREAD_PERCENTAGE (0-100) */
    uint8_t  dla_core;        /* 0xFF = none, 0/1 = DLA core */

    /* Camera policy (only for has_camera_policy) */
    uint8_t  cameras_active;  /* number of active cameras (0-20) */
    uint8_t  camera_fps;      /* fps for cameras */

    /* Export policy */
    uint8_t  export_threads;  /* --threads for video_export (0 = don't change) */
    uint8_t  export_crf;      /* --crf (0 = don't change) */
} drm_resource_profile_t;
```

### 3.4 Resource matrix per-process per-priority

| Process       | FROZEN | IDLE             | BACKGROUND           | LOW                  | MEDIUM               | HIGH                 | CRITICAL         | ALWAYS_ON            |
| ------------- | ------ | ---------------- | -------------------- | -------------------- | -------------------- | -------------------- | ---------------- | -------------------- |
| **recording** | —      | —                | —                    | —                    | —                    | —                    | —                | cpu:1.5 mem:2G NVENC |
| **counting**  | freeze | cpu:0.1          | —                    | cpu:0.5 DLA0         | cpu:1.5 DLA0+10%     | cpu:2.0 DLA0+20%     | cpu:3.0 DLA0+30% | —                    |
| **payment**   | freeze | cpu:0.1          | —                    | cpu:0.3              | cpu:0.5 DLA1         | cpu:1.0 DLA1         | cpu:1.5 DLA1+10% | —                    |
| **incident**  | freeze | cpu:0.1 mem:0.2G | —                    | —                    | cpu:1.5 gpu:20%      | cpu:3.0 gpu:40%      | cpu:5.0 gpu:60%  | —                    |
| **pose**      | freeze | cpu:0.1          | cpu:0.3 gpu:5%       | cpu:0.5 gpu:10%      | cpu:1.0 gpu:15%      | cpu:1.5 gpu:20%      | —                | —                    |
| **report**    | freeze | —                | cpu:0.2              | cpu:0.5              | cpu:1.0              | —                    | —                | —                    |
| **export**    | freeze | —                | cpu:0.5 thr:2 crf:40 | cpu:1.0 thr:3 crf:36 | cpu:2.0 thr:4 crf:28 | cpu:3.0 thr:6 crf:23 | —                | —                    |
| **emitter**   | freeze | cpu:0.1          | cpu:0.5              | cpu:1.0              | —                    | —                    | —                | —                    |

Note: `thr` = `--threads` for FFmpeg, `crf` = quality (lower = better + more CPU).

### 3.5 Budget check

DRM verifies that the sum of resources across all processes does not exceed available capacity:

```c
void drm_budget_check(drm_manager_t *mgr) {
    float  total_cpu = 0;
    uint64_t total_mem = 0;

    for (int i = 0; i < mgr->proc_count; i++) {
        drm_process_t *p = &mgr->processes[i];
        if (!p->registered || p->target_priority == PROC_PRIO_FROZEN)
            continue;
        drm_resource_profile_t *prof = &p->profiles[p->target_priority];
        total_cpu += (float)prof->cpu_quota_us / prof->cpu_period_us;
        total_mem += prof->memory_max;
    }

    /* 8 CPU cores, 12 GB budget (from TR-3) */
    if (total_cpu > 8.0 || total_mem > 12ULL * 1024 * 1024 * 1024) {
        /* Degradation: lower priority of the lowest process */
        drm_degrade_lowest(mgr);
    }
}
```

---

## 4. Bus Context

### 4.1 Context sources

```c
typedef struct {
    /* Doors */
    uint8_t  doors_open;         /* 0=closed, 1=open */
    uint64_t doors_changed_ms;   /* timestamp of last change */

    /* Motion */
    uint8_t  motion_state;       /* 0=stopped, 1=moving, 2=braking */
    float    speed_kmh;          /* current speed (GPS/CAN) */

    /* IMU (accelerometer) */
    float    accel_g;            /* current acceleration (magnitude, g) */
    float    accel_peak_g;       /* peak over last 2s */

    /* Incident */
    uint8_t  incident_active;    /* 0=none, 1=active */
    uint8_t  incident_severity;  /* 1-4 */
    uint64_t incident_start_ms;  /* incident start time */

    /* Stop */
    uint8_t  at_stop;            /* 0=no, 1=at bus stop */
    uint64_t stop_start_ms;      /* arrival time at stop */
} bus_context_t;
```

### 4.2 Data sources

| Parameter       | Source                         | Retrieval method                     |
| --------------- | ------------------------------ | ------------------------------------ |
| doors_open      | CAN bus (0x19B bit 2) / GPIO   | Daemon → IPC CMD_GET_LIVE_TELEMETRY  |
| motion_state    | GPS speed + CAN (0x244 speed)  | Daemon → IPC                         |
| speed_kmh       | GPS / CAN (0x244)              | Daemon → IPC                         |
| accel_g         | IMU (sensors.acceleration_xyz) | Daemon → IPC                         |
| incident_active | ML detector / operator / IMU   | IPC DRM_CMD_TRIGGER_INCIDENT         |
| at_stop         | GPS + route / CAN (0x244)      | Daemon → IPC                         |

### 4.3 Rules Engine

```c
/* Compute target priority for each process based on context */
void drm_rules_evaluate(drm_manager_t *mgr, const bus_context_t *ctx)
{
    /* ── recording: ALWAYS_ON (never reduced) ── */
    set_target(mgr, "recording", PROC_PRIO_ALWAYS_ON);

    /* ── counting: depends on doors ── */
    if (ctx->doors_open)
        set_target(mgr, "counting", PROC_PRIO_CRITICAL);
    else if (ctx->at_stop && elapsed_ms(ctx->doors_changed_ms) < 5000)
        set_target(mgr, "counting", PROC_PRIO_HIGH);  /* recently closed */
    else
        set_target(mgr, "counting", PROC_PRIO_LOW);

    /* ── payment: depends on doors ── */
    if (ctx->doors_open)
        set_target(mgr, "payment", PROC_PRIO_HIGH);
    else
        set_target(mgr, "payment", PROC_PRIO_IDLE);

    /* ── incident_analyzer: depends on incident ── */
    if (ctx->incident_active)
        set_target(mgr, "incident", PROC_PRIO_CRITICAL);
    else if (ctx->accel_peak_g > 3.0)  /* hard braking */
        set_target(mgr, "incident", PROC_PRIO_HIGH);
    else
        set_target(mgr, "incident", PROC_PRIO_IDLE);

    /* ── pose_behavior: always background, higher during incident ── */
    if (ctx->incident_active)
        set_target(mgr, "pose", PROC_PRIO_HIGH);
    else if (ctx->doors_open)
        set_target(mgr, "pose", PROC_PRIO_MEDIUM);
    else
        set_target(mgr, "pose", PROC_PRIO_BACKGROUND);

    /* ── report_gen: after doors close or incident ── */
    if (!ctx->doors_open && ctx->at_stop)
        set_target(mgr, "report", PROC_PRIO_MEDIUM);
    else
        set_target(mgr, "report", PROC_PRIO_LOW);

    /* ── export: background, frozen when resources scarce ── */
    if (ctx->incident_active || ctx->doors_open)
        set_target(mgr, "export", PROC_PRIO_FROZEN);
    else
        set_target(mgr, "export", PROC_PRIO_BACKGROUND);

    /* ── emitter: PoC-only, always background ── */
    set_target(mgr, "emitter", PROC_PRIO_BACKGROUND);

    /* ── Budget check ── */
    drm_budget_check(mgr);
}
```

### 4.4 Scenario: 10 minutes of a route

```
t=0:00  Moving (speed=40 km/h, doors=closed)
        recording=ALWAYS_ON  counting=LOW  payment=IDLE  pose=BACKGROUND
        incident=IDLE  export=BACKGROUND  report=LOW

t=0:30  Braking, approaching stop (speed→0)
        (no changes, waiting for door opening)

t=1:00  Stop. Doors OPEN.
        counting=CRITICAL↑  payment=HIGH↑  pose=MEDIUM↑
        export=FROZEN↓  report=LOW

t=1:15  Passenger didn't pay → payment alert (DRM doesn't change, internal to payment)

t=1:45  INCIDENT: passenger pushed (ML detector → IPC)
        incident=CRITICAL↑  pose=HIGH↑
        counting=CRITICAL (doors open, not reduced)
        Budget: 1.5+3.0+1.0+5.0+1.5 = 12.0 CPU → degrade export (already frozen)

t=1:55  Incident documented, resolve
        incident=IDLE↓  pose=MEDIUM↓

t=2:30  Doors CLOSED. Departure.
        counting=LOW↓  payment=IDLE↓  report=MEDIUM↑
        export=BACKGROUND↑ (unfrozen)

t=3:00  Passenger changed deck → counting: SHORT BURST (CRITICAL for 3s)
        counting=CRITICAL↑  (after 3s → LOW)

t=4:00  Hard braking (accel=2.5g > threshold 2.0g)
        incident=HIGH↑  pose=HIGH↑  export=FROZEN↓

t=4:05  Accel normalized, false alarm
        incident=IDLE↓  pose=BACKGROUND↓  export=BACKGROUND↑

t=5:00  Next stop — cycle repeats
```

### 4.5 Priority change triggers

| Trigger               | Source             | Latency | Affected processes                   |
| --------------------- | ------------------ | ------- | ------------------------------------ |
| Doors opened          | CAN bus / GPIO     | <100ms  | counting↑ payment↑ export↓           |
| Doors closed          | CAN bus / GPIO     | <100ms  | counting↓ payment↓ report↑ export↑   |
| Stop (speed=0)        | GPS / CAN          | <500ms  | counting preparation                 |
| Hard braking          | IMU (accel>2g)     | <50ms   | incident↑ pose↑ export↓              |
| Collision             | IMU (accel>5g)     | <50ms   | incident=CRITICAL                    |
| Cabin incident        | pose ML detect     | <200ms  | incident↑                            |
| Incident resolved     | operator / timeout | manual  | incident↓                            |
| Deck transition       | counting detect    | <500ms  | counting: burst 3s                   |
| CPU>80% (3 tick)      | /proc/stat         | 1.5s    | degrade lowest                       |
| RAM>budget (3 tick)   | /proc/meminfo      | 1.5s    | degrade lowest                       |
| Temp>85°C (3 tick)    | thermal            | 1.5s    | degrade all                          |
| Export requested      | MQTT               | event   | export↑ (if resources available)     |

---

## 5. Resource Budget

### 5.1 Jetson Orin 16GB Platform

| Resource  | Available                | Note                      |
| --------- | ------------------------ | ------------------------- |
| CPU       | 8 cores ARM Cortex-A78AE | SMT disabled on Jetson    |
| RAM       | 16 GB LPDDR5 (unified)   | Shared for CPU and GPU    |
| GPU CUDA  | 1024 cores (Ampere)      | Shared memory with CPU    |
| NVENC     | 1 session (HW)           | Hardware H.265 encoder    |
| NVDEC     | 4 sessions (HW)          | Hardware decoder          |
| DLA       | 2 cores                  | Deep Learning Accelerator |
| Storage   | NVMe SSD (4 TB raw)      | /dev/sda                  |

**Note on GPU:** MIG (Multi-Instance GPU) is **not supported** on Orin NX 16GB.
GPU partitioning is done through:
- **CUDA MPS** (Multi-Process Service) — CUDA sharing between processes
- **DLA** — offloading lightweight models (YOLOv8n-pose, MobileNetV3) to DLA
- **CUDA stream priorities** — preemption for critical tasks

### 5.2 Memory Budget

```
16 GB total
├── System (kernel + DRM) ................. 1.0 GB  [fixed]
├── recording (telemetry_daemon) .......... 2.0 GB  [ALWAYS_ON]
│   ├── NVDEC buffers (up to 30 cam) ..... 1.0 GB
│   ├── NVENC buffers .................... 0.6 GB
│   └── Ring buffers + IPC ............... 0.4 GB
├── counting_service ...................... 2.0 GB  [dynamic: IDLE=0.1G, CRITICAL=2.0G]
│   ├── TensorRT engines (4 models) ...... 0.5 GB
│   ├── TRT workspace .................... 0.5 GB
│   ├── 3D sensor buffers (7× D435i) ..... 0.4 GB
│   ├── OpenCV + PCL + Eigen3 ............ 0.3 GB
│   └── CSB (shared, 10 min) ............. 0.3 GB
├── payment_validator ..................... 0.5 GB  [dynamic: IDLE=0.1G, HIGH=0.5G]
│   ├── MobileNetV3-Lite TRT ............. 0.15 GB
│   └── Working memory ................... 0.35 GB
├── incident_analyzer ..................... 0.2-1.5 GB [dynamic: IDLE=0.2G, CRITICAL=1.5G]
│   ├── HRNet TRT ........................ 0.2 GB
│   └── Workspace (during incident) ...... 1.3 GB
├── pose_behavior ......................... 0.5 GB  [dynamic]
├── export (video_export) ................. 0-1.0 GB [dynamic: FROZEN=0, MEDIUM=1.0G]
├── report_generator ...................... 0.3 GB  [dynamic]
├── emitter (PoC only) .................... 1.0 GB  [BACKGROUND]
├── CUDA shared context ................... 0.5 GB  [fixed]
└── Reserve ............................... 6.5-8.0 GB
    (file cache, peak loads, fragmentation)

TOTAL (typical NORMAL): ~8.0 GB / 16 GB (50%)
TOTAL (stop + counting CRITICAL): ~9.5 GB / 16 GB (59%)
TOTAL (incident + everything active): ~11.0 GB / 16 GB (69%)
Limit (TR-3): <12.0 GB / 16 GB (75%)  ← MARGIN ~1.0 GB
```

### 5.3 CPU Budget — Typical Configurations

```
8 cores total (cpu.max in cgroups v2: microseconds per period 100000)

Moving (doors=closed, no incident):
  recording    │ ALWAYS_ON │ 150000/100000 (1.5 cores) │ weight=500
  counting     │ LOW       │  50000/100000 (0.5 cores) │ weight=50
  payment      │ IDLE      │  10000/100000 (0.1 cores) │ weight=10
  pose         │ BACKGROUND│  30000/100000 (0.3 cores) │ weight=20
  incident     │ IDLE      │  10000/100000 (0.1 cores) │ weight=10
  export       │ BACKGROUND│  50000/100000 (0.5 cores) │ weight=10
  report       │ LOW       │  50000/100000 (0.5 cores) │ weight=30
  emitter      │ BACKGROUND│  50000/100000 (0.5 cores) │ weight=20
  system (DRM) │ fixed     │  50000/100000 (0.5 cores) │ weight=100
                                             TOTAL: 4.5/8.0 cores
                                             HEADROOM: 3.5 cores

Stop (doors=open):
  recording    │ ALWAYS_ON │ 150000/100000 (1.5) │ weight=500
  counting     │ CRITICAL  │ 300000/100000 (3.0) │ weight=400
  payment      │ HIGH      │ 100000/100000 (1.0) │ weight=200
  pose         │ MEDIUM    │ 100000/100000 (1.0) │ weight=100
  incident     │ IDLE      │  10000/100000 (0.1) │ weight=10
  export       │ FROZEN    │      0 (freeze)     │ —
  report       │ LOW       │  50000/100000 (0.5) │ weight=30
  emitter      │ BACKGROUND│  50000/100000 (0.5) │ weight=20
  system       │ fixed     │  50000/100000 (0.5) │ weight=100
                                         TOTAL: 8.1/8.0 → budget_check → emitter frozen
                                         Total after check: 7.6/8.0

Incident during stop:
  recording    │ ALWAYS_ON │ 150000/100000 (1.5) │ weight=500
  counting     │ CRITICAL  │ 300000/100000 (3.0) │ weight=400
  incident     │ CRITICAL  │ 500000/100000 (5.0) │ weight=400
  pose         │ HIGH      │ 150000/100000 (1.5) │ weight=200
  payment      │ HIGH      │ 100000/100000 (1.0) │ weight=200
  export       │ FROZEN    │      0              │ —
  emitter      │ FROZEN    │      0              │ —
  report       │ FROZEN    │      0              │ —
  system       │ fixed     │  50000/100000 (0.5) │ weight=100
                                         TOTAL: 12.5/8.0 → OVERBUDGET
  → budget_check: degrade pose LOW(0.5), payment LOW(0.3)
  Total: 1.5+3.0+5.0+0.5+0.3+0.5 = 10.8 → degrade counting HIGH(2.0)
  Total: 1.5+2.0+5.0+0.5+0.3+0.5 = 9.8 → degrade pose BACKGROUND(0.3)
  Total: 1.5+2.0+5.0+0.3+0.3+0.5 = 9.6 → degrade payment IDLE(0.1)
  Total: 1.5+2.0+5.0+0.3+0.1+0.5 = 9.4 → still over!
  → cpu.weight ensures fair sharing: incident gets most CPU time
```

Note: cpu.max sets the **ceiling**, cpu.weight determines **proportions** under contention.
When overbudget, the Linux kernel automatically distributes CPU by weight; cpu.max limits
the maximum for each process.

### 5.4 GPU Budget

```
1024 CUDA cores + 2 DLA + 1 NVENC + 4 NVDEC

Moving (typical):
  DLA 0 ......... counting: YOLOv8n-pose (2-3 ms/frame)
  DLA 1 ......... payment: MobileNetV3-Lite (≤30 ms/frame)
  CUDA 10% ...... counting: EfficientNet-B0 + StereoNet + RAFT-Small
  CUDA 5% ....... pose: background monitoring
  CUDA 85% ...... free
  NVENC ......... recording: up to 30 cameras H.265 (hardware, not CUDA)
  NVDEC ......... recording: up to 30 cameras decode (hardware)

Stop (doors=open):
  DLA 0 ......... counting: YOLOv8n-pose (CRITICAL — max throughput)
  DLA 1 ......... payment: MobileNetV3-Lite
  CUDA 30% ...... counting: additional models (CRITICAL)
  CUDA 15% ...... pose: cabin monitoring (MEDIUM)
  CUDA 55% ...... free
  NVENC/NVDEC ... recording: up to 30 cameras (unchanged)

Incident:
  DLA 0 ......... counting (if doors open) / free
  DLA 1 ......... free (payment frozen)
  CUDA 60% ...... incident: HRNet + biomechanics
  CUDA 20% ...... pose: enhanced monitoring (HIGH)
  CUDA 10% ...... counting (if doors open)
  CUDA 10% ...... free
  NVENC/NVDEC ... recording: up to 30 cameras (ALWAYS_ON)
```

### 5.5 ML Models — Summary

| Phase | Model             | Size       | Inference | Device     | RAM (TRT)   |
| ----- | ----------------- | ---------- | --------- | ---------- | ----------- |
| 1     | YOLOv8n-pose      | 3.2 MB     | 2-3 ms    | **DLA 0**  | ~50 MB      |
| 1     | EfficientNet-B0   | 6.2 MB     | 7-9 ms    | CUDA       | ~100 MB     |
| 1     | StereoNet         | 1.8 MB     | 10-12 ms  | CUDA       | ~80 MB      |
| 1     | RAFT-Small        | 2.1 MB     | 5-7 ms    | CUDA       | ~70 MB      |
| 2     | MobileNetV3-Lite  | ~5 MB      | ≤30 ms    | **DLA 1**  | ~150 MB     |
| 3     | HRNet (optimized) | ~20 MB     | <5 ms     | CUDA       | ~200 MB     |
|       | **Total .engine** | **~38 MB** |           |            | **~650 MB** |

---

---


---

## 6. cgroups v2 Hierarchy

### 6.1 Tree (per-process scopes)

```
/sys/fs/cgroup/
└── telemetry.slice/                    ← created by DRM at initialization
    ├── system.scope/                   ← DRM manager
    │   ├── cgroup.procs               → PID drm_manager
    │   ├── cpu.max                    → "50000 100000"  (0.5 CPU)
    │   ├── memory.max                 → "268435456"     (256 MB)
    │   └── memory.swap.max            → "0"
    │
    ├── recording.scope/               ← telemetry_daemon (ALWAYS_ON)
    │   ├── cgroup.procs               → PID telemetry_poc
    │   ├── cpu.max                    → "150000 100000"  (1.5 CPU)
    │   ├── cpu.weight                 → "500"
    │   └── memory.max                 → "2147483648"     (2 GB)
    │
    ├── counting.scope/                ← counting_service (dynamic)
    │   ├── cgroup.procs               → PID counting_service
    │   ├── cpu.max                    → CRITICAL: "300000 100000" / LOW: "50000 100000"
    │   ├── cpu.weight                 → CRITICAL: "400" / LOW: "50"
    │   └── memory.max                 → "2147483648"     (2 GB)
    │
    ├── payment.scope/                 ← payment_validator (dynamic)
    │   ├── cgroup.procs               → PID payment_validator
    │   ├── cpu.max                    → HIGH: "100000 100000" / IDLE: "10000 100000"
    │   ├── cpu.weight                 → HIGH: "200" / IDLE: "10"
    │   └── memory.max                 → "536870912"      (0.5 GB)
    │
    ├── incident.scope/                ← incident_analyzer (dynamic)
    │   ├── cgroup.procs               → PID incident_analyzer
    │   ├── cpu.max                    → CRITICAL: "500000 100000" / IDLE: "10000 100000"
    │   ├── cpu.weight                 → CRITICAL: "400" / IDLE: "10"
    │   └── memory.max                 → CRITICAL: "1610612736" / IDLE: "209715200"
    │
    ├── pose.scope/                    ← pose_behavior (dynamic)
    ├── export.scope/                  ← video_export subprocess (dynamic)
    │   ├── cgroup.freeze              → FROZEN: "1" / other: "0"
    │   └── ...
    ├── report.scope/                  ← report_generator (dynamic)
    ├── emitter.scope/                 ← emitter_video + emitter_telemetry (PoC)
    └── mqtt.scope/                    ← mqtt_export_service (fixed)
```

### 6.2 cgroup Files and Their Values

| File              | Description                | Format                                            |
| ----------------- | -------------------------- | ------------------------------------------------- |
| `cpu.max`         | Hard CPU ceiling           | `"QUOTA PERIOD"` us. `"200000 100000"` = 2 cores  |
| `cpu.weight`      | Proportion under contention| 1-10000 (default 100). Higher = more CPU          |
| `memory.max`      | Hard RAM limit             | Bytes. On exceed → OOM-kill                       |
| `memory.swap.max` | Swap limit                 | `"0"` = no swap allowed (Jetson: no swap)         |
| `cgroup.freeze`   | Process freeze             | `"1"` = SIGSTOP all, `"0"` = SIGCONT              |
| `cgroup.procs`    | List of PIDs in group      | Writing a PID moves the process into the group    |

### 6.3 When DRM Writes to cgroup

DRM does **NOT** write to cgroup every 500ms. Writing occurs **only on priority change**:

```c
void drm_apply_priority(drm_manager_t *mgr, int proc_idx)
{
    drm_process_t *p = &mgr->processes[proc_idx];

    if (p->current_priority == p->target_priority)
        return;  /* priority unchanged — do nothing */

    drm_resource_profile_t *prof = &p->profiles[p->target_priority];

    /* Apply cgroup limits */
    if (p->target_priority == PROC_PRIO_FROZEN) {
        drm_cgroup_freeze(p->cgroup_scope, true);
    } else {
        if (p->current_priority == PROC_PRIO_FROZEN)
            drm_cgroup_freeze(p->cgroup_scope, false);  /* unfreeze */
        drm_cgroup_write_cpu(p->cgroup_scope, prof->cpu_quota_us, prof->cpu_period_us);
        drm_cgroup_write_weight(p->cgroup_scope, prof->cpu_weight);
        drm_cgroup_write_memory(p->cgroup_scope, prof->memory_max);
    }

    /* Notify the process */
    if (p->pid > 0)
        kill(p->pid, SIGUSR1);

    /* Log and update */
    drm_log("process %s: %s → %s", p->name,
            prio_name(p->current_priority), prio_name(p->target_priority));
    p->current_priority = p->target_priority;

    /* Publish to MQTT */
    drm_mqtt_publish_process_priority(mgr, proc_idx);
}
```

---

## 7. Observable and Controllable Parameters

### 7.1 Per-process: What DRM Observes

**telemetry_daemon (recording):**

| Parameter                  | Source                                        | Frequency |
| -------------------------- | --------------------------------------------- | --------- |
| CPU usage                  | cgroup `cpu.stat`                             | 500ms     |
| RSS                        | cgroup `memory.current`                       | 500ms     |
| Active cameras (mask)      | IPC: `CMD_GET_STATUS` → `camera_active_mask`  | 2s        |
| Frames dropped / written   | IPC: `CMD_GET_DATA_COUNTERS`                  | 5s        |
| Write speeds (KB/s)        | IPC: `CMD_GET_DATA_COUNTERS`                  | 5s        |
| Health (CPU/RAM/disk/temp) | IPC: `CMD_GET_HEALTH`                         | 5s        |
| Free space                 | IPC: `CMD_GET_STATUS` → `free_space_mb`       | 10s       |
| Bus context                | IPC: `CMD_GET_LIVE_TELEMETRY` → GPS, IMU, CAN | 1s        |

**counting_service / payment_validator / incident_analyzer / pose_behavior:**

| Parameter       | Source                       | Frequency |
| --------------- | ---------------------------- | --------- |
| CPU usage       | cgroup `cpu.stat`            | 500ms     |
| RSS             | cgroup `memory.current`      | 500ms     |
| GPU utilization | NVML / heartbeat self-report | 2s        |
| Inference FPS   | heartbeat self-report        | 2s        |
| PID alive       | `/proc/<pid>/stat`           | 1s        |

**mqtt_export_service:**

| Parameter    | Source                  | Frequency |
| ------------ | ----------------------- | --------- |
| CPU usage    | `/proc/<pid>/stat`      | 1s        |
| RSS          | `/proc/<pid>/status`    | 1s        |
| Publish rate | MQTT: message counter   | 5s        |
| PID alive    | `/proc/<pid>/stat`      | 1s        |

**video_export:**

| Parameter          | Source                  | Frequency |
| ------------------ | ----------------------- | --------- |
| CPU usage          | cgroup `cpu.stat`       | 500ms     |
| RSS                | cgroup `memory.current` | 500ms     |
| Export in progress | MQTT: `export/status`   | event     |
| Speed (x RT)       | MQTT: `export/progress` | 1s        |
| PID alive          | `/proc/<pid>/stat`      | 1s        |

**test_telemetry_daemon_client (daemon monitor, SDL2 GUI):**

| Parameter | Source               | Frequency |
| --------- | -------------------- | --------- |
| CPU usage | `/proc/<pid>/stat`   | 1s        |
| RSS       | `/proc/<pid>/status` | 1s        |
| PID alive | `/proc/<pid>/stat`   | 1s        |

Note: test_telemetry_daemon_client is placed in a cgroup container (like the daemon and MQTT).
Consumes ~2-3% CPU (SDL2 render 30fps + IPC polling 1-5Hz). ALWAYS_ON — monitoring
must not be stopped. In production replaced by headless dashboard.

### 7.2 Per-process: What DRM Controls

**telemetry_daemon (recording):**

| Parameter            | Mechanism                            | Effect                      |
| -------------------- | ------------------------------------ | --------------------------- |
| cpu.max / cpu.weight | cgroup                               | CPU ceiling/weight          |
| memory.max           | cgroup                               | RAM ceiling                 |
| Camera policy        | **NEW IPC: CMD_SET_CAMERA_POLICY**   | FPS/number of active cams   |
| Fsync mode           | IPC: CMD_SET_SYNC_CONFIG             | I/O load                    |
| SIGUSR1              | kill(pid, SIGUSR1)                   | Policy change notification  |

**counting / payment / incident / pose:**

| Parameter            | Mechanism                | Effect           |
| -------------------- | ------------------------ | ---------------- |
| cpu.max / cpu.weight | cgroup                   | CPU ceiling/weight |
| memory.max           | cgroup                   | RAM ceiling      |
| cgroup.freeze        | cgroup                   | Complete halt    |
| CUDA MPS %           | env at startup / restart | GPU share        |
| SIGUSR1              | kill(pid, SIGUSR1)       | Notification     |

**export (video_export subprocess) — background task:**

Export is **never frozen** — it is a background task using the remaining
CPU budget after other processes. DRM **dynamically** adjusts all export
parameters on each context change: cores, threads, workers, quality, memory.
Export speeds up/slows down but never stops.

| Parameter              | Mechanism                 | Effect                             |
| ---------------------- | ------------------------- | ---------------------------------- |
| cpu.max / cpu.weight   | cgroup (runtime)          | CPU ceiling (residual budget)      |
| memory.max             | cgroup (runtime)          | RAM ceiling                        |
| decode_workers         | policy file + SIGUSR1     | Decode parallelism (1-4)           |
| encode_threads         | policy file + SIGUSR1     | Encode parallelism (1-4)           |
| crf                    | policy file + SIGUSR1     | Quality: 36(normal)..42(economy)   |
| SIGUSR1                | kill(pid, SIGUSR1)        | Re-read policy, apply              |

Base CRF = 36 (good quality). DRM range: 36..42. When resources are scarce
DRM gradually raises CRF (less CPU for encoding) and reduces
workers/threads. Below 36 is not used — no point spending CPU.

Mechanism: DRM writes `/tmp/drm_export_policy.json` and sends SIGUSR1.
video_export re-reads the policy and applies new parameters to the next chunk.

**emitter_video_gui (PoC only) — not containerized:**

The emitter is NOT placed in a cgroup. Control is exclusively through camera policy:
DRM sends CMD_SET_CAMERA_POLICY to the daemon, daemon sends SIGUSR1 to the emitter.

| Parameter  | Mechanism               | Effect                           |
| ---------- | ----------------------- | -------------------------------- |
| FPS        | Camera policy → SIGUSR1 | 15→10→5 fps, load reduction      |
| Resolution | Camera policy → SIGUSR1 | 1080p→720p→480p                  |
| Bitrate    | Camera policy → SIGUSR1 | 6000→3000→1500→500 Kbps          |
| Active/OFF | Camera policy → SIGUSR1 | Stop/start individual cameras    |

**mqtt_export_service — ALWAYS_ON:**

The MQTT service is **never frozen or limited via cgroups**.
It is the system's eyes: the dashboard needs a continuous data stream.
Resource consumption is minimal (~1-2% CPU).

| Parameter          | Mechanism     | Effect                        |
| ------------------ | ------------- | ----------------------------- |
| Publish frequency  | Configuration | 1Hz → 0.5Hz under overload    |

**test_telemetry_daemon_client — ALWAYS_ON (container):**

The daemon monitor is placed in a cgroup container, like the daemon and MQTT export.
Monitoring **is not stopped** — it is an observation tool.
Consumption ~2-3% CPU (SDL2 render 30fps + IPC polling 1-5Hz).

| Parameter            | Mechanism          | Effect                    |
| -------------------- | ------------------ | ------------------------- |
| cpu.max / cpu.weight | cgroup             | CPU ceiling/weight        |
| memory.max           | cgroup             | RAM ceiling               |

### 7.3 Two-level Export Control

Exporting 30 minutes of video takes 6-7 minutes. During this time the context changes multiple times.

**Level 1: at launch** (one-time)
- mqtt_export_service reads DRM policy → sets `--threads`, `--crf`, env
- Determines initial process load

**Level 2: during execution** (continuous)
- cgroup cpu.max/freeze — Linux kernel applies instantly, no code in export
- DRM changes cpu.max on each export priority change
- SIGUSR1 — notification for logging ("export paused: doors open")

---

## 8. Camera Management

### 8.1 Camera Types by Priority

```c
typedef enum {
    CAM_TYPE_INTERIOR,    /* Cabin: cam 9,10,11 (Passenger Area) */
    CAM_TYPE_DOORS,       /* Doors: cam 12,13,14,15 (Front/Rear, Validator, Stairs) */
    CAM_TYPE_DRIVER,      /* Driver cab: cam 7,8 */
    CAM_TYPE_EXTERIOR,    /* External: cam 1-6, 18-20 */
    CAM_TYPE_AUXILIARY,   /* Auxiliary: cam 16 (Overhead), 17 (Wheelchair) */
} cam_type_t;
```

### 8.2 Camera Policy by Context

| Context           | Doors                 | Interior              | Driver                | Exterior              | Auxiliary          |
| ----------------- | --------------------- | --------------------- | --------------------- | --------------------- | ------------------ |
| Moving            | 720p 15fps 3Mbps      | 720p 15fps 3Mbps      | 720p 15fps 3Mbps      | 720p 15fps 3Mbps      | 720p 15fps 3Mbps   |
| Stop (doors open) | **1080p 15fps 6Mbps** | 720p 15fps 3Mbps      | 720p 15fps 3Mbps      | 720p 10fps 1.5Mbps    | 720p 10fps 1.5Mbps |
| Incident          | **1080p 15fps 6Mbps** | 720p 10fps 1.5Mbps    | 720p 10fps 1.5Mbps    | **STOP**              | **STOP**           |
| CPU overload      | 720p 10fps 1.5Mbps    | 480p 5fps 500Kbps     | 480p 5fps 500Kbps     | **480p 5fps 500Kbps** | **STOP**           |
| Temp overload     | **480p 5fps 500Kbps** | **480p 5fps 500Kbps** | **480p 5fps 500Kbps** | **STOP**              | **STOP**           |

### 8.3 Mechanism

DRM does not manage cameras directly. The chain:

1. DRM computes camera policy based on current context
2. DRM sends policy to daemon: IPC `CMD_SET_CAMERA_POLICY` (low latency)
3. DRM publishes policy to MQTT: `telemetry/<id>/drm/camera_policy` (for dashboard)
4. Daemon applies policy: changes fps, resolution, bitrate, stops/starts cameras

Detailed description of managed parameters, profiles and application mechanism — see **§21**.

```c
/* Camera policy — published by DRM, applied by daemon */
typedef struct {
    uint32_t camera_mask_active;                    /* bitmask of active cameras */
    drm_camera_stream_config_t cam[MAX_CAMERAS];    /* per-camera: fps, resolution, bitrate, gop, codec */
    uint64_t timestamp_ms;                          /* update timestamp */
} drm_camera_policy_t;

/* Per-camera config (see §21.3) */
typedef struct {
    uint8_t  active;             /* 0=stop, 1=running */
    uint8_t  fps;                /* 1-30, 0=don't change */
    uint16_t width;              /* 0=don't change */
    uint16_t height;             /* 0=don't change */
    uint32_t bitrate_kbps;       /* 0=auto, >0=target bitrate */
    uint8_t  gop_size;           /* 0=don't change, >0=GOP in frames */
    uint8_t  codec;              /* 0=don't change, 1=h264, 2=h265 */
} drm_camera_stream_config_t;
```

---

## 9. IPC Protocol (drm_protocol.h)

### 9.1 Transport

- **Socket:** Unix domain socket, SOCK_STREAM
- **Path:** `/tmp/drm.sock` (configurable via DRM_SOCKET env)
- **Model:** request-response (client → DRM → response)
- **Notifications:** DRM → process via SIGUSR1 (event-driven, zero overhead)
- **Timeout:** 1 second for response

### 9.2 Message Format

```c
#define DRM_MAGIC   0x44524D00  /* "DRM\0" */
#define DRM_VERSION 2

/* Request header (16 bytes) */
typedef struct {
    uint32_t magic;       /* DRM_MAGIC */
    uint8_t  version;     /* DRM_VERSION */
    uint8_t  command;     /* drm_command_t */
    uint16_t flags;       /* reserved */
    uint32_t payload_size;/* data size after header */
    uint32_t seq;         /* sequence number */
} drm_request_header_t;

/* Response header (16 bytes) */
typedef struct {
    uint32_t magic;       /* DRM_MAGIC */
    uint8_t  version;     /* DRM_VERSION */
    uint8_t  status;      /* drm_status_t: 0=OK, >0=error */
    uint16_t flags;       /* reserved */
    uint32_t payload_size;/* data size after header */
    uint32_t seq;         /* echo request seq */
} drm_response_header_t;
```

### 9.3 Commands

```c
typedef enum {
    /* ── Information queries ──────────────────────── */
    DRM_CMD_GET_STATE       = 0x01,  /* → drm_state_info_t */
    DRM_CMD_GET_METRICS     = 0x02,  /* → drm_metrics_t */
    DRM_CMD_GET_PROCESSES   = 0x03,  /* → drm_processes_info_t (all processes + priorities) */
    DRM_CMD_GET_CONTEXT     = 0x04,  /* → bus_context_t */

    /* ── Incident management ─────────────────────── */
    DRM_CMD_TRIGGER_INCIDENT = 0x10, /* payload: drm_incident_trigger_t */
    DRM_CMD_RESOLVE_INCIDENT = 0x11, /* no payload */

    /* ── Bus context ─────────────────────────────── */
    DRM_CMD_UPDATE_CONTEXT   = 0x15, /* payload: bus_context_update_t */

    /* ── Process registration ────────────────────── */
    DRM_CMD_REGISTER         = 0x20, /* payload: drm_register_t → drm_register_resp_t */
    DRM_CMD_UNREGISTER       = 0x21, /* payload: drm_unregister_t */
    DRM_CMD_HEARTBEAT        = 0x22, /* payload: drm_heartbeat_t */

    /* ── Configuration / debug ───────────────────── */
    DRM_CMD_SET_PRIORITY     = 0x30, /* payload: drm_set_priority_t (manual override) */
    DRM_CMD_RELOAD_CONFIG    = 0x31, /* no payload */
    DRM_CMD_FORCE_CONTEXT    = 0x32, /* payload: bus_context_t (debug/PoC simulation) */
} drm_command_t;
```

### 9.4 Data Structures

```c
/* ── DRM_CMD_GET_STATE response ──────────────────── */
typedef struct {
    uint32_t uptime_sec;
    uint16_t registered_procs;
    uint16_t active_procs;       /* with priority > IDLE */
    uint32_t priority_changes;   /* total priority changes */
    uint32_t incident_count;
    uint64_t last_incident_ts;
    bus_context_t context;       /* current bus context */
} drm_state_info_t;

/* ── DRM_CMD_GET_METRICS response ────────────────── */
typedef struct {
    float    cpu_usage_pct;
    float    cpu_per_core[8];
    uint64_t mem_total_bytes;
    uint64_t mem_used_bytes;
    uint64_t mem_available_bytes;
    float    gpu_usage_pct;
    uint64_t gpu_mem_used_bytes;
    float    cpu_temp_c;
    float    gpu_temp_c;
    float    board_temp_c;
} drm_metrics_t;

/* ── DRM_CMD_GET_PROCESSES response ──────────────── */
typedef struct {
    char     name[64];
    pid_t    pid;
    uint8_t  current_priority;   /* proc_priority_t */
    uint8_t  target_priority;
    float    cpu_usage_pct;
    uint64_t mem_current_bytes;
    float    gpu_usage_pct;
    uint64_t last_heartbeat_ms;
    uint32_t cpu_quota_us;       /* current cpu.max quota */
    uint16_t cpu_weight;         /* current cpu.weight */
} drm_process_info_t;

typedef struct {
    uint16_t count;
    drm_process_info_t processes[DRM_MAX_PROCESSES];
} drm_processes_info_t;

/* ── DRM_CMD_TRIGGER_INCIDENT ────────────────────── */
typedef struct {
    uint8_t  severity;        /* 1-4 */
    uint8_t  source;          /* 0=manual, 1=auto_imu, 2=auto_ml, 3=external */
    uint16_t reserved;
    char     description[128];
} drm_incident_trigger_t;

/* ── DRM_CMD_REGISTER ────────────────────────────── */
typedef struct {
    pid_t    pid;
    char     name[64];        /* "counting", "export", ... */
    uint8_t  initial_priority;/* initial priority */
    uint8_t  flags;           /* bit0: always_on, bit1: has_camera_policy */
} drm_register_t;

typedef struct {
    uint8_t  status;          /* drm_status_t */
    uint8_t  assigned_priority;
    char     cgroup_scope[128]; /* assigned scope */
} drm_register_resp_t;

/* ── DRM_CMD_HEARTBEAT ───────────────────────────── */
typedef struct {
    pid_t    pid;
    uint64_t timestamp_ms;
    float    cpu_usage_pct;   /* self-reported */
    uint64_t rss_bytes;       /* self-reported */
    float    gpu_usage_pct;   /* self-reported (ML processes) */
    float    inference_fps;   /* self-reported (ML processes, 0 if N/A) */
} drm_heartbeat_t;

/* ── DRM_CMD_SET_PRIORITY (manual/debug) ─────────── */
typedef struct {
    char     process_name[64];
    uint8_t  priority;        /* proc_priority_t */
    uint16_t duration_sec;    /* 0 = permanent, >0 = temporary override */
} drm_set_priority_t;

/* ── DRM_CMD_FORCE_CONTEXT (debug/PoC) ───────────── */
/* payload = bus_context_t — allows dashboard to simulate events */
```

---

---


---

## 10. Monitoring (drm_monitor)

### 10.1 Metric Sources

| Metric                      | Source                                        | Frequency |
| --------------------------- | --------------------------------------------- | --------- |
| CPU usage (total)           | `/proc/stat`                                  | 500 ms    |
| CPU per core                | `/proc/stat` (per-cpu lines)                  | 500 ms    |
| Memory total/used/available | `/proc/meminfo`                               | 500 ms    |
| GPU usage                   | `/sys/devices/gpu.0/load` (Jetson)            | 500 ms    |
| GPU memory                  | `/sys/kernel/debug/nvmap/iovmm/maps` (Jetson) | 1000 ms   |
| CPU temperature             | `/sys/class/thermal/thermal_zone*/temp`       | 1000 ms   |
| GPU temperature             | `/sys/class/thermal/thermal_zone*/temp`       | 1000 ms   |
| Per-process CPU             | `/sys/fs/cgroup/.../cpu.stat`                 | 500 ms    |
| Per-process memory          | `/sys/fs/cgroup/.../memory.current`           | 500 ms    |
| Process alive               | `/proc/<pid>/stat`                            | 1000 ms   |
| Bus context (IMU, GPS, CAN) | Daemon IPC: CMD_GET_LIVE_TELEMETRY            | 1000 ms   |

### 10.2 Automatic Degradation Thresholds

```c
typedef struct {
    /* Overload threshold (3 consecutive readings) */
    float    overload_cpu_pct;       /* default: 80.0 */
    uint64_t overload_mem_bytes;     /* default: 10 GB */
    float    overload_temp_c;        /* default: 85.0 */

    /* Recovery threshold (3 consecutive readings) */
    float    recovery_cpu_pct;       /* default: 60.0 */
    uint64_t recovery_mem_bytes;     /* default: 8 GB */
    float    recovery_temp_c;        /* default: 80.0 */

    /* Debounce */
    uint8_t  debounce_count;         /* default: 3 (x 500ms = 1.5s) */

    /* IMU threshold for auto-incident */
    float    accel_incident_g;       /* default: 3.0 */
    float    accel_collision_g;      /* default: 5.0 (severity=4) */
} drm_thresholds_t;
```

When thresholds are exceeded DRM triggers **degradation** — lowers priority
of the lowest processes to FROZEN/IDLE, starting with export → emitter → report.

### 10.3 Main Loop

```c
while (running) {
    int n = epoll_wait(epfd, events, MAX_EVENTS, 100 /* ms */);
    for (int i = 0; i < n; i++)
        handle_ipc_event(events[i]);

    uint64_t now = monotonic_ms();

    /* Monitor: collect metrics */
    if (now - last_monitor >= 500) {
        drm_monitor_collect(&mgr->metrics);
        drm_monitor_collect_context(&mgr->context);  /* IMU, GPS, CAN from daemon */

        /* Check overload/recovery */
        drm_check_overload(mgr);

        last_monitor = now;
    }

    /* Rules engine: recalculate priorities by context */
    if (mgr->context_changed) {
        drm_rules_evaluate(mgr, &mgr->context);

        /* Apply changed priorities */
        for (int i = 0; i < mgr->proc_count; i++)
            drm_apply_priority(mgr, i);

        mgr->context_changed = false;
    }

    /* MQTT publish */
    if (now - last_mqtt >= 2000)
        drm_mqtt_publish_all(mgr);

    /* Watchdog */
    if (now - last_watchdog >= 1000)
        drm_watchdog_check(mgr);
}
```

---

## 11. MQTT Integration

### 11.1 Topics

| Topic                                 | Direction       | Frequency  | Data                                 |
| ------------------------------------- | --------------- | ---------- | ------------------------------------ |
| `telemetry/<id>/drm/state`            | DRM → dashboard | 2s + event | JSON: context, uptime, incidents     |
| `telemetry/<id>/drm/metrics`          | DRM → dashboard | 2s         | JSON: CPU%, RAM, GPU%, temp          |
| `telemetry/<id>/drm/processes`        | DRM → dashboard | 2s         | JSON: process array + priorities     |
| `telemetry/<id>/drm/camera_policy`    | DRM → daemon    | event      | JSON: masks + fps + resolutions      |
| `telemetry/<id>/drm/trigger_incident` | dashboard → DRM | button     | JSON: severity, description          |
| `telemetry/<id>/drm/resolve_incident` | dashboard → DRM | button     | JSON: {}                             |
| `telemetry/<id>/drm/simulate_context` | dashboard → DRM | button     | JSON: bus_context_t (PoC)            |
| `telemetry/<id>/drm/log`              | DRM → dashboard | event      | JSON: priority changes, errors       |

### 11.2 JSON Formats

**drm/state:**
```json
{
    "uptime_sec": 3600,
    "registered_procs": 6,
    "active_procs": 4,
    "priority_changes": 142,
    "incident_count": 2,
    "context": {
        "doors_open": true,
        "motion_state": "stopped",
        "speed_kmh": 0,
        "accel_g": 0.12,
        "incident_active": false,
        "at_stop": true
    }
}
```

**drm/processes:**
```json
{
    "processes": [
        {
            "name": "recording",
            "pid": 1234,
            "priority": "ALWAYS_ON",
            "cpu_pct": 18.5,
            "mem_mb": 1890,
            "gpu_pct": 0,
            "cpu_quota": "150000/100000",
            "cpu_weight": 500
        },
        {
            "name": "counting",
            "pid": 1235,
            "priority": "CRITICAL",
            "cpu_pct": 42.3,
            "mem_mb": 1650,
            "gpu_pct": 35.0,
            "cpu_quota": "300000/100000",
            "cpu_weight": 400
        },
        {
            "name": "export",
            "pid": 1240,
            "priority": "FROZEN",
            "cpu_pct": 0,
            "mem_mb": 45,
            "gpu_pct": 0,
            "cpu_quota": "frozen",
            "cpu_weight": 0
        }
    ]
}
```

**drm/simulate_context (PoC — dashboard buttons):**
```json
{
    "doors_open": true,
    "at_stop": true,
    "incident_active": false,
    "accel_g": 0.1
}
```

---

## 12. Configuration (system.yaml)

```yaml
# =============================================================================
# DRM — Dynamic Resource Manager v2.0
# =============================================================================
drm:
  enabled: true
  socket_path: "/tmp/drm.sock"
  monitor_interval_ms: 500
  mqtt_report_interval_ms: 2000
  cgroup_root: "/sys/fs/cgroup/telemetry.slice"

  # Automatic degradation thresholds
  thresholds:
    overload_cpu_pct: 80.0
    overload_mem_gb: 10.0
    overload_temp_c: 85.0
    recovery_cpu_pct: 60.0
    recovery_mem_gb: 8.0
    recovery_temp_c: 80.0
    debounce_count: 3
    accel_incident_g: 3.0
    accel_collision_g: 5.0

  # Per-process definitions
  processes:
    - name: recording
      scope: recording.scope
      always_on: true
      profiles:
        always_on: { cpu: "150000/100000", weight: 500, memory_mb: 2048 }

    - name: counting
      scope: counting.scope
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 100 }
        idle:       { cpu: "10000/100000",   weight: 10,  memory_mb: 100 }
        low:        { cpu: "50000/100000",   weight: 50,  memory_mb: 1024, cuda_mps: 10, dla: 0 }
        medium:     { cpu: "150000/100000",  weight: 150, memory_mb: 1536, cuda_mps: 15, dla: 0 }
        high:       { cpu: "200000/100000",  weight: 200, memory_mb: 2048, cuda_mps: 20, dla: 0 }
        critical:   { cpu: "300000/100000",  weight: 400, memory_mb: 2048, cuda_mps: 30, dla: 0 }

    - name: payment
      scope: payment.scope
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 50 }
        idle:       { cpu: "10000/100000",   weight: 10,  memory_mb: 100 }
        low:        { cpu: "30000/100000",   weight: 30,  memory_mb: 300 }
        medium:     { cpu: "50000/100000",   weight: 100, memory_mb: 500, dla: 1 }
        high:       { cpu: "100000/100000",  weight: 200, memory_mb: 500, dla: 1 }
        critical:   { cpu: "150000/100000",  weight: 300, memory_mb: 700, cuda_mps: 10, dla: 1 }

    - name: incident
      scope: incident.scope
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 50 }
        idle:       { cpu: "10000/100000",   weight: 10,  memory_mb: 200 }
        medium:     { cpu: "150000/100000",  weight: 150, memory_mb: 800,  cuda_mps: 20 }
        high:       { cpu: "300000/100000",  weight: 300, memory_mb: 1200, cuda_mps: 40 }
        critical:   { cpu: "500000/100000",  weight: 400, memory_mb: 1500, cuda_mps: 60 }

    - name: pose
      scope: pose.scope
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 50 }
        idle:       { cpu: "10000/100000",   weight: 10,  memory_mb: 100 }
        background: { cpu: "30000/100000",   weight: 20,  memory_mb: 300, cuda_mps: 5 }
        low:        { cpu: "50000/100000",   weight: 50,  memory_mb: 400, cuda_mps: 10 }
        medium:     { cpu: "100000/100000",  weight: 100, memory_mb: 500, cuda_mps: 15 }
        high:       { cpu: "150000/100000",  weight: 200, memory_mb: 600, cuda_mps: 20 }

    - name: export
      scope: export.scope
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 0 }
        background: { cpu: "50000/100000",   weight: 10,  memory_mb: 500,  threads: 2, crf: 40 }
        low:        { cpu: "100000/100000",  weight: 20,  memory_mb: 700,  threads: 3, crf: 36 }
        medium:     { cpu: "200000/100000",  weight: 50,  memory_mb: 1000, threads: 4, crf: 28 }
        high:       { cpu: "300000/100000",  weight: 100, memory_mb: 1200, threads: 6, crf: 23 }

    - name: report
      scope: report.scope
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 50 }
        idle:       { cpu: "0/100000",       weight: 1,   memory_mb: 50 }
        background: { cpu: "20000/100000",   weight: 15,  memory_mb: 200 }
        low:        { cpu: "50000/100000",   weight: 30,  memory_mb: 300 }
        medium:     { cpu: "100000/100000",  weight: 80,  memory_mb: 500 }

    - name: emitter
      scope: emitter.scope
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 50 }
        idle:       { cpu: "10000/100000",   weight: 5,   memory_mb: 100 }
        background: { cpu: "50000/100000",   weight: 20,  memory_mb: 1000 }
        low:        { cpu: "100000/100000",  weight: 30,  memory_mb: 1200 }

  # Camera policy by type
  camera_types:
    - { ids: [9,10,11],       type: "interior" }
    - { ids: [12,13,14,15],   type: "doors" }
    - { ids: [7,8],           type: "driver" }
    - { ids: [1,2,3,4,5,6,18,19,20], type: "exterior" }
    - { ids: [16,17],         type: "auxiliary" }

  # Rules (rules engine) — context → priorities
  rules:
    - when: { doors_open: true }
      set:  { counting: critical, payment: high, pose: medium, export: frozen }

    - when: { doors_open: false, at_stop: true }
      set:  { counting: low, payment: idle, report: medium, export: background }

    - when: { incident_active: true }
      set:  { incident: critical, pose: high, export: frozen }

    - when: { accel_g: ">3.0" }
      set:  { incident: high, pose: high }

    - when: { accel_g: ">5.0" }
      set:  { incident: critical }
      action: auto_trigger_incident

    # Default (moving without events)
    - when: { default: true }
      set:  { counting: low, payment: idle, pose: background, incident: idle,
              export: background, report: low, emitter: background }
```

---

## 13. Implementation Files

### 13.1 Directory Structure

```
src/c/drm/
├── drm_protocol.h            ← IPC protocol: headers, commands, structures
├── drm_types.h               ← Types: proc_priority_t, drm_process_t, bus_context_t
├── drm_manager.c             ← Main: initialization, main loop, cleanup
├── drm_manager.h             ← Manager API
├── drm_rules.c               ← Rules engine: context → priorities
├── drm_rules.h               ← Rules engine API
├── drm_monitor.c             ← Metric collection: /proc, /sys, cgroup stats
├── drm_monitor.h             ← Monitoring API
├── drm_cgroup.c              ← cgroups v2: create/delete per-process scopes
├── drm_cgroup.h              ← cgroups management API
├── drm_ipc_server.c          ← Unix socket server (epoll)
├── drm_ipc_server.h          ← IPC server API
├── drm_client.h              ← Client library (header-only)
├── drm_camera_policy.c       ← Camera policy by context
├── drm_camera_policy.h       ← Camera policy API
├── drm_mqtt.c                ← MQTT publishing
├── drm_mqtt.h                ← MQTT API
├── drm_config.c              ← Parsing drm: from system.yaml
├── drm_config.h              ← Configuration API
└── CMakeLists.txt            ← Build
```

### 13.2 Key Differences from v1.0

| Module v1.0           | Module v2.0              | Changes                                    |
| --------------------- | ------------------------ | ------------------------------------------ |
| drm_manager (FSM)     | drm_manager + drm_rules  | FSM replaced by rules engine               |
| drm_types (4 states)  | drm_types (8 priorities) | Per-process priorities instead of global state |
| drm_cgroup (5 levels) | drm_cgroup (N scopes)    | Per-process scopes instead of level slices |
| —                     | drm_rules.c              | **NEW:** context → priorities              |
| drm_camera_policy     | drm_camera_policy        | Logic by context, not by global state      |

---

## 14. Process Integration

### 14.1 Common Pattern (all processes)

```c
/* At startup: register with initial priority */
drm_client_register("/tmp/drm.sock", getpid(), "counting", PROC_PRIO_LOW, 0);

/* Every 2-5 seconds: heartbeat with real metrics from /proc/self */
float cpu_pct = read_self_cpu_pct();      /* /proc/self/stat → utime+stime delta */
uint64_t rss  = read_self_rss_bytes();    /* /proc/self/status → VmRSS kB */
drm_client_heartbeat("/tmp/drm.sock", getpid(), cpu_pct, rss);

/* Periodically (5s): poll DRM state for bus context + own priority */
drm_state_info_t state;
drm_client_get_state("/tmp/drm.sock", &state);  /* bus context */
drm_process_info_t pinfo;
drm_client_get_process_info("/tmp/drm.sock", "counting", &pinfo);  /* priority, quota */

/* SIGUSR1 handler: "DRM changed my priority" */
void sigusr1_handler(int sig) {
    drm_priority_changed = 1;  /* atomic flag, handled in main loop */
}
signal(SIGUSR1, sigusr1_handler);
```

**Implemented in passenger_counter (PoC):** full integration per this pattern —
real CPU%/RSS from /proc/self, SIGUSR1 handler, periodic DRM state polling,
display of real DRM parameters (priority, quota, weight) on SDL overlay.

### 14.2 mqtt_export_service

1. Register as "export" with initial_priority=BACKGROUND
2. On export request: check current priority
   - FROZEN → defer, publish status="queued_drm"
   - BACKGROUND+ → execute with `--threads`/`--crf` from current profile
3. On video_export spawn: add PID to export.scope cgroup
4. SIGUSR1 → log "priority changed to X"

### 14.3 telemetry_daemon

1. Register as "recording" with always_on=true
2. Subscribe to camera_policy (MQTT or IPC CMD_SET_CAMERA_POLICY)
3. On policy change: reconfigure cameras (fps, stop/start)

### 14.4 Emitters (PoC)

1. Register as "emitter"
2. SIGUSR1 → read policy file, stop/start cameras

---

## 15. Dashboard (web panel)

### 15.1 DRM Panel v2.0

```
┌────────────────────────────────────────────────────────────────────┐
│                    DRM Resource Manager v2.0                       │
│                                                                    │
│  Context: Stop | Doors: OPEN | Speed: 0 km/h                      │
│  Incidents: 2  |  Priority changes: 142  |  Uptime: 12h 34m       │
│                                                                    │
│  ┌──── Processes ───────────────────────────────────────────────┐  │
│  │                                                              │  │
│  │  recording    │ ALWAYS_ON │ ████░░░░ 19% CPU │ 1890 MB RAM  │  │
│  │  counting     │ CRITICAL  │ █████████ 42% CPU│ 1650 MB RAM  │  │
│  │  payment      │ HIGH      │ ███░░░░░ 12% CPU │  450 MB RAM  │  │
│  │  pose         │ MEDIUM    │ ██░░░░░░  8% CPU │  320 MB RAM  │  │
│  │  incident     │ IDLE      │ ░░░░░░░░  0% CPU │   85 MB RAM  │  │
│  │  export       │ FROZEN    │ ░░░░░░░░  0% CPU │   45 MB RAM  │  │
│  │  report       │ LOW       │ █░░░░░░░  3% CPU │  120 MB RAM  │  │
│  │  emitter      │ BACKGROUND│ █░░░░░░░  5% CPU │  780 MB RAM  │  │
│  │                                                              │  │
│  │  Total CPU: 89% (7.1/8.0 cores)  RAM: 5.3/12.0 GB           │  │
│  └──────────────────────────────────────────────────────────────┘  │
│                                                                    │
│  ┌──── Simulation (PoC) ────────────────────────────────────────┐  │
│  │  [Doors: OPEN/CLOSE]  [INCIDENT]  [Braking 3g]              │  │
│  │  [Resolve]  [Stop: on/off]                                   │  │
│  └──────────────────────────────────────────────────────────────┘  │
│                                                                    │
│  ┌──── Log ─────────────────────────────────────────────────────┐  │
│  │ 12:34:00  context: doors_open=true → counting=CRITICAL       │  │
│  │ 12:34:00  context: doors_open=true → payment=HIGH            │  │
│  │ 12:34:00  context: doors_open=true → export=FROZEN           │  │
│  │ 12:34:05  incident triggered (severity=3, source=ml)         │  │
│  │ 12:34:05  incident=CRITICAL, pose=HIGH                       │  │
│  │ 12:34:05  budget_check: emitter BACKGROUND→FROZEN            │  │
│  │ 12:34:55  incident resolved                                  │  │
│  │ 12:34:55  incident=IDLE, pose=MEDIUM                         │  │
│  └──────────────────────────────────────────────────────────────┘  │
└────────────────────────────────────────────────────────────────────┘
```

### 15.2 Simulation Buttons (PoC)

Dashboard publishes to MQTT `drm/simulate_context` → DRM applies as bus_context:
- **Doors: OPEN** → `{"doors_open": true, "at_stop": true}`
- **Doors: CLOSE** → `{"doors_open": false}`
- **INCIDENT** → DRM_CMD_TRIGGER_INCIDENT via MQTT proxy
- **Braking 3g** → `{"accel_g": 3.5}`
- **Resolve** → DRM_CMD_RESOLVE_INCIDENT

---

## 16. Build

```cmake
# src/c/drm/CMakeLists.txt
cmake_minimum_required(VERSION 3.16)
project(drm_manager C)

set(CMAKE_C_STANDARD 11)

add_executable(drm_manager
    drm_manager.c
    drm_rules.c
    drm_monitor.c
    drm_cgroup.c
    drm_ipc_server.c
    drm_camera_policy.c
    drm_mqtt.c
    drm_config.c
)

target_include_directories(drm_manager PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_ROOT}/src/c/include
    ${PROJECT_ROOT}/vendor/cJSON
    ${PROJECT_ROOT}/vendor/libyaml
)

target_link_libraries(drm_manager PRIVATE
    ${CJSON_A}
    ${LIBYAML_A}
    mosquitto
    pthread
    rt
)

add_library(drm_client STATIC drm_client_lib.c)
target_include_directories(drm_client PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
```

---

---


---

## 17. Implementation Phases

### Phase 1: Protocol + cgroups (foundation) — COMPLETED

1. `drm_protocol.h` — all structures (v2.0: per-process)
2. `drm_types.h` — proc_priority_t, drm_process_t, bus_context_t
3. `drm_cgroup.c/h` — create/delete per-process scopes
4. `drm_ipc_server.c/h` — Unix socket (/tmp/drm.sock)
5. `drm_client.h` — header-only IPC client
6. `drm_manager.c/h` — main loop, apply_priority, context engine
7. `drm_ctl.c` — CLI tool (status, list, force-context, incident)
8. Test: scopes, limits, IPC, CLI — passed

### Phase 2: MQTT + Dashboard + scenarios — COMPLETED

9. `drm_mqtt_publisher.c/h` — DRM→MQTT bridge in mqtt_export_service
   - Real CPU/GPU/IO/RAM metrics via /proc/<pid>/stat, /proc/<pid>/io
   - Per-process GPU via /proc/<pid>/fdinfo (drm-engine-* ns)
   - System GPU via /sys/class/drm/cardN/device/gpu_busy_percent
   - Process tree BFS excluding subtrees of other tracked processes
   - EMA smoothing with jump detection (snap on diff > 50%)
   - Publishing drm/state, drm/processes every 500ms (QoS 1)
10. `drm_scenario_engine.c/h` — 4 automatic 20-min scenarios:
    - City route (~30 events: stops, doors, braking)
    - Incident at stop (~35 events: severity 2-4, resolve)
    - Rush hour (~40 events: frequent stops, crowding)
    - Road accident (~40 events: collision at 5:00, event recorder 1.5g trigger, evacuation, CSV report)
    - Tick every 500ms → DRM IPC force_context/trigger_incident
    - Publishing drm/log on each event
11. `drm.js` — DRM panel in the web dashboard:
    - Bus context (doors, motion, speed, incident)
    - Stacked CPU bar with unique color per process
    - Process table: name, PID, priority, CPU%, GPU%, I/O, RAM, task
    - 4 scenario buttons with timer + Report button (after accident)
    - Event log (Russian, monospace, scrollable)
12. Integration into mqtt_export_service: subscribing to drm/scenario/*, routing in dashboard.js
13. Test: dashboard, scenarios, real metrics — passed

### Phase 2.1: Real Metrics — COMPLETED

14. Per-process GPU% via /proc/<pid>/fdinfo (drm-engine-gfx/dec/enc ns)
15. Per-process I/O MB/s via /proc/<pid>/io (read_bytes + write_bytes)
16. System GPU% via /sys/class/drm/card1/device/gpu_busy_percent
17. Absolute path to video_export via /proc/self/exe (fix exit=127)

### Phase 2.2: passenger_counter Integration — COMPLETED

18. `passenger_counter` — full DRM integration:
    - Registers as "counting" with initial priority LOW
    - Real CPU%/RSS metrics from /proc/self in heartbeat (every 2s)
    - SIGUSR1 handler for priority change notifications
    - Periodic DRM state polling (every 5s): bus context + process info
    - SDL overlay: real priority, cpu.max quota, cpu.weight, CPU%, RSS MB
    - `drm_client_get_process_info()` — new function in drm_client.h
19. Verification: `drm_ctl ps` shows counting with real CPU%/RSS

### Phase 3: Camera policy + ML integration — NOT STARTED

20. `drm_camera_policy.c/h` — policy by context
21. Daemon: register + camera policy handler (CMD_SET_CAMERA_POLICY)
22. Emitters: register + SIGUSR1 handler
23. Export: register + cgroup placement + policy-aware spawn
24. Integration with ML processes (payment, incident, pose)

---

## 18. Testing

### 18.1 Unit Tests

| Test                     | What it verifies                                |
| ------------------------ | ----------------------------------------------- |
| test_cgroup_scope_create | Per-process scope creation                      |
| test_cgroup_apply        | Writing cpu.max, memory.max, freeze             |
| test_rules_doors_open    | counting=CRITICAL, payment=HIGH on doors_open   |
| test_rules_incident      | incident=CRITICAL, pose=HIGH, export=FROZEN     |
| test_rules_default       | Correct priorities while moving                 |
| test_budget_check        | Degradation on overbudget                       |
| test_priority_change     | apply_priority + SIGUSR1                        |
| test_ipc_register        | Registration + scope assignment                 |
| test_camera_policy       | Camera masks by context                         |
| test_monitor_cpu         | Parsing /proc/stat                              |

### 18.2 Integration Tests

```bash
# Start all components
sudo ./drm_manager &
./emitter_telemetry &
./emitter_video_gui &
sudo ./telemetry_poc &

# Verify registration
drm_client_tool get_processes    # 4 processes, all BACKGROUND/LOW

# Simulate stop with door opening
drm_client_tool force_context '{"doors_open":true,"at_stop":true}'
drm_client_tool get_processes    # counting=CRITICAL, export=FROZEN

# Simulate incident
drm_client_tool trigger_incident 3 "test collision"
drm_client_tool get_processes    # incident=CRITICAL, pose=HIGH

# Resolve
drm_client_tool resolve_incident
drm_client_tool get_processes    # incident=IDLE

# Close doors
drm_client_tool force_context '{"doors_open":false}'
drm_client_tool get_processes    # counting=LOW, export=BACKGROUND
```

### 18.3 Benchmarks

| Metric           | Target      | How to measure              |
| ---------------- | ----------- | --------------------------- |
| Priority change  | < 100 ms    | drm_log timestamps          |
| DRM overhead     | < 1% CPU    | top -p $(pgrep drm_manager) |
| IPC latency      | < 1 ms      | client timestamps           |
| MQTT publish     | < 10 ms     | timestamps                  |
| DRM RAM          | < 10 MB RSS | /proc/self/status           |
| Change frequency | ≤ 20/min    | drm_log counter             |

### 18.4 Bench Testing with Load Emulation

On the x86-64 bench laptop real running processes are available but ML processes
are absent — they will only appear on Jetson Orin. DRM is tested in mixed mode:
real processes are managed normally, while load from unimplemented processes
is emulated through dummy processes with controlled CPU consumption.

| Component             | Status     | DRM management                                | Note                             |
| --------------------- | ---------- | --------------------------------------------- | -------------------------------- |
| telemetry_poc         | Real       | ALWAYS_ON, observation + camera policy handler | Accepts CMD_SET_CAMERA_POLICY    |
| mqtt_export_service   | Real       | ALWAYS_ON, publish frequency                  | Never freeze                     |
| video_export          | Real       | cgroup cpu.max, background task               | Uses remaining resources         |
| emitter_video_gui     | Real       | Camera policy: fps, resolution, bitrate       | SIGUSR1 + policy file            |
| emitter_telemetry     | Real       | Not managed                                   | GPS/CAN/sensors generator        |
| daemon_client (SDL2)  | Real       | ALWAYS_ON, cgroup (container)                 | ~2-3% CPU, IPC 1-5Hz, SDL2 30fps |
| counting (passengers) | Real (PoC) | passenger_counter (depth blob tracking)        | LOW↔CRITICAL, ~5-10% CPU         |
| payment (validation)  | Emulated   | cgroup cpu.max (dummy load)                   | FROZEN..HIGH, up to 10% CPU      |
| incident (incidents)  | Emulated   | cgroup cpu.max (dummy load)                   | FROZEN..CRITICAL, up to 40% CPU  |
| pose (poses/behavior) | Emulated   | cgroup cpu.max (dummy load)                   | FROZEN..HIGH, up to 15% CPU      |

**Principles:**

- **Export is a background task** using the remaining CPU budget after other processes.
  Never frozen, but dynamically limited via cpu.max.
  The more resources occupied by ML processes, the less export gets and the
  slower it runs. When resources free up — it speeds up automatically.
- **MQTT always runs.** It is the system's eyes: if you freeze MQTT, the dashboard
  goes blind and we cannot see the cause/result of DRM actions. Resource consumption
  is minimal (~1-2% CPU), so frequency management is a formality.
- **Camera policy controls daemon load.** Reducing fps/resolution on the emitter
  directly reduces the data volume the daemon receives and writes.

### 18.5 ML Process Emulation (drm_dummy_load)

The `drm_dummy_load` utility is a simple process consuming CPU in a controlled
amount. DRM places it in a cgroup scope and regulates consumption via cpu.max.

```c
/* drm_dummy_load.c — controlled CPU load generator */
int main(int argc, char *argv[]) {
    const char *name = argv[1];  /* "counting", "payment", etc. */

    /* Register with DRM */
    drm_client_register("/tmp/drm.sock", name, getpid());

    /* Work loop: CPU burn (limited by cgroup cpu.max) */
    volatile double x = 1.0;
    while (running) {
        for (int i = 0; i < 1000000; i++)
            x = x * 1.0001 + 0.0001;  /* CPU-intensive */
        usleep(100);  /* yield for correct cpu.max enforcement */
    }
}
```

**Load profiles of emulated processes:**

**Note:** counting (passenger_counter) is a real process, not emulated.

| Process  | CRITICAL       | HIGH             | MEDIUM           | LOW             | FROZEN        |
| -------- | -------------- | ---------------- | ---------------- | --------------- | ------------- |
| payment  | —              | 100000/100000    | 50000/100000     | —               | cgroup.freeze |
|          |                | (1 core, ~10%)   | (0.5 cores, ~5%) |                 | (0% CPU)      |
| incident | 400000/100000  | 200000/100000    | —                | —               | cgroup.freeze |
|          | (4 cores, ~40%)| (2 cores, ~20%)  |                  |                 | (0% CPU)      |
| pose     | —              | 150000/100000    | 100000/100000    | 50000/100000    | cgroup.freeze |
|          |                | (1.5 cores, ~15%)| (1 core, ~10%)   | (0.5 cores, ~5%)| (0% CPU)      |

On the bench (4C/8T) emulated loads are scaled proportionally: 800% total
instead of 800% on Jetson (8 ARM cores). Ratios between processes are preserved.

### 18.6 video_export Management on the Bench

video_export is a background task that receives the **remaining** CPU budget after
subtracting the load of real and emulated processes:

```
Export budget = Total CPU — daemon — mqtt — emitter — DRM — Σ(ML dummy)
```

| Context              | ML load                 | Export budget | Expected speed     |
| -------------------- | ----------------------- | ------------- | ------------------ |
| Moving (normal)      | counting=LOW (5%)       | ~72% CPU      | ~5x realtime       |
| Stop (doors open)    | counting=CRIT (30%) +   | ~32% CPU      | ~2x realtime       |
|                      | payment=HIGH (10%)      |               |                    |
| Incident             | incident=CRIT (40%) +   | ~17% CPU      | ~0.8x realtime     |
|                      | pose=HIGH (15%)         |               |                    |
| CPU overload         | counting=MED (15%) +    | ~45% CPU      | ~3x realtime       |
|                      | cameras→economy         | + CRF 23→28   |                    |
| Critical overheat    | cameras→minimal +       | ~60% CPU      | ~4x realtime       |
|                      | exterior→OFF            | + CRF 23→30   |                    |

DRM recalculates cpu.max for export.scope on each context change.
Export is never frozen — only speeds up/slows down.

### 18.7 Automatic Route Scenario

The `drm_scenario` utility replays a realistic city bus route,
generating events on schedule. DRM reacts to each event, reallocating
resources. The dashboard displays the process in real time.

**Scenario format (YAML):**

```yaml
# config/scenario_route1.yaml — Route #1 (cycle ~10 minutes)
scenario:
  name: "Route #1 — circular"
  loop: true              # loop for long-duration testing
  speed_multiplier: 1.0   # 1.0 = real time, 10.0 = 10x speedup

  events:
    # Depot departure
    - time_sec: 0
      type: context
      context: { doors_open: false, at_stop: false, speed_kmh: 0 }
      description: "Depot departure"

    - time_sec: 10
      type: context
      context: { speed_kmh: 30 }
      description: "Accelerating"

    # First stop
    - time_sec: 60
      type: context
      context: { speed_kmh: 0, at_stop: true }
      description: "Approaching stop 1"

    - time_sec: 65
      type: context
      context: { doors_open: true }
      description: "Doors open — boarding"
      # DRM: counting=CRITICAL, payment=HIGH, export→throttle
      # Camera policy: doors→max_quality, exterior→economy

    - time_sec: 95
      type: context
      context: { doors_open: false }
      description: "Doors closed"
      # DRM: counting=LOW, payment=FROZEN, export→full budget

    - time_sec: 100
      type: context
      context: { at_stop: false, speed_kmh: 40 }
      description: "Departure"

    # Second stop
    - time_sec: 180
      type: context
      context: { speed_kmh: 0, at_stop: true }
      description: "Approaching stop 2"

    - time_sec: 185
      type: context
      context: { doors_open: true }
      description: "Doors open"

    - time_sec: 210
      type: context
      context: { doors_open: false }
      description: "Doors closed"

    - time_sec: 215
      type: context
      context: { at_stop: false, speed_kmh: 50 }
      description: "Departure"

    # Hard braking → incident
    - time_sec: 270
      type: incident
      incident: { level: 3, reason: "emergency_braking", accel_g: 0.8 }
      description: "Hard braking (0.8g)"
      # DRM: incident=CRITICAL, pose=HIGH, export→minimal
      # Camera policy: exterior→OFF, doors→max_quality

    - time_sec: 290
      type: incident_resolve
      description: "Incident resolved"
      # DRM: incident=FROZEN, pose=FROZEN, export→full budget

    # Third stop
    - time_sec: 350
      type: context
      context: { speed_kmh: 0, at_stop: true }

    - time_sec: 355
      type: context
      context: { doors_open: true }

    - time_sec: 385
      type: context
      context: { doors_open: false, at_stop: false, speed_kmh: 35 }

    # Driver panic button
    - time_sec: 420
      type: incident
      incident: { level: 5, reason: "driver_panic_button" }
      description: "Panic button — fight in cabin"
      # DRM: incident=CRITICAL, pose=HIGH, counting=HIGH
      # Camera policy: interior+doors→max_quality

    - time_sec: 460
      type: incident_resolve
      description: "All clear"

    # CPU overheat simulation
    - time_sec: 500
      type: overload
      overload: { cpu_percent: 85, temp_celsius: 82 }
      description: "CPU overload + high temperature"
      # DRM: cameras→economy, export CRF→28

    - time_sec: 540
      type: overload_resolve
      description: "Temperature normal"

    # Fourth stop (terminus)
    - time_sec: 560
      type: context
      context: { speed_kmh: 0, at_stop: true }

    - time_sec: 565
      type: context
      context: { doors_open: true }

    - time_sec: 595
      type: context
      context: { doors_open: false, at_stop: false }
      description: "Return to depot"
```

**Running the scenario:**

```bash
# Real time (10 minutes)
drm_scenario --config config/scenario_route1.yaml

# Accelerated run (1 minute)
drm_scenario --config config/scenario_route1.yaml --speed 10

# Infinite loop for long-duration testing (24h)
drm_scenario --config config/scenario_route1.yaml --loop --speed 2
```

### 18.8 Expected Dashboard Results

During the scenario run the Dashboard should display:

```
1. Process table — priorities change in real time:
   counting:  FROZEN → LOW → CRITICAL (doors) → LOW → ...
   payment:   FROZEN → HIGH (doors) → FROZEN → ...
   incident:  FROZEN → CRITICAL (incident) → FROZEN → ...
   export:    BACKGROUND (72%) → BACKGROUND (32%) → BACKGROUND (17%) → ...

2. CPU budget — distribution visualization:
   ┌─────────────────────────────────────────┐
   │ daemon ██████ 15%                       │
   │ mqtt   █ 2%                             │
   │ count  ████████████████ 30% (CRITICAL)  │
   │ pay    █████ 10% (HIGH)                 │
   │ export █████████████████ 32% (residual) │
   │ free   █████ 11%                        │
   └─────────────────────────────────────────┘

3. Camera policy — current profile for each camera:
   doors 12-15:    max_quality (1080p 15fps 6Mbps)
   interior 9-11:  normal (720p 15fps 3Mbps)
   exterior 1-6:   economy (720p 10fps 1.5Mbps)
   Total bitrate: 42.5 → 58 → 35 Mbps

4. Event feed:
   [12:00:00] Context: depot departure
   [12:01:05] Doors open → counting=CRITICAL, payment=HIGH
   [12:01:05] Camera policy: doors→max_quality, exterior→economy
   [12:01:05] Export: cpu.max 72% → 32% (2x RT)
   [12:01:35] Doors closed → counting=LOW, payment=FROZEN
   [12:04:30] INCIDENT: hard braking (0.8g)
   ...
```

---

---


---

## 19. Safety and Fault Tolerance

| Scenario                   | Behavior                                                      |
| -------------------------- | ------------------------------------------------------------- |
| DRM crash                  | Processes continue (cgroups persist). Systemd restarts DRM.   |
| Process crash              | Watchdog: heartbeat timeout → remove PID from scope.          |
| OOM in scope               | Kernel OOM-killer → DRM logs, watchdog detects.               |
| cgroup API unavailable     | Degraded mode: logging without enforcement.                   |
| MQTT unavailable           | Buffering + retry. Does not block rules engine.               |
| Cannot fit budget          | budget_check: freeze lowest until balanced.                   |

---

## 20. Extensibility: Adding a New Process

DRM is designed for easy addition of new managed processes.
Each process is an independent unit with its own cgroup scope, set of
resource profiles and prioritization rules. Below is a step-by-step guide.

### 20.1 Overview: What Needs to Be Done

| Step | Where         | What                                                   |
| ---- | ------------- | ------------------------------------------------------ |
| 1    | `system.yaml` | Define process: name, scope, resource profiles         |
| 2    | `system.yaml` | Add rules for the new process                          |
| 3    | Process code  | Call `drm_client_register()` at startup                |
| 4    | Process code  | Implement SIGUSR1 handler                              |
| 5    | Process code  | Send heartbeat every 5s                                |
| 6    | Dashboard     | Process appears automatically (dynamic table)          |

### 20.2 Step 1: Definition in system.yaml

Add a block to `drm.processes`:

```yaml
drm:
  processes:
    # ... existing processes ...

    - name: face_recognition       # unique name (latin, snake_case)
      scope: face_recognition.scope # cgroup scope name
      profiles:
        frozen:     { cpu: "0/100000",      weight: 1,   memory_mb: 0 }
        idle:       { cpu: "10000/100000",   weight: 10,  memory_mb: 100 }
        background: { cpu: "30000/100000",   weight: 20,  memory_mb: 300, cuda_mps: 5 }
        low:        { cpu: "50000/100000",   weight: 50,  memory_mb: 500, cuda_mps: 10 }
        medium:     { cpu: "100000/100000",  weight: 100, memory_mb: 800, cuda_mps: 15, dla: 0 }
        high:       { cpu: "200000/100000",  weight: 200, memory_mb: 1200, cuda_mps: 25 }
        critical:   { cpu: "300000/100000",  weight: 350, memory_mb: 1500, cuda_mps: 35 }
```

**Profile filling rules:**

- Not all 8 levels need to be filled. Specify only the ones used.
- `cpu` — format `"QUOTA/PERIOD"` in microseconds. `"100000/100000"` = 1 CPU core.
- `weight` — from 1 (minimum) to 10000. Affects proportions under contention.
- `memory_mb` — hard RAM ceiling (OOM-kill on exceed).
- `cuda_mps` — % CUDA (0-100). Only if the process uses GPU.
- `dla` — 0 or 1 (DLA core number). Only if the model supports DLA.
- For processes without GPU: do not specify `cuda_mps` and `dla`.
- For custom parameters (like `threads`/`crf` for export): add a field to
  `drm_resource_profile_t` and handling in `drm_config.c`.

### 20.3 Step 2: Prioritization Rules

Add rules to `drm.rules`. Rules are applied top-down,
more specific ones override less specific:

```yaml
drm:
  rules:
    # When doors are open — face recognition for payment control
    - when: { doors_open: true }
      set:  { face_recognition: high }

    # Incident — face recognition for identification
    - when: { incident_active: true }
      set:  { face_recognition: critical }

    # Default — background mode
    - when: { default: true }
      set:  { face_recognition: background }
```

**Available conditions (when):**

| Condition         | Type      | Example                             |
| ----------------- | --------- | ----------------------------------- |
| `doors_open`      | bool      | `true` / `false`                    |
| `at_stop`         | bool      | `true` / `false`                    |
| `incident_active` | bool      | `true` / `false`                    |
| `motion_state`    | int       | 0=stopped, 1=moving, 2=braking      |
| `accel_g`         | threshold | `">3.0"` (string with operator)     |
| `speed_kmh`       | threshold | `">60.0"`                           |
| `default`         | bool      | `true` — fallback rule              |

For a new context condition (not in the list above): add a field to `bus_context_t`
(step described below in §20.7).

### 20.4 Step 3: Registration at Startup (process code)

```c
#include "drm_client.h"

int main() {
    /* 1. Connect to DRM and register */
    int rc = drm_client_register(
        "/tmp/drm.sock",       /* DRM socket (or from env DRM_SOCKET) */
        getpid(),              /* PID */
        "face_recognition",    /* name — MUST match system.yaml */
        PROC_PRIO_IDLE,        /* initial priority */
        0                      /* flags: 0=normal, DRM_FLAG_ALWAYS_ON, DRM_FLAG_HAS_CAMERA_POLICY */
    );
    if (rc != 0) {
        fprintf(stderr, "DRM register failed (rc=%d), running without DRM\n", rc);
        /* Process MUST work even without DRM (graceful degradation) */
    }

    /* 2. Set up SIGUSR1 handler */
    signal(SIGUSR1, sigusr1_handler);

    /* 3. Main loop */
    while (running) {
        do_work();

        /* 4. Heartbeat every 5 seconds */
        if (now - last_hb >= 5000) {
            drm_client_heartbeat("/tmp/drm.sock", getpid(),
                get_cpu_usage(), get_rss(), get_gpu_usage(), get_fps());
            last_hb = now;
        }
    }

    /* 5. Unregister on exit */
    drm_client_unregister("/tmp/drm.sock", getpid());
    return 0;
}
```

**drm_client.h** — header-only library (~100 lines). Does not require linking
with DRM. Only dependency: Unix socket.

### 20.5 Step 4: SIGUSR1 Handler

DRM notifies the process of a priority change via SIGUSR1. The process can
react or ignore — cgroups will enforce limits regardless.

```c
static volatile sig_atomic_t drm_priority_changed = 0;

static void sigusr1_handler(int sig) {
    (void)sig;
    drm_priority_changed = 1;
}

/* In main loop: */
if (drm_priority_changed) {
    drm_priority_changed = 0;

    /* Optionally: query current priority */
    uint8_t prio = drm_client_get_my_priority("/tmp/drm.sock", getpid());

    /* React (optional): */
    switch (prio) {
        case PROC_PRIO_IDLE:
            /* Stop ML inference, release GPU buffers */
            stop_inference();
            break;
        case PROC_PRIO_CRITICAL:
            /* Maximum resources: engage all cameras */
            start_all_cameras();
            break;
        default:
            /* Intermediate priority: DRM manages via cgroups */
            log_info("DRM priority changed to %d", prio);
            break;
    }
}
```

**Important:** SIGUSR1 is a notification, not an obligation. Even if the process does not
handle the signal, DRM will limit it via cgroup cpu.max / memory.max / freeze.

### 20.6 Step 5: Heartbeat

Heartbeat is a self-report of process metrics. DRM uses them for monitoring
and dashboard. Format:

```c
drm_client_heartbeat(
    socket_path,
    getpid(),
    cpu_pct,         /* Self-measured CPU% (or 0 if not measuring) */
    rss_bytes,       /* RSS from /proc/self/status (or 0) */
    gpu_pct,         /* GPU utilization (ML processes), 0 for CPU-only */
    inference_fps    /* Frames per second (ML), 0 for non-ML */
);
```

If the process does not send a heartbeat for more than 10 seconds, DRM considers it
"silent" and switches watchdog to alert mode.

### 20.7 Extending Bus Context

If the new process requires a new context condition (e.g., `floor_changed`
for a double-decker bus):

**1. Add field to `bus_context_t`:**
```c
typedef struct {
    /* ... existing fields ... */

    /* New field */
    uint8_t  floor_changed;      /* 0=no, 1=passenger moved between decks */
    uint64_t floor_changed_ms;   /* timestamp */
} bus_context_t;
```

**2. Add data source:**
- Via IPC from daemon (if daemon has this sensor)
- Via IPC DRM_CMD_UPDATE_CONTEXT from the detector process
- Via MQTT from an external source

**3. Add condition to `drm_rules.c`:**
```c
/* In parse_rule_condition(): */
if (strcmp(key, "floor_changed") == 0)
    return ctx->floor_changed == (val_bool ? 1 : 0);
```

**4. Use in system.yaml:**
```yaml
- when: { floor_changed: true }
  set:  { counting: critical, face_recognition: high }
```

### 20.8 Extending Resource Profile

If the process has its own managed parameter (analogous to `threads`/`crf` for export):

**1. Add field to `drm_resource_profile_t`:**
```c
typedef struct {
    /* ... existing fields ... */

    /* New: custom parameters for face_recognition */
    uint8_t  fr_model_quality;   /* 0=lite, 1=standard, 2=full */
    uint8_t  fr_max_faces;       /* maximum simultaneous faces */
} drm_resource_profile_t;
```

**2. Add parsing in `drm_config.c`:**
```c
/* In parse_profile(): */
if (yaml_get_int(node, "fr_model_quality", &val))
    prof->fr_model_quality = val;
if (yaml_get_int(node, "fr_max_faces", &val))
    prof->fr_max_faces = val;
```

**3. Use in system.yaml:**
```yaml
- name: face_recognition
  scope: face_recognition.scope
  profiles:
    background: { cpu: "30000/100000", weight: 20, memory_mb: 300,
                  cuda_mps: 5, fr_model_quality: 0, fr_max_faces: 2 }
    high:       { cpu: "200000/100000", weight: 200, memory_mb: 1200,
                  cuda_mps: 25, fr_model_quality: 2, fr_max_faces: 20 }
```

**4. Deliver to process:** DRM includes custom parameters in the response to heartbeat
or request `DRM_CMD_GET_MY_PROFILE`. The process adapts on its own.

### 20.9 Automatic Discovery

DRM supports dynamic registration — a process does not need to be predefined
in system.yaml. If a process calls `drm_client_register()` with a name
not in the configuration:

1. DRM creates a scope named `<name>.scope` in `telemetry.slice/`
2. Uses **default profile** (cpu: 0.5 cores, memory: 512MB, weight: 50)
3. No rules defined for it → priority is fixed at initial_priority
4. Appears on dashboard marked as "(unmanaged)"
5. The operator can add configuration to system.yaml and send
   `DRM_CMD_RELOAD_CONFIG`

### 20.10 New Process Addition Checklist

```
□ 1. system.yaml: block in drm.processes (name, scope, profiles)
□ 2. system.yaml: rules in drm.rules (when → set)
□ 3. Process code: #include "drm_client.h"
□ 4. Process code: drm_client_register() at startup
□ 5. Process code: signal(SIGUSR1, handler)
□ 6. Process code: drm_client_heartbeat() in main loop
□ 7. Process code: drm_client_unregister() on exit
□ 8. (optional) Extend bus_context_t if a new condition is needed
□ 9. (optional) Extend drm_resource_profile_t if custom parameters are needed
□ 10. Test: drm_client_tool get_processes → new process visible
□ 11. Test: simulate_context → priority changes per rules
□ 12. Dashboard: process appears automatically
```

---

## 21. Dynamic Camera Stream Management

### 21.1 Problem

Recording up to 30 cameras is a significant and constant load: CPU (RTSP reception,
demultiplexing), NVENC (hardware encoding), NVDEC (decoding for ML), RAM (buffers),
I/O (disk writes). With the limited resources of Jetson, this load must be
dynamically regulated.

### 21.2 Managed Camera Parameters

| Parameter      | Range           | Effect on load                                | Mechanism                                        |
| -------------- | --------------- | --------------------------------------------- | ------------------------------------------------ |
| **FPS**        | 1–30            | Linear: 15→5 fps = 3× less CPU/IO            | RTSP PLAY with new framerate / GStreamer caps     |
| **Resolution** | 480p/720p/1080p | Quadratic: 1080p→480p = ~5× fewer pixels      | RTSP DESCRIBE + new SDP / GStreamer capsfilter   |
| **Bitrate**    | 256K–8M         | Linearly affects I/O and buffer size          | H.265 encoder parameter (CQP/CBR target)         |
| **Active**     | on/off          | Complete camera stream stop                    | RTSP session teardown                           |
| **Codec**      | H.264/H.265     | H.265 ~40% less bitrate at same quality       | NVENC reconfiguration                            |
| **GOP size**   | 15–120          | Larger GOP = less bitrate, but worse seek     | Encoder parameter                                |

### 21.3 Camera Stream Policy

```c
/* Extended policy for each camera */
typedef struct {
    uint8_t  active;             /* 0=stop, 1=running */
    uint8_t  fps;                /* 1-30, 0=don't change */
    uint16_t width;              /* 0=don't change */
    uint16_t height;             /* 0=don't change */
    uint32_t bitrate_kbps;       /* 0=don't change (auto), >0=target bitrate */
    uint8_t  gop_size;           /* 0=don't change, >0=GOP in frames */
    uint8_t  codec;              /* 0=don't change, 1=h264, 2=h265 */
    uint8_t  reserved[2];
} drm_camera_stream_config_t;

typedef struct {
    uint32_t camera_mask_active;                    /* bitmask of active cameras */
    drm_camera_stream_config_t cam[MAX_CAMERAS];    /* per-camera settings */
    uint64_t timestamp_ms;                          /* update timestamp */
} drm_camera_policy_t;
```

### 21.4 Camera Profiles by DRM Priority

```yaml
# system.yaml — extended camera profiles
drm:
  camera_profiles:
    # Maximum quality (incident on door cameras)
    max_quality:
      fps: 15
      resolution: 1080p
      bitrate_kbps: 6000
      gop: 15

    # Standard mode (moving)
    normal:
      fps: 15
      resolution: 720p
      bitrate_kbps: 3000
      gop: 30

    # Economy mode (load reduction)
    economy:
      fps: 10
      resolution: 720p
      bitrate_kbps: 1500
      gop: 60

    # Minimal mode (CPU/temperature overload)
    minimal:
      fps: 5
      resolution: 480p
      bitrate_kbps: 500
      gop: 120

    # Stopped
    off:
      fps: 0
      active: false
```

### 21.5 Matrix: Context × Camera Type → Profile

| Context              | Doors (12-15)   | Interior (9-11) | Driver (7-8) | Exterior (1-6,18-20) | Auxiliary (16-17) |
| -------------------- | --------------- | --------------- | ------------ | -------------------- | ----------------- |
| Moving (normal)      | normal          | normal          | normal       | normal               | normal            |
| Stop (doors open)    | **max_quality** | normal          | normal       | economy              | economy           |
| Incident             | **max_quality** | normal          | normal       | **off**              | **off**           |
| CPU overload >80%    | economy         | economy         | economy      | **minimal**          | **off**           |
| Temp overload >85°C  | **minimal**     | **minimal**     | **minimal**  | **off**              | **off**           |
| Critical overload    | economy         | economy         | economy      | **off**              | **off**           |

### 21.6 Application Mechanism

```
DRM rules_evaluate()
    ↓ context → camera policy
    ↓
drm_camera_policy_build(ctx, &policy)
    ↓ for each camera: type × context → profile
    ↓
DRM → Daemon (two channels, parallel):
    ├── IPC: CMD_SET_CAMERA_POLICY (Unix socket, low latency)
    └── MQTT: telemetry/<id>/drm/camera_policy (for dashboard)
         ↓
Daemon: apply_camera_policy(&policy)
    ├── For RTSP cameras (real):
    │   ├── fps: recreate RTSP PLAY / GStreamer capsfilter
    │   ├── resolution: RTSP DESCRIBE → select sub-stream
    │   ├── bitrate: if camera supports — ONVIF SetVideoEncoderConfiguration
    │   ├── active=off: RTSP TEARDOWN, release NVDEC session
    │   └── active=on: RTSP SETUP + PLAY
    │
    └── For emulated cameras (emitter_video_gui):
        ├── fps: GStreamer videorate caps
        ├── resolution: GStreamer videoscale + capsfilter
        ├── bitrate: x265enc bitrate property
        ├── active=off: set pipeline to NULL
        └── active=on: set pipeline to PLAYING
```

### 21.7 IPC Command CMD_SET_CAMERA_POLICY

```c
/* New IPC command for daemon */
#define CMD_SET_CAMERA_POLICY  0x0700

/* Payload: drm_camera_policy_t (see §21.3) */

/* Daemon response: */
typedef struct {
    uint16_t result_code;        /* 0=OK */
    uint32_t cameras_applied;    /* bitmask of successfully reconfigured cameras */
    uint32_t cameras_failed;     /* bitmask of cameras with errors */
} camera_policy_response_t;
```

### 21.8 Load Reduction Estimates

```
Up to 30 cameras × 720p × 15fps = baseline (100%)

Scenario: stop with open doors
  4 doors  × 1080p × 15fps = 4 × 1.5× = 6.0× (increase)
  3 interior × 720p × 15fps = 3 × 1.0× = 3.0× (unchanged)
  2 driver × 720p × 15fps   = 2 × 1.0× = 2.0×
  9 exterior × 720p × 10fps = 9 × 0.67× = 6.0× (decrease)
  2 aux × 720p × 10fps      = 2 × 0.67× = 1.3×
  TOTAL: 18.3× out of 20.0× baseline = 91.5% (saving ~8.5%)

Scenario: CPU overload
  4 doors × 720p × 10fps    = 4 × 0.67× = 2.7×
  3 interior × 480p × 5fps  = 3 × 0.15× = 0.4×
  2 driver × 480p × 5fps    = 2 × 0.15× = 0.3×
  9 exterior × 480p × 5fps  = 9 × 0.15× = 1.3×
  2 aux → OFF               = 0
  TOTAL: 4.7× out of 20.0× baseline = 23.5% (saving ~76.5%)

Scenario: critical (temp>90°C)
  4 doors × 480p × 5fps     = 4 × 0.15× = 0.6×
  3 interior × 480p × 5fps  = 3 × 0.15× = 0.4×
  2 driver × 480p × 5fps    = 2 × 0.15× = 0.3×
  9 exterior → OFF           = 0
  2 aux → OFF               = 0
  TOTAL: 1.3× out of 20.0× baseline = 6.5% (saving ~93.5%)
```

### 21.9 Camera Emulator (emitter_video_gui)

emitter_video_gui supports dynamic reconfiguration via SIGUSR1 + policy file:

```c
/* On receiving SIGUSR1: */
void on_drm_policy_changed() {
    drm_camera_policy_t policy;
    drm_client_get_camera_policy("/tmp/drm.sock", &policy);

    for (int i = 0; i < num_cameras; i++) {
        drm_camera_stream_config_t *cfg = &policy.cam[i];

        if (!cfg->active && cameras[i].running) {
            /* Stop camera */
            gst_element_set_state(cameras[i].pipeline, GST_STATE_NULL);
            cameras[i].running = false;
        }
        else if (cfg->active && !cameras[i].running) {
            /* Start camera */
            gst_element_set_state(cameras[i].pipeline, GST_STATE_PLAYING);
            cameras[i].running = true;
        }

        if (cfg->fps && cfg->fps != cameras[i].current_fps) {
            /* Change FPS via videorate caps */
            GstCaps *caps = gst_caps_new_simple("video/x-raw",
                "framerate", GST_TYPE_FRACTION, cfg->fps, 1, NULL);
            g_object_set(cameras[i].capsfilter, "caps", caps, NULL);
            gst_caps_unref(caps);
            cameras[i].current_fps = cfg->fps;
        }

        if (cfg->width && cfg->height &&
            (cfg->width != cameras[i].width || cfg->height != cameras[i].height)) {
            /* Change resolution: recreate pipeline or videoscale */
            reconfigure_resolution(&cameras[i], cfg->width, cfg->height);
        }
    }
}
```

### 21.10 Dashboard: Camera Panel

The Dashboard shows the current configuration of each camera:

```
┌──── Cameras (Camera Policy) ────────────────────────────────────┐
│                                                                 │
│  Cam  │ Type      │ Status │ FPS │ Resolution │ Bitrate         │
│ ──────┼───────────┼────────┼─────┼────────────┼──────────       │
│  1    │ exterior  │  ON    │ 10  │ 720p       │ 1500 Kbps       │
│  7    │ driver    │  ON    │ 15  │ 720p       │ 3000 Kbps       │
│  9    │ interior  │  ON    │ 15  │ 720p       │ 3000 Kbps       │
│  12   │ doors     │  ON    │ 15  │ 1080p      │ 6000 Kbps       │
│  16   │ auxiliary │  OFF   │ —   │ —          │ —               │
│  ...  │           │        │     │            │                 │
│                                                                 │
│  Total bitrate: 42.5 Mbps   Active: 18/20                       │
│  Mode: Stop (doors open)                                        │
└─────────────────────────────────────────────────────────────────┘
```

---

## 22. Glossary

| Term                | Definition                                                      |
| ------------------- | --------------------------------------------------------------- |
| **proc_priority_t** | Process priority (FROZEN..ALWAYS_ON, 8 levels)                  |
| **scope**           | Per-process cgroup unit (recording.scope, export.scope, ...)    |
| **bus_context_t**   | Current bus state (doors, motion, IMU, incident)                |
| **rules engine**    | Module computing target priorities from context                 |
| **budget check**    | Verifying total resources ≤ available, degrading if not         |
| **cgroups v2**      | Linux kernel: process grouping + resource limiting              |
| **cpu.max**         | Hard CPU ceiling (quota/period in microseconds)                 |
| **cpu.weight**      | CPU proportion under contention (1-10000)                       |
| **cgroup.freeze**   | Freeze all processes in scope (≈SIGSTOP)                        |
| **CUDA MPS**        | Multi-Process Service: GPU sharing between processes            |
| **DLA**             | Deep Learning Accelerator (2 cores on Jetson Orin)              |
| **NVENC/NVDEC**     | Hardware encoder/decoder (separate from CUDA)                   |
| **SIGUSR1**         | Notification signal "DRM changed your priority" (zero overhead) |
| **CSB**             | Centralized Synchronized Buffer (shared memory)                 |
