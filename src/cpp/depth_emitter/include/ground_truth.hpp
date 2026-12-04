#pragma once
// ground_truth.hpp — ground truth output for depth emitter

#include <cstdint>
#include <cstddef>

static constexpr uint32_t GT_FRAME_MAGIC = 0x47545246; // "GTRF"
static constexpr int      GT_MAX_PASSENGERS = 64;

#pragma pack(push, 1)
struct PassengerGT {
    uint32_t id;              // unique passenger ID
    float    x_mm;            // center X on floor plane
    float    y_mm;            // center Y on floor plane
    float    head_depth_mm;   // depth of head from camera
    float    speed_ms;        // current speed m/s
    float    heading_rad;     // movement direction
    uint8_t  direction;       // 0=IN, 1=OUT
    uint8_t  is_child;
    uint8_t  crossed_line;    // 1=crossed door threshold this frame
    uint8_t  has_infant;      // 1=carrying infant on arms (counts as 1 passenger)
};

struct GroundTruthFrame {
    uint32_t    magic;           // GT_FRAME_MAGIC
    uint32_t    frame_number;    // matches depth frame_number
    uint64_t    timestamp_us;
    uint32_t    passenger_count; // active passengers in frame
    uint32_t    total_in;        // cumulative IN since start
    uint32_t    total_out;       // cumulative OUT since start
    int32_t     salon_count;     // passengers currently in salon (total_in - total_out)
    uint8_t     current_stop;    // 1-based stop number (0 = traveling/not route mode)
    uint8_t     total_stops;     // total stops in route (0 = not route mode)
    uint8_t     route_phase;     // 0=traveling, 1=at_stop
    uint8_t     reserved2;
    PassengerGT passengers[GT_MAX_PASSENGERS];
};
#pragma pack(pop)

static constexpr size_t GT_SHM_SIZE = sizeof(GroundTruthFrame) * 2; // double-buffered

class GroundTruthOutput {
public:
    ~GroundTruthOutput();

    bool create(const char* shm_name);
    void write_frame(const GroundTruthFrame& gt);
    void destroy();

    bool is_open() const { return ptr_ != nullptr; }

private:
    char     name_[64] = {};
    void*    ptr_      = nullptr;
    int      fd_       = -1;
    uint32_t seq_      = 0;
};
