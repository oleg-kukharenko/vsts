#pragma once
// depth_protocol.hpp — TCP wire protocol v2 for depth frame streaming
// Message-based: CONFIG (once on connect), DEPTH (per frame), IMU (200Hz)

#include <cstdint>
#include <cstddef>

static constexpr uint32_t DEPTH_PROTO_MAGIC   = 0x44505448; // "DPTH"
static constexpr uint32_t DEPTH_PROTO_VERSION  = 2;
static constexpr uint16_t DEPTH_PROTO_PORT     = 8574;

// --- Message types ---
enum DepthMsgType : uint32_t {
    DMSG_CONFIG = 1,  // Camera config (sent once per connection)
    DMSG_DEPTH  = 2,  // Depth frame + ground truth
    DMSG_IMU    = 3,  // IMU sample (accel + gyro)
};

// --- Generic message header (12 bytes) ---
// All messages start with this. Receiver reads 12 bytes, checks magic,
// then reads payload_bytes more bytes.
#pragma pack(push, 1)
struct DmsgHeader {
    uint32_t magic;          // DEPTH_PROTO_MAGIC
    uint32_t msg_type;       // DepthMsgType
    uint32_t payload_bytes;  // size of payload after this header
};

// --- CONFIG payload (sent once when client connects) ---
struct DmsgConfigPayload {
    uint32_t version;        // DEPTH_PROTO_VERSION
    uint32_t width;          // 640
    uint32_t height;         // 480
    float    fps;            // 15.0

    // Pinhole intrinsics (D457 typical values for 640x480 @ 87deg FOV)
    float    fx;             // focal length X (pixels) ~367
    float    fy;             // focal length Y (pixels) ~367
    float    cx;             // principal point X ~320
    float    cy;             // principal point Y ~240

    // Brown-Conrady distortion (D457 typical)
    float    k1, k2, k3;    // radial
    float    p1, p2;         // tangential

    // Camera physical params
    float    depth_scale;    // 0.001 = depth units are mm
    float    baseline_mm;    // stereo baseline (50mm for D457)
    float    min_depth_mm;   // minimum reliable depth (~200mm)
    float    max_depth_mm;   // maximum reliable depth (~10000mm)

    // Mount info
    float    mount_height_mm;   // camera height above floor
    float    mount_pitch_rad;   // pitch angle (negative = looking down)

    // Orthographic projection (0 = perspective mode)
    float    ortho_scale_x;     // px/mm (X axis). If > 0, image is orthographic.
    float    ortho_scale_y;     // px/mm (Y axis)

    uint8_t  reserved[24];      // was 32, used 8 bytes for ortho
};

// --- DEPTH payload (per frame) ---
struct DmsgDepthPayload {
    uint32_t frame_number;
    uint64_t timestamp_us;
    uint32_t depth_bytes;    // W*H*2 = 614400
    uint32_t gt_bytes;       // sizeof(GroundTruthFrame) or 0
    // Followed by: depth_data[depth_bytes] then gt_data[gt_bytes]
};

// --- IMU payload (200Hz) ---
struct DmsgImuPayload {
    uint64_t timestamp_us;
    float    accel_x;        // m/s^2 (camera frame: X=right, Y=down, Z=forward)
    float    accel_y;        // m/s^2
    float    accel_z;        // m/s^2
    float    gyro_x;         // rad/s
    float    gyro_y;         // rad/s
    float    gyro_z;         // rad/s
    float    temperature_c;  // sensor temperature
};

#pragma pack(pop)

static constexpr size_t DMSG_HEADER_SIZE         = sizeof(DmsgHeader);
static constexpr size_t DMSG_CONFIG_PAYLOAD_SIZE  = sizeof(DmsgConfigPayload);
static constexpr size_t DMSG_DEPTH_PAYLOAD_SIZE   = sizeof(DmsgDepthPayload);
static constexpr size_t DMSG_IMU_PAYLOAD_SIZE     = sizeof(DmsgImuPayload);
