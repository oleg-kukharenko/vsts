/*
 * drm_ctl.c — CLI tool for interacting with drm_manager
 *
 * Usage:
 *   drm_ctl status                          — show DRM state
 *   drm_ctl ps                              — list registered processes
 *   drm_ctl register <name> <pid> <prio>    — register a process
 *   drm_ctl unregister <name>               — unregister a process
 *   drm_ctl set-priority <name> <prio>      — change priority
 *   drm_ctl heartbeat <pid> <cpu%> <rss_mb> — send heartbeat
 *   drm_ctl context                         — show bus context
 *   drm_ctl incident <severity>             — trigger incident (1-4)
 *   drm_ctl resolve                         — resolve incident
 *   drm_ctl force-context <doors> <motion> <speed> — set context manually
 *
 * Priority names: frozen=0, idle=1, background=2, low=3,
 *                 medium=4, high=5, critical=6, always_on=7
 */

#define DRM_CLIENT_IMPLEMENTATION
#include "drm_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <inttypes.h>

static const char *g_sock = NULL;

/* ── Priority name parser ────────────────────────────────────────── */

static int parse_priority(const char *s, uint8_t *out)
{
    /* Accept number 0-7 */
    if (s[0] >= '0' && s[0] <= '7' && s[1] == '\0') {
        *out = (uint8_t)(s[0] - '0');
        return 0;
    }

    /* Accept name */
    static const struct { const char *name; uint8_t val; } map[] = {
        {"frozen",     0}, {"idle",       1}, {"background", 2}, {"low",    3},
        {"medium",     4}, {"high",       5}, {"critical",   6}, {"always_on", 7},
        {"bg",         2}, {"med",        4}, {"crit",       6}, {"ao",     7},
    };
    for (size_t i = 0; i < sizeof(map)/sizeof(map[0]); i++) {
        if (strcasecmp(s, map[i].name) == 0) {
            *out = map[i].val;
            return 0;
        }
    }
    fprintf(stderr, "Unknown priority: '%s'\n", s);
    return -1;
}

static const char *motion_name(uint8_t m)
{
    switch (m) {
    case 0: return "stopped";
    case 1: return "moving";
    case 2: return "braking";
    default: return "?";
    }
}

/* ── Commands ────────────────────────────────────────────────────── */

static int cmd_status(void)
{
    drm_state_info_t st;
    if (drm_client_get_state(g_sock, &st) < 0) {
        fprintf(stderr, "Failed to connect to drm_manager at %s\n",
                g_sock ? g_sock : DRM_DEFAULT_SOCKET);
        return 1;
    }

    printf("DRM Manager Status:\n");
    printf("  Uptime:           %u sec\n", st.uptime_sec);
    printf("  Registered procs: %u\n", st.registered_procs);
    printf("  Active procs:     %u (priority > IDLE)\n", st.active_procs);
    printf("  Priority changes: %u\n", st.priority_changes);
    printf("  Incidents:        %u\n", st.incident_count);
    printf("  Context:\n");
    printf("    doors:    %s\n", st.context.doors_open ? "OPEN" : "closed");
    printf("    motion:   %s\n", motion_name(st.context.motion_state));
    printf("    speed:    %.1f km/h\n", (double)st.context.speed_kmh);
    printf("    incident: %s", st.context.incident_active ? "ACTIVE" : "none");
    if (st.context.incident_active)
        printf(" (severity=%d)", st.context.incident_severity);
    printf("\n");
    printf("    at_stop:  %s\n", st.context.at_stop ? "yes" : "no");
    return 0;
}

static int cmd_ps(void)
{
    /* Use raw RPC to get processes */
    size_t buf_size = sizeof(drm_processes_resp_t) + DRM_MAX_PROCESSES * sizeof(drm_process_info_t);
    uint8_t *buf = malloc(buf_size);
    if (!buf) { fprintf(stderr, "OOM\n"); return 1; }
    uint32_t actual_size = 0;

    int status = drm_client_rpc(g_sock, DRM_CMD_GET_PROCESSES,
                                NULL, 0, buf, buf_size, &actual_size);
    if (status != DRM_STATUS_OK) {
        fprintf(stderr, "Failed to get processes (status=%d)\n", status);
        free(buf);
        return 1;
    }

    drm_processes_resp_t *hdr = (drm_processes_resp_t *)buf;
    drm_process_info_t *pi = (drm_process_info_t *)(buf + sizeof(*hdr));

    if (hdr->count == 0) {
        printf("No registered processes.\n");
        free(buf);
        return 0;
    }

    printf("%-20s %7s %-12s %-12s %6s %8s %10s %8s\n",
           "NAME", "PID", "CURRENT", "TARGET", "CPU%", "RSS(MB)", "QUOTA", "WEIGHT");
    printf("%-20s %7s %-12s %-12s %6s %8s %10s %8s\n",
           "----", "---", "-------", "------", "----", "------", "-----", "------");

    for (uint16_t i = 0; i < hdr->count; i++) {
        char quota_str[32];
        if (pi[i].cpu_quota_us == 0)
            snprintf(quota_str, sizeof(quota_str), "max");
        else
            snprintf(quota_str, sizeof(quota_str), "%u/%u",
                     pi[i].cpu_quota_us, 100000);

        printf("%-20s %7d %-12s %-12s %5.1f%% %7.1f %10s %8u\n",
               pi[i].name,
               pi[i].pid,
               drm_priority_name(pi[i].current_priority),
               drm_priority_name(pi[i].target_priority),
               (double)pi[i].cpu_usage_pct,
               (double)pi[i].mem_current_bytes / (1024.0 * 1024.0),
               quota_str,
               pi[i].cpu_weight);
    }
    free(buf);
    return 0;
}

static int cmd_register(const char *name, const char *pid_s, const char *prio_s)
{
    uint8_t prio;
    if (parse_priority(prio_s, &prio) < 0) return 1;
    pid_t pid = (pid_t)atoi(pid_s);

    if (drm_client_register(g_sock, pid, name, prio, 0) < 0) {
        fprintf(stderr, "Failed to register '%s'\n", name);
        return 1;
    }
    printf("Registered '%s' pid=%d priority=%s\n",
           name, pid, drm_priority_name(prio));
    return 0;
}

static int cmd_unregister(const char *name)
{
    if (drm_client_unregister(g_sock, name) < 0) {
        fprintf(stderr, "Failed to unregister '%s'\n", name);
        return 1;
    }
    printf("Unregistered '%s'\n", name);
    return 0;
}

static int cmd_set_priority(const char *name, const char *prio_s)
{
    uint8_t prio;
    if (parse_priority(prio_s, &prio) < 0) return 1;

    if (drm_client_set_priority(g_sock, name, prio) < 0) {
        fprintf(stderr, "Failed to set priority for '%s'\n", name);
        return 1;
    }
    printf("Set '%s' → %s\n", name, drm_priority_name(prio));
    return 0;
}

static int cmd_heartbeat(const char *pid_s, const char *cpu_s, const char *rss_s)
{
    pid_t pid = (pid_t)atoi(pid_s);
    float cpu = (float)atof(cpu_s);
    uint64_t rss = (uint64_t)(atof(rss_s) * 1024 * 1024);

    if (drm_client_heartbeat(g_sock, pid, cpu, rss) < 0) {
        fprintf(stderr, "Failed to send heartbeat\n");
        return 1;
    }
    printf("Heartbeat sent: pid=%d cpu=%.1f%% rss=%.1fMB\n",
           pid, (double)cpu, (double)rss / (1024.0 * 1024.0));
    return 0;
}

static int cmd_incident(const char *sev_s)
{
    drm_incident_trigger_t inc;
    memset(&inc, 0, sizeof(inc));
    inc.severity = (uint8_t)atoi(sev_s);
    inc.source = 0; /* manual */
    snprintf(inc.description, sizeof(inc.description), "manual via drm_ctl");

    int status = drm_client_rpc(g_sock, DRM_CMD_TRIGGER_INCIDENT,
                                &inc, sizeof(inc), NULL, 0, NULL);
    if (status != DRM_STATUS_OK) {
        fprintf(stderr, "Failed to trigger incident (status=%d)\n", status);
        return 1;
    }
    printf("Incident triggered (severity=%d)\n", inc.severity);
    return 0;
}

static int cmd_resolve(void)
{
    int status = drm_client_rpc(g_sock, DRM_CMD_RESOLVE_INCIDENT,
                                NULL, 0, NULL, 0, NULL);
    if (status != DRM_STATUS_OK) {
        fprintf(stderr, "Failed to resolve incident (status=%d)\n", status);
        return 1;
    }
    printf("Incident resolved\n");
    return 0;
}

static int cmd_force_context(const char *doors_s, const char *motion_s,
                             const char *speed_s)
{
    bus_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.doors_open = (uint8_t)atoi(doors_s);
    ctx.motion_state = (uint8_t)atoi(motion_s);
    ctx.speed_kmh = (float)atof(speed_s);
    ctx.at_stop = (ctx.doors_open && ctx.motion_state == 0) ? 1 : 0;

    int status = drm_client_rpc(g_sock, DRM_CMD_FORCE_CONTEXT,
                                &ctx, sizeof(ctx), NULL, 0, NULL);
    if (status != DRM_STATUS_OK) {
        fprintf(stderr, "Failed to force context (status=%d)\n", status);
        return 1;
    }
    printf("Context set: doors=%s motion=%s speed=%.1f at_stop=%s\n",
           ctx.doors_open ? "OPEN" : "closed",
           motion_name(ctx.motion_state),
           (double)ctx.speed_kmh,
           ctx.at_stop ? "yes" : "no");
    return 0;
}

/* ── Usage ───────────────────────────────────────────────────────── */

static void usage(void)
{
    fprintf(stderr,
        "Usage: drm_ctl [-s SOCKET] <command> [args...]\n"
        "\n"
        "Commands:\n"
        "  status                            Show DRM state\n"
        "  ps                                List registered processes\n"
        "  register <name> <pid> <priority>  Register process\n"
        "  unregister <name>                 Unregister process\n"
        "  set-priority <name> <priority>    Change priority\n"
        "  heartbeat <pid> <cpu%%> <rss_mb>   Send heartbeat\n"
        "  context                           Show bus context\n"
        "  incident <severity>               Trigger incident (1-4)\n"
        "  resolve                           Resolve incident\n"
        "  force-context <doors> <motion> <speed>\n"
        "                                    Set context (doors: 0|1, motion: 0|1|2)\n"
        "\n"
        "Priority: frozen|idle|background|low|medium|high|critical|always_on (or 0-7)\n"
        "\n"
        "Examples:\n"
        "  drm_ctl status\n"
        "  drm_ctl register recording $$ always_on\n"
        "  drm_ctl set-priority export frozen\n"
        "  drm_ctl force-context 1 0 0        # doors open, stopped\n"
        "  drm_ctl incident 3                  # severity 3\n"
    );
}

/* ── Main ────────────────────────────────────────────────────────── */

int main(int argc, char **argv)
{
    signal(SIGUSR1, SIG_IGN);

    /* Parse -s SOCKET option */
    int arg_start = 1;
    if (argc >= 3 && strcmp(argv[1], "-s") == 0) {
        g_sock = argv[2];
        arg_start = 3;
    } else {
        g_sock = getenv("DRM_SOCKET");
    }

    if (argc < arg_start + 1) {
        usage();
        return 1;
    }

    const char *cmd = argv[arg_start];
    int nargs = argc - arg_start - 1;

    if (strcmp(cmd, "status") == 0)
        return cmd_status();
    if (strcmp(cmd, "ps") == 0)
        return cmd_ps();
    if (strcmp(cmd, "context") == 0)
        return cmd_status();  /* status includes context */
    if (strcmp(cmd, "register") == 0 && nargs >= 3)
        return cmd_register(argv[arg_start+1], argv[arg_start+2], argv[arg_start+3]);
    if (strcmp(cmd, "unregister") == 0 && nargs >= 1)
        return cmd_unregister(argv[arg_start+1]);
    if (strcmp(cmd, "set-priority") == 0 && nargs >= 2)
        return cmd_set_priority(argv[arg_start+1], argv[arg_start+2]);
    if (strcmp(cmd, "heartbeat") == 0 && nargs >= 3)
        return cmd_heartbeat(argv[arg_start+1], argv[arg_start+2], argv[arg_start+3]);
    if (strcmp(cmd, "incident") == 0 && nargs >= 1)
        return cmd_incident(argv[arg_start+1]);
    if (strcmp(cmd, "resolve") == 0)
        return cmd_resolve();
    if (strcmp(cmd, "force-context") == 0 && nargs >= 3)
        return cmd_force_context(argv[arg_start+1], argv[arg_start+2], argv[arg_start+3]);
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        usage();
        return 0;
    }

    fprintf(stderr, "Unknown command or missing arguments: %s\n\n", cmd);
    usage();
    return 1;
}
