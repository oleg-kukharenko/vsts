#include "network_utils.h"
#include "logger.h"
#include "common_utils.h"
#include "errors.h"
#include "common.h"
#include "camera_state.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/stat.h>
#include <time.h>
#include <net/if.h>
#include <poll.h>
#include <fcntl.h>
#include <errno.h>


// ============================================================================
// HELPER FUNCTIONS
// ============================================================================

// Generic TCP port check (host:port, timeout_ms)
// IMPORTANT: declared as extern in network_utils.h,
// therefore this function MUST NOT be static.
int network_check_port_availability(const char* host, int port, int timeout_ms)
{
    if (!host || port <= 0) {
        return 0;
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        log_error("NET: failed to create socket for connectivity check");
        return 0;
    }

    // --- resolve host -> sockaddr_in addr ---
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons((uint16_t)port);

    int inet_res = inet_pton(AF_INET, host, &addr.sin_addr);
    if (inet_res != 1) {
        struct addrinfo hints;
        struct addrinfo *res = NULL;

        memset(&hints, 0, sizeof(hints));
        hints.ai_family   = AF_INET;
        hints.ai_socktype = SOCK_STREAM;

        char port_str[16];
        snprintf(port_str, sizeof(port_str), "%d", port);

        int gai = getaddrinfo(host, port_str, &hints, &res);
        if (gai != 0 || !res) {
            log_debug("NET: failed to resolve host: %s", host);
            if (res) freeaddrinfo(res);
            close(sock);
            return 0;
        }

        struct sockaddr_in *addr_in = (struct sockaddr_in *)res->ai_addr;
        memcpy(&addr, addr_in, sizeof(struct sockaddr_in));
        freeaddrinfo(res);
    }

    // --- non-blocking connect with poll timeout ---
    int flags = fcntl(sock, F_GETFL, 0);
    if (flags >= 0) {
        (void)fcntl(sock, F_SETFL, flags | O_NONBLOCK);
    }

    int rc = connect(sock, (struct sockaddr*)&addr, sizeof(addr));
    if (rc == 0) {
        close(sock);
        log_debug("NET: successfully connected to %s:%d", host, port);
        return 1;
    }

    if (errno != EINPROGRESS) {
        close(sock);
        log_debug("NET: failed to connect to %s:%d", host, port);
        return 0;
    }

    struct pollfd pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.fd = sock;
    pfd.events = POLLOUT;

    int prc = poll(&pfd, 1, timeout_ms);
    if (prc <= 0) {
        // timeout or error
        close(sock);
        log_debug("NET: failed to connect to %s:%d", host, port);
        return 0;
    }

    int so_error = 0;
    socklen_t len = sizeof(so_error);
    if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_error, &len) != 0) {
        close(sock);
        log_debug("NET: failed to connect to %s:%d", host, port);
        return 0;
    }

    close(sock);

    if (so_error == 0) {
        log_debug("NET: successfully connected to %s:%d", host, port);
        return 1;
    }

    log_debug("NET: failed to connect to %s:%d", host, port);
    return 0;
}


// ============================================================================
// CAMERAS / RTSP
// ============================================================================

// Check RTSP stream availability by URL (TCP connect to host:port)
int network_check_rtsp_availability(const char* rtsp_url, int timeout_ms)
{
    if (rtsp_url == NULL) {
        return 0;
    }

    char host[256] = {0};
    int port       = 554;  // default RTSP port

    // Case: rtsp://host:port/...
    if (sscanf(rtsp_url, "rtsp://%255[^:]:%d/%*s", host, &port) == 2) {
        // host/port parsed successfully
    }
    // Case: rtsp://host/...
    else if (sscanf(rtsp_url, "rtsp://%255[^/]/%*s", host) == 1) {
        // keep default port 554
    }
    else {
        log_error("NET: failed to parse RTSP URL: %s", rtsp_url);
        return 0;
    }

    return network_check_port_availability(host, port, timeout_ms);
}

/* Detect video codec via RTSP DESCRIBE + SDP parsing.
 * Returns: 0=h264, 1=h265, -1=detection failed. */
int network_rtsp_detect_codec(const char* rtsp_url, int timeout_ms)
{
    if (!rtsp_url) return -1;

    char host[256] = {0};
    int port = 554;

    if (sscanf(rtsp_url, "rtsp://%255[^:]:%d", host, &port) < 2) {
        if (sscanf(rtsp_url, "rtsp://%255[^/]", host) < 1) return -1;
    }

    /* TCP connect with timeout */
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons((uint16_t)port);
    inet_pton(AF_INET, host, &addr.sin_addr);

    /* non-blocking connect */
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    connect(fd, (struct sockaddr*)&addr, sizeof(addr));

    struct pollfd pfd = { .fd = fd, .events = POLLOUT };
    if (poll(&pfd, 1, timeout_ms) <= 0) { close(fd); return -1; }

    int err = 0;
    socklen_t len = sizeof(err);
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
    if (err != 0) { close(fd); return -1; }

    /* back to blocking */
    fcntl(fd, F_SETFL, flags);

    /* Set read timeout */
    struct timeval tv = { .tv_sec = timeout_ms / 1000, .tv_usec = (timeout_ms % 1000) * 1000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    /* Send RTSP DESCRIBE */
    char req[512];
    int req_len = snprintf(req, sizeof(req),
        "DESCRIBE %s RTSP/1.0\r\n"
        "CSeq: 1\r\n"
        "Accept: application/sdp\r\n"
        "\r\n", rtsp_url);

    if (send(fd, req, (size_t)req_len, 0) != req_len) { close(fd); return -1; }

    /* Read response (SDP is typically < 2KB) */
    char buf[2048];
    int total = 0;
    while (total < (int)sizeof(buf) - 1) {
        int n = (int)recv(fd, buf + total, (size_t)(sizeof(buf) - 1 - (size_t)total), 0);
        if (n <= 0) break;
        total += n;
        /* Stop once we see end of SDP (double newline after headers) */
        if (total > 4 && strstr(buf, "\r\n\r\n") != NULL &&
            strstr(buf + (total > 200 ? total - 200 : 0), "\r\n") != NULL) {
            /* Check if we got the full Content-Length worth of SDP */
            char *cl = strstr(buf, "Content-Length:");
            if (!cl) cl = strstr(buf, "content-length:");
            if (cl) {
                int content_len = atoi(cl + 15);
                char *body = strstr(buf, "\r\n\r\n");
                if (body && (total - (int)(body + 4 - buf)) >= content_len) break;
            } else {
                break;
            }
        }
    }
    close(fd);

    buf[total] = '\0';

    /* Check RTSP response status */
    if (strncmp(buf, "RTSP/1.0 200", 12) != 0) {
        log_debug("RTSP DESCRIBE: non-200 response from %s", rtsp_url);
        return -1;
    }

    /* Parse SDP for codec: look for rtpmap with H264 or H265 */
    int codec = -1;

    if (strstr(buf, "H265/90000") || strstr(buf, "H265/") ||
        strstr(buf, "h265/") || strstr(buf, "hevc/")) {
        codec = 1;  /* h265 */
    } else if (strstr(buf, "H264/90000") || strstr(buf, "H264/") ||
               strstr(buf, "h264/") || strstr(buf, "avc/")) {
        codec = 0;  /* h264 */
    }

    if (codec >= 0) {
        log_info("RTSP DESCRIBE: detected %s from %s",
                 codec == 1 ? "H.265" : "H.264", rtsp_url);
    } else {
        log_debug("RTSP DESCRIBE: could not determine codec from SDP of %s", rtsp_url);
    }

    return codec;
}

// ============================================================================
// TELEMETRY: AUDIO / GPS / CAN / SENSORS (via emitter_telemetry.py)
// ============================================================================
//
//   GPS:
//       - /tmp/ttyGPS_viewer (virtual pty for debugging)
//       - /dev/ttyS0 (production device)
//   AUDIO:
//       - ALSA Loopback: hw:Loopback,0,0 -> presence of /dev/snd directory
//   CAN:
//       - SocketCAN can0
//   SENSORS:
//       - JSON file /tmp/telemetry_sensors.json
//

// These functions are also declared in network_utils.h,
// so they MUST NOT be static to preserve ABI.

// Check audio device availability (ALSA Loopback)
int network_check_audio_availability(int timeout_ms)
{
    (void)timeout_ms;

    struct stat st;
    if (stat("/dev/snd", &st) == 0 && S_ISDIR(st.st_mode)) {
        log_debug("NET: audio device directory /dev/snd is present, assuming ALSA Loopback is available");
        return 1;
    }

    log_debug("NET: audio device directory /dev/snd is NOT present");
    return 0;
}

// Check GPS device availability (virtual or physical)
int network_check_gps_availability(int timeout_ms)
{
    (void)timeout_ms;

    struct stat st;
    if (stat("/tmp/ttyGPS_viewer", &st) == 0) {
        log_debug("NET: GPS source /tmp/ttyGPS_viewer is present");
        return 1;
    }

    if (stat("/dev/ttyS0", &st) == 0) {
        log_debug("NET: GPS source /dev/ttyS0 is present");
        return 1;
    }

    log_debug("NET: no GPS source found (/tmp/ttyGPS_viewer or /dev/ttyS0)");
    return 0;
}

// Check CAN interface availability (can0)
int network_check_can_availability(int timeout_ms)
{
    (void)timeout_ms;

    unsigned int idx = if_nametoindex("can0");
    if (idx != 0) {
        log_debug("NET: CAN interface can0 exists (index=%u)", idx);
        return 1;
    }

    log_debug("NET: CAN interface can0 does NOT exist");
    return 0;
}

// Check sensor JSON file availability
int network_check_sensors_availability(int timeout_ms)
{
    (void)timeout_ms;

    struct stat st;
    if (stat("/tmp/telemetry_sensors.json", &st) == 0 && S_ISREG(st.st_mode)) {
        log_debug("NET: sensors JSON file /tmp/telemetry_sensors.json is present");
        return 1;
    }

    log_debug("NET: sensors JSON file /tmp/telemetry_sensors.json is NOT present");
    return 0;
}

// ============================================================================
// OVERALL DEVICE AVAILABILITY STATUS
// ============================================================================

device_availability_t network_get_device_availability(void)
{
    device_availability_t availability;
    memset(&availability, 0, sizeof(availability));

    // Telemetry
    availability.audio_available   = network_check_audio_availability(2000);
    availability.gps_available     = network_check_gps_availability(2000);
    availability.can_available     = network_check_can_availability(2000);
    availability.sensors_available = network_check_sensors_availability(2000);

    // Cameras: do NOT check TCP availability here!
    // Each camera thread checks its own availability in camera_capture_thread.
    // Active camera count is obtained from camera_state.
    availability.active_cameras = camera_state_get_active_count();

    return availability;
}


// ============================================================================
// PERIODIC NETWORK / DEVICE PROCESSING
// ============================================================================

int process_network_data(void)
{
    // Called periodically (e.g., once per main-loop tick).
    // Responsible for:
    //   - periodic device availability polling,
    //   - logging status changes.
    //
    // Rate-limited to at most once per second.

    static time_t last_processing = 0;
    time_t current_time = time(NULL);

    if (current_time == (time_t)-1) {
        // system time is broken
        return SUCCESS;
    }

    if (current_time - last_processing < 1) {
        // less than 1 second since last check, skip
        return SUCCESS;
    }

    last_processing = current_time;

    device_availability_t availability = network_get_device_availability();

    static device_availability_t last_availability = {0};

    // Log only if the state has actually changed
    if (memcmp(&availability, &last_availability, sizeof(device_availability_t)) != 0) {
        log_info("Device availability - Cameras: %d, Audio: %s, GPS: %s, CAN: %s, Sensors: %s",
                 availability.active_cameras,
                 availability.audio_available   ? "YES" : "NO",
                 availability.gps_available     ? "YES" : "NO",
                 availability.can_available     ? "YES" : "NO",
                 availability.sensors_available ? "YES" : "NO");

        memcpy(&last_availability, &availability, sizeof(device_availability_t));
    }

    return SUCCESS;
}
