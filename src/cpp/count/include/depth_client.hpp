#pragma once
// depth_client.hpp — TCP client for depth emitter protocol v2

#include "depth_protocol.hpp"
#include "ground_truth.hpp"
#include "shm_output.hpp"
#include <atomic>
#include <cstdint>

struct DepthFrame {
    uint32_t         frame_number;
    uint64_t         timestamp_us;
    uint16_t         depth[DEPTH_WIDTH * DEPTH_HEIGHT];
    GroundTruthFrame gt;
    bool             has_gt;

    // Camera intrinsics (from CONFIG message)
    float fx, fy, cx, cy;
    float mount_height_mm;

    // Orthographic scale (px/mm). If > 0, camera uses ortho projection.
    float ortho_sx, ortho_sy;
};

class DepthClient {
public:
    ~DepthClient();

    bool connect(const char* host, uint16_t port);
    void disconnect();
    bool connected() const { return sock_ >= 0; }
    bool config_received() const { return config_received_; }
    int  socket_fd() const { return sock_; }

    // Blocking read of next depth frame (skips IMU messages).
    // Returns false on disconnect or when stop becomes true.
    bool next_frame(DepthFrame& out, std::atomic<bool>& stop);

private:
    int  sock_ = -1;
    bool config_received_ = false;

    // Cached from CONFIG
    float fx_ = 367.0f, fy_ = 367.0f;
    float cx_ = 320.0f, cy_ = 240.0f;
    float mount_height_mm_ = 2400.0f;
    float ortho_sx_ = 0, ortho_sy_ = 0;

    bool recv_exact(void* buf, size_t len, std::atomic<bool>& stop);
    bool skip_bytes(size_t len, std::atomic<bool>& stop);
};
