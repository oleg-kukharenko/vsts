#include "can_reader.h"
#include "can_signals.h"
#include "event_recorder.h"
#include "logger.h"

#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <time.h>

/* Reader thread state */
static pthread_t       g_reader_thread;
static volatile int    g_reader_running;
static int             g_can_socket = -1;
static int             g_epoll_fd   = -1;

/* Shared snapshot protected by mutex */
static pthread_mutex_t g_snapshot_mutex = PTHREAD_MUTEX_INITIALIZER;
static can_data_t      g_snapshot;
static volatile int    g_snapshot_updated;

/* Get current time in milliseconds */
static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
}

/* Create SocketCAN socket with kernel-level CAN_RAW_FILTER */
static int create_can_socket(const char *ifname,
                             const uint32_t *filter_ids, int filter_count)
{
    int sock = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (sock < 0) {
        log_error("CAN reader: socket() failed: %s", strerror(errno));
        return -1;
    }

    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    if (ioctl(sock, SIOCGIFINDEX, &ifr) < 0) {
        log_error("CAN reader: ioctl SIOCGIFINDEX on '%s': %s", ifname, strerror(errno));
        close(sock);
        return -1;
    }

    /* Apply kernel-level CAN ID filter (supports both 11-bit and 29-bit IDs) */
    if (filter_ids && filter_count > 0) {
        struct can_filter filters[16];
        int n = (filter_count > 16) ? 16 : filter_count;
        for (int i = 0; i < n; i++) {
            if (filter_ids[i] > 0x7FF) {
                /* 29-bit extended frame */
                filters[i].can_id   = filter_ids[i] | CAN_EFF_FLAG;
                filters[i].can_mask = CAN_EFF_MASK | CAN_EFF_FLAG;
            } else {
                /* 11-bit standard frame */
                filters[i].can_id   = filter_ids[i];
                filters[i].can_mask = CAN_SFF_MASK;
            }
        }
        if (setsockopt(sock, SOL_CAN_RAW, CAN_RAW_FILTER,
                       filters, n * sizeof(struct can_filter)) < 0) {
            log_warn("CAN reader: CAN_RAW_FILTER failed: %s (accepting all)", strerror(errno));
        }
    }

    struct sockaddr_can addr;
    memset(&addr, 0, sizeof(addr));
    addr.can_family  = AF_CAN;
    addr.can_ifindex = ifr.ifr_ifindex;
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        log_error("CAN reader: bind() failed: %s", strerror(errno));
        close(sock);
        return -1;
    }

    log_info("CAN reader: socket bound to '%s' (ifindex %d), %d filter ID(s)",
             ifname, ifr.ifr_ifindex, filter_count);
    return sock;
}

/* Reader thread function: continuously drains CAN socket */
static void *can_reader_thread_func(void *arg)
{
    (void)arg;

    struct epoll_event ev;
    ev.events  = EPOLLIN;
    ev.data.fd = g_can_socket;
    if (epoll_ctl(g_epoll_fd, EPOLL_CTL_ADD, g_can_socket, &ev) < 0) {
        log_error("CAN reader: epoll_ctl ADD failed: %s", strerror(errno));
        return NULL;
    }

    struct epoll_event events[4];

    while (g_reader_running) {
        int nfds = epoll_wait(g_epoll_fd, events, 4, 100 /* ms timeout */);
        if (nfds < 0) {
            if (errno == EINTR) continue;
            log_error("CAN reader: epoll_wait: %s", strerror(errno));
            break;
        }

        for (int i = 0; i < nfds; i++) {
            if (!(events[i].events & EPOLLIN)) continue;

            /* Drain all available frames in a burst */
            for (int burst = 0; burst < 64; burst++) {
                struct can_frame frame;
                ssize_t nbytes = read(g_can_socket, &frame, sizeof(frame));
                if (nbytes != sizeof(frame)) break;  /* no more frames */

                uint32_t can_id = (frame.can_id & CAN_EFF_FLAG)
                                ? (frame.can_id & CAN_EFF_MASK)
                                : (frame.can_id & CAN_SFF_MASK);

                uint32_t ts = now_ms();

                pthread_mutex_lock(&g_snapshot_mutex);
                g_snapshot.timestamp_ms = ts;
                can_decode_frame_into_snapshot(can_id, frame.data,
                                               frame.can_dlc, &g_snapshot);
                g_snapshot_updated = 1;
                /* Feed speed to event recorder (high-frequency) */
                if (can_id == CAN_ID_CCVS) {
                    event_recorder_feed_speed(ts, g_snapshot.speed_kmh * 0.621371f);
                }
                pthread_mutex_unlock(&g_snapshot_mutex);
            }
        }
    }

    log_info("CAN reader: thread exiting");
    return NULL;
}

int can_reader_start(const char *interface_name,
                     const uint32_t *filter_ids, int filter_count)
{
    if (g_reader_running) {
        log_warn("CAN reader: already running");
        return -1;
    }

    memset(&g_snapshot, 0, sizeof(g_snapshot));
    g_snapshot_updated = 0;

    g_can_socket = create_can_socket(interface_name, filter_ids, filter_count);
    if (g_can_socket < 0) return -1;

    g_epoll_fd = epoll_create1(0);
    if (g_epoll_fd < 0) {
        log_error("CAN reader: epoll_create1: %s", strerror(errno));
        close(g_can_socket);
        g_can_socket = -1;
        return -1;
    }

    g_reader_running = 1;
    if (pthread_create(&g_reader_thread, NULL, can_reader_thread_func, NULL) != 0) {
        log_error("CAN reader: pthread_create failed: %s", strerror(errno));
        g_reader_running = 0;
        close(g_epoll_fd);
        close(g_can_socket);
        g_epoll_fd = -1;
        g_can_socket = -1;
        return -1;
    }

    pthread_setname_np(g_reader_thread, "can_reader");
    log_info("CAN reader: thread started on '%s'", interface_name);
    return 0;
}

void can_reader_stop(void)
{
    if (!g_reader_running) return;

    g_reader_running = 0;
    pthread_join(g_reader_thread, NULL);

    if (g_epoll_fd >= 0) { close(g_epoll_fd); g_epoll_fd = -1; }
    if (g_can_socket >= 0) { close(g_can_socket); g_can_socket = -1; }

    log_info("CAN reader: stopped");
}

int can_reader_consume_snapshot(can_data_t *out)
{
    if (!out) return 0;

    pthread_mutex_lock(&g_snapshot_mutex);
    if (!g_snapshot_updated) {
        pthread_mutex_unlock(&g_snapshot_mutex);
        return 0;
    }
    *out = g_snapshot;
    g_snapshot_updated = 0;
    /* Don't reset snapshot — keep last known values for next tick */
    pthread_mutex_unlock(&g_snapshot_mutex);
    return 1;
}
