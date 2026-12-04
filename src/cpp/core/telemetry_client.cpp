#include "telemetry_protocol.hpp"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <cstddef>
#include <sys/time.h>

namespace tp {

static void recv_exact(int fd, uint8_t* out, size_t n) {
    size_t got = 0;
    while (got < n) {
        ssize_t r = ::recv(fd, out + got, n - got, 0);
        if (r == 0) throw std::runtime_error("socket closed while reading");
        if (r < 0) {
            if (errno == EINTR) continue;

            // socket timeouts
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ETIMEDOUT) {
                throw std::runtime_error("recv timeout");
            }

            throw std::runtime_error(std::string("recv failed: ") + std::strerror(errno));
        }
        got += (size_t)r;
    }
}

static void send_all(int fd, const uint8_t* data, size_t n, int /*timeout_ms*/ = -1)
{
    // timeout_ms is unused here: timeouts are set via setsockopt(SO_SNDTIMEO)
    // or via poll/select in UnixSock/recv_exact/send_exact.
    size_t off = 0;
    while (off < n)
    {
        ssize_t rc = ::send(fd, data + off, n - off, MSG_NOSIGNAL);
        if (rc > 0) { off += (size_t)rc; continue; }
        if (rc < 0 && errno == EINTR) continue;
        throw std::runtime_error(std::string("send failed: ") + std::strerror(errno));
    }
}

static void recv_all(int fd, void* out, size_t n, int /*timeout_ms*/ = -1)
{
    uint8_t* p = (uint8_t*)out;
    size_t off = 0;
    while (off < n)
    {
        ssize_t rc = ::recv(fd, p + off, n - off, 0);
        if (rc > 0) { off += (size_t)rc; continue; }
        if (rc == 0) throw std::runtime_error("recv failed: peer closed");
        if (errno == EINTR) continue;
        throw std::runtime_error(std::string("recv failed: ") + std::strerror(errno));
    }
}

class UnixSock {
public:
	explicit UnixSock(const std::string& path, int timeout_ms) {
		fd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
		if (fd_ < 0) throw std::runtime_error(std::string("socket(): ") + std::strerror(errno));

		sockaddr_un addr{};
		addr.sun_family = AF_UNIX;
		std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path.c_str());
		socklen_t len = (socklen_t)(offsetof(sockaddr_un, sun_path) + std::strlen(addr.sun_path) + 1);

		if (::connect(fd_, (sockaddr*)&addr, len) < 0) {
			int e = errno;
			::close(fd_);
			fd_ = -1;
			throw std::runtime_error(std::string("connect(): ") + std::strerror(e));
		}

		/*
		 * IMPORTANT:
		 * Timeout here is a standard SO_RCVTIMEO/SO_SNDTIMEO.
		 * Must be chosen based on command type:
		 *  - exports (RAW/combined/TL_EXPORT_SLICE) can take tens of seconds/minutes
		 *  - utility commands (tlinfo/tlmulti) should be fast
		 */
		if (timeout_ms <= 0) timeout_ms = 15000;

		timeval tv{};
		tv.tv_sec  = timeout_ms / 1000;
		tv.tv_usec = (timeout_ms % 1000) * 1000;

		if (::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
			throw std::runtime_error(std::string("setsockopt(SO_RCVTIMEO): ") + std::strerror(errno));
		}
		if (::setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0) {
			throw std::runtime_error(std::string("setsockopt(SO_SNDTIMEO): ") + std::strerror(errno));
		}
	}

	~UnixSock() {
		if (fd_ >= 0) ::close(fd_);
	}

	int fd() const { return fd_; }

private:
	int fd_{-1};
};


TelemetryClient::TelemetryClient(std::string socket_path)
    : socket_path_(socket_path.empty() ? g_cfg->command_socket : std::move(socket_path)) {}


std::pair<tp::ResponseHeader, std::vector<uint8_t>>
TelemetryClient::send_and_recv(const std::vector<uint8_t>& msg)
{
	// Determine connection timeout based on command type.
	// Reason: RAW/TL export (30 cameras for 30s)
	// can actually take longer than 15s.
	int timeout_ms = 15000;
	if (msg.size() >= sizeof(tp::CommandHeaderPacked))
	{
		tp::CommandHeaderPacked ch{};
		std::memcpy(&ch, msg.data(), sizeof(ch));
		const uint32_t cmd = ch.command;
		// These commands are heavy: daemon searches/collects chunks, writes files.
		if (cmd == tp::CMD_EXPORT_VIDEO || cmd == tp::CMD_EXPORT_TELEMETRY || cmd == tp::CMD_EXPORT_COMBINED)
			timeout_ms = 180000; // 3 min
		else if (cmd == tp::CMD_TL_EXPORT_SLICE)
			timeout_ms = 120000; // 2 min
		else if (cmd == tp::CMD_REBUILD_INDEX)
			timeout_ms = 600000; // 10 min - rebuild scans all video data
	}
	// Global override for testing/debugging.
	if (const char* v = std::getenv("TL_RPC_TIMEOUT_MS"))
	{
		char* end = nullptr;
		const long ms = std::strtol(v, &end, 10);
		if (end != v && ms > 0 && ms < 3600000)
			timeout_ms = (int)ms;
	}

	UnixSock sock(socket_path_, timeout_ms);
	const int fd = sock.fd();

	// send request (CommandHeaderPacked + payload)
	send_all(fd, msg.data(), msg.size());

	// recv response header (daemon response_header_t, 44 bytes)
	tp::ResponseHeaderPacked hp{};
	recv_exact(fd, reinterpret_cast<uint8_t*>(&hp), sizeof(hp));

	tp::ResponseHeader out{};
	out.magic      = hp.header.magic;
    out.version    = hp.header.version;
    out.command    = hp.header.command;
    out.data_size  = hp.header.data_size;
    out.timestamp  = hp.header.timestamp;
    out.checksum   = hp.header.checksum;
    out.result_code   = (int32_t)hp.result_code;
    out.response_size = hp.response_size;

	if (out.magic != tp::COMMAND_MAGIC)
		throw std::runtime_error("TelemetryClient: bad response magic");

	if (out.response_size > (128u * 1024u * 1024u))
		throw std::runtime_error("TelemetryClient: insane response_size");

	std::vector<uint8_t> body;
	if (out.response_size > 0)
	{
		body.resize(out.response_size);
		recv_exact(fd, body.data(), body.size());
	}

	return {out, std::move(body)};
}


tp::ResponseHeader TelemetryClient::export_video(uint64_t start_ms, uint64_t end_ms,
                                                 int camera_id,
                                                 const std::string& output_path,
                                                 uint32_t flags)
{
    // Daemon protocol expects camera_mask
    // camera_id is 0..19 -> mask = 1<<camera_id
    uint32_t mask = 0;
    if (camera_id >= 0 && camera_id < 20) {
        mask = (1u << (uint32_t)camera_id);
    }

    auto msg = tp::pack_export_video(start_ms, end_ms, mask, output_path, flags);
    auto res = send_and_recv(msg);
    return res.first;
}

tp::ResponseHeader
TelemetryClient::export_combined(uint64_t start_ms, uint64_t end_ms,
                                 bool include_gps, bool include_sensors, bool include_can,
                                 const std::string& output_path,
                                 const std::string& format)
{
	auto msg = pack_export_combined(start_ms, end_ms,
	                               include_gps, include_sensors, include_can,
	                               output_path, format);
	auto [rh, payload] = send_and_recv(msg);
	(void)payload; // likewise: daemon typically writes data to output_path
	return rh;
}

tp::ResponseHeader
TelemetryClient::export_telemetry(uint64_t start_ms, uint64_t end_ms,
                                  bool include_gps, bool include_sensors, bool include_can,
                                  const std::string& output_path,
                                  const std::string& format)
{
	auto msg = pack_export_telemetry(start_ms, end_ms,
	                                 include_gps, include_sensors, include_can,
	                                 output_path, format);
	auto [rh, payload] = send_and_recv(msg);
	(void)payload;
	return rh;
}


std::pair<tp::ResponseHeader, tp::TimelineInfoResp>
TelemetryClient::tlinfo()
{
    auto msg = tp::pack_timeline_info();
    auto [hdr, body] = send_and_recv(msg);

    tp::TimelineInfoResp info{};
    if (hdr.result_code == 0) {
        if (body.size() < sizeof(tp::TimelineInfoResp)) {
            throw std::runtime_error("tlinfo: response too small");
        }
        std::memcpy(&info, body.data(), sizeof(info));
    }
    return {hdr, info};
}

std::pair<tp::ResponseHeader, std::vector<uint8_t>>
TelemetryClient::tl_export_slice(uint16_t camera_id, uint64_t t0_ms, uint64_t t1_ms)
{
    auto msg = tp::pack_tl_export_slice(camera_id, t0_ms, t1_ms);
    auto [hdr, body] = send_and_recv(msg);
    return {hdr, body};
}

std::pair<tp::ResponseHeader, tp::TelemetryRangeData>
TelemetryClient::get_telemetry_range(uint64_t t0_ms, uint64_t t1_ms,
                                      bool gps, bool sensors, bool can)
{
    auto msg = tp::pack_telemetry_range(t0_ms, t1_ms, gps, sensors, can);
    auto [hdr, body] = send_and_recv(msg);

    tp::TelemetryRangeData data{};
    if (hdr.result_code == 0 && body.size() >= sizeof(tp::TelemetryRangeResp)) {
        tp::TelemetryRangeResp resp{};
        std::memcpy(&resp, body.data(), sizeof(resp));

        std::cerr << "[telemetry_client] TelemetryRangeResp: t0=" << resp.t0_ms
                  << " t1=" << resp.t1_ms
                  << " gps_count=" << resp.gps_count
                  << " sensors_count=" << resp.sensors_count
                  << " can_count=" << resp.can_count
                  << " gps_size=" << resp.gps_size
                  << " sensors_size=" << resp.sensors_size
                  << " can_size=" << resp.can_size
                  << " body.size=" << body.size()
                  << " TelemetryRangeResp.size=" << sizeof(tp::TelemetryRangeResp)
                  << "\n";

        data.t0_ms = resp.t0_ms;
        data.t1_ms = resp.t1_ms;

        const uint8_t* ptr = body.data() + sizeof(resp);
        const uint8_t* end = body.data() + body.size();

        // Parse GPS data
        if (resp.gps_count > 0 && resp.gps_size == sizeof(tp::GpsData)) {
            size_t gps_bytes = (size_t)resp.gps_count * resp.gps_size;
            if (ptr + gps_bytes <= end) {
                data.gps.resize(resp.gps_count);
                std::memcpy(data.gps.data(), ptr, gps_bytes);
                ptr += gps_bytes;
            }
        }

        // Parse sensors data
        if (resp.sensors_count > 0 && resp.sensors_size == sizeof(tp::SensorsData)) {
            size_t sens_bytes = (size_t)resp.sensors_count * resp.sensors_size;
            if (ptr + sens_bytes <= end) {
                data.sensors.resize(resp.sensors_count);
                std::memcpy(data.sensors.data(), ptr, sens_bytes);
                ptr += sens_bytes;
            }
        }

        // Parse CAN data
        if (resp.can_count > 0 && resp.can_size == sizeof(tp::CanData)) {
            size_t can_bytes = (size_t)resp.can_count * resp.can_size;
            if (ptr + can_bytes <= end) {
                data.can.resize(resp.can_count);
                std::memcpy(data.can.data(), ptr, can_bytes);
            }
        }
    }

    return {hdr, data};
}

} // namespace tp