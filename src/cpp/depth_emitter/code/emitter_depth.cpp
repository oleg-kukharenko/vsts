// emitter_depth.cpp — Synthetic D457 depth camera emitter
// Protocol v2: CONFIG (once) + DEPTH (15fps) + IMU (200Hz) over TCP port 8574
// Route mode: 10 stops, realistic bus route with salon passenger tracking
// Usage: emitter_depth [--scenario NAME] [--no-viewer] [--port N] [--no-shm]

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "depth_emitter_defaults.hpp"
#include "depth_renderer.hpp"
#include "noise_model.hpp"
#include "sdl_viewer.hpp"
#include "tcp_server.hpp"
#include "depth_protocol.hpp"
#include "bus_motion.hpp"

static std::atomic<bool> g_stop{false};

static void on_signal(int) { g_stop.store(true); }

int main(int argc, char* argv[]) {
    std::signal(SIGINT,  on_signal);
    std::signal(SIGTERM, on_signal);

    // --- Parse CLI args ---
    std::string scenario_name = "rush_hour";
    int drm_scenario = 0;  // 0=off, 1=city, 2=incident, 3=rush
    bool show_viewer = true;
    bool use_shm = true;
    float viewer_scale = 1.5f;
    uint16_t tcp_port = DEPTH_PROTO_PORT;

    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) {
            scenario_name = argv[++i];
        } else if (std::strcmp(argv[i], "--drm-scenario") == 0 && i + 1 < argc) {
            drm_scenario = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--no-viewer") == 0) {
            show_viewer = false;
        } else if (std::strcmp(argv[i], "--no-shm") == 0) {
            use_shm = false;
        } else if (std::strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            tcp_port = (uint16_t)std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            viewer_scale = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("Usage: emitter_depth [--scenario NAME] [--drm-scenario N] [--no-viewer] [--no-shm] [--port N] [--scale N]\n");
            std::printf("Scenarios: rush_hour (route mode), morning_peak, evening_normal, light_traffic, group_boarding\n");
            std::printf("DRM scenarios: 1=City Route, 2=Incident, 3=Rush Hour, 4=Road Accident (synchronized with the DRM page)\n");
            return 0;
        }
    }

    bool route_mode = (drm_scenario > 0) || (scenario_name == "rush_hour");

    const int WIDTH  = DEPTH_WIDTH;
    const int HEIGHT = DEPTH_HEIGHT;
    const int FPS    = 15;
    const float DT   = 1.0f / FPS;
    const float IMU_RATE = 200.0f;
    const float IMU_DT   = 1.0f / IMU_RATE;
    const int   IMU_PER_FRAME = (int)(IMU_RATE / FPS);

    const char* drm_names[] = {"", "City Route", "Incident", "Rush Hour", "Road Accident"};

    std::printf("============================================================\n");
    std::printf(" D457 Depth Emitter (synthetic) — Protocol v2\n");
    std::printf("   Resolution : %dx%d @ %d fps\n", WIDTH, HEIGHT, FPS);
    std::printf("   IMU        : %.0f Hz (%d samples/frame)\n", IMU_RATE, IMU_PER_FRAME);
    if (drm_scenario > 0) {
        std::printf("   Mode       : DRM ROUTE (scenario %d: %s, 20 min)\n",
                    drm_scenario, drm_names[drm_scenario]);
    } else {
        std::printf("   Mode       : %s\n", route_mode ? "ROUTE (10 stops)" : "FLOW (continuous)");
        std::printf("   Scenario   : %s\n", scenario_name.c_str());
    }
    std::printf("   TCP port   : %u\n", tcp_port);
    std::printf("   Viewer     : %s\n", show_viewer ? "ON" : "OFF");
    std::printf("   SHM        : %s\n", use_shm ? "ON" : "OFF");
    std::printf(" Press Ctrl+C to stop\n");
    std::printf("============================================================\n");

    // --- Camera (orthographic: floor fills the frame, no perspective distortion) ---
    PinholeCamera cam = PinholeCamera::from_fov(WIDTH, HEIGHT, 87.0f, 58.0f);
    // Orthographic: map floor area to frame.
    // World extent: platform_width × (exterior_y_min..interior_y_max)
    SceneConfig scene_cfg = depth_default_scene();
    float world_w = scene_cfg.platform_width_mm;
    float world_h = scene_cfg.interior_y_max - scene_cfg.exterior_y_min;
    cam.set_ortho(world_w, world_h);
    // Shift cy so that Y=0 (counting line) maps to a reasonable pixel row
    // Default cy = H/2. Y=0 should map near the vertical center.
    // With exterior_y_min=-1200, interior_y_max=1200, center is at Y=0.
    // Ortho project: v = ortho_sy * y + cy. For y=exterior_y_min: v=0, y=interior_y_max: v=H
    // → cy = -ortho_sy * exterior_y_min
    cam.cy = -cam.ortho_sy * scene_cfg.exterior_y_min;

    scene_cfg.cam_fx = cam.fx; scene_cfg.cam_fy = cam.fy;
    scene_cfg.cam_cx = cam.cx; scene_cfg.cam_cy = cam.cy;
    scene_cfg.cam_w = cam.width; scene_cfg.cam_h = cam.height;
    scene_cfg.ortho_sx = cam.ortho_sx; scene_cfg.ortho_sy = cam.ortho_sy;
    Scene scene;
    scene.init(scene_cfg);

    // --- Renderer ---
    DepthRenderer renderer;
    renderer.init(WIDTH, HEIGHT, cam, scene_cfg.camera_height_mm);

    // --- Noise (D457 realistic) ---
    NoiseConfig noise_cfg;
    noise_cfg.focal_px = cam.fx;
    noise_cfg.baseline_mm = 50.0f;
    NoiseModel noise;
    noise.init(noise_cfg);

    // --- Bus motion / IMU ---
    BusMotion bus;
    bus.init(IMU_RATE);

    // --- Passengers ---
    PassengerRanges adult_r, child_r;
    depth_default_passenger_ranges(adult_r, child_r);

    PassengerManager mgr;
    mgr.init(scene_cfg, adult_r, child_r, 0.0f, 600.0f, 0.0f);

    RouteConfig active_route;
    if (drm_scenario >= 1 && drm_scenario <= 4) {
        const RouteConfig drm_routes[] = {
            depth_drm_route_city(),
            depth_drm_route_incident(),
            depth_drm_route_rush(),
            depth_drm_route_accident()
        };
        active_route = drm_routes[drm_scenario - 1];
        mgr.set_route(active_route);
        std::printf("[DRM] Route: %zu stops, synchronized with DRM scenario %d (%s)\n",
                    active_route.stops.size(), drm_scenario, drm_names[drm_scenario]);
    } else if (route_mode) {
        active_route = depth_default_route();
        mgr.set_route(active_route);
    } else {
        mgr.set_scenario(depth_default_scenario(scenario_name));
    }

    // --- TCP server ---
    TcpServer tcp;
    if (!tcp.start(tcp_port)) {
        std::fprintf(stderr, "Failed to start TCP server on port %u\n", tcp_port);
        return 1;
    }

    auto config_msg = depth_build_config_msg(cam, scene_cfg.camera_height_mm);
    tcp.set_welcome(config_msg.data(), config_msg.size());

    // TCP buffers
    const size_t depth_msg_size = DMSG_HEADER_SIZE + DMSG_DEPTH_PAYLOAD_SIZE
                                  + DEPTH_FRAME_BYTES + sizeof(GroundTruthFrame);
    auto* depth_msg_buf = new uint8_t[depth_msg_size];

    uint8_t imu_msg_buf[DMSG_HEADER_SIZE + DMSG_IMU_PAYLOAD_SIZE];

    // --- SHM output (optional) ---
    ShmOutput shm_depth;
    GroundTruthOutput shm_gt;
    if (use_shm) {
        if (!shm_depth.create("/depth_emitter_frame")) {
            std::fprintf(stderr, "[WARN] Failed to create depth SHM, continuing without\n");
            use_shm = false;
        } else if (!shm_gt.create("/depth_emitter_gt")) {
            std::fprintf(stderr, "[WARN] Failed to create GT SHM, continuing without\n");
            shm_depth.destroy();
            use_shm = false;
        }
    }

    // --- SDL2 viewer (optional) ---
    SdlViewer viewer;
    if (show_viewer) {
        if (!viewer.init(WIDTH, HEIGHT, viewer_scale)) {
            std::fprintf(stderr, "[WARN] SDL2 viewer failed, continuing without\n");
            show_viewer = false;
        }
    }

    // --- Buffers ---
    auto* zbuf = new uint16_t[WIDTH * HEIGHT];
    auto* mat_mask = new uint8_t[WIDTH * HEIGHT];

    // --- Route/bus sync state ---
    RoutePhase prev_route_phase = RoutePhase::TRAVELING;
    int prev_stop = -1;

    // --- Main simulation loop ---
    uint32_t frame_num = 0;
    auto t_start = std::chrono::steady_clock::now();
    auto t_last_fps = t_start;
    int fps_counter = 0;
    float current_fps = 0;

    while (!g_stop.load()) {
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
                    if (cur_stop != prev_stop) {
                        std::printf("[ROUTE] === Stop %d/%d === (out:%d in:%d) Salon:%d\n",
                                    cur_stop, mgr.total_stops(),
                                    cur_stop > 0 ? active_route.stops[cur_stop-1].pax_out : 0,
                                    cur_stop > 0 ? active_route.stops[cur_stop-1].pax_in : 0,
                                    mgr.salon_count());
                    }
                } else {
                    bus.force_phase(BusPhase::CRUISING);
                    if (prev_route_phase == RoutePhase::AT_STOP) {
                        std::printf("[ROUTE] --- Departing, travel %.0fs --- Salon:%d\n",
                                    active_route.travel_sec, mgr.salon_count());
                    }
                }
                prev_route_phase = rp;
                prev_stop = cur_stop;
            }
        }

        // 3. Tick bus motion and emit IMU samples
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

        // 4. Render depth frame + material mask
        renderer.render(zbuf, mat_mask, scene, mgr.passengers());

        // 5. Apply noise
        noise.apply(zbuf, mat_mask, WIDTH, HEIGHT, frame_num);

        // 6. Ground truth
        GroundTruthFrame gt{};
        mgr.fill_ground_truth(gt, frame_num, ts_us);

        // 7. TCP broadcast depth frame
        {
            auto* dhdr = reinterpret_cast<DmsgHeader*>(depth_msg_buf);
            dhdr->magic = DEPTH_PROTO_MAGIC;
            dhdr->msg_type = DMSG_DEPTH;
            dhdr->payload_bytes = DMSG_DEPTH_PAYLOAD_SIZE + DEPTH_FRAME_BYTES + sizeof(GroundTruthFrame);

            auto* dpay = reinterpret_cast<DmsgDepthPayload*>(depth_msg_buf + DMSG_HEADER_SIZE);
            dpay->frame_number = frame_num;
            dpay->timestamp_us = ts_us;
            dpay->depth_bytes  = DEPTH_FRAME_BYTES;
            dpay->gt_bytes     = sizeof(GroundTruthFrame);

            uint8_t* data_start = depth_msg_buf + DMSG_HEADER_SIZE + DMSG_DEPTH_PAYLOAD_SIZE;
            std::memcpy(data_start, zbuf, DEPTH_FRAME_BYTES);
            std::memcpy(data_start + DEPTH_FRAME_BYTES, &gt, sizeof(GroundTruthFrame));

            tcp.broadcast(depth_msg_buf, depth_msg_size);
        }

        // 8. SHM (optional)
        if (use_shm) {
            shm_depth.write_frame(zbuf, frame_num, ts_us);
            shm_gt.write_frame(gt);
        }

        // 9. SDL2 viewer
        if (show_viewer) {
            viewer.update(zbuf, WIDTH, HEIGHT,
                          mgr.total_in(), mgr.total_out(), frame_num,
                          (int)mgr.passengers().size(), current_fps,
                          mgr.salon_count(), mgr.current_stop(), mgr.total_stops(),
                          (uint8_t)mgr.route_phase());
            if (!viewer.poll_events()) {
                g_stop.store(true);
            }
        }

        frame_num++;
        fps_counter++;

        // FPS + status log
        auto t_now = std::chrono::steady_clock::now();
        double fps_elapsed = std::chrono::duration<double>(t_now - t_last_fps).count();
        if (fps_elapsed >= 2.0) {
            current_fps = fps_counter / (float)fps_elapsed;
            fps_counter = 0;
            t_last_fps = t_now;

            const char* phase_str = "?";
            switch (bus.phase()) {
                case BusPhase::DOOR_OPEN:    phase_str = "STOP"; break;
                case BusPhase::DOOR_CLOSING: phase_str = "CLOSING"; break;
                case BusPhase::DEPARTING:    phase_str = "DEPART"; break;
                case BusPhase::CRUISING:     phase_str = "TRAVEL"; break;
                case BusPhase::ARRIVING:     phase_str = "ARRIVE"; break;
                case BusPhase::DOOR_OPENING: phase_str = "OPENING"; break;
            }

            if (mgr.is_route_mode()) {
                std::printf("[EMIT] F:%u IN:%u OUT:%u Salon:%d Pax:%zu Stop:%d/%d %s FPS:%.1f TCP:%d\n",
                            frame_num, mgr.total_in(), mgr.total_out(),
                            mgr.salon_count(), mgr.passengers().size(),
                            mgr.current_stop(), mgr.total_stops(),
                            phase_str, current_fps, tcp.client_count());
            } else {
                std::printf("[EMIT] F:%u IN:%u OUT:%u Pax:%zu FPS:%.1f TCP:%d %s\n",
                            frame_num, mgr.total_in(), mgr.total_out(),
                            mgr.passengers().size(), current_fps, tcp.client_count(), phase_str);
            }
        }

        // Frame timing
        auto t_frame_end = std::chrono::steady_clock::now();
        double frame_ms = std::chrono::duration<double, std::milli>(t_frame_end - t_frame_start).count();
        double target_ms = 1000.0 / FPS;
        if (frame_ms < target_ms) {
            std::this_thread::sleep_for(
                std::chrono::microseconds((int)((target_ms - frame_ms) * 1000)));
        }
    }

    std::printf("\n[MAIN] Stopping...\n");
    std::printf("[MAIN] Total frames: %u, IN: %u, OUT: %u, Salon: %d\n",
                frame_num, mgr.total_in(), mgr.total_out(), mgr.salon_count());

    delete[] zbuf;
    delete[] mat_mask;
    delete[] depth_msg_buf;
    tcp.stop();
    viewer.destroy();
    if (use_shm) {
        shm_depth.destroy();
        shm_gt.destroy();
    }

    std::printf("emitter_depth stopped\n");
    return 0;
}
