/*
 * drm_mqtt_publisher.c — DRM→MQTT bridge with real process monitoring
 *
 * Background thread:
 *  1. Polls DRM manager via IPC for state/context (every 500ms)
 *  2. Scans /proc for real processes — CPU% and RAM (every 2s)
 *  3. Queries DRM manager for registered processes (scenario-driven)
 *  4. Merges real + DRM data and publishes as JSON to MQTT (QoS 1)
 *
 * Also provides drm_mqtt_publish_log() and drm_mqtt_publish_scenario()
 * for the scenario engine (thread-safe via mosquitto_publish).
 */

#define DRM_CLIENT_IMPLEMENTATION
#include "drm_client.h"

#include "drm_mqtt_publisher.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <ctype.h>
#include <zlib.h>

#define DRM_POLL_INTERVAL_MS   500
#define DRM_TICK_SLEEP_MS      100
#define PROC_SCAN_INTERVAL_MS  500    /* /proc scan every 500ms — fast process discovery */

/* ------------------------------------------------------------------ */
/*  Helpers                                                            */
/* ------------------------------------------------------------------ */

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void build_topic(char *buf, size_t len,
                         const char *device_id, const char *suffix) {
    snprintf(buf, len, "telemetry/%s/%s", device_id, suffix);
}

static void publish_json_qos1(struct mosquitto *mosq,
                                const char *topic, char *json_str) {
    if (!json_str) return;
    int json_len = (int)strlen(json_str);
    int rc;

    if (json_len > 128) {
        uLongf comp_len = compressBound((uLong)json_len);
        uint8_t *comp = malloc(comp_len);
        if (comp && compress(comp, &comp_len, (const uint8_t *)json_str, (uLong)json_len) == Z_OK
            && (int)comp_len < json_len) {
            rc = mosquitto_publish(mosq, NULL, topic, (int)comp_len, comp, 1, false);
            free(comp);
            free(json_str);
            if (rc != 0)
                fprintf(stderr, "[WARN] drm publish(%s) failed: rc=%d\n", topic, rc);
            return;
        }
        free(comp);
    }

    rc = mosquitto_publish(mosq, NULL, topic, json_len, json_str, 1, false);
    if (rc != 0)
        fprintf(stderr, "[WARN] drm publish(%s) failed: rc=%d\n", topic, rc);
    free(json_str);
}

/* ------------------------------------------------------------------ */
/*  System-wide CPU/RAM from /proc/stat and /proc/meminfo              */
/* ------------------------------------------------------------------ */

// All g_prev_/g_system_* are accessed exclusively from the publisher thread — no mutex needed
static uint64_t g_prev_cpu_total = 0;
static uint64_t g_prev_cpu_idle  = 0;
static int      g_num_cpus       = 0;
static float    g_system_cpu_pct  = 0.0f;  /* total system CPU% (all cores) */
static float    g_system_mem_used_mb = 0.0f;
static float    g_system_mem_total_mb = 0.0f;
static float    g_system_gpu_pct = 0.0f;     /* system-wide GPU% from sysfs */
static uint64_t g_prev_sys_io_kb = 0;
static uint64_t g_prev_sys_io_ms = 0;
static float    g_system_io_mbps = 0.0f;     /* system-wide disk I/O MB/s */

/* Read /proc/stat first line → compute total CPU% across all cores */
static void update_system_cpu(void) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return;

    char line[256];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }
    fclose(f);

    uint64_t user, nice, sys, idle, iowait, irq, softirq, steal;
    if (sscanf(line, "cpu %lu %lu %lu %lu %lu %lu %lu %lu",
               &user, &nice, &sys, &idle, &iowait,
               &irq, &softirq, &steal) < 8) return;

    uint64_t total = user + nice + sys + idle + iowait + irq + softirq + steal;
    uint64_t idle_all = idle + iowait;

    if (g_prev_cpu_total > 0) {
        uint64_t dt = total - g_prev_cpu_total;
        uint64_t di = idle_all - g_prev_cpu_idle;
        if (dt > 0)
            g_system_cpu_pct = (float)(dt - di) / (float)dt * 100.0f;
    }
    g_prev_cpu_total = total;
    g_prev_cpu_idle  = idle_all;

    if (g_num_cpus == 0) {
        g_num_cpus = (int)sysconf(_SC_NPROCESSORS_ONLN);
        if (g_num_cpus < 1) g_num_cpus = 1;
    }
}

/* Read /proc/meminfo → total and used memory in MB */
static void update_system_mem(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return;

    uint64_t mem_total = 0, mem_available = 0;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "MemTotal: %lu kB", &mem_total) == 1) continue;
        if (sscanf(line, "MemAvailable: %lu kB", &mem_available) == 1) break;
    }
    fclose(f);

    g_system_mem_total_mb = (float)mem_total / 1024.0f;
    g_system_mem_used_mb = (float)(mem_total - mem_available) / 1024.0f;
}

/* Read system-wide GPU busy % from sysfs (AMD amdgpu driver) */
static void update_system_gpu(void) {
    /* Try common paths for AMD GPU */
    static const char *paths[] = {
        "/sys/class/drm/card0/device/gpu_busy_percent",
        "/sys/class/drm/card1/device/gpu_busy_percent",
        NULL
    };
    for (int i = 0; paths[i]; i++) {
        FILE *f = fopen(paths[i], "r");
        if (!f) continue;
        int pct = 0;
        if (fscanf(f, "%d", &pct) == 1)
            g_system_gpu_pct = (float)pct;
        fclose(f);
        return;
    }
}

/* Read /proc/vmstat pgpgin+pgpgout → system-wide disk I/O in MB/s */
static void update_system_io(void) {
    FILE *f = fopen("/proc/vmstat", "r");
    if (!f) return;

    uint64_t pgpgin = 0, pgpgout = 0;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "pgpgin ", 7) == 0)
            pgpgin = strtoull(line + 7, NULL, 10);
        else if (strncmp(line, "pgpgout ", 8) == 0)
            pgpgout = strtoull(line + 8, NULL, 10);
    }
    fclose(f);

    uint64_t total_kb = pgpgin + pgpgout;
    uint64_t now = mono_ms();

    if (g_prev_sys_io_kb > 0 && total_kb >= g_prev_sys_io_kb
        && g_prev_sys_io_ms > 0) {
        uint64_t dt_ms = now - g_prev_sys_io_ms;
        if (dt_ms > 50) {
            uint64_t delta_kb = total_kb - g_prev_sys_io_kb;
            g_system_io_mbps = (float)((double)delta_kb / 1024.0
                              / ((double)dt_ms / 1000.0));
        }
    }
    g_prev_sys_io_kb = total_kb;
    g_prev_sys_io_ms = now;
}

/* ------------------------------------------------------------------ */
/*  Real process monitoring via /proc                                  */
/* ------------------------------------------------------------------ */

#define MAX_REAL_PROCS  16

typedef struct {
    const char *comm_prefix;   /* match against /proc/[pid]/comm */
    const char *display_name;  /* JSON name */
    uint8_t     default_prio;  /* PROC_PRIO_* when not registered with DRM */
} proc_template_t;

static const proc_template_t PROC_TEMPLATES[] = {
    /* ALL processes: real data from /proc only, no simulation.
       comm_prefix="" means DRM-registered only (scenario manages priority). */
    {"telemetry_poc",  "daemon",      PROC_PRIO_ALWAYS_ON},
    {"emitter_teleme", "emitter",    PROC_PRIO_ALWAYS_ON},
    {"emitter_video",  "video_emu",  PROC_PRIO_ALWAYS_ON},
    {"emitter_depth",  "depth_emu",  PROC_PRIO_LOW      },
    {"test_telemetr",  "test_client", PROC_PRIO_LOW      },
    {"mqtt_export",    "mqtt",        PROC_PRIO_HIGH     },
    {"video_export",   "export",      PROC_PRIO_LOW      },
    {"drm_manager",    "drm",         PROC_PRIO_ALWAYS_ON},
    {"passenger_co",   "counting",    PROC_PRIO_LOW      },
    {"",               "payment",     PROC_PRIO_IDLE     },
    {"",               "pose",        PROC_PRIO_IDLE     },
    {"",               "incident",    PROC_PRIO_IDLE     },
    {"",               "report",      PROC_PRIO_IDLE     },
};
#define NUM_TEMPLATES (sizeof(PROC_TEMPLATES) / sizeof(PROC_TEMPLATES[0]))

/* Two-machine stand: the camera emulator runs on CAMERA_EMULATOR_HOST, so it
   is never in this machine's /proc. Taken from the environment or from
   /etc/telemetry/network.env (the dashboard's Start does not export it).
   Read once: the setting changes only with a redeploy. */
static int camera_emulator_is_remote(void)
{
    static int cached = -1;
    if (cached >= 0) return cached;
    cached = 0;
    const char *env = getenv("CAMERA_EMULATOR_HOST");
    if (env && env[0]) return cached = 1;
    FILE *f = fopen("/etc/telemetry/network.env", "r");
    if (!f) return cached;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        const char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (strncmp(s, "export ", 7) == 0) s += 7;
        if (strncmp(s, "CAMERA_EMULATOR_HOST=", 21) != 0) continue;
        s += 21;
        if (*s == '"' || *s == '\'') s++;
        if (*s && *s != '"' && *s != '\'' && *s != '\n' && *s != '#') cached = 1;
    }
    fclose(f);
    return cached;
}

/* DRM manager may register processes under different names.
   Map those names to our display_name so merge works correctly. */
typedef struct {
    const char *drm_name;      /* name registered in DRM manager */
    const char *display_name;  /* our template display_name */
} drm_name_alias_t;

static const drm_name_alias_t DRM_NAME_ALIASES[] = {
    {"recording",    "daemon"},   /* DRM registers daemon as "recording" */
    {"daemon",       "daemon"},
    {"emitter",      "emitter"},
    {"video_emu",    "video_emu"},
    {"depth_emu",    "depth_emu"},
    {"test_client",  "test_client"},
    {"mqtt",         "mqtt"},
    {"export",       "export"},
    {"drm",          "drm"},
    {"counting",   "counting"},
    {"payment",    "payment"},
    {"pose",       "pose"},
    {"incident",   "incident"},
    {"report",     "report"},
};
#define NUM_ALIASES (sizeof(DRM_NAME_ALIASES) / sizeof(DRM_NAME_ALIASES[0]))

/* Resolve a DRM process name to our display_name via alias table.
   Returns display_name if alias found, NULL otherwise. */
static const char *resolve_drm_alias(const char *drm_name) {
    for (int i = 0; i < (int)NUM_ALIASES; i++) {
        if (strcmp(drm_name, DRM_NAME_ALIASES[i].drm_name) == 0)
            return DRM_NAME_ALIASES[i].display_name;
    }
    return NULL;
}

typedef struct {
    pid_t    pid;
    int      tmpl_idx;        /* index into PROC_TEMPLATES */
    uint64_t prev_cpu_ticks;  /* utime + stime (jiffies) */
    uint64_t prev_sample_ms;  /* monotonic time of last sample */
    float    cpu_pct;
    float    cpu_pct_smooth;  /* EMA-smoothed CPU% (-1 = not yet valid) */
    int      sample_count;    /* number of valid CPU samples (for fast initial EMA) */
    uint64_t rss_bytes;
    uint64_t prev_io_bytes;   /* previous read+write bytes from /proc/pid/io */
    float    io_mbps;         /* I/O rate in MB/s */
    uint64_t prev_gpu_ns;     /* previous GPU engine time (ns) from fdinfo */
    float    gpu_pct;         /* GPU utilization % (0-100) */
    int      alive;           /* found in latest scan */
} real_proc_t;

static real_proc_t g_real[MAX_REAL_PROCS];
static int         g_real_count = 0;
static uint64_t    g_last_scan_ms = 0;
static long        g_clk_tck = 0;
static long        g_page_size = 0;

/* ── Cached state (updated by DRM IPC or directly by scenario engine) ── */

/* Per-process DRM priority/weight cache — survives across ticks.
   When DRM IPC includes a process, cache its priority/weight.
   When DRM IPC does NOT include the process, use cached value
   instead of template default to prevent flickering. */
static uint8_t  g_cached_prio_per[NUM_TEMPLATES];
static uint16_t g_cached_weight_per[NUM_TEMPLATES];
static int      g_cached_prio_valid[NUM_TEMPLATES];

/* Per-template metrics cache — keep last known CPU/RAM.
   When process temporarily disappears from /proc, use cached
   values instead of emitting 0 (which causes bar flickering). */
static float g_cached_cpu_tmpl[NUM_TEMPLATES];
static float g_cached_mem_tmpl[NUM_TEMPLATES];
static int   g_cached_metrics_valid[NUM_TEMPLATES];

/* Cached bus context — for publish_drm_state() when DRM IPC fails. */
static bus_context_t g_cached_context;
static int           g_cached_context_valid = 1; /* always publish; defaults = stopped bus */
static uint32_t      g_priority_changes = 0;
static uint32_t      g_incident_count = 0;
static uint64_t      g_state_start_ms = 0;  /* for uptime */

/* ── Process tree scanning ─────────────────────────────────────────
   Scan /proc once → build pid/ppid/cpu/mem table.
   Then for each tracked process, walk descendants to sum CPU + RAM.
   This correctly accounts for child processes (e.g. FFmpeg spawned
   by video_export) that cutime/cstime miss while still running.
   ─────────────────────────────────────────────────────────────────── */

#define MAX_SYSTEM_PROCS 1024

typedef struct {
    pid_t    pid;
    pid_t    ppid;
    uint64_t utime;
    uint64_t stime;
    uint64_t rss_pages;
    uint64_t io_bytes;   /* read_bytes + write_bytes from /proc/pid/io */
} proc_info_t;

static proc_info_t g_proc_table[MAX_SYSTEM_PROCS];
static int         g_proc_table_count = 0;

/* Scan all /proc entries once, populate g_proc_table */
static void build_proc_table(void) {
    g_proc_table_count = 0;

    DIR *d = opendir("/proc");
    if (!d) return;

    struct dirent *de;
    while ((de = readdir(d)) != NULL && g_proc_table_count < MAX_SYSTEM_PROCS) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        pid_t pid = atoi(de->d_name);
        if (pid <= 0) continue;

        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/stat", pid);
        FILE *f = fopen(path, "r");
        if (!f) continue;

        char line[512];
        if (!fgets(line, sizeof(line), f)) { fclose(f); continue; }
        fclose(f);

        char *p = strrchr(line, ')');
        if (!p) continue;
        p += 2; /* skip ") " */

        /* Fields after ')': state(3) ppid(4) ... utime(14) stime(15) */
        int ppid;
        unsigned long utime, stime;
        int n = sscanf(p, "%*c %d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu",
                       &ppid, &utime, &stime);
        if (n < 3) continue;

        /* RSS from /proc/[pid]/statm */
        uint64_t rss_pages = 0;
        snprintf(path, sizeof(path), "/proc/%d/statm", pid);
        f = fopen(path, "r");
        if (f) {
            unsigned long sz, res;
            if (fscanf(f, "%lu %lu", &sz, &res) == 2)
                rss_pages = res;
            fclose(f);
        }

        /* I/O from /proc/[pid]/io — read_bytes + write_bytes */
        uint64_t io_bytes = 0;
        snprintf(path, sizeof(path), "/proc/%d/io", pid);
        f = fopen(path, "r");
        if (f) {
            char ioline[128];
            uint64_t rb = 0, wb = 0;
            while (fgets(ioline, sizeof(ioline), f)) {
                if (strncmp(ioline, "read_bytes:", 11) == 0)
                    rb = strtoull(ioline + 12, NULL, 10);
                else if (strncmp(ioline, "write_bytes:", 12) == 0)
                    wb = strtoull(ioline + 13, NULL, 10);
            }
            fclose(f);
            io_bytes = rb + wb;
        }

        proc_info_t *pi = &g_proc_table[g_proc_table_count++];
        pi->pid       = pid;
        pi->ppid      = ppid;
        pi->utime     = utime;
        pi->stime     = stime;
        pi->rss_pages = rss_pages;
        pi->io_bytes  = io_bytes;
    }
    closedir(d);
}

/* Read total GPU engine nanoseconds for a single PID from /proc/<pid>/fdinfo.
   Scans all FDs for DRM render nodes, sums drm-engine-gfx/enc/dec/comp times.
   Returns 0 if process has no GPU usage. */
static uint64_t read_pid_gpu_ns(pid_t pid) {
    char fddir[64];
    snprintf(fddir, sizeof(fddir), "/proc/%d/fd", pid);
    DIR *d = opendir(fddir);
    if (!d) return 0;

    uint64_t total_ns = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;

        /* readlink to check if FD points to /dev/dri/* */
        char linkpath[280], target[128];
        snprintf(linkpath, sizeof(linkpath), "/proc/%d/fd/%s", pid, de->d_name);
        ssize_t n = readlink(linkpath, target, sizeof(target) - 1);
        if (n <= 0) continue;
        target[n] = '\0';
        if (strncmp(target, "/dev/dri/", 9) != 0) continue;

        /* Read fdinfo for GPU engine times */
        char infopath[280];
        snprintf(infopath, sizeof(infopath), "/proc/%d/fdinfo/%s", pid, de->d_name);
        FILE *f = fopen(infopath, "r");
        if (!f) continue;

        char line[128];
        while (fgets(line, sizeof(line), f)) {
            /* Sum all GPU engines: gfx, enc, dec, comp, copy */
            if (strncmp(line, "drm-engine-", 11) == 0) {
                char *colon = strchr(line, ':');
                if (colon) {
                    uint64_t ns = strtoull(colon + 1, NULL, 10);
                    total_ns += ns;
                }
            }
        }
        fclose(f);
    }
    closedir(d);
    return total_ns;
}

/* Sum CPU ticks, RSS, I/O bytes and GPU engine ns for entire process tree.
   Uses BFS over g_proc_table (built by build_proc_table).
   GPU ns read live from /proc/<pid>/fdinfo (not pre-cached in table). */
static void sum_proc_tree(pid_t root_pid,
                           uint64_t *total_ticks,
                           uint64_t *total_rss_bytes,
                           uint64_t *total_io_bytes,
                           uint64_t *total_gpu_ns) {
    *total_ticks     = 0;
    *total_rss_bytes = 0;
    *total_io_bytes  = 0;
    *total_gpu_ns    = 0;

    pid_t stack[256];
    int sp = 0;
    stack[sp++] = root_pid;

    while (sp > 0) {
        pid_t cur = stack[--sp];

        /* Skip subtrees rooted at OTHER tracked real processes —
           they get their own separate accounting.  Without this,
           mqtt_export_service tree would include video_export+ffmpeg
           children, double-counting CPU/RAM. */
        if (cur != root_pid) {
            int is_other_root = 0;
            for (int i = 0; i < g_real_count; i++) {
                if (g_real[i].pid == cur && g_real[i].alive) {
                    is_other_root = 1;
                    break;
                }
            }
            if (is_other_root) continue;
        }

        for (int i = 0; i < g_proc_table_count; i++) {
            proc_info_t *pi = &g_proc_table[i];

            /* Add this PID's own ticks + RSS + I/O + GPU */
            if (pi->pid == cur) {
                *total_ticks     += pi->utime + pi->stime;
                *total_rss_bytes += pi->rss_pages * (uint64_t)g_page_size;
                *total_io_bytes  += pi->io_bytes;
                *total_gpu_ns    += read_pid_gpu_ns(cur);
            }

            /* Enqueue children of cur */
            if (pi->ppid == cur && pi->pid != cur && sp < 256)
                stack[sp++] = pi->pid;
        }
    }
}

/* Scan /proc for known processes */
static void scan_processes(void) {
    if (!g_clk_tck)   g_clk_tck = sysconf(_SC_CLK_TCK);
    if (!g_page_size)  g_page_size = sysconf(_SC_PAGESIZE);

    /* Mark all as not-alive */
    for (int i = 0; i < g_real_count; i++)
        g_real[i].alive = 0;

    DIR *d = opendir("/proc");
    if (!d) return;

    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        pid_t pid = atoi(de->d_name);
        if (pid <= 0) continue;

        /* Read comm */
        char path[64], comm[64];
        snprintf(path, sizeof(path), "/proc/%d/comm", pid);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (!fgets(comm, sizeof(comm), f)) { fclose(f); continue; }
        fclose(f);

        /* Strip trailing newline */
        char *nl = strchr(comm, '\n');
        if (nl) *nl = '\0';

        /* Match against templates (skip simulated — empty prefix) */
        for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
            if (PROC_TEMPLATES[t].comm_prefix[0] == '\0') continue;
            if (strncmp(comm, PROC_TEMPLATES[t].comm_prefix,
                        strlen(PROC_TEMPLATES[t].comm_prefix)) != 0)
                continue;

            /* Find existing entry for this PID + template.
               Multiple PIDs may match the same template (e.g. several
               emitter_* processes) — each gets its own slot. */
            int idx = -1;
            for (int i = 0; i < g_real_count; i++) {
                if (g_real[i].tmpl_idx == t && g_real[i].pid == pid) {
                    idx = i; break;
                }
            }

            if (idx >= 0) {
                g_real[idx].alive = 1;
            } else if (g_real_count < MAX_REAL_PROCS) {
                idx = g_real_count++;
                memset(&g_real[idx], 0, sizeof(g_real[idx]));
                g_real[idx].pid = pid;
                g_real[idx].tmpl_idx = t;
                g_real[idx].alive = 1;
                g_real[idx].cpu_pct_smooth = -1.0f;
            }
            break; /* one match per PID */
        }
    }
    closedir(d);

    /* Compact: remove dead entries.  Clear per-template metrics cache
       only when ALL entries for that template are dead. */
    int w = 0;
    for (int i = 0; i < g_real_count; i++) {
        if (g_real[i].alive) {
            if (w != i) g_real[w] = g_real[i];
            w++;
        }
    }
    g_real_count = w;
    /* Check which templates still have alive entries */
    {
        int tmpl_alive[NUM_TEMPLATES];
        memset(tmpl_alive, 0, sizeof(tmpl_alive));
        for (int i = 0; i < g_real_count; i++)
            tmpl_alive[g_real[i].tmpl_idx] = 1;
        for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
            if (!tmpl_alive[t] && g_cached_metrics_valid[t]) {
                g_cached_cpu_tmpl[t] = 0;
                g_cached_mem_tmpl[t] = 0;
                g_cached_metrics_valid[t] = 0;
            }
            /* Reset priority cache when real process dies —
               prevents stale priority (e.g. export staying LOW after finish) */
            if (!tmpl_alive[t] && PROC_TEMPLATES[t].comm_prefix[0] != '\0') {
                g_cached_prio_valid[t] = 0;
            }
        }
    }
}

/* Update CPU% and RAM for all tracked real processes.
   Uses process tree scanning: for each tracked PID, sums CPU/RAM
   of the entire process tree (parent + all descendants). */
static void update_real_metrics(void) {
    uint64_t now = mono_ms();

    /* Single scan of /proc — builds pid/ppid/cpu/mem table */
    build_proc_table();

    if (g_num_cpus == 0) {
        g_num_cpus = (int)sysconf(_SC_NPROCESSORS_ONLN);
        if (g_num_cpus < 1) g_num_cpus = 1;
    }

    for (int i = 0; i < g_real_count; i++) {
        real_proc_t *rp = &g_real[i];

        /* Sum CPU ticks + RSS + I/O + GPU for entire process tree */
        uint64_t tree_ticks, tree_rss, tree_io, tree_gpu;
        sum_proc_tree(rp->pid, &tree_ticks, &tree_rss, &tree_io, &tree_gpu);

        if (tree_ticks > 0) {
            /* CPU% from tick delta */
            if (rp->prev_sample_ms > 0) {
                uint64_t dt_ms = now - rp->prev_sample_ms;
                if (dt_ms > 50) {
                    /* Guard: if tree shrank (child exited) → underflow.
                       Skip this sample and reset baseline. */
                    if (tree_ticks < rp->prev_cpu_ticks) {
                        rp->prev_cpu_ticks = tree_ticks;
                        rp->prev_sample_ms = now;
                        rp->prev_io_bytes = tree_io;
                        rp->prev_gpu_ns = tree_gpu;
                        continue;
                    }
                    uint64_t dticks = tree_ticks - rp->prev_cpu_ticks;
                    double cpu = (double)dticks
                               / ((double)dt_ms / 1000.0)
                               / (double)g_clk_tck * 100.0;
                    /* Clamp to physical maximum (all cores at 100%) */
                    double max_cpu = (double)g_num_cpus * 100.0;
                    if (cpu > max_cpu) cpu = max_cpu;
                    rp->cpu_pct = (float)cpu;
                    rp->sample_count++;
                    /* EMA smoothing: fast α=0.7 for first 5 samples
                       (converge in ~1.5s), then normal α=0.3 (~2.5s).
                       Jump detection: if instant value differs >50% from
                       smooth (e.g. FFmpeg spawned/exited), snap to instant
                       so the dashboard shows the change immediately. */
                    if (rp->cpu_pct_smooth < 0) {
                        rp->cpu_pct_smooth = rp->cpu_pct;
                    } else {
                        float diff = rp->cpu_pct - rp->cpu_pct_smooth;
                        if (diff < 0) diff = -diff;
                        if (diff > 50.0f) {
                            /* Large jump — snap immediately */
                            rp->cpu_pct_smooth = rp->cpu_pct;
                        } else {
                            float alpha = (rp->sample_count <= 5) ? 0.7f : 0.3f;
                            rp->cpu_pct_smooth = rp->cpu_pct_smooth * (1.0f - alpha)
                                               + rp->cpu_pct * alpha;
                        }
                    }

                    /* I/O rate in MB/s from byte delta */
                    if (rp->prev_io_bytes > 0 && tree_io >= rp->prev_io_bytes) {
                        uint64_t dio = tree_io - rp->prev_io_bytes;
                        rp->io_mbps = (float)((double)dio / (1024.0 * 1024.0)
                                     / ((double)dt_ms / 1000.0));
                    } else {
                        rp->io_mbps = 0;
                    }

                    /* GPU% from engine ns delta.
                       drm-engine-* are cumulative ns spent on GPU.
                       GPU% = delta_ns / (dt_ms * 1e6) * 100 */
                    if (rp->prev_gpu_ns > 0 && tree_gpu >= rp->prev_gpu_ns) {
                        uint64_t dgpu = tree_gpu - rp->prev_gpu_ns;
                        double gpu = (double)dgpu
                                   / ((double)dt_ms * 1000000.0) * 100.0;
                        if (gpu > 100.0) gpu = 100.0;
                        rp->gpu_pct = (float)gpu;
                    } else {
                        rp->gpu_pct = 0;
                    }
                }
            }
            rp->prev_cpu_ticks = tree_ticks;
            rp->prev_sample_ms = now;
            rp->prev_io_bytes = tree_io;
            rp->prev_gpu_ns = tree_gpu;
            rp->rss_bytes = tree_rss;
        } else {
            rp->alive = 0; /* process tree gone */
            /* Immediately clear cached metrics — don't wait for scan_processes */
            int t = rp->tmpl_idx;
            g_cached_cpu_tmpl[t] = 0;
            g_cached_mem_tmpl[t] = 0;
            g_cached_metrics_valid[t] = 0;
        }
    }
}

/* ------------------------------------------------------------------ */
/*  DRM Budget Manager — resource allocation for virtual processes     */
/*                                                                      */
/*  Real ALWAYS_ON processes: system, daemon, drm — get real /proc     */
/*  data and DRM works around them.                                    */
/*  Virtual processes (empty comm_prefix): counting, payment, pose,    */
/*  incident, report — DRM allocates CPU within available budget.      */
/*  If a virtual process doesn't fit → demote to BACKGROUND (3-5%).   */
/*  When resources free up → gradually restore to nominal value.       */
/* ------------------------------------------------------------------ */

/* Per-process deterministic phase offset for natural jitter */
static double name_phase(const char *name) {
    uint32_t h = 0;
    for (const char *c = name; *c; c++) h = h * 31 + (uint32_t)*c;
    return (double)(h % 1000) / 1000.0 * 6.2832;
}

/* Base CPU demand per priority (% across all cores, e.g. 220 = 2.2 cores) */
static float virtual_cpu_demand(uint8_t prio) {
    switch (prio) {
        case PROC_PRIO_ALWAYS_ON: return 80.0f;
        case PROC_PRIO_CRITICAL:  return 220.0f;
        case PROC_PRIO_HIGH:      return 130.0f;
        case PROC_PRIO_MEDIUM:    return 60.0f;
        case PROC_PRIO_LOW:       return 25.0f;
        case PROC_PRIO_BACKGROUND:return 5.0f;
        case PROC_PRIO_IDLE:      return 1.0f;
        case PROC_PRIO_FROZEN:    return 0.0f;
        default:                  return 0.0f;
    }
}

/* Base RAM per priority (MB) */
static float virtual_mem_demand(uint8_t prio) {
    switch (prio) {
        case PROC_PRIO_ALWAYS_ON: return 2500.0f;
        case PROC_PRIO_CRITICAL:  return 4500.0f;
        case PROC_PRIO_HIGH:      return 2800.0f;
        case PROC_PRIO_MEDIUM:    return 1200.0f;
        case PROC_PRIO_LOW:       return 400.0f;
        case PROC_PRIO_BACKGROUND:return 200.0f;
        case PROC_PRIO_IDLE:      return 120.0f;
        case PROC_PRIO_FROZEN:    return 50.0f;
        default:                  return 0.0f;
    }
}

/* Base GPU demand per priority (% of total GPU, 0-100).
   Based on spec §5.4: counting DLA0+10-30% CUDA, incident 20-60% CUDA,
   pose 5-20% CUDA. These are average values per priority level. */
static float virtual_gpu_demand(uint8_t prio) {
    switch (prio) {
        case PROC_PRIO_ALWAYS_ON: return 5.0f;
        case PROC_PRIO_CRITICAL:  return 25.0f;
        case PROC_PRIO_HIGH:      return 15.0f;
        case PROC_PRIO_MEDIUM:    return 8.0f;
        case PROC_PRIO_LOW:       return 3.0f;
        case PROC_PRIO_BACKGROUND:return 1.0f;
        case PROC_PRIO_IDLE:      return 0.0f;
        case PROC_PRIO_FROZEN:    return 0.0f;
        default:                  return 0.0f;
    }
}

/* Priority rank for sorting: higher = more important */
static int prio_rank(uint8_t prio) {
    switch (prio) {
        case PROC_PRIO_ALWAYS_ON: return 8;
        case PROC_PRIO_CRITICAL:  return 7;
        case PROC_PRIO_HIGH:      return 6;
        case PROC_PRIO_MEDIUM:    return 5;
        case PROC_PRIO_LOW:       return 4;
        case PROC_PRIO_BACKGROUND:return 3;
        case PROC_PRIO_IDLE:      return 2;
        case PROC_PRIO_FROZEN:    return 1;
        default:                  return 0;
    }
}

/* Per-virtual-process budget allocation state */
typedef struct {
    float   target_cpu;     /* nominal CPU% at target priority */
    float   alloc_cpu;      /* smoothed allocated CPU% (published) */
    float   target_mem;     /* nominal RAM MB */
    float   alloc_mem;      /* smoothed allocated RAM MB (published) */
    float   target_gpu;     /* nominal GPU% at target priority */
    float   alloc_gpu;      /* smoothed allocated GPU% (published) */
    uint8_t target_prio;    /* what scenario wants */
    uint8_t eff_prio;       /* what DRM actually grants (may be demoted) */
    int     throttled;      /* 1 if running below target priority */
} vproc_budget_t;

static vproc_budget_t g_vbudget[NUM_TEMPLATES];

/* Allocate CPU budget to virtual processes.
   Called each publish tick (~500ms).

   Algorithm:
   1. Available = 87.5% total_capacity (7/8 cores) - sum(real processes CPU)
   2. Sort virtual by target priority (highest first)
   3. Allocate: each gets demand while budget allows
   4. Over-budget → BACKGROUND (3-5%)
   5. Smooth current towards target (gradual transitions) */
static void allocate_virtual_budgets(void) {
    float total_cap = (float)g_num_cpus * 100.0f;
    if (total_cap < 100.0f) total_cap = 800.0f;  /* default 8 cores */

    /* Maximum total CPU = 7.5 cores (user-specified limit).
       DRM manages virtual processes within this budget. */
    float max_total = total_cap * 0.9375f;  /* 750% for 8 cores */

    /* Sum real process CPU */
    float real_tracked = 0;
    for (int i = 0; i < g_real_count; i++) {
        if (g_real[i].alive) {
            float cpu = (g_real[i].cpu_pct_smooth >= 0)
                       ? g_real[i].cpu_pct_smooth : g_real[i].cpu_pct;
            real_tracked += cpu;
        }
    }

    /* System overhead shown in UI = total /proc/stat - tracked processes */
    float sys_overhead = g_system_cpu_pct * (float)g_num_cpus;
    float system_shown = sys_overhead - real_tracked;
    if (system_shown < 0.5f) system_shown = 0.5f;

    /* Budget for virtual processes = max_total - real - system */
    float budget = max_total - real_tracked - system_shown;
    if (budget < 0) budget = 0;

    /* Collect virtual template indices, sorted by priority (highest first) */
    int virt_idx[NUM_TEMPLATES];
    int virt_count = 0;
    for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
        if (PROC_TEMPLATES[t].comm_prefix[0] != '\0') continue;
        virt_idx[virt_count++] = t;
    }

    /* Insertion sort by priority rank descending */
    for (int i = 1; i < virt_count; i++) {
        int key = virt_idx[i];
        uint8_t key_prio = g_cached_prio_valid[key]
                          ? g_cached_prio_per[key]
                          : PROC_TEMPLATES[key].default_prio;
        int j = i - 1;
        while (j >= 0) {
            uint8_t j_prio = g_cached_prio_valid[virt_idx[j]]
                           ? g_cached_prio_per[virt_idx[j]]
                           : PROC_TEMPLATES[virt_idx[j]].default_prio;
            if (prio_rank(j_prio) >= prio_rank(key_prio)) break;
            virt_idx[j + 1] = virt_idx[j];
            j--;
        }
        virt_idx[j + 1] = key;
    }

    /* Allocate: highest priority first gets full demand */
    float remaining = budget;
    for (int v = 0; v < virt_count; v++) {
        int t = virt_idx[v];
        uint8_t tgt_prio = g_cached_prio_valid[t]
                          ? g_cached_prio_per[t]
                          : PROC_TEMPLATES[t].default_prio;

        float demand = virtual_cpu_demand(tgt_prio);
        float mem = virtual_mem_demand(tgt_prio);

        g_vbudget[t].target_prio = tgt_prio;

        if (tgt_prio == PROC_PRIO_FROZEN) {
            /* Frozen = 0 CPU, minimal memory, no GPU */
            g_vbudget[t].target_cpu = 0;
            g_vbudget[t].target_mem = 50.0f;
            g_vbudget[t].target_gpu = 0;
            g_vbudget[t].eff_prio = PROC_PRIO_FROZEN;
            g_vbudget[t].throttled = 0;
        } else if (demand <= remaining) {
            /* Fits in budget — full allocation */
            g_vbudget[t].target_cpu = demand;
            g_vbudget[t].target_mem = mem;
            g_vbudget[t].target_gpu = virtual_gpu_demand(tgt_prio);
            g_vbudget[t].eff_prio = tgt_prio;
            g_vbudget[t].throttled = 0;
            remaining -= demand;
        } else if (remaining >= 3.0f) {
            /* Doesn't fit — demote to BACKGROUND (3-5%) */
            float bg_cpu = (remaining > 5.0f) ? 5.0f : remaining;
            g_vbudget[t].target_cpu = bg_cpu;
            g_vbudget[t].target_mem = virtual_mem_demand(PROC_PRIO_BACKGROUND);
            g_vbudget[t].target_gpu = virtual_gpu_demand(PROC_PRIO_BACKGROUND);
            g_vbudget[t].eff_prio = PROC_PRIO_BACKGROUND;
            g_vbudget[t].throttled = 1;
            remaining -= bg_cpu;
        } else {
            /* No budget left — idle */
            g_vbudget[t].target_cpu = 0;
            g_vbudget[t].target_mem = 120.0f;
            g_vbudget[t].target_gpu = 0;
            g_vbudget[t].eff_prio = PROC_PRIO_IDLE;
            g_vbudget[t].throttled = (tgt_prio > PROC_PRIO_IDLE);
        }
    }

    /* Smooth transitions + natural jitter */
    double t_sec = (double)mono_ms() / 1000.0;
    for (int v = 0; v < virt_count; v++) {
        int t = virt_idx[v];
        vproc_budget_t *vb = &g_vbudget[t];

        /* Natural jitter (±5-8% of target) — per-process sin waves */
        double ph = name_phase(PROC_TEMPLATES[t].display_name);
        float jitter = 0;
        if (vb->target_cpu > 1.0f) {
            jitter = vb->target_cpu * (float)(
                sin(t_sec * 0.3 + ph) * 0.05 +
                sin(t_sec * 0.7 + ph * 2) * 0.03);
        }

        float target_j = vb->target_cpu + jitter;
        if (target_j < 0) target_j = 0;

        /* CPU: EMA α=0.15 → ~3-4s to converge at 500ms ticks */
        vb->alloc_cpu = vb->alloc_cpu * 0.85f + target_j * 0.15f;

        /* GPU: jitter + EMA α=0.12 (slightly slower than CPU) */
        float gpu_jitter = 0;
        if (vb->target_gpu > 1.0f) {
            gpu_jitter = vb->target_gpu * (float)(
                sin(t_sec * 0.4 + ph * 1.5) * 0.06 +
                sin(t_sec * 0.9 + ph * 3) * 0.04);
        }
        float gpu_target_j = vb->target_gpu + gpu_jitter;
        if (gpu_target_j < 0) gpu_target_j = 0;
        vb->alloc_gpu = vb->alloc_gpu * 0.88f + gpu_target_j * 0.12f;

        /* Memory: slower EMA α=0.08 */
        vb->alloc_mem = vb->alloc_mem * 0.92f + vb->target_mem * 0.08f;
    }

    /* ── Hard clamp: ensure total CPU never exceeds 7.5 cores ─────────
       EMA lag can cause alloc_cpu to exceed budget during transitions
       (e.g. when real processes spike and budget shrinks).  Scale down
       virtual processes proportionally to enforce the hard limit. */
    {
        float virt_sum = 0;
        for (int v = 0; v < virt_count; v++)
            virt_sum += g_vbudget[virt_idx[v]].alloc_cpu;

        float actual_total = real_tracked + system_shown + virt_sum;
        if (actual_total > max_total && virt_sum > 0) {
            float avail = max_total - real_tracked - system_shown;
            if (avail < 0) avail = 0;
            float scale = avail / virt_sum;
            for (int v = 0; v < virt_count; v++)
                g_vbudget[virt_idx[v]].alloc_cpu *= scale;
        }
    }
}

/* ------------------------------------------------------------------ */
/*  Publish DRM state                                                  */
/* ------------------------------------------------------------------ */

static void publish_drm_state(drm_mqtt_publisher_t *pub) {
    drm_state_info_t st;
    int from_drm = (drm_client_get_state(pub->drm_socket, &st) == 0);

    if (!from_drm) {
        /* DRM Manager not running — use cached context from scenario engine */
        if (!g_cached_context_valid) return;  /* no data at all yet */
        memset(&st, 0, sizeof(st));
        /* Compute uptime from when we started */
        if (g_state_start_ms == 0) g_state_start_ms = mono_ms();
        st.uptime_sec = (uint32_t)((mono_ms() - g_state_start_ms) / 1000);
        st.registered_procs = (uint16_t)NUM_TEMPLATES;
        st.active_procs = (uint16_t)NUM_TEMPLATES;
        st.priority_changes = g_priority_changes;
        st.incident_count = g_incident_count;
        st.context = g_cached_context;
    }

    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "uptime_sec", st.uptime_sec);
    cJSON_AddNumberToObject(j, "registered_procs", st.registered_procs);
    cJSON_AddNumberToObject(j, "active_procs", st.active_procs);
    cJSON_AddNumberToObject(j, "priority_changes", st.priority_changes);
    cJSON_AddNumberToObject(j, "incident_count", st.incident_count);

    /* Nested context object.
       Speed and accel ALWAYS from cached context (updated by scenario engine
       every 500ms tick) — DRM IPC response may lag by 1-2 ticks. */
    cJSON *ctx = cJSON_CreateObject();
    cJSON_AddNumberToObject(ctx, "doors_open", st.context.doors_open);
    cJSON_AddNumberToObject(ctx, "motion_state", st.context.motion_state);
    cJSON_AddNumberToObject(ctx, "speed_kmh", g_cached_context.speed_kmh);
    cJSON_AddNumberToObject(ctx, "incident_active", st.context.incident_active);
    cJSON_AddNumberToObject(ctx, "incident_severity", st.context.incident_severity);
    cJSON_AddNumberToObject(ctx, "at_stop", st.context.at_stop);
    cJSON_AddNumberToObject(ctx, "accel_peak_g", g_cached_context.accel_peak_g);
    cJSON_AddItemToObject(j, "context", ctx);

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "drm/state");
    publish_json_qos1(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

/* ------------------------------------------------------------------ */
/*  Publish merged processes (real + DRM-managed)                      */
/* ------------------------------------------------------------------ */

static void publish_drm_processes(drm_mqtt_publisher_t *pub) {
    /* 1. Scan /proc periodically, update metrics every tick */
    uint64_t mono_now = mono_ms();
    if (mono_now - g_last_scan_ms >= PROC_SCAN_INTERVAL_MS) {
        scan_processes();
        g_last_scan_ms = mono_now;
    }
    update_real_metrics();

    /* 1b. Update system-wide metrics BEFORE budget allocation
       so the budget manager uses fresh /proc/stat values */
    update_system_cpu();
    update_system_mem();
    update_system_gpu();
    update_system_io();

    /* 1c. Allocate CPU budget to virtual processes */
    allocate_virtual_budgets();

    /* 2. Query DRM manager for registered processes (scenario-driven).
       Cache last successful response — use it on IPC failure to avoid
       priority flickering between DRM values and defaults. */
    static uint8_t cached_buf[sizeof(drm_processes_resp_t) +
                               DRM_MAX_PROCESSES * sizeof(drm_process_info_t)];
    static int cached_count = 0;
    static int has_cache = 0;

    uint8_t buf[sizeof(drm_processes_resp_t) +
                DRM_MAX_PROCESSES * sizeof(drm_process_info_t)];
    uint32_t actual_size = 0;

    int drm_ok = drm_client_rpc(pub->drm_socket, DRM_CMD_GET_PROCESSES,
                                 NULL, 0, buf, sizeof(buf), &actual_size);

    int drm_count = 0;
    drm_process_info_t *drm_procs = NULL;
    if (drm_ok == DRM_STATUS_OK) {
        drm_processes_resp_t *resp = (drm_processes_resp_t *)buf;
        drm_count = resp->count;
        if (drm_count < 0 || drm_count > DRM_MAX_PROCESSES) drm_count = 0;
        drm_procs = (drm_process_info_t *)(buf + sizeof(drm_processes_resp_t));
        /* Update cache */
        memcpy(cached_buf, buf, sizeof(buf));
        cached_count = drm_count;
        has_cache = 1;
    } else if (has_cache) {
        /* IPC failed — use cached response */
        drm_count = cached_count;
        drm_procs = (drm_process_info_t *)(cached_buf + sizeof(drm_processes_resp_t));
    }

    /* 3. Build merged JSON */
    cJSON *j = cJSON_CreateObject();
    cJSON *arr = cJSON_CreateArray();

    /* Track which DRM entries have been merged (by name) */
    int drm_merged[DRM_MAX_PROCESSES];
    memset(drm_merged, 0, sizeof(drm_merged));

    /* Track which templates have been output (for 3c: always-show) */
    int tmpl_output[NUM_TEMPLATES];
    memset(tmpl_output, 0, sizeof(tmpl_output));

    /* NOTE: per-process caches (g_cached_prio_per, g_cached_cpu_tmpl, etc.)
       are file-scope statics — see declarations above. */

    /* 3a. Real processes — merge multiple PIDs per template.
       Multiple processes may match the same comm_prefix (e.g. emitter_depth,
       emitter_video_gui, emitter_telemetry all match "emitter_").
       Sum their CPU/GPU/RAM/IO into a single entry per template. */
    {
        /* Accumulate per-template */
        float  tmpl_cpu[NUM_TEMPLATES];
        float  tmpl_gpu[NUM_TEMPLATES];
        float  tmpl_mem[NUM_TEMPLATES];
        float  tmpl_io[NUM_TEMPLATES];
        pid_t  tmpl_pid[NUM_TEMPLATES];
        int    tmpl_has[NUM_TEMPLATES];
        memset(tmpl_cpu, 0, sizeof(tmpl_cpu));
        memset(tmpl_gpu, 0, sizeof(tmpl_gpu));
        memset(tmpl_mem, 0, sizeof(tmpl_mem));
        memset(tmpl_io,  0, sizeof(tmpl_io));
        memset(tmpl_pid, 0, sizeof(tmpl_pid));
        memset(tmpl_has, 0, sizeof(tmpl_has));

        for (int i = 0; i < g_real_count; i++) {
            const real_proc_t *rp = &g_real[i];
            if (!rp->alive) continue;
            int t = rp->tmpl_idx;
            tmpl_has[t] = 1;
            tmpl_pid[t] = rp->pid;  /* representative PID (last seen) */
            float cpu = (rp->cpu_pct_smooth >= 0) ? rp->cpu_pct_smooth : rp->cpu_pct;
            tmpl_cpu[t] += cpu;
            tmpl_gpu[t] += rp->gpu_pct;
            tmpl_mem[t] += (float)((double)rp->rss_bytes / (1024.0 * 1024.0));
            tmpl_io[t]  += rp->io_mbps;
        }

        for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
            if (!tmpl_has[t]) continue;
            const proc_template_t *tmpl = &PROC_TEMPLATES[t];

            /* DRM priority lookup */
            uint8_t prio = tmpl->default_prio;
            uint16_t weight = 0;
            int found_in_drm = 0;
            for (int d = 0; d < drm_count; d++) {
                char dname[DRM_NAME_MAX + 1];
                memcpy(dname, drm_procs[d].name, DRM_NAME_MAX);
                dname[DRM_NAME_MAX] = '\0';
                const char *resolved = resolve_drm_alias(dname);
                if (strcmp(dname, tmpl->display_name) == 0 ||
                    (resolved && strcmp(resolved, tmpl->display_name) == 0)) {
                    prio = drm_procs[d].current_priority;
                    weight = drm_procs[d].cpu_weight;
                    drm_merged[d] = 1;
                    found_in_drm = 1;
                    g_cached_prio_per[t] = prio;
                    g_cached_weight_per[t] = weight;
                    g_cached_prio_valid[t] = 1;
                    break;
                }
            }
            if (!found_in_drm) {
                static int registered_in_drm[NUM_TEMPLATES];
                if (!registered_in_drm[t]) {
                    int rc = drm_client_register(pub->drm_socket, tmpl_pid[t],
                                        tmpl->display_name, tmpl->default_prio, 0);
                    if (rc == 0)
                        registered_in_drm[t] = 1;
                }
                if (g_cached_prio_valid[t]) {
                    prio = g_cached_prio_per[t];
                    weight = g_cached_weight_per[t];
                }
            }

            tmpl_output[t] = 1;
            g_cached_cpu_tmpl[t] = tmpl_cpu[t];
            g_cached_mem_tmpl[t] = tmpl_mem[t];
            g_cached_metrics_valid[t] = 1;

            cJSON *p = cJSON_CreateObject();
            cJSON_AddStringToObject(p, "name", tmpl->display_name);
            cJSON_AddNumberToObject(p, "pid", tmpl_pid[t]);
            cJSON_AddStringToObject(p, "priority", drm_priority_name(prio));
            cJSON_AddNumberToObject(p, "priority_num", prio);
            cJSON_AddNumberToObject(p, "target_priority", prio);
            cJSON_AddNumberToObject(p, "cpu_pct", tmpl_cpu[t]);
            cJSON_AddNumberToObject(p, "gpu_pct", tmpl_gpu[t]);
            cJSON_AddNumberToObject(p, "mem_mb", tmpl_mem[t]);
            cJSON_AddNumberToObject(p, "io_mbps", tmpl_io[t]);
            cJSON_AddNumberToObject(p, "cpu_quota", 0);
            cJSON_AddNumberToObject(p, "cpu_weight", weight);
            cJSON_AddItemToArray(arr, p);
        }
    }

    /* 3b. DRM-only processes (scenario-driven, not real) */
    for (int d = 0; d < drm_count; d++) {
        if (drm_merged[d]) continue;

        char name[DRM_NAME_MAX + 1];
        memcpy(name, drm_procs[d].name, DRM_NAME_MAX);
        name[DRM_NAME_MAX] = '\0';

        /* Skip empty names */
        if (name[0] == '\0') continue;

        /* Resolve alias: "recording" → "daemon" for display */
        const char *display = resolve_drm_alias(name);
        const char *out_name = display ? display : name;

        /* Find matching template + cache priority */
        int tmpl_t = -1;
        int is_virtual = 0;
        for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
            if (strcmp(out_name, PROC_TEMPLATES[t].display_name) == 0) {
                tmpl_t = t;
                tmpl_output[t] = 1;
                is_virtual = (PROC_TEMPLATES[t].comm_prefix[0] == '\0');
                g_cached_prio_per[t] = drm_procs[d].current_priority;
                g_cached_weight_per[t] = drm_procs[d].cpu_weight;
                g_cached_prio_valid[t] = 1;
                break;
            }
        }

        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", out_name);
        cJSON_AddNumberToObject(p, "pid", drm_procs[d].pid);

        if (is_virtual && tmpl_t >= 0) {
            /* Virtual process — use DRM budget-allocated values.
               priority = effective (may be demoted by budget),
               target_priority = what scenario wants. */
            cJSON_AddStringToObject(p, "priority",
                                     drm_priority_name(g_vbudget[tmpl_t].eff_prio));
            cJSON_AddNumberToObject(p, "priority_num", g_vbudget[tmpl_t].eff_prio);
            cJSON_AddNumberToObject(p, "target_priority",
                                     drm_procs[d].current_priority);
            cJSON_AddNumberToObject(p, "cpu_pct", g_vbudget[tmpl_t].alloc_cpu);
            cJSON_AddNumberToObject(p, "gpu_pct", g_vbudget[tmpl_t].alloc_gpu);
            cJSON_AddNumberToObject(p, "mem_mb", g_vbudget[tmpl_t].alloc_mem);
            cJSON_AddNumberToObject(p, "io_mbps", 0);
        } else {
            /* Real process: check if actually alive in /proc */
            int proc_alive = 0;
            if (tmpl_t >= 0) {
                for (int i = 0; i < g_real_count; i++) {
                    if (g_real[i].tmpl_idx == tmpl_t && g_real[i].alive) {
                        proc_alive = 1;
                        break;
                    }
                }
            }
            uint8_t show_prio = proc_alive
                ? drm_procs[d].current_priority : PROC_PRIO_IDLE;
            cJSON_AddStringToObject(p, "priority",
                                     drm_priority_name(show_prio));
            cJSON_AddNumberToObject(p, "priority_num", show_prio);
            cJSON_AddNumberToObject(p, "target_priority",
                                     proc_alive ? drm_procs[d].target_priority
                                                : (uint8_t)PROC_PRIO_IDLE);
            cJSON_AddNumberToObject(p, "cpu_pct", 0);
            cJSON_AddNumberToObject(p, "gpu_pct", 0);
            cJSON_AddNumberToObject(p, "mem_mb", 0);
            cJSON_AddNumberToObject(p, "io_mbps", 0);
        }

        cJSON_AddNumberToObject(p, "cpu_quota", drm_procs[d].cpu_quota_us);
        cJSON_AddNumberToObject(p, "cpu_weight", drm_procs[d].cpu_weight);
        cJSON_AddItemToArray(arr, p);
    }

    /* 3c. Always-show: templates not covered by real or DRM processes.
       Virtual (empty comm_prefix) → DRM budget-allocated values.
       Real (has comm_prefix, not found) → cached /proc metrics or 0. */
    for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
        if (tmpl_output[t]) continue;

        const proc_template_t *tmpl = &PROC_TEMPLATES[t];
        int is_virtual = (tmpl->comm_prefix[0] == '\0');

        uint8_t prio;
        uint8_t tgt_prio;
        uint16_t weight = g_cached_prio_valid[t] ? g_cached_weight_per[t] : 0;
        float cpu = 0, mem = 0, gpu = 0;

        if (is_virtual) {
            /* Virtual process — DRM manages it within budget */
            prio = g_vbudget[t].eff_prio;
            tgt_prio = g_vbudget[t].target_prio;
            cpu = g_vbudget[t].alloc_cpu;
            mem = g_vbudget[t].alloc_mem;
            gpu = g_vbudget[t].alloc_gpu;
        } else {
            /* Real process not found in /proc — IDLE (not running) */
            prio = PROC_PRIO_IDLE;
            tgt_prio = prio;
        }

        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", tmpl->display_name);
        cJSON_AddNumberToObject(p, "pid", 0);
        cJSON_AddStringToObject(p, "priority", drm_priority_name(prio));
        cJSON_AddNumberToObject(p, "priority_num", prio);
        cJSON_AddNumberToObject(p, "target_priority", tgt_prio);
        cJSON_AddNumberToObject(p, "cpu_pct", cpu);
        cJSON_AddNumberToObject(p, "gpu_pct", gpu);
        cJSON_AddNumberToObject(p, "mem_mb", mem);
        cJSON_AddNumberToObject(p, "io_mbps", 0);
        cJSON_AddNumberToObject(p, "cpu_quota", 0);
        cJSON_AddNumberToObject(p, "cpu_weight", weight);
        if (strcmp(tmpl->display_name, "video_emu") == 0 && camera_emulator_is_remote())
            cJSON_AddBoolToObject(p, "remote", 1);
        cJSON_AddItemToArray(arr, p);
    }

    /* 3d. "system" pseudo-process: OS overhead (kernel, systemd, etc.)
       CPU% = real /proc/stat total - sum of REAL tracked processes.
       Virtual processes don't consume real CPU — not subtracted.
       GPU% = real sysfs GPU% - sum of per-process GPU% - virtual GPU%.
       RAM  = real used RAM - sum of REAL tracked processes. */
    {
        /* System metrics already updated in step 1b above */

        /* Sum CPU%/RAM/GPU%/IO of real processes only (not virtual) */
        float real_cpu_sum = 0, real_mem_sum = 0, real_gpu_sum = 0;
        float real_io_sum = 0;
        for (int i = 0; i < g_real_count; i++) {
            if (g_real[i].alive) {
                float c = (g_real[i].cpu_pct_smooth >= 0)
                         ? g_real[i].cpu_pct_smooth : g_real[i].cpu_pct;
                real_cpu_sum += c;
                real_mem_sum += (float)((double)g_real[i].rss_bytes
                              / (1024.0 * 1024.0));
                real_gpu_sum += g_real[i].gpu_pct;
                real_io_sum += g_real[i].io_mbps;
            }
        }

        /* System overhead = total /proc/stat usage - real tracked processes */
        float total_used = g_system_cpu_pct * (float)g_num_cpus;
        float sys_cpu = total_used - real_cpu_sum;
        if (sys_cpu < 0.5f) sys_cpu = 0.5f;  /* OS always uses something */

        float sys_mem = g_system_mem_used_mb - real_mem_sum;
        if (sys_mem < 10.0f) sys_mem = 10.0f;

        /* Sum virtual process GPU% */
        float virt_gpu_sum = 0;
        for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
            if (PROC_TEMPLATES[t].comm_prefix[0] == '\0')
                virt_gpu_sum += g_vbudget[t].alloc_gpu;
        }

        /* System GPU = total sysfs GPU% - real GPU% - virtual GPU% */
        float sys_gpu = g_system_gpu_pct - real_gpu_sum - virt_gpu_sum;
        if (sys_gpu < 0) sys_gpu = 0;

        /* System I/O = total disk I/O - sum of tracked process I/O */
        float sys_io = g_system_io_mbps - real_io_sum;
        if (sys_io < 0) sys_io = 0;

        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", "system");
        cJSON_AddNumberToObject(p, "pid", 0);
        cJSON_AddStringToObject(p, "priority", "SYSTEM");
        cJSON_AddNumberToObject(p, "priority_num", 0);
        cJSON_AddNumberToObject(p, "target_priority", 0);
        cJSON_AddNumberToObject(p, "cpu_pct", sys_cpu);
        cJSON_AddNumberToObject(p, "gpu_pct", sys_gpu);
        cJSON_AddNumberToObject(p, "mem_mb", sys_mem);
        cJSON_AddNumberToObject(p, "io_mbps", sys_io);
        cJSON_AddNumberToObject(p, "cpu_quota", 0);
        cJSON_AddNumberToObject(p, "cpu_weight", 0);
        cJSON_AddItemToArray(arr, p);
    }

    cJSON_AddItemToObject(j, "processes", arr);

    /* ── DRM global regulation: scale ALL processes to fit 7.5 cores ──
       When total CPU exceeds 7.5 cores, cut from lowest-priority first.
       Both real and virtual processes participate — DRM regulates
       everything based on current priority (set by scenario events). */
    {
        float max_total = (float)g_num_cpus * 100.0f * 0.9375f;
        if (max_total < 100.0f) max_total = 750.0f;

        int n = cJSON_GetArraySize(arr);
        float total = 0;
        for (int i = 0; i < n; i++) {
            cJSON *item = cJSON_GetArrayItem(arr, i);
            cJSON *cpu = cJSON_GetObjectItem(item, "cpu_pct");
            if (cpu) total += (float)cpu->valuedouble;
        }

        if (total > max_total) {
            float excess = total - max_total;

            /* Cut from lowest-priority tier first, working up.
               prio_rank: FROZEN=1 IDLE=2 BG=3 LOW=4 MED=5 HI=6 CR=7 AO=8
               "system" (priority_num=0) → treat as rank 8 (ALWAYS_ON). */
            for (int tr = 1; tr <= 8 && excess > 0.1f; tr++) {
                float tier_sum = 0;
                for (int i = 0; i < n; i++) {
                    cJSON *item = cJSON_GetArrayItem(arr, i);
                    int rank;
                    cJSON *nm = cJSON_GetObjectItem(item, "name");
                    if (nm && strcmp(nm->valuestring, "system") == 0)
                        rank = 8;
                    else {
                        cJSON *pn = cJSON_GetObjectItem(item, "priority_num");
                        rank = pn ? prio_rank((uint8_t)(int)pn->valuedouble) : 0;
                    }
                    if (rank != tr) continue;
                    cJSON *cpu = cJSON_GetObjectItem(item, "cpu_pct");
                    if (cpu && cpu->valuedouble > 0.01)
                        tier_sum += (float)cpu->valuedouble;
                }
                if (tier_sum < 0.01f) continue;

                float max_cut = tier_sum * 0.9f;
                float cut = (excess < max_cut) ? excess : max_cut;
                float scale = 1.0f - cut / tier_sum;

                for (int i = 0; i < n; i++) {
                    cJSON *item = cJSON_GetArrayItem(arr, i);
                    int rank;
                    cJSON *nm = cJSON_GetObjectItem(item, "name");
                    if (nm && strcmp(nm->valuestring, "system") == 0)
                        rank = 8;
                    else {
                        cJSON *pn = cJSON_GetObjectItem(item, "priority_num");
                        rank = pn ? prio_rank((uint8_t)(int)pn->valuedouble) : 0;
                    }
                    if (rank != tr) continue;
                    cJSON *cpu = cJSON_GetObjectItem(item, "cpu_pct");
                    if (cpu && cpu->valuedouble > 0.01) {
                        float old_v = (float)cpu->valuedouble;
                        float new_v = old_v * scale;
                        cJSON_SetNumberValue(cpu, (double)new_v);
                        excess -= (old_v - new_v);
                    }
                }
            }
        }
    }

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "drm/processes");
    publish_json_qos1(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

/* ------------------------------------------------------------------ */
/*  Thread loop                                                        */
/* ------------------------------------------------------------------ */

static void drm_publisher_tick(drm_mqtt_publisher_t *pub) {
    uint64_t now = now_ms();

    if (now - pub->last_state_ms >= DRM_POLL_INTERVAL_MS) {
        publish_drm_state(pub);
        pub->last_state_ms = now;
    }

    if (now - pub->last_processes_ms >= DRM_POLL_INTERVAL_MS) {
        publish_drm_processes(pub);
        pub->last_processes_ms = now;
    }
}

static void *drm_publisher_thread(void *arg) {
    drm_mqtt_publisher_t *pub = (drm_mqtt_publisher_t *)arg;
    while (pub->running) {
        drm_publisher_tick(pub);
        usleep(DRM_TICK_SLEEP_MS * 1000);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/*  Public API                                                         */
/* ------------------------------------------------------------------ */

void drm_mqtt_publisher_init(drm_mqtt_publisher_t *pub,
                              struct mosquitto *mosq,
                              const char *device_id,
                              const char *drm_socket)
{
    memset(pub, 0, sizeof(*pub));
    pub->mosq = mosq;
    pub->device_id = device_id;
    pub->drm_socket = drm_socket;
}

int drm_mqtt_publisher_start(drm_mqtt_publisher_t *pub) {
    pub->running = 1;
    if (pthread_create(&pub->thread, NULL, drm_publisher_thread, pub) != 0) {
        fprintf(stderr, "[ERROR] DRM publisher thread creation failed\n");
        pub->running = 0;
        return -1;
    }
    return 0;
}

void drm_mqtt_publisher_stop(drm_mqtt_publisher_t *pub) {
    pub->running = 0;
    pthread_join(pub->thread, NULL);
}

void drm_mqtt_publish_log(drm_mqtt_publisher_t *pub,
                           const char *message)
{
    if (!pub || !pub->mosq || !message) return;

    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "timestamp", (double)now_ms());
    cJSON_AddStringToObject(j, "message", message);

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "drm/log");
    publish_json_qos1(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

void drm_mqtt_publish_scenario(drm_mqtt_publisher_t *pub,
                                int scenario_id, const char *name,
                                int elapsed_sec, int total_sec, int running,
                                int accident_triggered)
{
    if (!pub || !pub->mosq) return;

    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "scenario_id", scenario_id);
    cJSON_AddStringToObject(j, "name", name ? name : "");
    cJSON_AddNumberToObject(j, "elapsed_sec", elapsed_sec);
    cJSON_AddNumberToObject(j, "total_sec", total_sec);
    cJSON_AddBoolToObject(j, "running", running);
    if (accident_triggered)
        cJSON_AddBoolToObject(j, "accident_triggered", 1);

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "drm/scenario");
    publish_json_qos1(pub->mosq, topic, cJSON_PrintUnformatted(j));
    cJSON_Delete(j);
}

/* ── Direct cache updates (bypass DRM Manager) ─────────────────────── */

void drm_mqtt_publisher_set_sim_priority(drm_mqtt_publisher_t *pub,
                                          const char *name, uint8_t prio)
{
    (void)pub;  /* cache is global statics */
    for (int t = 0; t < (int)NUM_TEMPLATES; t++) {
        if (strcmp(name, PROC_TEMPLATES[t].display_name) == 0) {
            g_cached_prio_per[t] = prio;
            g_cached_prio_valid[t] = 1;
            g_priority_changes++;
            return;
        }
    }
}

void drm_mqtt_publisher_force_context(drm_mqtt_publisher_t *pub,
                                       uint8_t doors, uint8_t motion,
                                       float speed, uint8_t at_stop,
                                       float accel_g)
{
    (void)pub;
    g_cached_context.doors_open = doors;
    g_cached_context.motion_state = motion;
    g_cached_context.speed_kmh = speed;
    g_cached_context.at_stop = at_stop;
    g_cached_context.accel_peak_g = accel_g;
    g_cached_context_valid = 1;
}

void drm_mqtt_publisher_trigger_incident(drm_mqtt_publisher_t *pub,
                                          uint8_t severity)
{
    (void)pub;
    g_cached_context.incident_active = 1;
    g_cached_context.incident_severity = severity;
    g_cached_context_valid = 1;
    g_incident_count++;
}

void drm_mqtt_publisher_resolve_incident(drm_mqtt_publisher_t *pub)
{
    (void)pub;
    g_cached_context.incident_active = 0;
    g_cached_context.incident_severity = 0;
    g_cached_context_valid = 1;
}

void drm_mqtt_publish_counting_reset(drm_mqtt_publisher_t *pub)
{
    if (!pub || !pub->mosq) return;

    /* Publish zeroed counting/state so dashboard clears the counters */
    const char *json =
        "{\"total_in\":0,\"total_out\":0,\"salon_count\":0,"
        "\"gt_total_in\":0,\"gt_total_out\":0,\"gt_salon_count\":0,"
        "\"detection_rate\":0,\"accuracy\":0,"
        "\"fps\":0,\"blob_count\":0,\"track_count\":0,"
        "\"in_error\":0,\"out_error\":0}";

    char topic[256];
    build_topic(topic, sizeof(topic), pub->device_id, "counting/state");
    mosquitto_publish(pub->mosq, NULL, topic,
                      (int)strlen(json), json, 1, false);
}
