#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include "common.h"
#include "command_server.h"
#include "common_utils.h"

#ifndef SOCKET_PATH
#define SOCKET_PATH "/tmp/telemetry_daemon.sock"
#endif


static volatile sig_atomic_t g_running = 1;

/* ===== Signal handling ===== */

static pid_t g_audio_monitor_pid = -1;

static void start_audio_monitor(void)
{
    if (g_audio_monitor_pid > 0) {
        // already running
        return;
    }
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork for audio monitor");
        return;
    }
    if (pid == 0) {
        // child: launch shell pipe
        // Read PCM from FIFO written by daemon and send to system audio output.
        {
            char cmd_buf[512];
            snprintf(cmd_buf, sizeof(cmd_buf),
                     "cat %s | aplay -q -f S16_LE -r 8000 -c 1 -D default",
                     AUDIO_MONITOR_FIFO_PATH);
            execl("/bin/sh", "sh", "-c", cmd_buf, (char *)NULL);
        }

        _exit(127);
    }
    g_audio_monitor_pid = pid;
}


static void stop_audio_monitor(void)
{
    if (g_audio_monitor_pid > 0) {
        kill(g_audio_monitor_pid, SIGTERM);
        waitpid(g_audio_monitor_pid, NULL, 0);
        g_audio_monitor_pid = -1;
    }
}

static void handle_signal(int sig)
{
    (void)sig;
    g_running = 0;
}

/* ===== Generic command sender for daemon (same as legacy client) ===== */

static int send_command(uint16_t command_code,
                        const void *payload, uint32_t payload_size,
                        uint8_t *resp_buf, size_t resp_buf_size,
                        size_t *out_resp_size)
{
    int sock = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sock < 0) {
        return -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, SOCKET_PATH, sizeof(addr.sun_path) - 1);

    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sock);
        return -1;
    }

    uint8_t cmd_buf[1024];
    if (payload_size + sizeof(command_header_t) > sizeof(cmd_buf)) {
        close(sock);
        return -1;
    }

    command_header_t *hdr = (command_header_t *)cmd_buf;
    memset(hdr, 0, sizeof(*hdr));
    hdr->magic     = COMMAND_MAGIC;
    hdr->version   = PROTOCOL_VERSION;
    hdr->command   = command_code;
    hdr->data_size = payload_size;
    hdr->timestamp = (uint64_t)time(NULL) * 1000ULL;
    hdr->checksum  = 0;
    hdr->checksum  = calculate_checksum((uint8_t *)hdr, sizeof(*hdr));

    if (payload_size > 0 && payload) {
        memcpy(cmd_buf + sizeof(command_header_t), payload, payload_size);
    }

    ssize_t total = sizeof(command_header_t) + payload_size;
    ssize_t sent  = write(sock, cmd_buf, total);
    if (sent != total) {
        close(sock);
        return -1;
    }

    ssize_t r = read(sock, resp_buf, resp_buf_size);
    if (r <= 0) {
        close(sock);
        return -1;
    }

    close(sock);
    if (out_resp_size) {
        *out_resp_size = (size_t)r;
    }
    return 0;
}

/* Send a simple command without payload, log the result */
static void send_simple_command(uint16_t cmd, const char *label)
{
    uint8_t resp[256];
    size_t  resp_size = 0;

    int rc = send_command(cmd, NULL, 0, resp, sizeof(resp), &resp_size);
    if (rc != 0) {
        fprintf(stderr,
                "[CLIENT] %s: send_command failed (cmd=0x%04X, rc=%d)\n",
                label ? label : "CMD",
                (unsigned)cmd,
                rc);
        return;
    }

    if (resp_size < sizeof(response_header_t)) {
        fprintf(stderr,
                "[CLIENT] %s: short response (cmd=0x%04X, size=%zu)\n",
                label ? label : "CMD",
                (unsigned)cmd,
                resp_size);
        return;
    }

    response_header_t *rh = (response_header_t *)resp;
    fprintf(stderr,
            "[CLIENT] %s: result_code=%u, response_size=%zu\n",
            label ? label : "CMD",
            (unsigned)rh->result_code,
            resp_size);
}

/* Special CMD_SHUTDOWN_DAEMON send without waiting for response.
 * Prevents client hang when the daemon is heavily loaded and
 * cannot send a reply in time.
 */
static void send_shutdown_command(void)
{
    uint8_t resp_buf[256];
    size_t resp_size = 0;

    fprintf(stderr, "[CLIENT] sending CMD_SHUTDOWN_DAEMON via send_command()\n");
    fflush(stderr);

    int rc = send_command(CMD_SHUTDOWN_DAEMON,
                          NULL,
                          0,
                          resp_buf,
                          sizeof(resp_buf),
                          &resp_size);
    if (rc < 0)
    {
        fprintf(stderr, "[CLIENT] CMD_SHUTDOWN_DAEMON failed (send_command rc=%d)\n", rc);
    }
    else
    {
        fprintf(stderr, "[CLIENT] CMD_SHUTDOWN_DAEMON ok, response size=%zu bytes\n",
                resp_size);
    }
}



/* ===== Formatting utilities ===== */

static void format_uptime(uint64_t seconds, char *buf, size_t buf_size)
{
    uint64_t h = seconds / 3600;
    uint64_t m = (seconds % 3600) / 60;
    uint64_t s = seconds % 60;
    snprintf(buf, buf_size, "%llu:%02llu:%02llu",
             (unsigned long long)h,
             (unsigned long long)m,
             (unsigned long long)s);
}

static void format_bytes(double bytes, char *buf, size_t buf_size)
{
    const double KB = 1024.0;
    const double MB = 1024.0 * 1024.0;
    const double GB = 1024.0 * 1024.0 * 1024.0;

    if (bytes >= GB) {
        snprintf(buf, buf_size, "%.1f GB", bytes / GB);
    } else if (bytes >= MB) {
        snprintf(buf, buf_size, "%.1f MB", bytes / MB);
    } else if (bytes >= KB) {
        snprintf(buf, buf_size, "%.1f KB", bytes / KB);
    } else {
        snprintf(buf, buf_size, "%.0f B", bytes);
    }
}

static void draw_storage_bar(SDL_Renderer *renderer,
                             int x, int y, int width,
                             const storage_info_t *st)
{
    if (!st || !st->initialized) {
        return;
    }

    uint64_t total = st->total_size;
    uint64_t used  = st->used_size;

    if (total == 0) {
        return;
    }

    double frac = (double)used / (double)total;
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;

    int bar_h = 18;

    SDL_Rect outer = { x, y, width, bar_h };
    SDL_Rect inner = { x + 1, y + 1, (int)((width - 2) * frac), bar_h - 2 };

    /* bar background */
    SDL_SetRenderDrawColor(renderer, 40, 40, 40, 255);
    SDL_RenderFillRect(renderer, &outer);

    /* border */
    SDL_SetRenderDrawColor(renderer, 80, 80, 80, 255);
    SDL_RenderDrawRect(renderer, &outer);

    /* filled portion -- color by level */
    if (frac < 0.7) {
        SDL_SetRenderDrawColor(renderer, 0, 160, 0, 255);      // green
    } else if (frac < 0.9) {
        SDL_SetRenderDrawColor(renderer, 200, 160, 0, 255);    // yellow
    } else {
        SDL_SetRenderDrawColor(renderer, 200, 0, 0, 255);      // red
    }
    SDL_RenderFillRect(renderer, &inner);
}

/* ===== Text rendering via SDL_ttf ===== */

static int draw_text(SDL_Renderer *renderer,
                     TTF_Font *font,
                     int x, int y,
                     const char *text,
                     SDL_Color color)
{
    if (!text || !*text) return 0;

    SDL_Surface *surface = TTF_RenderUTF8_Blended(font, text, color);
    if (!surface) return -1;

    SDL_Texture *texture = SDL_CreateTextureFromSurface(renderer, surface);
    if (!texture) {
        SDL_FreeSurface(surface);
        return -1;
    }

    SDL_Rect dst;
    dst.x = x;
    dst.y = y;
    dst.w = surface->w;
    dst.h = surface->h;

    SDL_FreeSurface(surface);

    SDL_RenderCopy(renderer, texture, NULL, &dst);
    SDL_DestroyTexture(texture);
    return dst.h; /* text height */
}

/* ===== Daemon polling ===== */

static void fetch_daemon_state(system_status_t *st,
                               storage_info_t *sinfo,
                               data_counters_t *cnt,
                               int *have_status,
                               int *have_storage,
                               int *have_counters)
{
    uint8_t resp[1024];
    size_t resp_size = 0;

    *have_status   = 0;
    *have_storage  = 0;
    *have_counters = 0;

    /* STATUS */
    if (send_command(CMD_GET_STATUS, NULL, 0, resp, sizeof(resp), &resp_size) == 0 &&
        resp_size >= sizeof(response_header_t) + sizeof(system_status_t)) {

        response_header_t *rh = (response_header_t *)resp;
        if (rh->result_code == SUCCESS) {
            memcpy(st,
                   resp + sizeof(response_header_t),
                   sizeof(system_status_t));
            *have_status = 1;
        }
    }

    /* STORAGE INFO */
    if (send_command(CMD_GET_STORAGE_INFO, NULL, 0, resp, sizeof(resp), &resp_size) == 0 &&
        resp_size >= sizeof(response_header_t) + sizeof(storage_info_t)) {

        response_header_t *rh = (response_header_t *)resp;
        if (rh->result_code == SUCCESS) {
            memcpy(sinfo,
                   resp + sizeof(response_header_t),
                   sizeof(storage_info_t));
            *have_storage = 1;
        }
    }

    /* DATA COUNTERS */
    /* DATA COUNTERS */
    if (send_command(CMD_GET_DATA_COUNTERS, NULL, 0,
                     resp, sizeof(resp), &resp_size) == 0)
    {
        fprintf(stderr,
                "[CLIENT] sizeof(response_header_t)=%u sizeof(data_counters_t)=%u resp_size=%u\n",
                (unsigned)sizeof(response_header_t),
                (unsigned)sizeof(data_counters_t),
                (unsigned)resp_size);
 
        if (resp_size >= sizeof(response_header_t) + sizeof(data_counters_t))
        {
            response_header_t *rh = (response_header_t *)resp;
            if (rh->result_code == SUCCESS)
            {
                memcpy(cnt,
                       resp + sizeof(response_header_t),
                       sizeof(data_counters_t));
                *have_counters = 1;

                /* Debug output for understanding counter behavior */
                fprintf(stderr,
                        "[CLIENT] video_total=%llu, video_session=%llu, "
                        "video_chunks_per_sec=%.3f, video_bytes_per_sec=%.3f\n",
                        (unsigned long long)cnt->total_video_chunks,
                        (unsigned long long)cnt->session_video_chunks,
                        cnt->video_chunks_per_sec,
                        cnt->video_bytes_per_sec);
            }
            else
            {
                fprintf(stderr, "[CLIENT] CMD_GET_DATA_COUNTERS result_code=%d\n", rh->result_code);
            }
        }
        else
        {
            fprintf(stderr,
                    "[CLIENT] WARN: short DATA_COUNTERS response: resp_size=%u need>=%u\n",
                    (unsigned)resp_size,
                    (unsigned)(sizeof(response_header_t) + sizeof(data_counters_t)));
        }
    }

}

// Daemon polling: live telemetry (GPS / Sensors / CAN)
static void fetch_live_telemetry(live_telemetry_snapshot_t *live,
                                 int *have_live)
{
    uint8_t resp[sizeof(response_header_t) + sizeof(live_telemetry_snapshot_t)];
    size_t  resp_size = 0;

    if (!live || !have_live) {
        return;
    }
    *have_live = 0;
    int rc = send_command(CMD_GET_LIVE_TELEMETRY,
                          NULL,
                          0,
                          resp,
                          sizeof(resp),
                          &resp_size);
    if (rc != 0) {
        // failed to communicate with daemon
        return;
    }
    if (resp_size < sizeof(response_header_t) + sizeof(live_telemetry_snapshot_t)) {
        // response too short
        return;
    }
    response_header_t *rh = (response_header_t *)resp;
    if (rh->result_code != SUCCESS) {
        // daemon returned an error
        return;
    }
    memcpy(live,
           resp + sizeof(response_header_t),
           sizeof(live_telemetry_snapshot_t));

    *have_live = 1;
}


/* ===== Drawing a single "screen" ===== */

static void draw_telemetry_panel(SDL_Renderer *renderer,
                                 TTF_Font *font,
                                 int x, int y, int w, int h,
                                 const char *title,
                                 uint64_t records_total,
                                 double bytes_per_sec,
                                 double records_per_sec)
{
    SDL_Rect r = { x, y, w, h };

    /* Panel background */
    SDL_SetRenderDrawColor(renderer, 25, 30, 35, 255);
    SDL_RenderFillRect(renderer, &r);

    /* Border */
    SDL_SetRenderDrawColor(renderer, 80, 80, 80, 255);
    SDL_RenderDrawRect(renderer, &r);

    SDL_Color title_color = {200, 200, 200, 255};
    SDL_Color text_color  = {220, 220, 220, 255};

    int padding = 8;
    int tx = x + padding;
    int ty = y + padding;

    /* Panel title */
    draw_text(renderer, font, tx, ty, title, title_color);
    ty += 26;

    /* Rates and record counts */
    char buf[128];
    char bps[64];

    format_bytes(bytes_per_sec, bps, sizeof(bps));
    snprintf(buf, sizeof(buf), "Rate: %s/s (%.2f rec/s)", bps, records_per_sec);
    draw_text(renderer, font, tx, ty, buf, text_color);
    ty += 22;

    snprintf(buf, sizeof(buf), "Total records: %llu",
             (unsigned long long)records_total);
    draw_text(renderer, font, tx, ty, buf, text_color);
}

static void draw_scene(SDL_Renderer *renderer,
                       TTF_Font *font,
                       const system_status_t *st,
                       const storage_info_t *sinfo,
                       const data_counters_t *cnt,
                       const live_telemetry_snapshot_t *live,
                       int have_status,
                       int have_storage,
                       int have_counters,
                       int have_live,
                       int width,
                       int height)
{
    SDL_SetRenderDrawColor(renderer, 16, 20, 24, 255);
    SDL_RenderClear(renderer);

    SDL_Color white  = {230, 230, 230, 255};
    SDL_Color gray   = {180, 180, 180, 255};
    SDL_Color green  = { 46, 204, 113, 255};
    SDL_Color red    = {231, 76, 60, 255};
    SDL_Color yellow = {241, 196, 15, 255};

    int y = 20;

    /* Title */
    draw_text(renderer, font, 20, y, "Telemetry Daemon Monitor (SDL2)", white);
    y += 40;

    /* Separator line */
    SDL_SetRenderDrawColor(renderer, 80, 80, 80, 255);
    SDL_RenderDrawLine(renderer, 20, y, width - 20, y);
    y += 20;

    /* ---- Left column: status and throughput ---- */

    /* SYSTEM STATUS */
    draw_text(renderer, font, 20, y, "System status", gray);
    y += 30;

    uint64_t snapshot_age_ms = 0;
    int have_snapshot_age = 0;
    int panel_height   = 120;
    int panel_margin_x = 20;
    int panel_gap      = 20;
    int panel_width    = (width - panel_margin_x * 2 - panel_gap * 2) / 3;
    int panel_y        = height - panel_height - 60;


    if (have_status && st) {
        char buf[128];

        uint64_t up_sec = st->uptime;
        uint64_t up_h   = up_sec / 3600;
        uint64_t up_m   = (up_sec % 3600) / 60;
        uint64_t up_s   = up_sec % 60;

        snprintf(buf, sizeof(buf), "Uptime        : %lluh %llum %llus",
                 (unsigned long long)up_h,
                 (unsigned long long)up_m,
                 (unsigned long long)up_s);
        draw_text(renderer, font, 40, y, buf, white);
        y += 22;

        snprintf(buf, sizeof(buf), "Free space    : %llu MB",
                 (unsigned long long)st->free_space_mb);
        draw_text(renderer, font, 40, y, buf, white);
        y += 22;

        snprintf(buf, sizeof(buf), "Active cameras: %u",
                 st->active_cameras);
        draw_text(renderer, font, 40, y, buf, white);
        y += 22;

        snprintf(buf, sizeof(buf), "Total errors  : %u",
                 st->total_errors);
        draw_text(renderer, font, 40, y, buf, white);
        y += 22;

        const char *health_str = "UNKNOWN";
        SDL_Color   health_col = yellow;
        switch (st->system_health) {
            case 0:  health_str = "OK";       health_col = green;  break;
            case 1:  health_str = "WARNING";  health_col = yellow; break;
            case 2:  health_str = "CRITICAL"; health_col = red;    break;
        }

        snprintf(buf, sizeof(buf), "Health        : %s", health_str);
        draw_text(renderer, font, 40, y, buf, health_col);
        y += 22;

        snprintf(buf, sizeof(buf), "Maintenance   : %s",
                 st->maintenance_mode ? "ON" : "OFF");
        draw_text(renderer, font, 40, y, buf,
                  st->maintenance_mode ? yellow : gray);
        y += 30;
    } else {
        draw_text(renderer, font, 40, y, "System status unavailable", red);
        y += 40;
    }

    /* STORAGE */
    draw_text(renderer, font, 20, y, "Storage", gray);
    y += 30;

    if (have_storage && sinfo) {
        char buf[128];

        double used_gb  = (double)sinfo->used_size  / (1024.0 * 1024.0 * 1024.0);
        double total_gb = (double)sinfo->total_size / (1024.0 * 1024.0 * 1024.0);
        double free_gb  = (double)sinfo->free_size  / (1024.0 * 1024.0 * 1024.0);

        snprintf(buf, sizeof(buf),
                 "Used / Total  : %.2f / %.2f GB (free %.2f GB)",
                 used_gb, total_gb, free_gb);
        draw_text(renderer, font, 40, y, buf, white);
        y += 24;

        snprintf(buf, sizeof(buf), "Sector size   : %u bytes", sinfo->sector_size);
        draw_text(renderer, font, 40, y, buf, white);
        y += 24;

        snprintf(buf, sizeof(buf), "Max cameras   : %u", sinfo->max_cameras);
        draw_text(renderer, font, 40, y, buf, white);
        y += 30;

        /* Usage bar */
        double used_pct = (sinfo->total_size > 0)
                        ? (100.0 * (double)sinfo->used_size / (double)sinfo->total_size)
                        : 0.0;

        int bar_x = 40;
        int bar_y = y;
        int bar_w = width / 2 - 80;
        int bar_h = 18;

        SDL_Rect bar = { bar_x, bar_y, bar_w, bar_h };
        SDL_SetRenderDrawColor(renderer, 60, 60, 60, 255);
        SDL_RenderFillRect(renderer, &bar);

        SDL_Rect fill = { bar_x, bar_y,
                          (int)(bar_w * (used_pct / 100.0)), bar_h };
        SDL_SetRenderDrawColor(renderer,
                               used_pct < 80.0 ?  46 : 231,
                               used_pct < 80.0 ? 204 :  76,
                               used_pct < 80.0 ? 113 :  60,
                               255);
        SDL_RenderFillRect(renderer, &fill);

        y += 40;
    } else {
        draw_text(renderer, font, 40, y, "Storage info unavailable", red);
        y += 40;
    }

    /* THROUGHPUT (left column, rates only) */

    draw_text(renderer, font, 20, y, "Session throughput (bytes/sec)", gray);
    y += 30;

    if (have_counters && cnt) {
        char buf[128];

        char vps[64], aps[64], gps_bps[64], sps[64], cps[64];
        format_bytes(cnt->video_bytes_per_sec,   vps, sizeof(vps));
        format_bytes(cnt->audio_bytes_per_sec,   aps, sizeof(aps));
        format_bytes(cnt->gps_bytes_per_sec,     gps_bps, sizeof(gps_bps));
        format_bytes(cnt->sensors_bytes_per_sec, sps, sizeof(sps));
        format_bytes(cnt->can_bytes_per_sec,     cps, sizeof(cps));

        snprintf(buf, sizeof(buf), "Video  : %s/s", vps);
        draw_text(renderer, font, 40, y, buf, white);
        y += 24;

        snprintf(buf, sizeof(buf), "Audio  : %s/s", aps);
        draw_text(renderer, font, 40, y, buf, white);
        y += 24;

        snprintf(buf, sizeof(buf), "GPS    : %s/s", gps_bps);
        draw_text(renderer, font, 40, y, buf, white);
        y += 24;

        snprintf(buf, sizeof(buf), "Sensors: %s/s", sps);
        draw_text(renderer, font, 40, y, buf, white);
        y += 24;

        snprintf(buf, sizeof(buf), "CAN    : %s/s", cps);
        draw_text(renderer, font, 40, y, buf, white);
        y += 30;
    } else {
        draw_text(renderer, font, 40, y, "Counters unavailable", red);
        y += 30;
    }
    
    char buf1[128];

    if (have_snapshot_age) {
        snprintf(buf1, sizeof(buf1), "Live snapshot age: %llu ms",
             (unsigned long long)snapshot_age_ms);
        draw_text(renderer, font, 20, height - panel_height - panel_margin_x - 24, buf1, gray);
    }
    
    /* ---- Right column: totals + camera map ---- */
    if (have_counters && cnt) {
        int right_x = width - 320;  /* shifted left to fit everything */
        int ry      = 80;
        char buf2[128];

        draw_text(renderer, font, right_x, ry, "Totals (session)", gray);
        ry += 40;

        snprintf(buf2, sizeof(buf2), "Video chunks : %llu",
                 (unsigned long long)cnt->session_video_chunks);
        draw_text(renderer, font, right_x, ry, buf2, white);
        ry += 20;

        snprintf(buf2, sizeof(buf2), "Video KB     : %.1f",
                 (double)cnt->session_video_bytes / 1024.0);
        draw_text(renderer, font, right_x, ry, buf2, white);
        ry += 20;

        snprintf(buf2, sizeof(buf2), "Audio chunks : %llu",
                 (unsigned long long)cnt->session_audio_chunks);
        draw_text(renderer, font, right_x, ry, buf2, white);
        ry += 20;

        snprintf(buf2, sizeof(buf2), "GPS records  : %llu",
                 (unsigned long long)cnt->session_gps_records);
        draw_text(renderer, font, right_x, ry, buf2, white);
        ry += 20;

        snprintf(buf2, sizeof(buf2), "Sensors recs : %llu",
                 (unsigned long long)cnt->session_sensors_records);
        draw_text(renderer, font, right_x, ry, buf2, white);
        ry += 20;

        snprintf(buf2, sizeof(buf2), "CAN records  : %llu",
                 (unsigned long long)cnt->session_can_records);
        draw_text(renderer, font, right_x, ry, buf2, white);
        ry += 70;

    /* Mini-map of 20 cameras */
    draw_text(renderer, font, right_x, ry, "Cameras activity", gray);
    ry += 40;

    int grid_cols = 4;
    int cell_w    = 32;
    int cell_h    = 32;
    int gap       = 12;

    /* Get camera activity from status->camera_active_mask */
    uint32_t cam_mask = 0;
    if (have_status && st) {
        cam_mask = st->camera_active_mask;
    }

    for (int i = 0; i < MAX_CAMERAS; ++i) {
        int row = i / grid_cols;
        int col = i % grid_cols;

        SDL_Rect r = {
            right_x + col * (cell_w + gap),
            ry + row * (cell_h + gap),
            cell_w,
            cell_h
        };

        /* Camera is active if the corresponding bit in mask is set */
        int active = (cam_mask & (1u << i)) != 0;

        if (active) {
            SDL_SetRenderDrawColor(renderer, 0, 180, 0, 255);
        } else {
            SDL_SetRenderDrawColor(renderer, 60, 60, 60, 255);
        }
        SDL_RenderFillRect(renderer, &r);

        SDL_SetRenderDrawColor(renderer, 120, 120, 120, 255);
        SDL_RenderDrawRect(renderer, &r);

        char cam_label[16];
        snprintf(cam_label, sizeof(cam_label), "%02d", i + 1);

        SDL_Color col_text = active ? (SDL_Color){0, 0, 0, 255}
                                    : (SDL_Color){200, 200, 200, 255};
        draw_text(renderer, font, r.x + 6, r.y + 1, cam_label, col_text);
    }


    /* ---- Bottom three panels: live GPS / Sensors / CAN ---- */

 
    SDL_Rect r_gps = { panel_margin_x,
                       panel_y,
                       panel_width,
                       panel_height };
    SDL_Rect r_sens = { panel_margin_x + panel_width + panel_gap,
                        panel_y,
                        panel_width,
                        panel_height };
    SDL_Rect r_can = { panel_margin_x + 2 * (panel_width + panel_gap),
                       panel_y,
                       panel_width,
                       panel_height };

    /* Background for all three panels */
    SDL_SetRenderDrawColor(renderer, 25, 30, 35, 255);
    SDL_RenderFillRect(renderer, &r_gps);
    SDL_RenderFillRect(renderer, &r_sens);
    SDL_RenderFillRect(renderer, &r_can);

    SDL_SetRenderDrawColor(renderer, 80, 80, 80, 255);
    SDL_RenderDrawRect(renderer, &r_gps);
    SDL_RenderDrawRect(renderer, &r_sens);
    SDL_RenderDrawRect(renderer, &r_can);

    if (have_live && live) {
        char buf[256];

        /* ---- Live telemetry snapshot age (latency indicator) ---- */

        if (have_live && live && live->snapshot_time_ms > 0) {
            uint64_t now_ms = get_current_timestamp_ms();  // wall-clock time, same as in daemon
            if (now_ms >= (uint64_t)live->snapshot_time_ms) {
                snapshot_age_ms = now_ms - (uint64_t)live->snapshot_time_ms;
            } else {
                snapshot_age_ms = 0;
            }
            have_snapshot_age = 1;
        }

        /* GPS panel */
        int x = r_gps.x + 8;
        int yy = r_gps.y + 8;
        draw_text(renderer, font, x, yy, "GPS", gray);
        yy += 24;

        if (live->gps_valid) {
            snprintf(buf, sizeof(buf), "lat: %.6f", live->gps.latitude);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "lon: %.6f", live->gps.longitude);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "speed: %.1f", live->gps.speed);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "sats: %u, fix: %u",
                     live->gps.satellites,
                     live->gps.fix_type);
            draw_text(renderer, font, x, yy, buf, white);
        } else {
            draw_text(renderer, font, x, yy, "no recent GPS data", red);
        }

        /* Sensors panel */
        x = r_sens.x + 8;
        yy = r_sens.y + 8;
        draw_text(renderer, font, x, yy, "Sensors", gray);
        yy += 24;

        if (live->sensors_valid) {
            snprintf(buf, sizeof(buf), "ax: %.3f", live->sensors.acceleration_x);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "ay: %.3f", live->sensors.acceleration_y);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "az: %.3f", live->sensors.acceleration_z);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "temp: %.1f C, hum: %.1f%%",
                     live->sensors.temperature,
                     live->sensors.humidity);
            draw_text(renderer, font, x, yy, buf, white);
        } else {
            draw_text(renderer, font, x, yy, "no recent Sensors data", red);
        }

        /* CAN panel */
        x = r_can.x + 8;
        yy = r_can.y + 8;
        draw_text(renderer, font, x, yy, "CAN", gray);
        yy += 24;

        if (live->can_valid) {
            snprintf(buf, sizeof(buf), "speed: %.1f km/h", live->can.speed_kmh);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "RPM  : %.0f  throt: %.0f%%", live->can.rpm, live->can.throttle_pct);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "cool : %.0f C  oil: %.0f C", live->can.coolant_temp_c, live->can.oil_temp_c);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "fuel : %.0f%%  brake: %.0f%%",
                     live->can.fuel_pct, live->can.brake_pct);
            draw_text(renderer, font, x, yy, buf, white);
            yy += 20;

            snprintf(buf, sizeof(buf), "steer: %.1f  turn: %d  door: %d",
                     live->can.steering_angle_deg, live->can.turn_signals, live->can.door_status);
            draw_text(renderer, font, x, yy, buf, white);

        } else {
            draw_text(renderer, font, x, yy, "no recent CAN data", red);
        }


    } else {
        draw_text(renderer, font,
                  r_gps.x + 8,
                  r_gps.y + 8,
                  "live telemetry unavailable",
                  red);
    }


    /* Frame counters line (all cameras) -- above the hint bar */

    if (have_counters && cnt) {
        char buf_frames[256];
        snprintf(buf_frames, sizeof(buf_frames),
                 "Frames (all cameras): in=%llu / written=%llu / dropped=%llu",
                 (unsigned long long)cnt->video_frames_enqueued,
                 (unsigned long long)cnt->video_frames_written,
                 (unsigned long long)cnt->video_frames_dropped);  // <-- here

        // Slightly above the hint bar
        draw_text(renderer, font, 20, height - 52, buf_frames, gray);
    }


    /* Bottom hint bar */
    draw_text(renderer, font, 20, height - 30,
              "ESC / Close window to exit (q: shutdown, f: format)", gray);

    SDL_RenderPresent(renderer);
    }
}



/* ===== main ===== */

int main(void)
{
    signal(SIGINT,  handle_signal);
    signal(SIGTERM, handle_signal);

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init error: %s\n", SDL_GetError());
        return 1;
    }
    if (TTF_Init() != 0) {
        fprintf(stderr, "TTF_Init error: %s\n", TTF_GetError());
        SDL_Quit();
        return 1;
    }

    int width  = 1200;
    int height = 800;

    SDL_Window *win = SDL_CreateWindow("Telemetry Daemon Monitor",
                                       SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED,
                                       width, height,
                                       SDL_WINDOW_SHOWN);
    if (!win) {
        fprintf(stderr, "SDL_CreateWindow error: %s\n", SDL_GetError());
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    SDL_Renderer *renderer = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!renderer) {
        fprintf(stderr, "SDL_CreateRenderer error: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    TTF_Font *font = TTF_OpenFont("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 16);
    if (!font) {
        fprintf(stderr, "TTF_OpenFont error: %s\n", TTF_GetError());
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(win);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    system_status_t             status;
    storage_info_t              sinfo;
    data_counters_t             counters;
    live_telemetry_snapshot_t   live;

    int have_status   = 0;
    int have_storage  = 0;
    int have_counters = 0;
    int have_live     = 0;

    uint32_t last_state_poll_ms = 0;
    uint32_t last_live_poll_ms  = 0;
    const uint32_t state_poll_interval_ms = 1000;  /* heavy requests: once per second */
    const uint32_t live_poll_interval_ms  = 200;  /* lightweight live telemetry: 10 Hz */

    while (g_running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) {
                g_running = 0;
            } else if (e.type == SDL_KEYDOWN) {
                switch (e.key.keysym.sym) {
                    case SDLK_ESCAPE:
                        g_running = 0;
                        break;
                    case SDLK_q:
                       fprintf(stderr, "[CLIENT] key 'q' pressed, sending CMD_SHUTDOWN_DAEMON\n");
                        fflush(stderr);
                        send_shutdown_command();
                        g_running = 0;
                        break;

                    case SDLK_f:
                        fprintf(stderr, "[CLIENT] key 'f' pressed, sending CMD_FORMAT_STORAGE\n");
                        fflush(stderr);
                        // Format storage
                        send_simple_command(CMD_FORMAT_STORAGE, "CMD_FORMAT_STORAGE");
                        // Shut down the daemon
                        sleep(1);
                        send_shutdown_command();
                        g_running = 0;
                        break;
                    case SDLK_a:
                        if (g_audio_monitor_pid > 0)
                            stop_audio_monitor();
                        else
                        start_audio_monitor();
                        break;
                    default:
                        break;
                }
            }
        }

        uint32_t now = SDL_GetTicks();

        /* Heavy requests (status, storage, counters) -- less frequent */
        if (now - last_state_poll_ms >= state_poll_interval_ms) {
            fetch_daemon_state(&status, &sinfo, &counters,
                               &have_status, &have_storage, &have_counters);
            last_state_poll_ms = now;

            /* Console output for dropped frames debugging */
            if (have_counters) {
                static uint64_t last_enq = 0, last_wr = 0, last_dr = 0;
                if (counters.video_frames_enqueued != last_enq ||
                    counters.video_frames_dropped != last_dr) {
                    fprintf(stderr, "[SYNC] enqueued=%llu written=%llu dropped=%llu (delta_drop=%llu)\n",
                            (unsigned long long)counters.video_frames_enqueued,
                            (unsigned long long)counters.video_frames_written,
                            (unsigned long long)counters.video_frames_dropped,
                            (unsigned long long)(counters.video_frames_dropped - last_dr));
                    last_enq = counters.video_frames_enqueued;
                    last_wr = counters.video_frames_written;
                    last_dr = counters.video_frames_dropped;
                }
            }
        }

        /* Live telemetry (GPS / Sensors / CAN) -- more frequent */
        if (now - last_live_poll_ms >= live_poll_interval_ms) {
            fetch_live_telemetry(&live, &have_live);
            last_live_poll_ms = now;
        }

        draw_scene(renderer, font,
                   have_status   ? &status   : NULL,
                   have_storage  ? &sinfo    : NULL,
                   have_counters ? &counters : NULL,
                   have_live     ? &live     : NULL,
                   have_status,
                   have_storage,
                   have_counters,
                   have_live,
                   width, height);

        SDL_Delay(33);
    }

    TTF_CloseFont(font);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    TTF_Quit();
    SDL_Quit();

    return 0;
}

