#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <mutex>
#include <chrono>
#include <fstream>
#include <sstream>
#include <iomanip>

namespace tlx {

struct ChunkMetrics {
    uint32_t chunk_id = 0;
    uint64_t t0_ms = 0;
    uint64_t t1_ms = 0;

    uint32_t frames_out = 0;
    uint32_t frames_no_signal = 0;

    uint32_t slots_count = 0;
    uint32_t slots_video_present = 0;
    uint32_t slots_audio_present = 0;
    uint32_t slots_telem_present = 0;

    double decode_ms = 0;
    double overlay_ms = 0;
    double encode_ms = 0;
    double write_ms = 0;
};

struct PipelineMetrics {
    uint64_t t0_ms = 0;
    uint64_t t1_ms = 0;
    uint32_t chunk_ms = 0;
    uint32_t output_fps = 0;
    uint32_t threads = 0;

    double total_wall_ms = 0;

    double sum_decode_ms = 0;
    double sum_overlay_ms = 0;
    double sum_encode_ms = 0;
    double sum_write_ms = 0;

    uint64_t total_frames = 0;
    uint64_t total_no_signal_frames = 0;

    size_t q_decode_max = 0;
    size_t q_overlay_max = 0;
    size_t q_encode_max = 0;
    size_t q_write_max = 0;

    std::vector<ChunkMetrics> chunks;
};

class StageTimer {
public:
    StageTimer(double& out_ms)
        : out_ms_(out_ms), start_(std::chrono::steady_clock::now()) {}
    ~StageTimer() {
        using namespace std::chrono;
        auto end = steady_clock::now();
        out_ms_ += (double)duration_cast<microseconds>(end - start_).count() / 1000.0;
    }
private:
    double& out_ms_;
    std::chrono::steady_clock::time_point start_;
};

class MetricsAggregator {
public:
    void set_header(uint64_t t0, uint64_t t1, uint32_t chunk_ms, uint32_t fps, uint32_t threads) {
        std::lock_guard<std::mutex> lk(mu_);
        m_.t0_ms = t0;
        m_.t1_ms = t1;
        m_.chunk_ms = chunk_ms;
        m_.output_fps = fps;
        m_.threads = threads;
    }

    void set_queue_max(size_t qd, size_t qo, size_t qe, size_t qw) {
        std::lock_guard<std::mutex> lk(mu_);
        m_.q_decode_max = qd;
        m_.q_overlay_max = qo;
        m_.q_encode_max = qe;
        m_.q_write_max = qw;
    }

    void add_chunk(const ChunkMetrics& c) {
        std::lock_guard<std::mutex> lk(mu_);
        m_.chunks.push_back(c);
        m_.sum_decode_ms += c.decode_ms;
        m_.sum_overlay_ms += c.overlay_ms;
        m_.sum_encode_ms += c.encode_ms;
        m_.sum_write_ms += c.write_ms;
        m_.total_frames += c.frames_out;
        m_.total_no_signal_frames += c.frames_no_signal;
    }

    void set_total_wall(double ms) {
        std::lock_guard<std::mutex> lk(mu_);
        m_.total_wall_ms = ms;
    }

    PipelineMetrics snapshot() const {
        std::lock_guard<std::mutex> lk(mu_);
        return m_;
    }

    static void write_json(const PipelineMetrics& pm, const std::string& path) {
        std::ofstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("cannot write metrics: " + path);

        auto esc = [](const std::string& s)->std::string{
            std::string o; o.reserve(s.size()+8);
            for(char c: s){
                if (c=='\\' || c=='"') { o.push_back('\\'); o.push_back(c); }
                else if (c=='\n') o += "\\n";
                else o.push_back(c);
            }
            return o;
        };

        f << "{\n";
        f << "  \"t0_ms\": " << pm.t0_ms << ",\n";
        f << "  \"t1_ms\": " << pm.t1_ms << ",\n";
        f << "  \"chunk_ms\": " << pm.chunk_ms << ",\n";
        f << "  \"output_fps\": " << pm.output_fps << ",\n";
        f << "  \"threads\": " << pm.threads << ",\n";
        f << "  \"total_wall_ms\": " << std::fixed << std::setprecision(3) << pm.total_wall_ms << ",\n";
        f << "  \"sum_decode_ms\": " << pm.sum_decode_ms << ",\n";
        f << "  \"sum_overlay_ms\": " << pm.sum_overlay_ms << ",\n";
        f << "  \"sum_encode_ms\": " << pm.sum_encode_ms << ",\n";
        f << "  \"sum_write_ms\": " << pm.sum_write_ms << ",\n";
        f << "  \"total_frames\": " << pm.total_frames << ",\n";
        f << "  \"total_no_signal_frames\": " << pm.total_no_signal_frames << ",\n";
        f << "  \"queue_max\": {\n";
        f << "    \"decode\": " << pm.q_decode_max << ",\n";
        f << "    \"overlay\": " << pm.q_overlay_max << ",\n";
        f << "    \"encode\": " << pm.q_encode_max << ",\n";
        f << "    \"write\": " << pm.q_write_max << "\n";
        f << "  },\n";
        f << "  \"chunks\": [\n";
        for (size_t i = 0; i < pm.chunks.size(); ++i) {
            const auto& c = pm.chunks[i];
            f << "    {\n";
            f << "      \"chunk_id\": " << c.chunk_id << ",\n";
            f << "      \"t0_ms\": " << c.t0_ms << ",\n";
            f << "      \"t1_ms\": " << c.t1_ms << ",\n";
            f << "      \"frames_out\": " << c.frames_out << ",\n";
            f << "      \"frames_no_signal\": " << c.frames_no_signal << ",\n";
            f << "      \"slots_count\": " << c.slots_count << ",\n";
            f << "      \"slots_video_present\": " << c.slots_video_present << ",\n";
            f << "      \"slots_audio_present\": " << c.slots_audio_present << ",\n";
            f << "      \"slots_telem_present\": " << c.slots_telem_present << ",\n";
            f << "      \"decode_ms\": " << c.decode_ms << ",\n";
            f << "      \"overlay_ms\": " << c.overlay_ms << ",\n";
            f << "      \"encode_ms\": " << c.encode_ms << ",\n";
            f << "      \"write_ms\": " << c.write_ms << "\n";
            f << "    }" << (i + 1 < pm.chunks.size() ? "," : "") << "\n";
        }
        f << "  ]\n";
        f << "}\n";
    }

private:
    mutable std::mutex mu_;
    PipelineMetrics m_;
};

} // namespace tlx
