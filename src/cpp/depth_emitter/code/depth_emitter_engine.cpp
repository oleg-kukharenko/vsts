// depth_emitter_engine.cpp — DepthEmitterEngine implementation
// Runs the full depth emitter pipeline in a background thread

#include "depth_emitter_engine.hpp"
#include "depth_emitter_defaults.hpp"
#include "shm_output.hpp"
#include "ground_truth.hpp"
#include "scene.hpp"
#include "depth_renderer.hpp"
#include "passenger_manager.hpp"
#include "noise_model.hpp"
#include "tcp_server.hpp"
#include "depth_protocol.hpp"
#include "bus_motion.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>

DepthEmitterEngine::~DepthEmitterEngine() {
    stop();
}

void DepthEmitterEngine::set_status_callback(StatusCb cb) {
    std::lock_guard<std::mutex> lk(cb_mu_);
    status_cb_ = std::move(cb);
}

void DepthEmitterEngine::log_status(const std::string& msg) {
    std::lock_guard<std::mutex> lk(cb_mu_);
    if (status_cb_) status_cb_(msg);
}

bool DepthEmitterEngine::start(const Config& cfg) {
    if (running_.load()) return false;

    stop_flag_.store(false);
    thread_ = std::thread(&DepthEmitterEngine::sim_loop, this, cfg);
    return true;
}

void DepthEmitterEngine::stop() {
    stop_flag_.store(true);
    if (thread_.joinable()) thread_.join();
}

void DepthEmitterEngine::sim_loop(Config cfg) {
    running_.store(true);

    const int WIDTH  = DEPTH_WIDTH;
    const int HEIGHT = DEPTH_HEIGHT;
    const int FPS    = 15;
    const float DT   = 1.0f / FPS;
    const float IMU_RATE = 200.0f;
    const float IMU_DT   = 1.0f / IMU_RATE;
    const int   IMU_PER_FRAME = (int)(IMU_RATE / FPS);

    // Camera (orthographic: floor fills the frame, no perspective distortion)
    PinholeCamera cam = PinholeCamera::from_fov(WIDTH, HEIGHT, 87.0f, 58.0f);
    SceneConfig scene_cfg = depth_default_scene();
    float world_w = scene_cfg.platform_width_mm;
    float world_h = scene_cfg.interior_y_max - scene_cfg.exterior_y_min;
    cam.set_ortho(world_w, world_h);
    cam.cy = -cam.ortho_sy * scene_cfg.exterior_y_min;

    scene_cfg.cam_fx = cam.fx; scene_cfg.cam_fy = cam.fy;
    scene_cfg.cam_cx = cam.cx; scene_cfg.cam_cy = cam.cy;
    scene_cfg.cam_w = cam.width; scene_cfg.cam_h = cam.height;
    scene_cfg.ortho_sx = cam.ortho_sx; scene_cfg.ortho_sy = cam.ortho_sy;
    Scene scene;
    scene.init(scene_cfg);

    // Renderer
    DepthRenderer renderer;
    renderer.init(WIDTH, HEIGHT, cam, scene_cfg.camera_height_mm);

    // Noise
    NoiseConfig noise_cfg;
    noise_cfg.focal_px = cam.fx;
    noise_cfg.baseline_mm = 50.0f;
    NoiseModel noise;
    noise.init(noise_cfg);

    // Bus motion / IMU
    BusMotion bus;
    bus.init(IMU_RATE);

    // Passengers
    PassengerRanges adult_r, child_r;
    depth_default_passenger_ranges(adult_r, child_r);

    PassengerManager mgr;
    mgr.init(scene_cfg, adult_r, child_r, 0.0f, 600.0f, 0.0f);

    if (cfg.drm_scenario >= 1 && cfg.drm_scenario <= 4) {
        const RouteConfig drm_routes[] = {
            depth_drm_route_city(),
            depth_drm_route_incident(),
            depth_drm_route_rush(),
            depth_drm_route_accident()
        };
        mgr.set_route(drm_routes[cfg.drm_scenario - 1]);
        log_status("[DEPTH] DRM scenario " + std::to_string(cfg.drm_scenario)
                   + " route (" + std::to_string(drm_routes[cfg.drm_scenario - 1].stops.size())
                   + " stops, 20 min)");
    } else if (cfg.route_mode) {
        mgr.set_route(depth_default_route());
    } else {
        mgr.set_scenario(depth_default_scenario("rush_hour"));
    }

    // TCP server
    TcpServer tcp;
    if (!tcp.start(cfg.tcp_port)) {
        log_status("[DEPTH] Failed to start TCP on port " + std::to_string(cfg.tcp_port));
        running_.store(false);
        return;
    }

    auto config_msg = depth_build_config_msg(cam, scene_cfg.camera_height_mm);
    tcp.set_welcome(config_msg.data(), config_msg.size());

    // TCP buffers
    const size_t depth_msg_size = DMSG_HEADER_SIZE + DMSG_DEPTH_PAYLOAD_SIZE
                                  + DEPTH_FRAME_BYTES + sizeof(GroundTruthFrame);
    std::vector<uint8_t> depth_msg_buf(depth_msg_size);
    uint8_t imu_msg_buf[DMSG_HEADER_SIZE + DMSG_IMU_PAYLOAD_SIZE];

    // SHM
    ShmOutput shm_depth;
    GroundTruthOutput shm_gt;
    bool use_shm = cfg.use_shm;
    if (use_shm) {
        if (!shm_depth.create("/depth_emitter_frame")) {
            log_status("[DEPTH] SHM create failed, continuing without");
            use_shm = false;
        } else if (!shm_gt.create("/depth_emitter_gt")) {
            shm_depth.destroy();
            use_shm = false;
        }
    }

    // Frame buffers
    std::vector<uint16_t> zbuf(WIDTH * HEIGHT);
    std::vector<uint8_t>  mat_mask(WIDTH * HEIGHT);

    // Route/bus sync
    RoutePhase prev_route_phase = RoutePhase::TRAVELING;
    int prev_stop = -1;

    uint32_t frame_num = 0;

    log_status("[DEPTH] Started: TCP port " + std::to_string(cfg.tcp_port)
               + (cfg.route_mode ? " ROUTE mode" : " FLOW mode"));

    while (!stop_flag_.load()) {
        auto t_frame_start = std::chrono::steady_clock::now();

        auto now = std::chrono::system_clock::now();
        uint64_t ts_us = std::chrono::duration_cast<std::chrono::microseconds>(
            now.time_since_epoch()).count();

        // 1. Tick passengers
        mgr.tick(DT);

        // 2. Sync BusMotion with route phase
        if (mgr.is_route_mode()) {
            RoutePhase rp = mgr.route_phase();
            int cur_stop = mgr.current_stop();

            if (rp != prev_route_phase || cur_stop != prev_stop) {
                if (rp == RoutePhase::AT_STOP) {
                    bus.force_phase(BusPhase::DOOR_OPEN);
                } else {
                    bus.force_phase(BusPhase::CRUISING);
                }
                prev_route_phase = rp;
                prev_stop = cur_stop;
            }
        }

        // 3. IMU
        for (int i = 0; i < IMU_PER_FRAME; i++) {
            bus.tick(IMU_DT);

            auto imu_s = bus.sample();
            uint64_t imu_ts = ts_us + (uint64_t)(i * IMU_DT * 1e6);

            auto* ihdr = reinterpret_cast<DmsgHeader*>(imu_msg_buf);
            ihdr->magic = DEPTH_PROTO_MAGIC;
            ihdr->msg_type = DMSG_IMU;
            ihdr->payload_bytes = DMSG_IMU_PAYLOAD_SIZE;

            auto* ipay = reinterpret_cast<DmsgImuPayload*>(imu_msg_buf + DMSG_HEADER_SIZE);
            ipay->timestamp_us = imu_ts;
            ipay->accel_x = imu_s.accel_x;
            ipay->accel_y = imu_s.accel_y;
            ipay->accel_z = imu_s.accel_z;
            ipay->gyro_x  = imu_s.gyro_x;
            ipay->gyro_y  = imu_s.gyro_y;
            ipay->gyro_z  = imu_s.gyro_z;
            ipay->temperature_c = imu_s.temperature_c;

            tcp.broadcast(imu_msg_buf, sizeof(imu_msg_buf));
        }

        // 4. Render
        renderer.render(zbuf.data(), mat_mask.data(), scene, mgr.passengers());

        // 5. Noise
        noise.apply(zbuf.data(), mat_mask.data(), WIDTH, HEIGHT, frame_num);

        // 6. Ground truth
        GroundTruthFrame gt{};
        mgr.fill_ground_truth(gt, frame_num, ts_us);

        // 7. TCP broadcast depth
        {
            auto* dhdr = reinterpret_cast<DmsgHeader*>(depth_msg_buf.data());
            dhdr->magic = DEPTH_PROTO_MAGIC;
            dhdr->msg_type = DMSG_DEPTH;
            dhdr->payload_bytes = DMSG_DEPTH_PAYLOAD_SIZE + DEPTH_FRAME_BYTES + sizeof(GroundTruthFrame);

            auto* dpay = reinterpret_cast<DmsgDepthPayload*>(depth_msg_buf.data() + DMSG_HEADER_SIZE);
            dpay->frame_number = frame_num;
            dpay->timestamp_us = ts_us;
            dpay->depth_bytes  = DEPTH_FRAME_BYTES;
            dpay->gt_bytes     = sizeof(GroundTruthFrame);

            uint8_t* data_start = depth_msg_buf.data() + DMSG_HEADER_SIZE + DMSG_DEPTH_PAYLOAD_SIZE;
            std::memcpy(data_start, zbuf.data(), DEPTH_FRAME_BYTES);
            std::memcpy(data_start + DEPTH_FRAME_BYTES, &gt, sizeof(GroundTruthFrame));

            tcp.broadcast(depth_msg_buf.data(), depth_msg_size);
        }

        // 8. SHM
        if (use_shm) {
            shm_depth.write_frame(zbuf.data(), frame_num, ts_us);
            shm_gt.write_frame(gt);
        }

        // Update atomic stats
        total_in_.store(mgr.total_in(), std::memory_order_relaxed);
        total_out_.store(mgr.total_out(), std::memory_order_relaxed);
        salon_.store(mgr.salon_count(), std::memory_order_relaxed);
        cur_stop_.store(mgr.current_stop(), std::memory_order_relaxed);
        total_stops_.store(mgr.total_stops(), std::memory_order_relaxed);

        frame_num++;

        // Frame timing
        auto t_frame_end = std::chrono::steady_clock::now();
        double frame_ms = std::chrono::duration<double, std::milli>(t_frame_end - t_frame_start).count();
        double target_ms = 1000.0 / FPS;
        if (frame_ms < target_ms) {
            std::this_thread::sleep_for(
                std::chrono::microseconds((int)((target_ms - frame_ms) * 1000)));
        }
    }

    // Cleanup
    tcp.stop();
    if (use_shm) {
        shm_depth.destroy();
        shm_gt.destroy();
    }

    log_status("[DEPTH] Stopped (frames: " + std::to_string(frame_num)
               + ", IN: " + std::to_string(mgr.total_in())
               + ", OUT: " + std::to_string(mgr.total_out()) + ")");

    running_.store(false);
}
