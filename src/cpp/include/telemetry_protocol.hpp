#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>

extern "C" {
#include "telemetry_config.h"
}

namespace tp {

// [CONFIG] Socket path now from g_cfg->command_socket
// static constexpr const char* SOCKET_PATH = "/tmp/telemetry_daemon.sock";
inline const char* get_socket_path() { return g_cfg->command_socket; }

static constexpr uint32_t COMMAND_MAGIC    = 0x54454C45; // "TELE"
static constexpr uint16_t PROTOCOL_VERSION = 1;

static constexpr int EXPORT_PATH_LEN   = 256;
static constexpr int EXPORT_FORMAT_LEN = 16;

// commands (IDs must match daemon and python)
static constexpr uint16_t CMD_GET_STATUS         = 0x0001;
static constexpr uint16_t CMD_GET_STORAGE_INFO   = 0x0002;
static constexpr uint16_t CMD_GET_HEALTH         = 0x0003;
static constexpr uint16_t CMD_EXPORT_VIDEO       = 0x0004;
static constexpr uint16_t CMD_EXPORT_TELEMETRY   = 0x0101;
static constexpr uint16_t CMD_EXPORT_COMBINED    = 0x0102;
static constexpr uint16_t CMD_GET_TIMELINE_SLICE  = 0x0312;
static constexpr uint16_t CMD_GET_TIMELINE_SLICE_MULTI = 0x0313;
static constexpr uint16_t CMD_GET_TIMELINE_INFO = 0x0314;
static constexpr uint16_t CMD_TL_EXPORT_SLICE = 0x0315;
static constexpr uint16_t CMD_GET_TELEMETRY_RANGE = 0x0601;
static constexpr uint16_t CMD_GET_INDEX_STATS = 0x0700;
static constexpr uint16_t CMD_REBUILD_INDEX = 0x0701;

/* ===== TL EXPORT CONFIG (shared defaults) ===== */
static constexpr uint32_t TL_SLOT_MS = 10;  // compile-time protocol constant
// [CONFIG] Export defaults now from g_cfg
// static constexpr uint32_t TL_EXPORT_DEFAULT_CHUNK_MS = 5000;
// static constexpr uint32_t TL_EXPORT_DEFAULT_OUTPUT_FPS = 15;
inline uint32_t TL_EXPORT_DEFAULT_CHUNK_MS_fn()  { return (uint32_t)g_cfg->export_default_chunk_ms; }
inline uint32_t TL_EXPORT_DEFAULT_OUTPUT_FPS_fn() { return (uint32_t)g_cfg->export_default_fps; }
static constexpr uint32_t TL_EXPORT_DEFAULT_TELEM_STALE_MS = 1000;  // protocol constant

/* ===== Wire header sizes (MUST match daemon command_server.h) =====
 *
 * daemon structs (NOT packed):
 *   command_header_t: magic,u16 version,u16 command,u32 data_size,u64 timestamp,u32 checksum
 *   response_header_t: command_header_t header,u16 result_code,u32 response_size,u32 reserved
 *
 * IMPORTANT:
 *  - sizeof(command_header_t) on x86_64 == 32 because of padding:
 *      after data_size (offset 12) -> pad 4 -> timestamp at 16
 *      checksum at 24, then tail pad 4 -> total 32
 *  - checksum is calculate_checksum(bytes of command_header_t with checksum=0),
 *    so padding bytes MUST be deterministic (we set them to 0).
 */

static constexpr size_t COMMAND_HEADER_SIZE  = 32;
static constexpr size_t RESPONSE_HEADER_SIZE = 48;

#pragma pack(push, 1)

/* Exact on-wire layout matching daemon's natural-aligned command_header_t (32 bytes) */
struct CommandHeaderPacked
{
	uint32_t magic;      /* 0 */
	uint16_t version;    /* 4 */
	uint16_t command;    /* 6 */
	uint32_t data_size;  /* 8 */

	uint32_t pad0;       /* 12..15 : align timestamp to 8, MUST be 0 */

	uint64_t timestamp;  /* 16..23 */
	uint32_t checksum;   /* 24..27 */

	uint32_t pad1;       /* 28..31 : tail padding to sizeof==32, MUST be 0 */
};

static_assert(sizeof(CommandHeaderPacked) == COMMAND_HEADER_SIZE,
              "CommandHeaderPacked size mismatch");

/* Exact on-wire layout matching daemon response_header_t (44 bytes) */
struct ResponseHeaderPacked
{
	CommandHeaderPacked header; /* 32 */

	uint16_t result_code;       /* 32..33 */
	uint16_t pad0;              /* 34..35 : align uint32_t */

	uint32_t response_size;     /* 36..39 */
	uint32_t reserved;          /* 40..43 */

	uint32_t pad1;              /* 44..47 : tail pad to align struct(8) */
};


static_assert(sizeof(ResponseHeaderPacked) == RESPONSE_HEADER_SIZE,
              "ResponseHeaderPacked size mismatch");


// IMPORTANT: packed to avoid padding between camera_mask and start_time.
// Server (C) reads fields sequentially: 4 + 8 + 8 + 256 = 276 bytes.
// Extended: + 4 bytes flags (backward-compatible, daemon checks data_size).
constexpr uint32_t EXPORT_FLAG_SKIP_SIDECARS = 0x01;

struct __attribute__((packed)) ExportVideoCmd {
    uint32_t camera_mask;
    uint64_t start_time;
    uint64_t end_time;
    char output_path[EXPORT_PATH_LEN];
    uint32_t flags;             // EXPORT_FLAG_* bits
};
static_assert(sizeof(ExportVideoCmd) == 4 + 8 + 8 + EXPORT_PATH_LEN + 4,
              "ExportVideoCmd size mismatch with server protocol");

struct ExportTelemetryCmd {
    uint8_t include_gps;
    uint8_t include_sensors;
    uint8_t include_can;
    uint8_t pad[5];
    uint64_t start_time;
    uint64_t end_time;
    char output_path[EXPORT_PATH_LEN];
    char format[EXPORT_FORMAT_LEN];
};

struct TimelineSliceCmd {
    uint16_t stream_id;
    uint16_t reserved;
    uint64_t t0_ms;
    uint64_t t1_ms;
};

struct TLExportSliceCmd {
    uint16_t camera_id;   // 0..MAX_CAMERAS-1
    uint16_t reserved;    // 0
    uint64_t t0_ms;       // inclusive
    uint64_t t1_ms;       // exclusive
};

struct TLExportSliceRespHeader {
    uint64_t t0_ms;        // inclusive
    uint64_t t1_ms;        // exclusive
    uint32_t slot_ms;      // = TL_SLOT_MS (10)
    uint32_t slots_count;  // N
    uint32_t mask_bytes;   // (N+7)/8
    uint32_t flags;        // 0
    // followed by: video_bits[mask_bytes], audio_bits[mask_bytes], telem_bits[mask_bytes]
};

struct TimelineSliceMultiCmdHeader {
    uint16_t stream_count;  // N
    uint16_t reserved;
    uint64_t t0_ms;
    uint64_t t1_ms;
    // followed by N * uint16_t stream_id
};

struct TimelineSliceRespHeader {
    uint16_t stream_count;     // 1 or N
    uint16_t reserved;
    uint32_t bytes_per_stream;
    uint32_t total_bytes;
};

struct TimelineInfoResp {
    uint64_t base_time_ms;
    uint64_t total_slots;
    uint32_t slot_ms;
    uint16_t streams_total;
    uint16_t reserved;
    uint64_t write_slot;
    uint64_t epoch;
    uint64_t last_data_ts_ms; /* actual timestamp of last written data */
};

struct TlExportSliceCmd {
    uint16_t camera_id;   // 0..MAX_CAMERAS-1
    uint16_t reserved;    // 0
    uint64_t t0_ms;       // inclusive
    uint64_t t1_ms;       // exclusive
};

struct TlExportSliceRespHeader {
    uint64_t t0_ms;        // inclusive
    uint64_t t1_ms;        // exclusive
    uint32_t slot_ms;      // = 10
    uint32_t slots_count;  // N = (t1-t0)/slot_ms
    uint32_t mask_bytes;   // (N+7)/8
    uint32_t flags;        // 0
    // followed by:
    // uint8_t video_bits[mask_bytes]
    // uint8_t audio_bits[mask_bytes]
    // uint8_t telem_bits[mask_bytes]
};

/* ===== Telemetry data structures (match daemon common.h) ===== */
/* NOTE: These structs use NATURAL alignment (not packed) to match C daemon! */
#pragma pack(pop)

static constexpr int MAX_SENSORS = 10;

struct GpsData {
    uint64_t timestamp;
    double   latitude;
    double   longitude;
    double   altitude;
    double   speed;
    double   course;
    float    h_accuracy;
    float    v_accuracy;
    float    speed_accuracy;
    float    pdop;
    uint8_t  satellites;
    uint8_t  fix_type;
    uint8_t  reserved[6];
};

struct SensorsData {
    uint64_t timestamp;
    float acceleration_x;
    float acceleration_y;
    float acceleration_z;
    float gyro_x;          // roll rate, deg/s
    float gyro_y;          // pitch rate, deg/s
    float gyro_z;          // yaw rate, deg/s
    float temperature;
    float humidity;
    float pressure;        // atmospheric pressure, hPa (mbar)
    uint8_t sensor_count;
    float additional_sensors[MAX_SENSORS];
};

/* CAN decoded snapshot (40 bytes, mirrors can_data_t from common.h) */
struct __attribute__((packed)) CanData {
    uint32_t timestamp_ms;        // 4
    float    speed_kmh;           // 4   CCVS (SPN 84)
    float    rpm;                 // 4   EEC1 (SPN 190)
    float    throttle_pct;        // 4   EEC2 (SPN 91)
    float    brake_pct;           // 4   EBC1 (SPN 521)
    float    fuel_pct;            // 4   DD   (SPN 96)
    float    coolant_temp_c;      // 4   ET1  (SPN 110)
    float    oil_temp_c;          // 4   ET1  (SPN 175)
    float    steering_angle_deg;  // 4   VDC2 (SPN 1807)
    uint8_t  turn_signals;        // 1
    uint8_t  door_status;         // 1
    uint16_t valid_mask;          // 2
};

/* Resume packing for protocol structs */
#pragma pack(push, 1)

/* CMD_GET_TELEMETRY_RANGE request */
struct TelemetryRangeCmd {
    uint64_t t0_ms;
    uint64_t t1_ms;
    uint8_t include_gps;
    uint8_t include_sensors;
    uint8_t include_can;
    uint8_t reserved;
};

/* CMD_GET_TELEMETRY_RANGE response header */
struct TelemetryRangeResp {
    uint64_t t0_ms;
    uint64_t t1_ms;
    uint32_t gps_count;
    uint32_t sensors_count;
    uint32_t can_count;
    uint32_t gps_size;      // sizeof(GpsData)
    uint32_t sensors_size;  // sizeof(SensorsData)
    uint32_t can_size;      // sizeof(CanData)
    // followed by: GpsData[gps_count], SensorsData[sensors_count], CanData[can_count]
};

#pragma pack(pop)

/* Client-side convenience struct (NOT on-wire) */
struct ResponseHeader
{
	uint32_t magic = 0;
	uint16_t version = 0;
	uint16_t command = 0;
	uint32_t data_size = 0;
	uint64_t timestamp = 0;
	uint32_t checksum = 0;

	int32_t  result_code = 0;
	uint32_t response_size = 0;
};

// Checksum matching common_utils.c (used by daemon via calculate_checksum)
inline uint32_t checksum_djb2(const uint8_t* data, size_t n)
{
	uint32_t csum = 5381;  // DJB2 seed (must match daemon's calculate_checksum)
	for (size_t i = 0; i < n; ++i)
	{
		csum = ((csum << 5) + csum + data[i]) & 0xFFFFFFFFu;
	}
	return csum;
}

inline void pad_copy(char* dst, size_t dst_len, const std::string& s)
{
	std::memset(dst, 0, dst_len);
	if (!s.empty())
	{
		std::memcpy(dst, s.data(), (s.size() < dst_len) ? s.size() : dst_len);
	}
}

/*
 * pack_header MUST match daemon validate_command_header():
 *  - header->checksum is verified as calculate_checksum(bytes_of_header_with_checksum_zeroed)
 *  - payload checksum / timestamp do NOT exist in the wire header
 */
inline uint64_t now_ms_u64()
{
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

inline std::vector<uint8_t> pack_header(uint16_t cmd, const uint8_t* /*payload*/, uint32_t payload_size)
{
	CommandHeaderPacked hdr{};
	hdr.magic     = COMMAND_MAGIC;
	hdr.version   = PROTOCOL_VERSION;
	hdr.command   = cmd;
	hdr.data_size = payload_size;

	// padding bytes MUST be deterministic
	hdr.pad0 = 0;
	hdr.pad1 = 0;

	// daemon header has timestamp and it participates in checksum
	hdr.timestamp = now_ms_u64();

	// daemon: temp = *header; temp.checksum=0; calculate_checksum(&temp,sizeof(temp))
	hdr.checksum = 0;
	hdr.checksum = checksum_djb2(reinterpret_cast<const uint8_t*>(&hdr), sizeof(hdr));

	std::vector<uint8_t> out(sizeof(hdr));
	std::memcpy(out.data(), &hdr, sizeof(hdr));
	return out;
}

inline std::vector<uint8_t> pack_header(uint16_t cmd, uint32_t payload_size)
{
	return pack_header(cmd, nullptr, payload_size);
}


inline std::vector<uint8_t> pack_simple(uint16_t cmd_id) {
    return pack_header(cmd_id, 0);
}

inline std::vector<uint8_t> pack_export_video(uint64_t start_ms, uint64_t end_ms,
                                              uint32_t camera_mask,
                                              const std::string& output_path,
                                              uint32_t flags = 0) {
    ExportVideoCmd cmd{};
    cmd.camera_mask = camera_mask;
    cmd.start_time  = start_ms;
    cmd.end_time    = end_ms;
    cmd.flags       = flags;
    pad_copy(cmd.output_path, EXPORT_PATH_LEN, output_path);

    std::vector<uint8_t> payload(sizeof(cmd));
    std::memcpy(payload.data(), &cmd, sizeof(cmd));

    auto hdr = pack_header(CMD_EXPORT_VIDEO, static_cast<uint32_t>(payload.size()));

    std::vector<uint8_t> out;
    out.reserve(hdr.size() + payload.size());
    out.insert(out.end(), hdr.begin(), hdr.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline std::vector<uint8_t> pack_export_telemetry(uint64_t start_ms, uint64_t end_ms,
                                                  bool gps, bool sensors, bool can,
                                                  const std::string& output_path,
                                                  const std::string& fmt) {
    ExportTelemetryCmd cmd{};
    cmd.include_gps     = gps ? 1 : 0;
    cmd.include_sensors = sensors ? 1 : 0;
    cmd.include_can     = can ? 1 : 0;
    std::memset(cmd.pad, 0, sizeof(cmd.pad));
    cmd.start_time = start_ms;
    cmd.end_time   = end_ms;
    pad_copy(cmd.output_path, EXPORT_PATH_LEN, output_path);
    pad_copy(cmd.format, EXPORT_FORMAT_LEN, fmt);

    std::vector<uint8_t> payload(sizeof(cmd));
    std::memcpy(payload.data(), &cmd, sizeof(cmd));

    auto hdr = pack_header(CMD_EXPORT_TELEMETRY, static_cast<uint32_t>(payload.size()));

    std::vector<uint8_t> out;
    out.reserve(hdr.size() + payload.size());
    out.insert(out.end(), hdr.begin(), hdr.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline std::vector<uint8_t> pack_export_combined(uint64_t start_ms, uint64_t end_ms,
                                                 bool gps, bool sensors, bool can,
                                                 const std::string& output_path,
                                                 const std::string& fmt) {
    ExportTelemetryCmd cmd{};
    cmd.include_gps     = gps ? 1 : 0;
    cmd.include_sensors = sensors ? 1 : 0;
    cmd.include_can     = can ? 1 : 0;
    std::memset(cmd.pad, 0, sizeof(cmd.pad));
    cmd.start_time = start_ms;
    cmd.end_time   = end_ms;
    pad_copy(cmd.output_path, EXPORT_PATH_LEN, output_path);
    pad_copy(cmd.format, EXPORT_FORMAT_LEN, fmt);

    std::vector<uint8_t> payload(sizeof(cmd));
    std::memcpy(payload.data(), &cmd, sizeof(cmd));

    auto hdr = pack_header(CMD_EXPORT_COMBINED, static_cast<uint32_t>(payload.size()));

    std::vector<uint8_t> out;
    out.reserve(hdr.size() + payload.size());
    out.insert(out.end(), hdr.begin(), hdr.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline std::vector<uint8_t> pack_timeline_slice_multi(uint64_t t0_ms, uint64_t t1_ms,
                                                      const std::vector<uint16_t>& stream_ids) {
    TimelineSliceMultiCmdHeader hdr_cmd{};
    hdr_cmd.stream_count = (uint16_t)stream_ids.size();
    hdr_cmd.reserved = 0;
    hdr_cmd.t0_ms = t0_ms;
    hdr_cmd.t1_ms = t1_ms;

    const size_t ids_bytes = stream_ids.size() * sizeof(uint16_t);
    std::vector<uint8_t> payload(sizeof(hdr_cmd) + ids_bytes, 0);
    std::memcpy(payload.data(), &hdr_cmd, sizeof(hdr_cmd));
    if (ids_bytes) {
        std::memcpy(payload.data() + sizeof(hdr_cmd), stream_ids.data(), ids_bytes);
    }

    auto h = pack_header(CMD_GET_TIMELINE_SLICE_MULTI, static_cast<uint32_t>(payload.size()));

    std::vector<uint8_t> out;
    out.reserve(h.size() + payload.size());
    out.insert(out.end(), h.begin(), h.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline constexpr size_t mask_bytes_for_slots(uint32_t slots_count) {
    return (size_t)((slots_count + 7u) / 8u);
}

// LSB-first: slot i -> byte i>>3, bit (i&7)
inline bool mask_test_slot(const uint8_t* bm, uint32_t slot_i) {
    return ((bm[slot_i >> 3] >> (slot_i & 7u)) & 1u) != 0;
}

inline std::vector<uint8_t> pack_tl_export_slice(uint16_t camera_id, uint64_t t0_ms, uint64_t t1_ms)
{
    TlExportSliceCmd cmd{};
    cmd.camera_id = camera_id;
    cmd.reserved  = 0;
    cmd.t0_ms = t0_ms;
    cmd.t1_ms = t1_ms;

    std::vector<uint8_t> payload(sizeof(cmd));
    std::memcpy(payload.data(), &cmd, sizeof(cmd));

    auto h = pack_header(CMD_TL_EXPORT_SLICE, static_cast<uint32_t>(payload.size()));

    std::vector<uint8_t> out;
    out.reserve(h.size() + payload.size());
    out.insert(out.end(), h.begin(), h.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

inline std::vector<uint8_t> pack_timeline_info()
{
    return pack_header(CMD_GET_TIMELINE_INFO, 0);
}

inline std::vector<uint8_t> pack_telemetry_range(uint64_t t0_ms, uint64_t t1_ms,
                                                  bool gps, bool sensors, bool can)
{
    TelemetryRangeCmd cmd{};
    cmd.t0_ms = t0_ms;
    cmd.t1_ms = t1_ms;
    cmd.include_gps = gps ? 1 : 0;
    cmd.include_sensors = sensors ? 1 : 0;
    cmd.include_can = can ? 1 : 0;
    cmd.reserved = 0;

    std::vector<uint8_t> payload(sizeof(cmd));
    std::memcpy(payload.data(), &cmd, sizeof(cmd));

    auto h = pack_header(CMD_GET_TELEMETRY_RANGE, static_cast<uint32_t>(payload.size()));

    std::vector<uint8_t> out;
    out.reserve(h.size() + payload.size());
    out.insert(out.end(), h.begin(), h.end());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

/* Index stats response structure - matches daemon's packed index_stats_resp_t */
#pragma pack(push, 1)
struct IndexStatsResp {
    uint32_t total_entries;
    uint32_t entries_per_camera[20];  /* MAX_CAMERAS */
    uint64_t global_min_timestamp;
    uint64_t global_max_timestamp;
    uint64_t checkpoint_seq;
    uint8_t  overflow_pending;
    uint8_t  reserved[7];
    /* Extended: per-camera min/max timestamps */
    uint64_t cam_min_timestamp[20];
    uint64_t cam_max_timestamp[20];
};
#pragma pack(pop)

inline std::vector<uint8_t> pack_index_stats()
{
    return pack_simple(CMD_GET_INDEX_STATS);
}

inline std::vector<uint8_t> pack_rebuild_index()
{
    return pack_simple(CMD_REBUILD_INDEX);
}

/* Parsed telemetry data for convenience */
struct TelemetryRangeData {
    uint64_t t0_ms = 0;
    uint64_t t1_ms = 0;
    std::vector<GpsData> gps;
    std::vector<SensorsData> sensors;
    std::vector<CanData> can;
};

// ======= Public client interface (full type visible to video_export.cpp) =======
class TelemetryClient {
public:
    explicit TelemetryClient(std::string socket_path = "");

    std::pair<tp::ResponseHeader, std::vector<uint8_t>>
    send_and_recv(const std::vector<uint8_t>& msg);

    tp::ResponseHeader export_combined(uint64_t start_ms, uint64_t end_ms,
                                       bool gps, bool sensors, bool can,
                                       const std::string& output_path,
                                       const std::string& fmt = "json");

    tp::ResponseHeader export_video(uint64_t start_ms, uint64_t end_ms,
                                    int camera_id,
                                    const std::string& output_path,
                                    uint32_t flags = 0);

    tp::ResponseHeader export_telemetry(uint64_t start_ms, uint64_t end_ms,
                                        bool gps, bool sensors, bool can,
                                        const std::string& output_path,
                                        const std::string& fmt = "json");
    // TL
    std::pair<ResponseHeader, TimelineInfoResp> tlinfo();
    std::pair<ResponseHeader, std::vector<uint8_t>> tl_export_slice(uint16_t camera_id, uint64_t t0_ms, uint64_t t1_ms);

    // Telemetry range
    std::pair<ResponseHeader, TelemetryRangeData> get_telemetry_range(
        uint64_t t0_ms, uint64_t t1_ms,
        bool gps = true, bool sensors = true, bool can = true);

private:
    std::string socket_path_;
};

} // namespace tp
