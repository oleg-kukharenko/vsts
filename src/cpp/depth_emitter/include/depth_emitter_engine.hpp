#pragma once
// depth_emitter_engine.hpp — facade for running depth emitter as a thread
// Used by emitter_video_gui to embed depth simulation inside the GUI process

#include <atomic>
#include <thread>
#include <functional>
#include <cstdint>
#include <string>
#include <mutex>

class DepthEmitterEngine {
public:
    using StatusCb = std::function<void(const std::string& msg)>;

    struct Config {
        uint16_t tcp_port      = 8574;
        bool     use_shm       = true;
        bool     route_mode    = true;
        int      drm_scenario  = 0;   // 0=default, 1=city, 2=incident, 3=rush
    };

    ~DepthEmitterEngine();

    void set_status_callback(StatusCb cb);

    bool start(const Config& cfg);
    bool start() { Config c; return start(c); }
    void stop();
    bool running() const { return running_.load(std::memory_order_relaxed); }

    uint32_t total_in()    const { return total_in_.load(std::memory_order_relaxed); }
    uint32_t total_out()   const { return total_out_.load(std::memory_order_relaxed); }
    int      salon_count() const { return salon_.load(std::memory_order_relaxed); }
    int      current_stop() const { return cur_stop_.load(std::memory_order_relaxed); }
    int      total_stops()  const { return total_stops_.load(std::memory_order_relaxed); }

private:
    std::atomic<bool>     running_{false};
    std::atomic<bool>     stop_flag_{false};
    std::thread           thread_;

    std::mutex            cb_mu_;
    StatusCb              status_cb_;

    std::atomic<uint32_t> total_in_{0};
    std::atomic<uint32_t> total_out_{0};
    std::atomic<int32_t>  salon_{0};
    std::atomic<int32_t>  cur_stop_{0};
    std::atomic<int32_t>  total_stops_{0};

    void sim_loop(Config cfg);
    void log_status(const std::string& msg);
};
