#pragma once
// shm_output.hpp — POSIX shared memory double-buffered depth frame output

#include <cstdint>
#include <cstring>
#include <atomic>

static constexpr uint32_t DEPTH_FRAME_MAGIC   = 0x44455054; // "DEPT"
static constexpr uint32_t DEPTH_FRAME_VERSION = 1;
static constexpr int      DEPTH_WIDTH         = 640;
static constexpr int      DEPTH_HEIGHT        = 480;
static constexpr uint32_t DEPTH_FRAME_PIXELS  = DEPTH_WIDTH * DEPTH_HEIGHT;
static constexpr uint32_t DEPTH_FRAME_BYTES   = DEPTH_FRAME_PIXELS * sizeof(uint16_t); // 614400

#pragma pack(push, 1)
struct DepthFrameHeader {
    uint32_t magic;           // DEPTH_FRAME_MAGIC
    uint32_t version;         // DEPTH_FRAME_VERSION
    uint32_t width;           // 640
    uint32_t height;          // 480
    uint32_t frame_number;    // monotonic counter
    uint64_t timestamp_us;    // microseconds since epoch
    uint32_t data_size;       // DEPTH_FRAME_BYTES
    uint32_t write_seq;       // incremented on each write (for lock-free consumer)
    uint8_t  reserved[32];
};
#pragma pack(pop)

// SHM layout: [DepthFrameHeader] [Frame0: 614400B] [Frame1: 614400B]
static constexpr size_t DEPTH_SHM_SIZE =
    sizeof(DepthFrameHeader) + 2 * DEPTH_FRAME_BYTES;

class ShmOutput {
public:
    ShmOutput() = default;
    ~ShmOutput();

    // Create and map SHM segment. Returns false on failure.
    bool create(const char* shm_name);

    // Write a depth frame. frame_number and timestamp are set by caller.
    void write_frame(const uint16_t* depth_data, uint32_t frame_number, uint64_t timestamp_us);

    // Cleanup: unmap and unlink SHM
    void destroy();

    bool is_open() const { return ptr_ != nullptr; }

private:
    char     name_[64] = {};
    void*    ptr_      = nullptr;
    size_t   size_     = 0;
    int      fd_       = -1;
};
