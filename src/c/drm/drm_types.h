/*
 * drm_types.h — DRM core types: priorities, resource profiles, process descriptors
 *
 * Part of DRM (Dynamic Resource Manager) for telemetry_poc.
 * See DRM_SPECIFICATION.md §3-§4 for details.
 */
#ifndef DRM_TYPES_H
#define DRM_TYPES_H

#include <stdint.h>
#include <sys/types.h>

/* ── Priority levels (§3) ─────────────────────────────────────────── */

typedef enum {
    PROC_PRIO_FROZEN     = 0,   /* cgroup.freeze=1, full stop           */
    PROC_PRIO_IDLE       = 1,   /* minimal resources                    */
    PROC_PRIO_BACKGROUND = 2,   /* leftover budget (export)             */
    PROC_PRIO_LOW        = 3,   /* reduced                              */
    PROC_PRIO_MEDIUM     = 4,   /* standard workload                    */
    PROC_PRIO_HIGH       = 5,   /* elevated, preempts below             */
    PROC_PRIO_CRITICAL   = 6,   /* maximum resources                    */
    PROC_PRIO_ALWAYS_ON  = 7,   /* fixed (daemon, MQTT, monitor)        */
    PROC_PRIO_COUNT      = 8
} proc_priority_t;

static inline const char* drm_priority_name(proc_priority_t p) {
    static const char* names[] = {
        "FROZEN", "IDLE", "BACKGROUND", "LOW",
        "MEDIUM", "HIGH", "CRITICAL", "ALWAYS_ON"
    };
    return (p < PROC_PRIO_COUNT) ? names[p] : "UNKNOWN";
}

/* ── Resource profile per priority level (§6.2) ──────────────────── */

typedef struct {
    uint32_t cpu_quota_us;      /* cpu.max quota (µs per period), 0=max  */
    uint32_t cpu_period_us;     /* cpu.max period, default 100000 (100ms)*/
    uint16_t cpu_weight;        /* cpu.weight 1-10000, default 100       */
    uint16_t reserved;
    uint64_t memory_max;        /* written as memory.high (soft limit), 0=unlimited */
} drm_resource_profile_t;

/* ── Process flags ───────────────────────────────────────────────── */

#define DRM_PROC_FLAG_ALWAYS_ON       (1u << 0)  /* never frozen            */
#define DRM_PROC_FLAG_HAS_CAMERA_POL  (1u << 1)  /* accepts camera policy   */
#define DRM_PROC_FLAG_BACKGROUND      (1u << 2)  /* export: residual budget */

/* ── Process descriptor (§3.2) ───────────────────────────────────── */

#define DRM_MAX_PROCESSES 12
#define DRM_NAME_MAX      64
#define DRM_SCOPE_MAX    128

typedef struct {
    char     name[DRM_NAME_MAX];        /* "recording", "counting", ...     */
    pid_t    pid;                       /* 0 = not running                  */
    uint8_t  current_priority;          /* proc_priority_t                  */
    uint8_t  target_priority;           /* pending change                   */
    uint8_t  flags;                     /* DRM_PROC_FLAG_*                  */
    uint8_t  registered;               /* 1 = slot in use                  */
    char     cgroup_scope[DRM_SCOPE_MAX]; /* e.g. telemetry.slice/recording.scope */

    /* Resource profiles: one per priority level */
    drm_resource_profile_t profiles[PROC_PRIO_COUNT];

    /* Live metrics (updated from cgroup stats) */
    float    cpu_usage_pct;
    uint64_t mem_current_bytes;
    uint64_t last_heartbeat_ms;

    /* CPU delta tracking (Phase 2) */
    uint64_t prev_cpu_usec;         /* previous usage_usec reading       */
    uint64_t prev_poll_ms;          /* wall-clock ms of previous poll    */

    /* Auto-throttle state (Phase 2) */
    uint8_t  manual_priority;       /* priority set by IPC command       */
    uint8_t  auto_throttled;        /* 1 = currently below manual_priority */
} drm_process_t;

/* ── Bus context (§4) ────────────────────────────────────────────── */

typedef struct {
    uint8_t  doors_open;               /* 0=closed, 1=open                 */
    uint8_t  motion_state;             /* 0=stopped, 1=moving, 2=braking   */
    uint8_t  incident_active;          /* 0=no, 1=yes                      */
    uint8_t  incident_severity;        /* 1-4                              */
    uint8_t  at_stop;                  /* at bus stop                      */
    uint8_t  reserved[3];
    float    speed_kmh;
    float    accel_peak_g;             /* peak in last 2s                  */
    uint64_t doors_changed_ms;
    uint64_t incident_start_ms;
    uint64_t stop_start_ms;
} bus_context_t;

/* ── DRM manager state ───────────────────────────────────────────── */

typedef struct {
    drm_process_t procs[DRM_MAX_PROCESSES];
    int           proc_count;
    bus_context_t context;
    int           context_changed;
    uint64_t      start_time_ms;
    uint32_t      priority_changes;
    uint32_t      incident_count;
} drm_state_t;

#endif /* DRM_TYPES_H */
