#include "depth_client.hpp"

#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

DepthClient::~DepthClient() {
    disconnect();
}

bool DepthClient::connect(const char* host, uint16_t port) {
    disconnect();

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_aton(host, &addr.sin_addr);

    if (::connect(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        close(fd);
        return false;
    }

    int opt = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));
    int rcvbuf = 2000000;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

    sock_ = fd;
    config_received_ = false;
    return true;
}

void DepthClient::disconnect() {
    if (sock_ >= 0) {
        close(sock_);
        sock_ = -1;
    }
    config_received_ = false;
}

bool DepthClient::recv_exact(void* buf, size_t len, std::atomic<bool>& stop) {
    auto* ptr = static_cast<uint8_t*>(buf);
    size_t got = 0;
    while (got < len && !stop.load()) {
        struct pollfd pfd{};
        pfd.fd = sock_;
        pfd.events = POLLIN;
        int ret = poll(&pfd, 1, 200);
        if (ret < 0) return false;
        if (ret == 0) continue;
        ssize_t n = recv(sock_, ptr + got, len - got, 0);
        if (n <= 0) return false;
        got += (size_t)n;
    }
    return got == len;
}

bool DepthClient::skip_bytes(size_t len, std::atomic<bool>& stop) {
    uint8_t tmp[4096];
    while (len > 0 && !stop.load()) {
        size_t chunk = std::min(len, sizeof(tmp));
        if (!recv_exact(tmp, chunk, stop)) return false;
        len -= chunk;
    }
    return true;
}

bool DepthClient::next_frame(DepthFrame& out, std::atomic<bool>& stop) {
    DmsgHeader hdr{};

    while (!stop.load()) {
        if (!recv_exact(&hdr, DMSG_HEADER_SIZE, stop)) return false;

        // Resync on bad magic
        if (hdr.magic != DEPTH_PROTO_MAGIC) {
            std::memmove(&hdr, reinterpret_cast<uint8_t*>(&hdr) + 1, DMSG_HEADER_SIZE - 1);
            uint8_t byte;
            if (recv_exact(&byte, 1, stop)) {
                reinterpret_cast<uint8_t*>(&hdr)[DMSG_HEADER_SIZE - 1] = byte;
            }
            continue;
        }

        switch (hdr.msg_type) {
            case DMSG_CONFIG: {
                DmsgConfigPayload cfg{};
                if (hdr.payload_bytes >= DMSG_CONFIG_PAYLOAD_SIZE) {
                    if (!recv_exact(&cfg, DMSG_CONFIG_PAYLOAD_SIZE, stop)) return false;
                    if (hdr.payload_bytes > DMSG_CONFIG_PAYLOAD_SIZE)
                        skip_bytes(hdr.payload_bytes - DMSG_CONFIG_PAYLOAD_SIZE, stop);
                } else {
                    skip_bytes(hdr.payload_bytes, stop);
                    break;
                }
                fx_ = cfg.fx;
                fy_ = cfg.fy;
                cx_ = cfg.cx;
                cy_ = cfg.cy;
                mount_height_mm_ = cfg.mount_height_mm;
                ortho_sx_ = cfg.ortho_scale_x;
                ortho_sy_ = cfg.ortho_scale_y;
                config_received_ = true;
                std::printf("[CLIENT] CONFIG: %ux%u @%.0ffps fx=%.1f fy=%.1f height=%.0fmm ortho=%.3f,%.3f\n",
                            cfg.width, cfg.height, cfg.fps, cfg.fx, cfg.fy, cfg.mount_height_mm,
                            ortho_sx_, ortho_sy_);
                break;
            }

            case DMSG_IMU:
                skip_bytes(hdr.payload_bytes, stop);
                break;

            case DMSG_DEPTH: {
                if (hdr.payload_bytes < DMSG_DEPTH_PAYLOAD_SIZE) {
                    skip_bytes(hdr.payload_bytes, stop);
                    break;
                }

                DmsgDepthPayload dpay{};
                if (!recv_exact(&dpay, DMSG_DEPTH_PAYLOAD_SIZE, stop)) return false;

                size_t remaining = hdr.payload_bytes - DMSG_DEPTH_PAYLOAD_SIZE;

                // Read depth data
                if (dpay.depth_bytes != DEPTH_FRAME_BYTES || remaining < dpay.depth_bytes) {
                    skip_bytes(remaining, stop);
                    break;
                }
                if (!recv_exact(out.depth, DEPTH_FRAME_BYTES, stop)) return false;
                remaining -= DEPTH_FRAME_BYTES;

                // Read GT data
                out.has_gt = false;
                if (dpay.gt_bytes >= sizeof(GroundTruthFrame) && remaining >= dpay.gt_bytes) {
                    if (!recv_exact(&out.gt, sizeof(GroundTruthFrame), stop)) return false;
                    remaining -= sizeof(GroundTruthFrame);
                    if (dpay.gt_bytes > sizeof(GroundTruthFrame))
                        remaining -= (dpay.gt_bytes - sizeof(GroundTruthFrame));
                    out.has_gt = (out.gt.magic == GT_FRAME_MAGIC);
                }
                if (remaining > 0) skip_bytes(remaining, stop);

                out.frame_number = dpay.frame_number;
                out.timestamp_us = dpay.timestamp_us;
                out.fx = fx_;
                out.fy = fy_;
                out.cx = cx_;
                out.cy = cy_;
                out.mount_height_mm = mount_height_mm_;
                out.ortho_sx = ortho_sx_;
                out.ortho_sy = ortho_sy_;
                return true;
            }

            default:
                skip_bytes(hdr.payload_bytes, stop);
                break;
        }
    }
    return false;
}
