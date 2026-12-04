/*
 * drm_manager.c — DRM manager process
 *
 * Standalone daemon:
 *   1. Creates cgroup hierarchy (telemetry.slice/)
 *   2. Listens on Unix socket for IPC commands
 *   3. Polls cgroup metrics every 500ms
 *   4. Applies pending priority changes
 *
 * Usage: sudo ./drm_manager [--socket PATH]
 *
 * See DRM_SPECIFICATION.md §6, §9 for details.
 */

#include "drm_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <sys/epoll.h>
#include <sys/resource.h>
#include <inttypes.h>

/* ── Logging ─────────────────────────────────────────────────────── */

#define DRM_LOG_PREFIX "[drm] "

#define drm_log(fmt, ...) \
    fprintf(stderr, DRM_LOG_PREFIX fmt "\n", ##__VA_ARGS__)

/* ── Globals ─────────────────────────────────────────────────────── */

static volatile sig_atomic_t g_running = 1;

static void signal_handler(int sig)
{
    (void)sig;
    g_running = 0;
}

/* ── Time helpers ────────────────────────────────────────────────── */

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* ── Default resource profiles (§5.3) ────────────────────────────── */

void drm_init_default_profiles(drm_resource_profile_t profiles[PROC_PRIO_COUNT])
{
    /* period = 100ms for all levels */
    const uint32_t period = 100000;

    /* FROZEN: no resources (cgroup.freeze=1 handles this) */
    profiles[PROC_PRIO_FROZEN] = (drm_resource_profile_t){
        .cpu_quota_us = 0, .cpu_period_us = period,
        .cpu_weight = 1, .memory_max = 0
    };

    /* IDLE: minimal */
    profiles[PROC_PRIO_IDLE] = (drm_resource_profile_t){
        .cpu_quota_us = 10000, .cpu_period_us = period,
        .cpu_weight = 10, .memory_max = 209715200  /* 200 MB */
    };

    /* BACKGROUND: residual budget.
     * Memory is a soft limit (memory.high). Above it the kernel reclaims
     * continuously, which nearly stops the group; the export of 720p video
     * needs about 1 GB, so the lower levels limit CPU, not memory. */
    /* BACKGROUND and LOW have no hard CPU cap (quota 0 = "max"): under
     * contention their low weight gives way to everything above them, and
     * when the CPU is idle they use it. A hard 0.5-core cap made a one-minute
     * export on a machine without a GPU take over six minutes. */
    profiles[PROC_PRIO_BACKGROUND] = (drm_resource_profile_t){
        .cpu_quota_us = 0, .cpu_period_us = period,
        .cpu_weight = 20, .memory_max = 1610612736  /* 1.5 GB */
    };

    /* LOW */
    profiles[PROC_PRIO_LOW] = (drm_resource_profile_t){
        .cpu_quota_us = 0, .cpu_period_us = period,
        .cpu_weight = 50, .memory_max = 1610612736  /* 1.5 GB */
    };

    /* MEDIUM */
    profiles[PROC_PRIO_MEDIUM] = (drm_resource_profile_t){
        .cpu_quota_us = 100000, .cpu_period_us = period,
        .cpu_weight = 100, .memory_max = 1610612736  /* 1.5 GB */
    };

    /* HIGH */
    profiles[PROC_PRIO_HIGH] = (drm_resource_profile_t){
        .cpu_quota_us = 150000, .cpu_period_us = period,
        .cpu_weight = 200, .memory_max = 1610612736  /* 1.5 GB */
    };

    /* CRITICAL */
    profiles[PROC_PRIO_CRITICAL] = (drm_resource_profile_t){
        .cpu_quota_us = 300000, .cpu_period_us = period,
        .cpu_weight = 400, .memory_max = 2147483648UL  /* 2 GB */
    };

    /* ALWAYS_ON: generous, fixed */
    profiles[PROC_PRIO_ALWAYS_ON] = (drm_resource_profile_t){
        .cpu_quota_us = 150000, .cpu_period_us = period,
        .cpu_weight = 500, .memory_max = 2147483648UL  /* 2 GB */
    };
}

/* ── Command handlers ────────────────────────────────────────────── */

static uint8_t handle_get_state(drm_state_t *state,
                                void **resp_payload, uint32_t *resp_size)
{
    drm_state_info_t *info = malloc(sizeof(*info));
    if (!info) return DRM_STATUS_ERROR;

    uint64_t uptime = (now_ms() - state->start_time_ms) / 1000;
    info->uptime_sec = (uint32_t)uptime;
    info->registered_procs = 0;
    info->active_procs = 0;
    for (int i = 0; i < state->proc_count; i++) {
        if (state->procs[i].registered) {
            info->registered_procs++;
            if (state->procs[i].current_priority > PROC_PRIO_IDLE)
                info->active_procs++;
        }
    }
    info->priority_changes = state->priority_changes;
    info->incident_count = state->incident_count;
    info->context = state->context;

    *resp_payload = info;
    *resp_size = sizeof(*info);
    return DRM_STATUS_OK;
}

static uint8_t handle_get_processes(drm_state_t *state,
                                    void **resp_payload, uint32_t *resp_size)
{
    /* Count registered processes */
    uint16_t count = 0;
    for (int i = 0; i < state->proc_count; i++) {
        if (state->procs[i].registered)
            count++;
    }

    size_t total = sizeof(drm_processes_resp_t) +
                   count * sizeof(drm_process_info_t);
    uint8_t *buf = calloc(1, total);
    if (!buf) return DRM_STATUS_ERROR;

    drm_processes_resp_t *resp = (drm_processes_resp_t *)buf;
    resp->count = count;

    drm_process_info_t *dst = (drm_process_info_t *)(buf + sizeof(*resp));
    for (int i = 0; i < state->proc_count; i++) {
        drm_process_t *p = &state->procs[i];
        if (!p->registered) continue;

        memcpy(dst->name, p->name, DRM_NAME_MAX);
        dst->pid = (int32_t)p->pid;
        dst->current_priority = p->current_priority;
        dst->target_priority = p->target_priority;
        dst->flags = p->flags;
        dst->cpu_usage_pct = p->cpu_usage_pct;
        dst->mem_current_bytes = p->mem_current_bytes;
        dst->cpu_quota_us = p->profiles[p->current_priority].cpu_quota_us;
        dst->cpu_weight = p->profiles[p->current_priority].cpu_weight;
        dst++;
    }

    *resp_payload = buf;
    *resp_size = (uint32_t)total;
    return DRM_STATUS_OK;
}

static uint8_t handle_get_context(drm_state_t *state,
                                  void **resp_payload, uint32_t *resp_size)
{
    bus_context_t *ctx = malloc(sizeof(*ctx));
    if (!ctx) return DRM_STATUS_ERROR;
    *ctx = state->context;
    *resp_payload = ctx;
    *resp_size = sizeof(*ctx);
    return DRM_STATUS_OK;
}

static int find_proc_by_name(drm_state_t *state, const char *name)
{
    for (int i = 0; i < state->proc_count; i++) {
        if (state->procs[i].registered &&
            strncmp(state->procs[i].name, name, DRM_NAME_MAX) == 0)
            return i;
    }
    return -1;
}

static int find_free_slot(drm_state_t *state)
{
    for (int i = 0; i < DRM_MAX_PROCESSES; i++) {
        if (!state->procs[i].registered)
            return i;
    }
    return -1;
}

static uint8_t handle_register(drm_state_t *state,
                               const void *payload, uint32_t payload_size,
                               void **resp_payload, uint32_t *resp_size)
{
    if (payload_size < sizeof(drm_register_t))
        return DRM_STATUS_INVALID;

    const drm_register_t *req = (const drm_register_t *)payload;

    /* Check if already registered */
    int existing = find_proc_by_name(state, req->name);
    if (existing >= 0) {
        /* Update PID and priority */
        drm_process_t *p = &state->procs[existing];
        p->pid = (pid_t)req->pid;
        p->target_priority = req->initial_priority;
        p->manual_priority = req->initial_priority;
        p->auto_throttled = 0;
        /* A simulated entry (pid 0) may be taken over by the real process:
         * make sure its scope exists, move the PID in, and force the limits
         * to be written again on the next pass. */
        if (req->pid > 0) {
            drm_cgroup_create_scope(req->name);
            drm_cgroup_add_pid(req->name, (pid_t)req->pid);
            p->current_priority = (req->initial_priority == PROC_PRIO_FROZEN)
                                      ? PROC_PRIO_IDLE : PROC_PRIO_FROZEN;
        }
        drm_log("re-registered '%s' pid=%d prio=%s",
                p->name, req->pid,
                drm_priority_name(req->initial_priority));

        drm_register_resp_t *resp = calloc(1, sizeof(*resp));
        if (!resp) return DRM_STATUS_ERROR;
        resp->status = DRM_STATUS_OK;
        resp->assigned_priority = req->initial_priority;
        snprintf(resp->cgroup_scope, DRM_SCOPE_MAX, "%s", p->cgroup_scope);
        *resp_payload = resp;
        *resp_size = sizeof(*resp);
        return DRM_STATUS_OK;
    }

    /* Find free slot */
    int idx = find_free_slot(state);
    if (idx < 0) return DRM_STATUS_FULL;

    drm_process_t *p = &state->procs[idx];
    memset(p, 0, sizeof(*p));

    snprintf(p->name, DRM_NAME_MAX, "%s", req->name);
    p->pid = (pid_t)req->pid;
    p->current_priority = PROC_PRIO_FROZEN; /* will trigger apply */
    p->target_priority = req->initial_priority;
    p->manual_priority = req->initial_priority;
    p->flags = req->flags;
    p->registered = 1;
    snprintf(p->cgroup_scope, DRM_SCOPE_MAX,
             "telemetry.slice/%s.scope", req->name);

    /* Initialize default profiles */
    drm_init_default_profiles(p->profiles);

    /* Update proc count */
    if (idx >= state->proc_count)
        state->proc_count = idx + 1;

    /* Create cgroup scope and add PID (skip for simulated processes) */
    if (req->pid > 0) {
        drm_cgroup_create_scope(req->name);
        drm_cgroup_add_pid(req->name, (pid_t)req->pid);
    }

    drm_log("registered '%s' pid=%d prio=%s slot=%d",
            req->name, req->pid,
            drm_priority_name(req->initial_priority), idx);

    /* Build response */
    drm_register_resp_t *resp = calloc(1, sizeof(*resp));
    if (!resp) return DRM_STATUS_ERROR;
    resp->status = DRM_STATUS_OK;
    resp->assigned_priority = req->initial_priority;
    snprintf(resp->cgroup_scope, DRM_SCOPE_MAX, "%s", p->cgroup_scope);
    *resp_payload = resp;
    *resp_size = sizeof(*resp);
    return DRM_STATUS_OK;
}

static uint8_t handle_unregister(drm_state_t *state,
                                 const void *payload, uint32_t payload_size)
{
    if (payload_size < sizeof(drm_unregister_t))
        return DRM_STATUS_INVALID;

    const drm_unregister_t *req = (const drm_unregister_t *)payload;
    int idx = find_proc_by_name(state, req->name);
    if (idx < 0) return DRM_STATUS_NOT_FOUND;

    drm_process_t *p = &state->procs[idx];

    /* Cannot unregister ALWAYS_ON processes */
    if (p->flags & DRM_PROC_FLAG_ALWAYS_ON)
        return DRM_STATUS_DENIED;

    drm_log("unregistered '%s' pid=%d", p->name, (int)p->pid);
    p->registered = 0;
    p->pid = 0;

    return DRM_STATUS_OK;
}

static uint8_t handle_heartbeat(drm_state_t *state,
                                const void *payload, uint32_t payload_size)
{
    if (payload_size < sizeof(drm_heartbeat_t))
        return DRM_STATUS_INVALID;

    const drm_heartbeat_t *hb = (const drm_heartbeat_t *)payload;

    /* Find process by PID */
    for (int i = 0; i < state->proc_count; i++) {
        drm_process_t *p = &state->procs[i];
        if (p->registered && p->pid == (pid_t)hb->pid) {
            p->last_heartbeat_ms = hb->timestamp_ms;
            p->cpu_usage_pct = hb->cpu_usage_pct;
            p->mem_current_bytes = hb->rss_bytes;
            return DRM_STATUS_OK;
        }
    }
    return DRM_STATUS_NOT_FOUND;
}

static uint8_t handle_set_priority(drm_state_t *state,
                                   const void *payload, uint32_t payload_size)
{
    if (payload_size < sizeof(drm_set_priority_t))
        return DRM_STATUS_INVALID;

    const drm_set_priority_t *req = (const drm_set_priority_t *)payload;

    int idx = find_proc_by_name(state, req->name);
    if (idx < 0) return DRM_STATUS_NOT_FOUND;

    drm_process_t *p = &state->procs[idx];

    if ((p->flags & DRM_PROC_FLAG_ALWAYS_ON) && req->priority != PROC_PRIO_ALWAYS_ON)
        return DRM_STATUS_DENIED;

    if (req->priority >= PROC_PRIO_COUNT)
        return DRM_STATUS_INVALID;

    drm_log("set_priority '%s': %s → %s (manual)",
            p->name,
            drm_priority_name(p->current_priority),
            drm_priority_name(req->priority));

    p->target_priority = req->priority;
    p->manual_priority = req->priority;
    p->auto_throttled = 0;  /* manual override clears auto state */
    return DRM_STATUS_OK;
}

static uint8_t handle_force_context(drm_state_t *state,
                                    const void *payload, uint32_t payload_size)
{
    if (payload_size < sizeof(bus_context_t))
        return DRM_STATUS_INVALID;

    const bus_context_t *ctx = (const bus_context_t *)payload;
    /* Log only meaningful context changes (doors/motion/incident), not speed ticks */
    int changed = (state->context.doors_open != ctx->doors_open ||
                   state->context.motion_state != ctx->motion_state ||
                   state->context.incident_active != ctx->incident_active);

    state->context = *ctx;
    state->context_changed = 1;

    if (changed)
        drm_log("context: doors=%s motion=%d speed=%.1f incident=%d",
                ctx->doors_open ? "OPEN" : "closed",
                ctx->motion_state,
                (double)ctx->speed_kmh,
                ctx->incident_active);

    return DRM_STATUS_OK;
}

static uint8_t handle_trigger_incident(drm_state_t *state,
                                       const void *payload, uint32_t payload_size)
{
    if (payload_size < sizeof(drm_incident_trigger_t))
        return DRM_STATUS_INVALID;

    const drm_incident_trigger_t *inc = (const drm_incident_trigger_t *)payload;

    state->context.incident_active = 1;
    state->context.incident_severity = inc->severity;
    state->context.incident_start_ms = now_ms();
    state->context_changed = 1;
    state->incident_count++;

    drm_log("INCIDENT triggered: severity=%d source=%d desc='%.64s'",
            inc->severity, inc->source, inc->description);

    return DRM_STATUS_OK;
}

static uint8_t handle_resolve_incident(drm_state_t *state)
{
    if (!state->context.incident_active)
        return DRM_STATUS_OK;

    state->context.incident_active = 0;
    state->context.incident_severity = 0;
    state->context_changed = 1;

    drm_log("incident resolved");
    return DRM_STATUS_OK;
}

/* ── Dispatch ────────────────────────────────────────────────────── */

uint8_t drm_dispatch_command(drm_state_t *state,
                             uint8_t command,
                             const void *payload,
                             uint32_t payload_size,
                             void **resp_payload,
                             uint32_t *resp_size)
{
    *resp_payload = NULL;
    *resp_size = 0;

    switch (command) {
    case DRM_CMD_GET_STATE:
        return handle_get_state(state, resp_payload, resp_size);

    case DRM_CMD_GET_PROCESSES:
        return handle_get_processes(state, resp_payload, resp_size);

    case DRM_CMD_GET_CONTEXT:
        return handle_get_context(state, resp_payload, resp_size);

    case DRM_CMD_REGISTER:
        return handle_register(state, payload, payload_size,
                               resp_payload, resp_size);

    case DRM_CMD_UNREGISTER:
        return handle_unregister(state, payload, payload_size);

    case DRM_CMD_HEARTBEAT:
        return handle_heartbeat(state, payload, payload_size);

    case DRM_CMD_SET_PRIORITY:
        return handle_set_priority(state, payload, payload_size);

    case DRM_CMD_FORCE_CONTEXT:
        return handle_force_context(state, payload, payload_size);

    case DRM_CMD_TRIGGER_INCIDENT:
        return handle_trigger_incident(state, payload, payload_size);

    case DRM_CMD_RESOLVE_INCIDENT:
        return handle_resolve_incident(state);

    default:
        drm_log("unknown command: 0x%02X", command);
        return DRM_STATUS_INVALID;
    }
}

/* ── Priority application (§6.3) ─────────────────────────────────── */

void drm_apply_pending_priorities(drm_state_t *state)
{
    for (int i = 0; i < state->proc_count; i++) {
        drm_process_t *p = &state->procs[i];
        if (!p->registered) continue;
        if (p->current_priority == p->target_priority) continue;

        drm_resource_profile_t *prof = &p->profiles[p->target_priority];

        /* Apply resource enforcement (skip simulated processes with no real PID).
           PID must be > 1 to avoid affecting init or process group 0. */
        if (p->pid > 1) {
            /* 1. Try cgroup v2 enforcement (works on Jetson) */
            int cg_ok = 0;
            if (p->target_priority == PROC_PRIO_FROZEN) {
                cg_ok = (drm_cgroup_freeze(p->name, true) == 0);
            } else {
                if (p->current_priority == PROC_PRIO_FROZEN)
                    drm_cgroup_freeze(p->name, false);
                cg_ok = (drm_cgroup_write_limits(p->name, prof) == 0);
            }

            /* 2. Fallback: nice + SIGSTOP/SIGCONT (works on any Linux) */
            if (!cg_ok) {
                if (p->target_priority == PROC_PRIO_FROZEN) {
                    kill(p->pid, SIGSTOP);
                } else {
                    if (p->current_priority == PROC_PRIO_FROZEN)
                        kill(p->pid, SIGCONT);

                    /* Map priority to nice value (-20..19) */
                    int nice_val;
                    switch (p->target_priority) {
                        case PROC_PRIO_ALWAYS_ON: nice_val = -15; break;
                        case PROC_PRIO_CRITICAL:  nice_val = -10; break;
                        case PROC_PRIO_HIGH:      nice_val = -5;  break;
                        case PROC_PRIO_MEDIUM:    nice_val =  0;  break;
                        case PROC_PRIO_LOW:       nice_val =  5;  break;
                        case PROC_PRIO_BACKGROUND: nice_val = 15; break;
                        case PROC_PRIO_IDLE:      nice_val = 19;  break;
                        default:                  nice_val =  0;  break;
                    }
                    if (setpriority(PRIO_PROCESS, p->pid, nice_val) < 0)
                        drm_log("setpriority(%d, %d) failed: %s",
                                (int)p->pid, nice_val, strerror(errno));
                }
            }
        }

        /* Note: no SIGUSR1 notification — our processes don't handle it,
           and the default action (terminate) would kill them. */

        drm_log("priority '%s': %s → %s",
                p->name,
                drm_priority_name(p->current_priority),
                drm_priority_name(p->target_priority));

        p->current_priority = p->target_priority;
        state->priority_changes++;
    }
}

/* ── Metrics polling ─────────────────────────────────────────────── */

void drm_poll_metrics(drm_state_t *state)
{
    for (int i = 0; i < state->proc_count; i++) {
        drm_process_t *p = &state->procs[i];
        if (!p->registered) continue;
        if (p->current_priority == PROC_PRIO_FROZEN) continue;
        if (p->pid == 0) continue;  /* simulated process — no cgroup */

        /* Read memory.current */
        uint64_t mem = 0;
        if (drm_cgroup_read_memory_current(p->name, &mem) == 0)
            p->mem_current_bytes = mem;

        /* Read cpu.stat → usage_usec and compute CPU% from delta */
        uint64_t cpu_usec = 0;
        if (drm_cgroup_read_cpu_usage(p->name, &cpu_usec) == 0) {
            uint64_t t_now = now_ms();
            if (p->prev_poll_ms > 0 && t_now > p->prev_poll_ms) {
                uint64_t dt_ms = t_now - p->prev_poll_ms;
                uint64_t du = cpu_usec - p->prev_cpu_usec;
                /* du is microseconds of CPU time across all cores;
                   dt_ms*1000 converts wall-clock to microseconds.
                   Result: 100% = 1 full core, 800% = 8 cores. */
                p->cpu_usage_pct = (float)du / (float)(dt_ms * 1000) * 100.0f;
                if (p->cpu_usage_pct < 0.0f) p->cpu_usage_pct = 0.0f;
            }
            p->prev_cpu_usec = cpu_usec;
            p->prev_poll_ms = t_now;
        }
    }
}

/* ── Reactive CPU budget enforcement (Phase 2) ───────────────────── */

#define DRM_HIGH_CPU_PCT    90   /* % of total budget → start demoting    */
#define DRM_LOW_CPU_PCT     70   /* % of total budget → start restoring   */
#define DRM_THROTTLE_COOLDOWN 3  /* poll cycles between actions (~1.5s)   */

static int throttle_cooldown = 0;

void drm_enforce_budgets(drm_state_t *state)
{
    if (throttle_cooldown > 0) {
        throttle_cooldown--;
        return;
    }

    /* Sum actual CPU usage across all active processes */
    float total_cpu = 0.0f;
    for (int i = 0; i < state->proc_count; i++) {
        drm_process_t *p = &state->procs[i];
        if (!p->registered || p->pid == 0) continue;
        if (p->current_priority == PROC_PRIO_FROZEN) continue;
        total_cpu += p->cpu_usage_pct;
    }

    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpu < 1) ncpu = 8;
    float high_thresh = (float)ncpu * DRM_HIGH_CPU_PCT;  /* e.g. 720% */
    float low_thresh  = (float)ncpu * DRM_LOW_CPU_PCT;   /* e.g. 560% */

    if (total_cpu > high_thresh) {
        /* ── Overloaded: demote the lowest-priority eligible process ─── */
        int victim = -1;
        uint8_t victim_prio = PROC_PRIO_COUNT;

        for (int i = 0; i < state->proc_count; i++) {
            drm_process_t *p = &state->procs[i];
            if (!p->registered || p->pid == 0) continue;
            if (p->current_priority <= PROC_PRIO_IDLE) continue;
            if (p->current_priority == PROC_PRIO_ALWAYS_ON) continue;
            if (p->flags & DRM_PROC_FLAG_ALWAYS_ON) continue;

            /* Pick the process with the lowest current priority
               (least important, demote first) */
            if (p->current_priority < victim_prio) {
                victim_prio = p->current_priority;
                victim = i;
            }
        }

        if (victim >= 0) {
            drm_process_t *v = &state->procs[victim];
            uint8_t new_prio = v->current_priority - 1;
            if (new_prio < PROC_PRIO_IDLE) new_prio = PROC_PRIO_IDLE;

            drm_log("CPU OVERLOAD (%.0f%% > %.0f%%): auto-demoting '%s' %s → %s",
                    (double)total_cpu, (double)high_thresh,
                    v->name,
                    drm_priority_name(v->current_priority),
                    drm_priority_name(new_prio));

            v->target_priority = new_prio;
            v->auto_throttled = 1;
            throttle_cooldown = DRM_THROTTLE_COOLDOWN;
        }

    } else if (total_cpu < low_thresh) {
        /* ── Under-loaded: restore one auto-throttled process ────────── */
        int candidate = -1;
        uint8_t cand_prio = PROC_PRIO_COUNT;

        for (int i = 0; i < state->proc_count; i++) {
            drm_process_t *p = &state->procs[i];
            if (!p->registered) continue;
            if (!p->auto_throttled) continue;
            if (p->current_priority >= p->manual_priority) {
                /* Already restored to manual — clear flag */
                p->auto_throttled = 0;
                continue;
            }

            /* Pick the auto-throttled process closest to its manual
               priority (highest current_priority = least demoted) */
            if (candidate < 0 || p->current_priority > cand_prio) {
                cand_prio = p->current_priority;
                candidate = i;
            }
        }

        if (candidate >= 0) {
            drm_process_t *c = &state->procs[candidate];
            uint8_t new_prio = c->current_priority + 1;
            if (new_prio > c->manual_priority) new_prio = c->manual_priority;

            drm_log("CPU OK (%.0f%% < %.0f%%): restoring '%s' %s → %s",
                    (double)total_cpu, (double)low_thresh,
                    c->name,
                    drm_priority_name(c->current_priority),
                    drm_priority_name(new_prio));

            c->target_priority = new_prio;
            if (new_prio >= c->manual_priority)
                c->auto_throttled = 0;
            throttle_cooldown = DRM_THROTTLE_COOLDOWN;
        }
    }
}

/* ── Main ────────────────────────────────────────────────────────── */

int main(int argc, char **argv)
{
    const char *socket_path = DRM_DEFAULT_SOCKET;

    /* Parse args */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc)
            socket_path = argv[++i];
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            fprintf(stderr,
                    "Usage: drm_manager [--socket PATH]\n"
                    "  --socket PATH   Unix socket path (default: %s)\n",
                    DRM_DEFAULT_SOCKET);
            return 0;
        }
    }

    /* Override socket path from env */
    const char *env_sock = getenv("DRM_SOCKET");
    if (env_sock) socket_path = env_sock;

    /* Signals */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGPIPE, SIG_IGN);

    drm_log("DRM Manager starting (pid=%d)", (int)getpid());

    /* Initialize state */
    drm_state_t state;
    memset(&state, 0, sizeof(state));
    state.start_time_ms = now_ms();

    /* Initialize cgroup hierarchy */
    if (drm_cgroup_init() < 0) {
        drm_log("WARNING: cgroup init failed — running without cgroup enforcement");
        drm_log("(requires root or cgroup delegation)");
    }

    /* Create IPC server */
    drm_ipc_server_t *ipc = drm_ipc_create(socket_path, &state,
                                             drm_dispatch_command);
    if (!ipc) {
        drm_log("FATAL: cannot create IPC server on %s", socket_path);
        return 1;
    }

    /* Main event loop */
    drm_log("entering main loop (poll interval 500ms)");

    uint64_t last_metrics_ms = 0;

    while (g_running) {
        /* Process IPC events (non-blocking, handles accept + dispatch) */
        int ipc_fd = drm_ipc_get_fd(ipc);
        struct epoll_event ev;
        int n = epoll_wait(ipc_fd, &ev, 1, 500);  /* 500ms timeout */

        if (n > 0) {
            drm_ipc_process(ipc);
        } else if (n < 0 && errno != EINTR) {
            drm_log("epoll_wait error: %s", strerror(errno));
        }

        /* Apply any pending priority changes */
        drm_apply_pending_priorities(&state);

        /* Poll cgroup metrics + enforce budgets every ~500ms */
        uint64_t t = now_ms();
        if (t - last_metrics_ms >= 500) {
            drm_poll_metrics(&state);
            drm_enforce_budgets(&state);
            last_metrics_ms = t;
        }
    }

    /* Cleanup */
    drm_log("shutting down...");
    drm_ipc_destroy(ipc);
    drm_log("DRM Manager stopped");

    return 0;
}
