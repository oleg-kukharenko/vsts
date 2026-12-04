/*
 * drm_cgroup.h — cgroups v2 operations for DRM
 *
 * Creates and manages per-process cgroup scopes under telemetry.slice/.
 * See DRM_SPECIFICATION.md §6 for hierarchy details.
 */
#ifndef DRM_CGROUP_H
#define DRM_CGROUP_H

#include <stdint.h>
#include <stdbool.h>
#include <sys/types.h>
#include "drm_types.h"

/* Base path for cgroup hierarchy */
#define DRM_CGROUP_BASE "/sys/fs/cgroup/telemetry.slice"

/* ── Initialization / cleanup ────────────────────────────────────── */

/*
 * Create telemetry.slice/ and enable cpu+memory controllers.
 * Returns 0 on success, -1 on error.
 */
int drm_cgroup_init(void);

/*
 * Remove a scope directory (rmdir, non-recursive).
 * Scope must be empty (no processes) before calling.
 */
int drm_cgroup_destroy_scope(const char *scope_name);

/* ── Scope management ────────────────────────────────────────────── */

/*
 * Create {scope_name}.scope/ under telemetry.slice/ and enable controllers.
 * Idempotent: returns 0 if scope already exists.
 */
int drm_cgroup_create_scope(const char *scope_name);

/*
 * Move a process into a scope by writing PID to cgroup.procs.
 */
int drm_cgroup_add_pid(const char *scope_name, pid_t pid);

/* ── Resource limits ─────────────────────────────────────────────── */

/*
 * Write cpu.max: "quota_us period_us" (0 quota = "max period_us").
 */
int drm_cgroup_write_cpu(const char *scope_name,
                         uint32_t quota_us, uint32_t period_us);

/*
 * Write cpu.weight (1-10000).
 */
int drm_cgroup_write_weight(const char *scope_name, uint16_t weight);

/*
 * Write memory.max in bytes (0 = "max" = unlimited).
 */
int drm_cgroup_write_memory(const char *scope_name, uint64_t max_bytes);

/*
 * Write memory.swap.max (typically 0 to disable swap).
 */
int drm_cgroup_write_swap(const char *scope_name, uint64_t max_bytes);

/*
 * Apply a full resource profile to a scope.
 * Convenience wrapper: writes cpu.max, cpu.weight, memory.max.
 */
int drm_cgroup_write_limits(const char *scope_name,
                            const drm_resource_profile_t *profile);

/*
 * Freeze/unfreeze a scope (cgroup.freeze = 1/0).
 */
int drm_cgroup_freeze(const char *scope_name, bool freeze);

/* ── Metrics ─────────────────────────────────────────────────────── */

/* CPU usage in microseconds (from cpu.stat: usage_usec) */
int drm_cgroup_read_cpu_usage(const char *scope_name, uint64_t *usage_usec);

/* Current memory usage in bytes (from memory.current) */
int drm_cgroup_read_memory_current(const char *scope_name, uint64_t *bytes);

#endif /* DRM_CGROUP_H */
