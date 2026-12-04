/*
 * drm_cgroup.c — cgroups v2 operations for DRM
 *
 * All operations are on /sys/fs/cgroup/telemetry.slice/{scope}.scope/
 * Requires root or appropriate cgroup delegation.
 *
 * See DRM_SPECIFICATION.md §6 for hierarchy and file descriptions.
 */

#include "drm_cgroup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <inttypes.h>

/* ── Logging ─────────────────────────────────────────────────────── */

#define DRM_LOG_PREFIX "[drm_cgroup] "

#define drm_log(fmt, ...) \
    fprintf(stderr, DRM_LOG_PREFIX fmt "\n", ##__VA_ARGS__)

#define drm_err(fmt, ...) \
    fprintf(stderr, DRM_LOG_PREFIX "ERROR: " fmt ": %s\n", ##__VA_ARGS__, strerror(errno))

/* ── Helpers ─────────────────────────────────────────────────────── */

/* Build path: DRM_CGROUP_BASE/{scope_name}.scope/{file} */
static int build_path(char *buf, size_t bufsz,
                      const char *scope_name, const char *file)
{
    int n;
    if (file)
        n = snprintf(buf, bufsz, "%s/%s.scope/%s",
                     DRM_CGROUP_BASE, scope_name, file);
    else
        n = snprintf(buf, bufsz, "%s/%s.scope",
                     DRM_CGROUP_BASE, scope_name);

    if (n < 0 || (size_t)n >= bufsz) {
        drm_log("path too long for scope '%s'", scope_name);
        return -1;
    }
    return 0;
}

/* Write a string to a cgroup file. Returns 0 on success, -1 on error. */
static int cgroup_write(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) {
        drm_err("open %s", path);
        return -1;
    }

    size_t len = strlen(value);
    ssize_t written = write(fd, value, len);
    close(fd);

    if (written < 0) {
        drm_err("write %s ← \"%s\"", path, value);
        return -1;
    }
    if ((size_t)written != len) {
        drm_log("short write %s: %zd/%zu", path, written, len);
        return -1;
    }

    return 0;
}

/* Read file contents into buf. Returns bytes read or -1 on error. */
static ssize_t cgroup_read(const char *path, char *buf, size_t bufsz)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        drm_err("open %s", path);
        return -1;
    }

    ssize_t n = read(fd, buf, bufsz - 1);
    close(fd);

    if (n < 0) {
        drm_err("read %s", path);
        return -1;
    }
    buf[n] = '\0';
    return n;
}

/* Create directory if it doesn't exist. Returns 0 on success. */
static int ensure_dir(const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        if (S_ISDIR(st.st_mode))
            return 0;
        drm_log("%s exists but is not a directory", path);
        return -1;
    }

    if (mkdir(path, 0755) < 0) {
        drm_err("mkdir %s", path);
        return -1;
    }
    return 0;
}

/* Enable cpu and memory controllers on a cgroup directory */
static int enable_controllers(const char *dir_path)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/cgroup.subtree_control", dir_path);
    return cgroup_write(path, "+cpu +memory");
}

/* ── Public API ──────────────────────────────────────────────────── */

int drm_cgroup_init(void)
{
    drm_log("initializing cgroup hierarchy at %s", DRM_CGROUP_BASE);

    /* Create telemetry.slice/ */
    if (ensure_dir(DRM_CGROUP_BASE) < 0)
        return -1;

    /* Enable controllers on parent so children can use them.
     * First enable on /sys/fs/cgroup/ (parent of telemetry.slice) */
    if (enable_controllers("/sys/fs/cgroup") < 0) {
        drm_log("warning: could not enable controllers on /sys/fs/cgroup "
                "(may already be enabled or require delegation)");
        /* Non-fatal: controllers may already be enabled */
    }

    /* Enable on telemetry.slice/ for per-scope control */
    if (enable_controllers(DRM_CGROUP_BASE) < 0) {
        drm_log("warning: could not enable controllers on %s", DRM_CGROUP_BASE);
    }

    drm_log("cgroup hierarchy ready");
    return 0;
}

int drm_cgroup_create_scope(const char *scope_name)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, NULL) < 0)
        return -1;

    if (ensure_dir(path) < 0)
        return -1;

    /* Disable swap for all scopes (Jetson has no swap) */
    char swap_path[576];
    snprintf(swap_path, sizeof(swap_path), "%s/memory.swap.max", path);
    /* Ignore errors — swap controller might not be available */
    cgroup_write(swap_path, "0");

    drm_log("scope created: %s.scope", scope_name);
    return 0;
}

int drm_cgroup_destroy_scope(const char *scope_name)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, NULL) < 0)
        return -1;

    if (rmdir(path) < 0) {
        drm_err("rmdir %s", path);
        return -1;
    }

    drm_log("scope destroyed: %s.scope", scope_name);
    return 0;
}

int drm_cgroup_add_pid(const char *scope_name, pid_t pid)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "cgroup.procs") < 0)
        return -1;

    char val[32];
    snprintf(val, sizeof(val), "%d", (int)pid);

    if (cgroup_write(path, val) < 0)
        return -1;

    drm_log("pid %d → %s.scope", (int)pid, scope_name);
    return 0;
}

/* ── Resource limits ─────────────────────────────────────────────── */

int drm_cgroup_write_cpu(const char *scope_name,
                         uint32_t quota_us, uint32_t period_us)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "cpu.max") < 0)
        return -1;

    char val[64];
    if (quota_us == 0)
        snprintf(val, sizeof(val), "max %u", period_us);
    else
        snprintf(val, sizeof(val), "%u %u", quota_us, period_us);

    return cgroup_write(path, val);
}

int drm_cgroup_write_weight(const char *scope_name, uint16_t weight)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "cpu.weight") < 0)
        return -1;

    char val[16];
    snprintf(val, sizeof(val), "%u", (unsigned)weight);

    return cgroup_write(path, val);
}

int drm_cgroup_write_memory(const char *scope_name, uint64_t max_bytes)
{
    /* The priority's memory figure is written as memory.high, a soft limit:
     * above it the kernel reclaims and throttles the group but does not kill
     * it. memory.max (the OOM-kill limit) is left at "max". A hard limit
     * killed exports (about 1.2 GB for 720p) running at LOW (512 MB). */
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "memory.high") < 0)
        return -1;

    char val[32];
    if (max_bytes == 0)
        snprintf(val, sizeof(val), "max");
    else
        snprintf(val, sizeof(val), "%" PRIu64, max_bytes);

    int rc = cgroup_write(path, val);

    char maxpath[512];
    if (build_path(maxpath, sizeof(maxpath), scope_name, "memory.max") == 0)
        (void)cgroup_write(maxpath, "max");
    return rc;
}

int drm_cgroup_write_swap(const char *scope_name, uint64_t max_bytes)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "memory.swap.max") < 0)
        return -1;

    char val[32];
    if (max_bytes == 0)
        snprintf(val, sizeof(val), "0");
    else
        snprintf(val, sizeof(val), "%" PRIu64, max_bytes);

    return cgroup_write(path, val);
}

int drm_cgroup_write_limits(const char *scope_name,
                            const drm_resource_profile_t *profile)
{
    int rc = 0;

    if (drm_cgroup_write_cpu(scope_name,
                             profile->cpu_quota_us,
                             profile->cpu_period_us) < 0)
        rc = -1;

    if (profile->cpu_weight > 0) {
        if (drm_cgroup_write_weight(scope_name, profile->cpu_weight) < 0)
            rc = -1;
    }

    /* Memory is not limited: the priority's memory figure is a budget for
     * accounting (and the figure shown for simulated processes). A real
     * process such as an export needs memory in proportion to its work
     * (1-2 GB for a 720p minute); a hard limit OOM-killed it and a soft
     * limit (memory.high) stalled it in constant reclaim. Clear any limit a
     * previous version left behind. */
    if (drm_cgroup_write_memory(scope_name, 0) < 0)
        rc = -1;

    return rc;
}

int drm_cgroup_freeze(const char *scope_name, bool freeze)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "cgroup.freeze") < 0)
        return -1;

    int rc = cgroup_write(path, freeze ? "1" : "0");
    if (rc == 0)
        drm_log("%s.scope %s", scope_name, freeze ? "FROZEN" : "UNFROZEN");
    return rc;
}

/* ── Metrics ─────────────────────────────────────────────────────── */

int drm_cgroup_read_cpu_usage(const char *scope_name, uint64_t *usage_usec)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "cpu.stat") < 0)
        return -1;

    char buf[1024];
    if (cgroup_read(path, buf, sizeof(buf)) < 0)
        return -1;

    /*
     * cpu.stat format:
     *   usage_usec 12345678
     *   user_usec 1234567
     *   system_usec 1234567
     *   ...
     */
    const char *p = strstr(buf, "usage_usec ");
    if (!p) {
        drm_log("usage_usec not found in %s", path);
        return -1;
    }

    *usage_usec = strtoull(p + 11, NULL, 10);
    return 0;
}

int drm_cgroup_read_memory_current(const char *scope_name, uint64_t *bytes)
{
    char path[512];
    if (build_path(path, sizeof(path), scope_name, "memory.current") < 0)
        return -1;

    char buf[64];
    if (cgroup_read(path, buf, sizeof(buf)) < 0)
        return -1;

    *bytes = strtoull(buf, NULL, 10);
    return 0;
}
