/* camera_capture.c -- RTSP client version using network_check_rtsp_availability() */

#include "camera_capture.h"
#include "logger.h"
#include "system_log.h"
#include "data_synchronizer.h"
#include "camera_state.h"
#include "common_utils.h"
#include "errors.h"
#include "rtp_receiver.h"
#include "common.h"
#include "network_utils.h"   

#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>

extern char **environ;

typedef struct camera_capture_context_s {
    uint8_t                  camera_id;
    bool                     is_running;
    bool                     is_available;
    bool                     use_rtp;          /* true -- camera sends RTP directly to our port */
    pthread_t                thread_id;
    const camera_config_t   *config;
    uint16_t                 rtp_port;        /* local rtp_receiver port */
    pid_t                    rtsp_client_pid; /* PID of local RTSP client (gst-launch-1.0) */
    int                      detected_codec;  /* -1=unknown, 0=h264, 1=h265 (from RTSP DESCRIBE) */
    int                      rtsp_retry_count;     /* number of failed RTSP client restarts */
    uint64_t                 rtsp_next_retry_ms;   /* earliest time to attempt next restart */
    uint64_t                 rtsp_started_ms;      /* when the current RTSP client was spawned */
    bool                     rtsp_permanently_failed; /* true after 5 failures — skip until system restart */
} camera_capture_context_t;

#define CAMERA_RTSP_RETRY_DELAY_MS   120000   /* longest delay between retries */
#define CAMERA_RTSP_FIRST_DELAY_MS   2000     /* first retry; doubles up to the longest */
#define CAMERA_RTSP_STABLE_MS        60000    /* a client that ran this long counts as healthy */

static camera_capture_context_t g_camera_contexts[MAX_CAMERAS];
static bool g_initialized = false;
static pthread_t g_monitor_thread;
static volatile int g_monitor_stop_requested = 0;

/* ---------- helper functions ---------- */

/*
 * Determines whether this is a direct RTP mode URL:
 *  - rtsp://localhost:8554/...
 *  - rtsp://127.0.0.1:8554/...
 *  - rtsp://0.0.0.0:8554/...
 *  - rtsp://VIDEO_RTP_LISTEN_ADDR:8554/...
 *  - rtsp://CAMERA_EMITTER_HOST:8554/...   <-- emulator on another host
 *
 * Expected port: VIDEO_RTP_BASE_PORT + (cam_id - 1)
 */
static bool is_rtp_mode_url(const char *rtsp_url, uint8_t cam0, uint16_t *out_port)
{
    if (!rtsp_url) {
        return false;
    }

    char host[256] = {0};
    int port = 0;

    if (sscanf(rtsp_url, "rtsp://%255[^:]:%d", host, &port) != 2) {
        return false;
    }

    int expected_port = VIDEO_RTP_BASE_PORT + (int)cam0;

    if (port == expected_port) {
        if (strcmp(host, "localhost") == 0 ||
            strcmp(host, "127.0.0.1") == 0 ||
            strcmp(host, VIDEO_RTP_LISTEN_ADDR) == 0 ||
            strcmp(host, "0.0.0.0") == 0)
        {
            if (out_port) *out_port = (uint16_t)port;
            return true;
        }
    }

    return false;
}


/* Return the effective codec string for this camera: detected > configured */
static const char* effective_codec(const camera_capture_context_t *ctx)
{
    if (ctx->detected_codec == 1) return "h265";
    if (ctx->detected_codec == 0) return "h264";
    return (ctx->config && ctx->config->codec) ? ctx->config->codec : "h264";
}

/* ---------- local RTSP client management (gst-launch-1.0) ---------- */

static pid_t start_rtsp_client(camera_capture_context_t *context)
{
    if (!context || !context->config || !context->config->rtsp_url) {
        return -1;
    }

    const camera_config_t *cfg = context->config;
    uint8_t camera_id = context->camera_id;

    const char *codec_str = effective_codec(context);
    bool is_h265 = (strcmp(codec_str, "h265") == 0 ||
                    strcmp(codec_str, "hevc") == 0);

    /* --------- prepare argv for gst-launch-1.0 ---------
     * protocols=tcp: RTP interleaved in the RTSP TCP connection. Only the
     * RTSP port has to be reachable (no UDP), which matters when the cameras
     * are on another host or behind a firewall, and no packets are lost to
     * UDP buffer overruns under load. */
    char arg_location[512];
    char arg_host[128];
    char arg_port[64];

    snprintf(arg_location, sizeof(arg_location), "location=%s", cfg->rtsp_url);
    snprintf(arg_host, sizeof(arg_host), "host=%s", VIDEO_RTP_CLIENT_ADDR);
    snprintf(arg_port, sizeof(arg_port), "port=%u", (unsigned)context->rtp_port);

    const char *argv_h264[] = {
        "gst-launch-1.0", "-q",
        "rtspsrc", arg_location, "latency=100", "protocols=tcp",
        "!", "rtph264depay",
        "!", "h264parse", "config-interval=-1",
        "!", "video/x-h264,stream-format=byte-stream",
        "!", "tcpclientsink", arg_host, arg_port, "sync=false", "async=false",
        NULL
    };

    const char *argv_h265[] = {
        "gst-launch-1.0", "-q",
        "rtspsrc", arg_location, "latency=100", "protocols=tcp",
        "!", "rtph265depay",
        "!", "h265parse", "config-interval=-1",
        "!", "video/x-h265,stream-format=byte-stream",
        "!", "tcpclientsink", arg_host, arg_port, "sync=false", "async=false",
        NULL
    };

    const char *const *argv = is_h265 ? argv_h265 : argv_h264;

    /* --------- env --------- */
    char env_gst_debug[] = "GST_DEBUG=2";
    char *envp[] = { env_gst_debug, NULL };

    /* --------- stdout/stderr -> logs/rtsp_cam_<id>.log --------- */
    char log_path[256];
    snprintf(log_path, sizeof(log_path), "logs/rtsp_cam_%u.log", camera_id);

    int log_fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (log_fd < 0) {
        log_fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
    }

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);

    if (log_fd >= 0) {
        posix_spawn_file_actions_adddup2(&fa, log_fd, STDOUT_FILENO);
        posix_spawn_file_actions_adddup2(&fa, log_fd, STDERR_FILENO);

        /* IMPORTANT: this will close log_fd in the CHILD (after dup2), but NOT in the parent */
        posix_spawn_file_actions_addclose(&fa, log_fd);
    }

    /* IMPORTANT: place child process into its own process group
     * so that Ctrl+C (SIGINT) in foreground mode does not kill gst-launch-1.0 */
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);  /* 0 = new group with PGID = child PID */

    pid_t pid = -1;
    int rc = posix_spawnp(&pid,
                          "gst-launch-1.0",
                          &fa,
                          &attr,
                          (char * const *)argv,
                          envp);

    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);

    /* IMPORTANT: close log_fd in the PARENT, otherwise FD will leak */
    if (log_fd >= 0) {
        close(log_fd);
        log_fd = -1;
    }

    if (rc != 0) {
        log_error("Camera %u: posix_spawnp(gst-launch-1.0) failed: rc=%d (%s)",
                  camera_id, rc, strerror(rc));
        context->rtsp_client_pid = -1;
        return -1;
    }

    log_info("Camera %u: spawned RTSP client pid=%d (%s -> %s:%u codec=%s)",
             camera_id, (int)pid, cfg->rtsp_url,
             VIDEO_RTP_CLIENT_ADDR, (unsigned)context->rtp_port, codec_str);

    context->rtsp_client_pid = pid;
    context->rtsp_started_ms = get_current_timestamp_ms();
    return pid;
}


static void stop_rtsp_client(camera_capture_context_t *context)
{
    if (!context) return;

    pid_t pid = context->rtsp_client_pid;
    if (pid <= 0) {
        return;
    }

    // Send SIGTERM first
    if (kill(pid, 0) == 0) {
        kill(pid, SIGTERM);
    }

    // Wait up to 2 seconds with WNOHANG polling
    int status = 0;
    pid_t r = 0;
    for (int i = 0; i < 20; i++) {  // 20 * 100ms = 2 seconds
        r = waitpid(pid, &status, WNOHANG);
        if (r != 0) break;
        usleep(100000);  // 100ms
    }

    if (r == 0) {
        // Still running after timeout - send SIGKILL
        log_warn("Camera %u: RTSP client pid=%d didn't exit after SIGTERM, sending SIGKILL",
                 context->camera_id, (int)pid);
        kill(pid, SIGKILL);
        // One more try with short wait
        for (int i = 0; i < 5; i++) {
            r = waitpid(pid, &status, WNOHANG);
            if (r != 0) break;
            usleep(100000);
        }
    }

    if (r > 0) {
        log_info("Camera %u: RTSP client pid=%d exited with status=%d",
                 context->camera_id, (int)pid, status);
    } else {
        log_warn("Camera %u: RTSP client pid=%d may still be running (zombied)",
                 context->camera_id, (int)pid);
    }

    context->rtsp_client_pid = -1;
}

/* periodically check whether the child process has exited on its own */
static void reap_rtsp_client_if_exited(camera_capture_context_t *context)
{
    if (!context) return;
    pid_t pid = context->rtsp_client_pid;
    if (pid <= 0) {
        return;
    }

    int status = 0;
    pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == 0) {
        return; /* still alive */
    }
    if (r > 0) {
        log_info("Camera %u: RTSP client pid=%d exited (status=%d)",
                 context->camera_id, (int)pid, status);
        context->rtsp_client_pid = -1;
        /* Schedule a retry with exponential backoff (2 s, 4 s, ... 120 s).
         * A client that ran for a while before exiting (a camera rebooted,
         * a stream ended) starts again from the shortest delay. The camera
         * is never given up: on a vehicle it may come back at any time. */
        uint64_t now_ms = get_current_timestamp_ms();
        if (context->rtsp_started_ms != 0 &&
            now_ms - context->rtsp_started_ms >= CAMERA_RTSP_STABLE_MS) {
            context->rtsp_retry_count = 0;
        }
        context->rtsp_retry_count++;
        uint64_t delay = CAMERA_RTSP_FIRST_DELAY_MS;
        for (int i = 1; i < context->rtsp_retry_count && delay < CAMERA_RTSP_RETRY_DELAY_MS; i++)
            delay *= 2;
        if (delay > CAMERA_RTSP_RETRY_DELAY_MS)
            delay = CAMERA_RTSP_RETRY_DELAY_MS;
        context->rtsp_next_retry_ms = now_ms + delay;
        log_warn("Camera %u: RTSP client exited (failure %d in a row), next attempt in %llu ms",
                 (unsigned)context->camera_id + 1, context->rtsp_retry_count,
                 (unsigned long long)delay);
        return;
    }
    if (r < 0 && errno == ECHILD) {
        context->rtsp_client_pid = -1;
    }
}

/* ---------- per-camera capture / monitoring thread ---------- */

static void* camera_capture_thread(void* arg)
{
    camera_capture_context_t* context = (camera_capture_context_t*)arg;
    uint8_t cam0 = context->camera_id;            /* 0..19 */
    uint32_t cam_num = (uint32_t)cam0 + 1;        /* 1..20 for display */
    const camera_config_t* config = context->config;

    log_info("Camera %u capture/monitor thread started (cam0=%u), url=%s",
             cam_num, (unsigned)cam0, config ? config->rtsp_url : "(null)");

    uint64_t last_status_check = 0;

    while (context->is_running) {
        uint64_t now_ms = get_current_timestamp_ms();

        /* Periodic camera availability check via TCP (RTSP) */
        if (now_ms - last_status_check > CAMERA_AVAILABILITY_CHECK_INTERVAL_MS) {
            bool available = (network_check_rtsp_availability(config->rtsp_url,
                                                             CAMERA_AVAILABILITY_CHECK_TIMEOUT_MS) != 0);
            if (available != context->is_available) {
                context->is_available = available;
                if (available) {
                    /* Probe actual codec via RTSP DESCRIBE */
                    int probed = network_rtsp_detect_codec(config->rtsp_url, 2000);
                    if (probed >= 0 && probed != context->detected_codec) {
                        const char *old_c = effective_codec(context);
                        context->detected_codec = probed;
                        const char *new_c = effective_codec(context);
                        log_info("Camera %d: codec changed %s -> %s, restarting RTP receiver",
                                 cam_num, old_c, new_c);
                        rtp_receiver_stop(cam0);
                        /* RTSP client uses old codec — kill it so it restarts with new one */
                        stop_rtsp_client(context);
                    }
                    log_info("Camera %d became available (codec=%s)", cam_num, effective_codec(context));
                    /* Reset retry backoff on successful availability */
                    if (context->rtsp_retry_count > 0 || context->rtsp_permanently_failed) {
                        log_info("Camera %d: resetting retry counter (was %d, perm_failed=%d)",
                                 cam_num, context->rtsp_retry_count, context->rtsp_permanently_failed);
                        context->rtsp_retry_count = 0;
                        context->rtsp_next_retry_ms = 0;
                        context->rtsp_permanently_failed = false;
                    }
                    camera_state_update(cam0, CAMERA_STATUS_ACTIVE);
                    camera_state_mark_stream_recovery(cam0, now_ms);
                } else {
                    log_warn("Camera %d became unavailable", cam_num);
                    camera_state_update(cam0, CAMERA_STATUS_ERROR);
                    camera_state_mark_stream_interruption(cam0, now_ms);
                }
            }
            last_status_check = now_ms;
        }

        /* ensure the RTP receiver for this camera is alive */
        if (!rtp_receiver_is_running(cam0)) {
            const char *eff = effective_codec(context);
            rtp_codec_t codec = (strcmp(eff, "h265") == 0) ?
                                 RTP_CODEC_H265 : RTP_CODEC_H264;

            log_info("Camera %u (cam0=%u): calling rtp_receiver_start on %s:%u (%s)",
                    cam_num, (unsigned)cam0,
                    VIDEO_RTP_LISTEN_ADDR, context->rtp_port, eff);

            int rc = rtp_receiver_start(cam0,
                                        VIDEO_RTP_LISTEN_ADDR,
                                        context->rtp_port,
                                        codec);

            log_info("Camera %u: rtp_receiver_start rc=%d", cam_num, rc);

            if (rc != SUCCESS) {
                log_error("Camera %d: failed to (re)start RTP receiver on %s:%u (%s): %d",
                          cam_num,
                          VIDEO_RTP_LISTEN_ADDR,
                          context->rtp_port,
                          eff,
                          rc);
            } else {
                log_info("Camera %d: RTP receiver (re)started on %s:%u",
                         cam_num,
                         VIDEO_RTP_LISTEN_ADDR,
                         context->rtp_port);
            }
        }

        /* direct RTP mode -- wait for external client (emitter/camera) */
                /* direct RTP mode -- wait for external client (emitter/camera) */
        if (context->use_rtp) {
            /* nothing additional to do */
        } else {
            /* RTSP mode: start/maintain local RTSP client via GStreamer */

            reap_rtsp_client_if_exited(context);

            /*
             * IMPORTANT:
             * The RTSP client is NO LONGER stopped based on network_check_rtsp_availability().
             * The availability check now only affects camera_state and GUI;
             * the stream is not killed. The RTSP client must always be running
             * if the camera is configured.
             */

            if (context->rtsp_client_pid <= 0 && !context->rtsp_permanently_failed) {
                uint64_t now = get_current_timestamp_ms();
                if (context->rtsp_retry_count == 0 || now >= context->rtsp_next_retry_ms) {
                    start_rtsp_client(context);
                }
            }
        }


        usleep(CAMERA_THREAD_SLEEP_US); /* CPU optimization */
    }

    if (!context->use_rtp && context->rtsp_client_pid > 0) {
        stop_rtsp_client(context);
    }

    log_info("Camera %u capture/monitor thread stopped (cam0=%u)", cam_num, (unsigned)cam0);

    return NULL;
}

/* ---------- module initialization / cleanup ---------- */

int camera_capture_init(void)
{
    if (g_initialized) {
        return SUCCESS;
    }

    memset(g_camera_contexts, 0, sizeof(g_camera_contexts));

    for (int i = 0; i < g_cfg->camera_count; i++) {
        const camera_config_t* cfg = get_camera_config((uint32_t)i);
        if (cfg) {
            g_camera_contexts[i].camera_id       = (uint8_t)i;   /* cam0 = 0..MAX_CAMERAS-1 */
            g_camera_contexts[i].config          = cfg;
            g_camera_contexts[i].is_running      = false;
            g_camera_contexts[i].is_available    = false;
            g_camera_contexts[i].use_rtp         = false;
            g_camera_contexts[i].rtp_port        = 0;
            g_camera_contexts[i].rtsp_client_pid = -1;
        }
    }

    g_initialized = true;
    log_info("Camera capture module initialized");
    return SUCCESS;
}

int camera_capture_cleanup(void)
{
    if (!g_initialized) {
        return SUCCESS;
    }

    log_info("Camera capture cleanup: signaling all threads to stop...");

    /* 1) First signal all threads to stop */
    for (int i = 0; i < g_cfg->camera_count; i++) {
        g_camera_contexts[i].is_running = false;
    }

    /* 2) Stop all RTP receivers (closes sockets, wakes recv/accept) */
    log_info("Camera capture cleanup: stopping RTP receivers...");
    for (int i = 0; i < g_cfg->camera_count; i++) {
        rtp_receiver_stop((uint32_t)i);
    }

    /* 3) Stop all RTSP clients (GStreamer processes) */
    log_info("Camera capture cleanup: stopping RTSP clients...");
    for (int i = 0; i < g_cfg->camera_count; i++) {
        if (!g_camera_contexts[i].use_rtp && g_camera_contexts[i].rtsp_client_pid > 0) {
            stop_rtsp_client(&g_camera_contexts[i]);
        }
    }

    /* 4) Now join all capture threads (with timeout to avoid hanging) */
    log_info("Camera capture cleanup: joining capture threads...");
    for (int i = 0; i < g_cfg->camera_count; i++) {
        if (g_camera_contexts[i].thread_id != 0) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 2;  // 2 seconds per thread

            int jrc = pthread_timedjoin_np(g_camera_contexts[i].thread_id, NULL, &ts);
            if (jrc != 0) {
                log_warn("Camera %d capture thread join timeout/error: %d", i, jrc);
            }
            g_camera_contexts[i].thread_id = 0;
        }
    }

    g_initialized = false;
    log_info("Camera capture module cleanup completed");
    return SUCCESS;
}

/* ---------- camera start / stop ---------- */

int camera_capture_start(uint8_t cam0)
{
    if (cam0 >= MAX_CAMERAS) {
        return ERROR_INVALID_CAMERA;
    }

    uint32_t cam_num = (uint32_t)cam0 + 1;

    camera_capture_context_t* context = &g_camera_contexts[cam0];
    if (context->is_running) {
        log_warn("Camera %u is already running (cam0=%u)", cam_num, (unsigned)cam0);
        return SUCCESS;
    }

    const camera_config_t* cfg = context->config;
    if (!cfg) {
        return ERROR_INVALID_PARAMETER;
    }

    uint16_t rtp_port = 0;
    bool use_rtp_url = is_rtp_mode_url(cfg->rtsp_url, cam0, &rtp_port);

    if (use_rtp_url) {
        context->use_rtp  = true;
        context->rtp_port = rtp_port;
    } else {
        context->use_rtp  = false;
        context->rtp_port = (uint16_t)(VIDEO_RTP_BASE_PORT + cam0);
    }

    context->rtsp_client_pid = -1;
    context->detected_codec  = -1;  /* unknown until probed */

    context->is_available = (network_check_rtsp_availability(cfg->rtsp_url, 2000) != 0);

    if (!context->is_available) {
        log_warn("Camera %u is not available, starting in monitoring mode (cam0=%u)", cam_num, (unsigned)cam0);
        camera_state_update((uint8_t)cam0, CAMERA_STATUS_INACTIVE);
    } else {
        /* Probe actual codec via RTSP DESCRIBE */
        int probed = network_rtsp_detect_codec(cfg->rtsp_url, 2000);
        if (probed >= 0) context->detected_codec = probed;
        camera_state_update((uint8_t)cam0, CAMERA_STATUS_ACTIVE);
    }

    const char *eff = effective_codec(context);
    rtp_codec_t codec = (strcmp(eff, "h265") == 0) ?
                         RTP_CODEC_H265 : RTP_CODEC_H264;

    int rc = rtp_receiver_start((uint32_t)cam0,
                               VIDEO_RTP_LISTEN_ADDR,
                               context->rtp_port,
                               codec);

    if (rc != SUCCESS) {
        log_error("Camera %u: failed to start RTP receiver on %s:%u (%s) cam0=%u: %d",
                  cam_num,
                  VIDEO_RTP_LISTEN_ADDR,
                  context->rtp_port,
                  eff,
                  (unsigned)cam0,
                  rc);
    } else {
        log_info("Camera %u: RTP receiver started on %s:%u (%s) cam0=%u",
                 cam_num,
                 VIDEO_RTP_LISTEN_ADDR,
                 context->rtp_port,
                 eff,
                 (unsigned)cam0);
    }

    context->is_running = true;
    int result = pthread_create(&context->thread_id, NULL,
                                camera_capture_thread, context);
    if (result != 0) {
        context->is_running = false;
        log_error("Failed to create capture thread for camera %u (cam0=%u): %d", cam_num, (unsigned)cam0, result);
        rtp_receiver_stop((uint32_t)cam0);
        return ERROR_CAMERA_INIT;
    }

    log_info("Camera %u capture started (cam0=%u) (available: %s, mode: %s)",
             cam_num,
             (unsigned)cam0,
             context->is_available ? "yes" : "no",
             context->use_rtp ? "RTP-direct" : "RTSP+GStreamer");
    return SUCCESS;
}

int camera_capture_stop(uint8_t cam0)
{
    if (cam0 >= MAX_CAMERAS) {
        return ERROR_INVALID_CAMERA;
    }

    uint32_t cam_num = (uint32_t)cam0 + 1;

    camera_capture_context_t* context = &g_camera_contexts[cam0];
    if (!context->is_running) {
        return SUCCESS;
    }

    context->is_running = false;

    // Timed join to avoid blocking forever
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 3;
    int jrc = pthread_timedjoin_np(context->thread_id, NULL, &ts);
    if (jrc != 0) {
        log_warn("Camera %u capture thread join timeout/error: %d", cam_num, jrc);
    }

    if (!context->use_rtp && context->rtsp_client_pid > 0) {
        stop_rtsp_client(context);
    }

    rtp_receiver_stop((uint32_t)cam0);

    log_info("Camera %u capture stopped (cam0=%u)", cam_num, (unsigned)cam0);
    return SUCCESS;
}
  
/* ---------- helper APIs ---------- */

bool camera_capture_is_running(uint8_t camera_id)
{
    /* camera_id is already cam0 (0..MAX_CAMERAS-1) here */
    if (camera_id >= MAX_CAMERAS)
    {
        return false;
    }

    return g_camera_contexts[camera_id].is_running;
}

bool camera_capture_check_availability(uint8_t cam0)
{
    if (cam0 >= MAX_CAMERAS) {
        return false;
    }

    const camera_config_t* config = get_camera_config((uint32_t)cam0);
    if (!config) {
        return false;
    }

    return (network_check_rtsp_availability(config->rtsp_url, 2000) != 0);
}

int camera_capture_get_active_cameras(uint8_t* active_cameras, uint32_t* count)
{
    if (!active_cameras || !count) {
        return ERROR_INVALID_PARAMETER;
    }

    uint32_t active_count = 0;
    for (int i = 0; i < g_cfg->camera_count; i++) {
        if (g_camera_contexts[i].is_running &&
            g_camera_contexts[i].is_available) {
            active_cameras[active_count++] = g_camera_contexts[i].camera_id;
        }
    }

    *count = active_count;
    return SUCCESS;
}

/* ---------- background monitor for all cameras ---------- */

static void* camera_capture_monitor_thread(void* arg)
{
    (void)arg;

    for (int camera_id = 0; camera_id < g_cfg->camera_count && !g_monitor_stop_requested; camera_id++) {
        const camera_config_t* config = get_camera_config(camera_id);
        if (config) {
            camera_capture_start((uint8_t)camera_id);
        }
    }

    while (!g_monitor_stop_requested) {
        for (int camera_id = 0; camera_id < g_cfg->camera_count && !g_monitor_stop_requested; camera_id++) {
            camera_state_t state;
            if (camera_state_get(camera_id, &state) == SUCCESS) {
                if (state.status == CAMERA_STATUS_ERROR &&
                    camera_capture_check_availability(camera_id) &&
                    !camera_capture_is_running(camera_id))
                {
                    log_warn("Restarting camera %d due to recovery", camera_id);
                    camera_capture_start((uint8_t)camera_id);
                }
            }
        }

        /* Use short intervals to respond to stop_requested faster */
        for (int i = 0; i < 50 && !g_monitor_stop_requested; i++) {
            usleep(100000);  /* 100ms x 50 = 5 sec */
        }
    }

    log_info("Camera monitor thread exiting");
    return NULL;
}

int camera_capture_start_monitoring_thread(void)
{
    g_monitor_stop_requested = 0;
    int rc = pthread_create(&g_monitor_thread, NULL,
                            camera_capture_monitor_thread, NULL);
    if (rc != 0) {
        log_error("Failed to start camera monitor thread: %d", rc);
        return ERROR_CAMERA_INIT;
    }
    return SUCCESS;
}

void camera_capture_stop_monitoring_thread(void)
{
    if (g_monitor_stop_requested) {
        return;  /* Already stopped */
    }
    log_info("Stopping camera monitor thread...");
    g_monitor_stop_requested = 1;

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 3;  // 3 seconds maximum

    int jrc = pthread_timedjoin_np(g_monitor_thread, NULL, &ts);
    if (jrc != 0) {
        log_warn("Camera monitor thread join timeout/error: %d", jrc);
    } else {
        log_info("Camera monitor thread stopped");
    }
}
