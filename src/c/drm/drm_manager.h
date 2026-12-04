/*
 * drm_manager.h — DRM manager: main loop, initialization, command dispatch
 *
 * Standalone process that manages per-process cgroup resources.
 * See DRM_SPECIFICATION.md §1-§6 for architecture.
 */
#ifndef DRM_MANAGER_H
#define DRM_MANAGER_H

#include "drm_types.h"
#include "drm_protocol.h"
#include "drm_cgroup.h"
#include "drm_ipc_server.h"

/* ── Default resource profiles per priority level (§5.3) ──────── */

/*
 * Initialize default resource profiles for a process.
 * These can be overridden by config or registration payload.
 *
 * Profiles are per-priority-level; when a process changes priority,
 * the corresponding profile is applied to its cgroup scope.
 */
void drm_init_default_profiles(drm_resource_profile_t profiles[PROC_PRIO_COUNT]);

/* ── Command dispatch ────────────────────────────────────────────── */

/*
 * Main command handler — dispatches IPC commands to specific handlers.
 * Used as drm_cmd_handler_t callback for drm_ipc_server.
 */
uint8_t drm_dispatch_command(drm_state_t *state,
                             uint8_t command,
                             const void *payload,
                             uint32_t payload_size,
                             void **resp_payload,
                             uint32_t *resp_size);

/* ── Priority application ────────────────────────────────────────── */

/*
 * Apply pending priority changes (target != current) for all processes.
 * Writes cgroup limits and sends SIGUSR1 to the process.
 */
void drm_apply_pending_priorities(drm_state_t *state);

/* ── Metrics polling ─────────────────────────────────────────────── */

/*
 * Read cpu.stat and memory.current from cgroups for all registered processes.
 * Updates cpu_usage_pct and mem_current_bytes in drm_process_t.
 */
void drm_poll_metrics(drm_state_t *state);

/* ── Reactive budget enforcement (Phase 2) ─────────────────────── */

/*
 * Auto-demote processes when total CPU exceeds threshold,
 * auto-restore when load drops below lower threshold.
 * Called after drm_poll_metrics() in the main loop.
 */
void drm_enforce_budgets(drm_state_t *state);

#endif /* DRM_MANAGER_H */
