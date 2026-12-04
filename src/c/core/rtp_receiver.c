/* rtp_receiver.c */

#include "rtp_receiver.h"
#include "common.h"
#include "logger.h"
#include "errors.h"
#include "data_synchronizer.h"
#include "time_management.h"
#include "camera_state.h"
#include "raw_storage.h"
#include "common_utils.h"

#include <pthread.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>

#ifndef RTP_TCP_RECV_BUF_SIZE
#define RTP_TCP_RECV_BUF_SIZE (64 * 1024)
#endif

/* Maximum accumulation buffer size (per camera) for the TCP AnnexB stream.
 * If no startcode is found for a long time (corrupted stream), prevent unbounded growth. */
#ifndef RTP_STREAM_BUF_MAX
#define RTP_STREAM_BUF_MAX (4 * 1024 * 1024)
#endif

#ifndef RTP_STREAM_BUF_INIT
#define RTP_STREAM_BUF_INIT (256 * 1024)
#endif

typedef struct {
    uint32_t    camera_id;
    rtp_codec_t codec;

    char        listen_ip[64];
    uint16_t    listen_port;

    int         sock;         // listen socket
    int         client_sock;  // accepted socket

    pthread_t   thread;
    pthread_mutex_t lock;

    volatile int running;

    /* TCP stream AnnexB accumulator */
    uint8_t*    stream_buf;
    size_t      stream_len;
    size_t      stream_cap;

    uint64_t    drop_junk_bytes;
    uint64_t    drop_overflow_cnt;

    // Interruption diagnostics
    uint64_t    last_packet_time_ms;
    int         stream_active;
    int         interruption_reported;

    // NAL type counters for diagnostics (H.265)
    uint64_t    nal_cnt_vps;       // VPS (32)
    uint64_t    nal_cnt_sps;       // SPS (33)
    uint64_t    nal_cnt_pps;       // PPS (34)
    uint64_t    nal_cnt_aud;       // AUD (35)
    uint64_t    nal_cnt_sei;       // SEI prefix/suffix (39/40)
    uint64_t    nal_cnt_idr;       // IDR (19/20)
    uint64_t    nal_cnt_trail;     // TRAIL_R/N (1/0)
    uint64_t    nal_cnt_other;     // Other NALs
    uint64_t    nal_bytes_total;   // Total NAL payload bytes
    uint64_t    last_nal_diag_ms;  // Last diagnostic log time
} rtp_cam_ctx_t;

static rtp_cam_ctx_t g_ctx[MAX_CAMERAS];
static int g_inited = 0;

static void close_fd_safe(int *fd)
{
    if (fd && *fd >= 0) {
        close(*fd);
        *fd = -1;
    }
}

/* Find AnnexB startcode (00 00 01) or (00 00 00 01) starting from pos.
 * Returns 1 if found and writes idx and sc_len (3 or 4).
 * Returns 0 if not found. */
static int annexb_find_startcode(const uint8_t* p, size_t n, size_t pos, size_t* idx, size_t* sc_len)
{
    if (!p || n < 3 || pos >= n) return 0;

    /* scan up to at least n-3 */
    for (size_t i = pos; i + 3 <= n; ++i) {
        if (p[i] == 0x00 && p[i + 1] == 0x00) {
            if (p[i + 2] == 0x01) {
                if (idx) *idx = i;
                if (sc_len) *sc_len = 3;
                return 1;
            }
            if (i + 4 <= n && p[i + 2] == 0x00 && p[i + 3] == 0x01) {
                if (idx) *idx = i;
                if (sc_len) *sc_len = 4;
                return 1;
            }
        }
    }
    return 0;
}

static int stream_buf_reserve(rtp_cam_ctx_t* ctx, size_t need_total)
{
    if (!ctx) return 0;

    if (need_total <= ctx->stream_cap) return 1;

    size_t new_cap = ctx->stream_cap ? ctx->stream_cap : (size_t)RTP_STREAM_BUF_INIT;
    while (new_cap < need_total) {
        new_cap *= 2;
        if (new_cap > (size_t)RTP_STREAM_BUF_MAX) {
            new_cap = (size_t)RTP_STREAM_BUF_MAX;
            break;
        }
    }

    if (new_cap < need_total) {
        /* cannot grow to required size (hit MAX limit) */
        return 0;
    }

    uint8_t* nb = (uint8_t*)realloc(ctx->stream_buf, new_cap);
    if (!nb) return 0;

    ctx->stream_buf = nb;
    ctx->stream_cap = new_cap;
    return 1;
}

static void stream_buf_compact_prefix(rtp_cam_ctx_t* ctx, size_t drop_prefix)
{
    if (!ctx || drop_prefix == 0) return;
    if (drop_prefix >= ctx->stream_len) {
        ctx->stream_len = 0;
        return;
    }

    size_t remaining = ctx->stream_len - drop_prefix;  /* safe: checked above */
    memmove(ctx->stream_buf, ctx->stream_buf + drop_prefix, remaining);
    ctx->stream_len = remaining;
}

static void* rtp_receiver_thread(void* arg)
{
    rtp_cam_ctx_t* ctx = (rtp_cam_ctx_t*)arg;
    if (!ctx) return NULL;

    const uint32_t cam0    = (uint32_t)ctx->camera_id; /* 0..MAX_CAMERAS-1 */
    const uint32_t cam_num = cam0 + 1;                 /* 1..MAX_CAMERAS (for logs) */

    /* TCP listen socket */
    ctx->sock = socket(AF_INET, SOCK_STREAM, 0);
    if (ctx->sock < 0) {
        log_error("VIDEO: cam%u (cam0=%u) cannot create TCP socket: %s",
                  cam_num, (unsigned)cam0, strerror(errno));
        ctx->running = 0;
        return NULL;
    }

    /* no-inherit */
    {
        int fd_flags = fcntl(ctx->sock, F_GETFD);
        if (fd_flags != -1) {
            (void)fcntl(ctx->sock, F_SETFD, fd_flags | FD_CLOEXEC);
        }
    }

    {
        int yes = 1;
        (void)setsockopt(ctx->sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(ctx->listen_port);

    if (inet_pton(AF_INET, ctx->listen_ip, &addr.sin_addr) != 1) {
        log_error("VIDEO: cam%u (cam0=%u) invalid listen_ip=%s",
                  cam_num, (unsigned)cam0, ctx->listen_ip);
        close_fd_safe(&ctx->sock);
        ctx->running = 0;
        return NULL;
    }

    if (bind(ctx->sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        log_error("VIDEO: cam%u (cam0=%u) bind(%s:%u) failed: %s",
                  cam_num, (unsigned)cam0, ctx->listen_ip, ctx->listen_port, strerror(errno));
        close_fd_safe(&ctx->sock);
        ctx->running = 0;
        return NULL;
    }

    if (listen(ctx->sock, 1) < 0) {
        log_error("VIDEO: cam%u (cam0=%u) listen() failed: %s",
                  cam_num, (unsigned)cam0, strerror(errno));
        close_fd_safe(&ctx->sock);
        ctx->running = 0;
        return NULL;
    }

    log_info("VIDEO: cam%u (cam0=%u) receiver listening on %s:%u codec=%s",
             cam_num, (unsigned)cam0, ctx->listen_ip, ctx->listen_port,
             (ctx->codec == RTP_CODEC_H265) ? "h265" : "h264");

    uint8_t* buf = (uint8_t*)malloc(RTP_TCP_RECV_BUF_SIZE);
    if (!buf) {
        log_error("VIDEO: cam%u (cam0=%u) OOM for recv buffer",
                  cam_num, (unsigned)cam0);
        close_fd_safe(&ctx->sock);
        ctx->running = 0;
        return NULL;
    }

    /* init stream buffer */
    ctx->stream_buf = NULL;
    ctx->stream_len = 0;
    ctx->stream_cap = 0;
    ctx->drop_junk_bytes = 0;
    ctx->drop_overflow_cnt = 0;

    if (!stream_buf_reserve(ctx, (size_t)RTP_STREAM_BUF_INIT)) {
        log_error("VIDEO: cam%u (cam0=%u) OOM for stream buffer init",
                  cam_num, (unsigned)cam0);
        free(buf);
        close_fd_safe(&ctx->sock);
        ctx->running = 0;
        return NULL;
    }

    ctx->client_sock = -1;
    ctx->last_packet_time_ms = get_monotonic_ms();
    ctx->stream_active = 0;
    ctx->interruption_reported = 1;

    static uint64_t s_vid_enq_fail_cnt[MAX_CAMERAS] = {0};

    while (ctx->running)
    {
        if (ctx->client_sock < 0)
        {
            struct sockaddr_in cli;
            socklen_t cli_len = sizeof(cli);

            int cs = accept(ctx->sock, (struct sockaddr*)&cli, &cli_len);
            if (cs < 0) {
                if (!ctx->running) break;
                if (errno == EINTR) continue;

                /* socket was closed in stop() */
                if (errno == EBADF || errno == EINVAL) {
                    break;
                }

                log_error("VIDEO: cam%u (cam0=%u) accept() failed: %s",
                          cam_num, (unsigned)cam0, strerror(errno));
                usleep(50 * 1000);
                continue;
            }

            /* If shutdown already started, do not continue or recv() may block */
            if (!ctx->running) {
                close(cs);
                break;
            }

            /* no-inherit */
            {
                int cfl = fcntl(cs, F_GETFD);
                if (cfl != -1) {
                    (void)fcntl(cs, F_SETFD, cfl | FD_CLOEXEC);
                }
            }

            /* Set recv timeout so we don't block forever on a dead connection.
             * If no data arrives within 5s, recv() returns -1/EAGAIN and we
             * close + re-accept — picking up the next (working) GStreamer client. */
            {
                struct timeval tv_rcv;
                tv_rcv.tv_sec  = 5;
                tv_rcv.tv_usec = 0;
                setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, &tv_rcv, sizeof(tv_rcv));
            }

            ctx->client_sock = cs;
            ctx->stream_active = 1;
            ctx->interruption_reported = 0;
            ctx->last_packet_time_ms = get_monotonic_ms();
            ctx->stream_len = 0;

            /* Reset NAL counters on new connection */
            ctx->nal_cnt_vps = 0;
            ctx->nal_cnt_sps = 0;
            ctx->nal_cnt_pps = 0;
            ctx->nal_cnt_aud = 0;
            ctx->nal_cnt_sei = 0;
            ctx->nal_cnt_idr = 0;
            ctx->nal_cnt_trail = 0;
            ctx->nal_cnt_other = 0;
            ctx->nal_bytes_total = 0;
            ctx->last_nal_diag_ms = get_monotonic_ms();

            camera_state_update(cam0, CAMERA_STATUS_ACTIVE);
            log_info("VIDEO: cam%u (cam0=%u) client connected",
                     cam_num, (unsigned)cam0);
        }

        /* recv */
        ssize_t n = recv(ctx->client_sock, buf, RTP_TCP_RECV_BUF_SIZE, 0);
        if (n <= 0) {
            int err = errno;
            if (!ctx->running) break;

            if (n == 0) {
                log_warn("VIDEO: cam%u (cam0=%u) client disconnected",
                         cam_num, (unsigned)cam0);
            } else if (err == EAGAIN || err == EWOULDBLOCK) {
                log_warn("VIDEO: cam%u (cam0=%u) recv timeout (no data for 5s) — reconnecting",
                         cam_num, (unsigned)cam0);
            } else {
                log_error("VIDEO: cam%u (cam0=%u) recv() failed: errno=%d (%s)",
                          cam_num, (unsigned)cam0, err, strerror(err));
            }

            uint64_t now_wall_ms = get_current_timestamp_ms();
            camera_state_mark_stream_interruption(cam0, now_wall_ms);
            camera_state_update(cam0, CAMERA_STATUS_INACTIVE);

            close_fd_safe(&ctx->client_sock);
            ctx->stream_active = 0;
            ctx->interruption_reported = 1;
            usleep(50 * 1000);
            continue;
        }

        /* n > 0 */
        raw_storage_diag_add_rtp_bytes((uint8_t)cam0, (size_t)n);

        ctx->last_packet_time_ms = get_monotonic_ms();
        ctx->stream_active = 1;
        ctx->interruption_reported = 0;

        /* append to stream buffer */
        if ((ctx->stream_len + (size_t)n) > (size_t)RTP_STREAM_BUF_MAX) {
            /* overflow: trim everything except last 64KB (to catch startcode at boundary) */
            size_t keep = 64 * 1024;
            if (keep > ctx->stream_len) keep = ctx->stream_len;

            if (keep > 0) {
                memmove(ctx->stream_buf, ctx->stream_buf + (ctx->stream_len - keep), keep);
            }
            ctx->stream_len = keep;
            ctx->drop_overflow_cnt++;

            if (ctx->drop_overflow_cnt == 1 || (ctx->drop_overflow_cnt % 100ULL) == 0ULL) {
                log_warn("VIDEO: cam%u (cam0=%u) stream_buf overflow -> compact keep=%zu overflow_cnt=%llu",
                         cam_num, (unsigned)cam0, keep, (unsigned long long)ctx->drop_overflow_cnt);
            }
        }

        if (!stream_buf_reserve(ctx, ctx->stream_len + (size_t)n)) {
            /* OOM / limit -> drop the chunk, but do not crash */
            ctx->drop_overflow_cnt++;
            if (ctx->drop_overflow_cnt == 1 || (ctx->drop_overflow_cnt % 100ULL) == 0ULL) {
                log_error("VIDEO: cam%u (cam0=%u) cannot grow stream_buf need=%zu cap=%zu overflow_cnt=%llu (drop packet)",
                          cam_num, (unsigned)cam0, ctx->stream_len + (size_t)n, ctx->stream_cap,
                          (unsigned long long)ctx->drop_overflow_cnt);
            }
            continue;
        }

        memcpy(ctx->stream_buf + ctx->stream_len, buf, (size_t)n);
        ctx->stream_len += (size_t)n;

        /* timestamp: system wall-clock (as used for TL) */
        uint64_t ts_ms = get_system_timestamp_ms();

        /* Parse AnnexB within the TCP stream:
         * - find the first startcode
         * - discard junk before it
         * - extract NAL from startcode to next startcode
         * - keep the tail (last NAL without next startcode) until next recv() */
        while (ctx->stream_len >= 4) {
            size_t sc0 = 0, sc0_len = 0;
            if (!annexb_find_startcode(ctx->stream_buf, ctx->stream_len, 0, &sc0, &sc0_len)) {
                /* no startcode: keep last 4 bytes (in case of boundary split), discard the rest */
                if (ctx->stream_len > 4) {
                    size_t drop = ctx->stream_len - 4;
                    ctx->drop_junk_bytes += drop;
                    stream_buf_compact_prefix(ctx, drop);
                }
                break;
            }

            if (sc0 > 0) {
                /* junk before the first startcode */
                ctx->drop_junk_bytes += sc0;
                stream_buf_compact_prefix(ctx, sc0);
                /* now startcode should be at position 0 */
                continue;
            }

            /* find next startcode */
            size_t sc1 = 0, sc1_len = 0;
            if (!annexb_find_startcode(ctx->stream_buf, ctx->stream_len, sc0_len, &sc1, &sc1_len)) {
                /* next not found -> wait for more data */
                break;
            }

            if (sc1 == 0) {
                /* should not happen in theory, but avoid infinite loop */
                stream_buf_compact_prefix(ctx, 1);
                continue;
            }

            size_t nal_len = sc1; /* from 0 to sc1 (excluding next startcode) */
            if (nal_len >= 4) {
                /* NAL type tracking */
                size_t off = sc0_len;
                int nal_t = -1;
                int is_key = 0;

                if (off < nal_len) {
                    ctx->nal_bytes_total += nal_len;

                    if (ctx->codec == RTP_CODEC_H264) {
                        nal_t = (int)(ctx->stream_buf[off] & 0x1F);
                        is_key = (nal_t == 5) ? 1 : 0; /* IDR */

                        /* Count NAL types for H.264 */
                        switch (nal_t) {
                            case 7:  ctx->nal_cnt_sps++; break;   /* SPS */
                            case 8:  ctx->nal_cnt_pps++; break;   /* PPS */
                            case 9:  ctx->nal_cnt_aud++; break;   /* AUD */
                            case 6:  ctx->nal_cnt_sei++; break;   /* SEI */
                            case 5:  ctx->nal_cnt_idr++; break;   /* IDR */
                            case 1:  ctx->nal_cnt_trail++; break; /* non-IDR (P/B frames) */
                            default: ctx->nal_cnt_other++; break;
                        }
                    } else if (ctx->codec == RTP_CODEC_H265) {
                        nal_t = (int)((ctx->stream_buf[off] >> 1) & 0x3F);
                        is_key = (nal_t == 19 || nal_t == 20) ? 1 : 0; /* IDR */

                        /* Count NAL types for H.265 */
                        switch (nal_t) {
                            case 32: ctx->nal_cnt_vps++; break;   /* VPS */
                            case 33: ctx->nal_cnt_sps++; break;   /* SPS */
                            case 34: ctx->nal_cnt_pps++; break;   /* PPS */
                            case 35: ctx->nal_cnt_aud++; break;   /* AUD */
                            case 39:
                            case 40: ctx->nal_cnt_sei++; break;   /* SEI prefix/suffix */
                            case 19:
                            case 20: ctx->nal_cnt_idr++; break;   /* IDR */
                            case 0:
                            case 1:  ctx->nal_cnt_trail++; break; /* TRAIL_N/R (P/B frames) */
                            default: ctx->nal_cnt_other++; break;
                        }
                    }
                }
                (void)is_key; /* suppress unused warning */

                /* Periodic NAL diagnostics (every 5 seconds) */
                uint64_t now_ms = get_monotonic_ms();
                if (now_ms - ctx->last_nal_diag_ms > 5000) {
                    log_debug("NAL-DIAG cam%u: VPS=%llu SPS=%llu PPS=%llu AUD=%llu SEI=%llu "
                             "IDR=%llu TRAIL=%llu other=%llu total_bytes=%llu nal_len=%zu",
                             cam_num,
                             (unsigned long long)ctx->nal_cnt_vps,
                             (unsigned long long)ctx->nal_cnt_sps,
                             (unsigned long long)ctx->nal_cnt_pps,
                             (unsigned long long)ctx->nal_cnt_aud,
                             (unsigned long long)ctx->nal_cnt_sei,
                             (unsigned long long)ctx->nal_cnt_idr,
                             (unsigned long long)ctx->nal_cnt_trail,
                             (unsigned long long)ctx->nal_cnt_other,
                             (unsigned long long)ctx->nal_bytes_total,
                             nal_len);
                    ctx->last_nal_diag_ms = now_ms;
                }

                /* IMPORTANT: no cam-1 here. camera_id is already 0..19 */
                int rc = data_synchronizer_write_video(cam0, ctx->stream_buf, (uint32_t)nal_len, ts_ms);
                if (rc != SUCCESS) {
                    uint64_t c = ++s_vid_enq_fail_cnt[cam0];
                    if ((c % 1000ULL) == 1ULL) {
                        log_error("VIDEO: enq failed cam%u (cam0=%u) size=%u rc=%d fail_cnt=%llu",
                                  cam_num, (unsigned)cam0, (unsigned)nal_len, rc, (unsigned long long)c);
                    }
                }
            }

            /* remove processed NAL; next startcode becomes the buffer start */
            stream_buf_compact_prefix(ctx, sc1);
        }
    }

    free(buf);
    free(ctx->stream_buf);
    ctx->stream_buf = NULL;
    ctx->stream_len = 0;
    ctx->stream_cap = 0;

    close_fd_safe(&ctx->client_sock);
    close_fd_safe(&ctx->sock);

    log_info("VIDEO: cam%u (cam0=%u) receiver thread stopped",
             cam_num, (unsigned)cam0);
    return NULL;
}


/* Public API */

int rtp_receiver_start(uint32_t camera_id,
                       const char *listen_ip,
                       uint16_t listen_port,
                       rtp_codec_t codec)
{
    if (!CAMERA_ID_VALID(camera_id)) {
        return ERROR_INVALID_CAMERA;
    }
    if (!listen_ip || listen_port == 0) {
        return ERROR_INVALID_PARAMETER;
    }

    if (!g_inited) {
        memset(g_ctx, 0, sizeof(g_ctx));
        for (int i = 0; i < MAX_CAMERAS; i++) {
            g_ctx[i].sock = -1;
            g_ctx[i].client_sock = -1;
            g_ctx[i].running = 0;
            pthread_mutex_init(&g_ctx[i].lock, NULL);
        }
        g_inited = 1;
    }

    rtp_cam_ctx_t* ctx = &g_ctx[camera_id];

    pthread_mutex_lock(&ctx->lock);

    if (ctx->running) {
        pthread_mutex_unlock(&ctx->lock);
        log_warn("VIDEO: camera %u receiver already running", (unsigned)camera_id);
        return SUCCESS;
    }

    /* do not memset(ctx) -- it contains the mutex */
    ctx->camera_id   = camera_id;
    ctx->codec       = codec;
    ctx->listen_port = listen_port;

    ctx->sock        = -1;
    ctx->client_sock = -1;

    ctx->stream_buf  = NULL;
    ctx->stream_len  = 0;
    ctx->stream_cap  = 0;
    ctx->drop_junk_bytes = 0;
    ctx->drop_overflow_cnt = 0;

    ctx->last_packet_time_ms = 0;
    ctx->stream_active = 0;
    ctx->interruption_reported = 1;

    memset(ctx->listen_ip, 0, sizeof(ctx->listen_ip));
    strncpy(ctx->listen_ip, listen_ip, sizeof(ctx->listen_ip) - 1);

    ctx->running = 1;

    /* Inform storage about the camera codec type (camera_id 0..19) */
    uint8_t codec_type = (codec == RTP_CODEC_H265) ? CODEC_H265 : CODEC_H264;
    int rc_codec = raw_storage_set_camera_codec((uint8_t)camera_id, codec_type);
    if (rc_codec != SUCCESS) {
        log_warn("VIDEO: failed to set storage codec=%u for camera %u (rc=%d)",
                 codec_type, (unsigned)camera_id, rc_codec);
    }

    pthread_mutex_unlock(&ctx->lock);

    int rc = pthread_create(&ctx->thread, NULL, rtp_receiver_thread, ctx);
    if (rc != 0) {
        log_error("VIDEO: camera %u pthread_create failed: %s", (unsigned)camera_id, strerror(rc));
        ctx->running = 0;
        return ERROR_THREAD_CREATE;
    }

    return SUCCESS;
}

void rtp_receiver_stop(uint32_t camera_id)
{
    if (!CAMERA_ID_VALID(camera_id)) return;
    if (!g_inited) return;

    rtp_cam_ctx_t* ctx = &g_ctx[camera_id];
    if (!ctx->running) return;

    /* 1) Set stop flag */
    ctx->running = 0;

    /* 2) Wake up recv() */
    close_fd_safe(&ctx->client_sock);

    /* 3) Wake up accept(): wakeup-connect to the listen port */
    if (ctx->sock >= 0) {
        int wfd = socket(AF_INET, SOCK_STREAM, 0);
        if (wfd >= 0) {
            struct sockaddr_in wa;
            memset(&wa, 0, sizeof(wa));
            wa.sin_family = AF_INET;
            wa.sin_port   = htons(ctx->listen_port);
            if (inet_pton(AF_INET, ctx->listen_ip, &wa.sin_addr) == 1) {
                /* If accept is blocking, this connect will wake it up */
                (void)connect(wfd, (struct sockaddr*)&wa, sizeof(wa));
            }
            close(wfd);
        }

        /* 4) Close listen socket */
        shutdown(ctx->sock, SHUT_RDWR);
        close_fd_safe(&ctx->sock);
    }

    /* 5) join with timeout to avoid blocking forever */
#ifdef __linux__
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 3;  /* 3 seconds timeout */

    int jrc = pthread_timedjoin_np(ctx->thread, NULL, &ts);
    if (jrc != 0) {
        log_warn("RTP receiver thread join timeout/error for camera %u: %d", camera_id, jrc);
    }
#else
    pthread_join(ctx->thread, NULL);
#endif
}

bool rtp_receiver_is_running(uint32_t camera_id)
{
    if (!g_inited) return false;
    if (!CAMERA_ID_VALID(camera_id)) return false;
    return (g_ctx[camera_id].running != 0);
}
