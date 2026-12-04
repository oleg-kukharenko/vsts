// passenger_counter.cpp — standalone passenger counting module
// Connects to depth emitter via TCP, performs clustering, tracking, counting.
// Usage: passenger_counter [--host ADDR] [--port N] [--scale N] [--headless] [--no-mqtt]

#include "depth_client.hpp"
#include "foreground.hpp"
#include "blob_detector.hpp"
#include "centroid_tracker.hpp"
#include "line_counter.hpp"
#include "gt_validator.hpp"
#include "count_viewer.hpp"
#include "shm_output.hpp"

#ifdef HAVE_MQTT
#include "count_mqtt.hpp"
#endif

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <poll.h>
#include <string>
#include <thread>
#include <unistd.h>

// DRM client (C header-only, needs implementation)
#define DRM_CLIENT_IMPLEMENTATION
extern "C" {
#include "drm_client.h"
}

static std::atomic<bool> g_stop{false};
static void on_signal(int) { g_stop.store(true, std::memory_order_release); }

// SIGUSR1: DRM manager notifies priority changes
static std::atomic<bool> g_drm_priority_changed{false};
static void on_sigusr1(int) { g_drm_priority_changed.store(true, std::memory_order_release); }

// --- Self-monitoring: /proc/self ---

static float read_self_cpu_pct() {
    static uint64_t prev_ticks = 0;
    static std::chrono::steady_clock::time_point prev_time = std::chrono::steady_clock::now();
    static long clk_tck = sysconf(_SC_CLK_TCK);

    FILE* f = std::fopen("/proc/self/stat", "r");
    if (!f) return 0;

    char buf[1024];
    if (!std::fgets(buf, sizeof(buf), f)) { std::fclose(f); return 0; }
    std::fclose(f);

    // Find closing ')' of comm field (may contain spaces)
    char* p = std::strrchr(buf, ')');
    if (!p) return 0;
    p += 2; // skip ") "

    // Skip 11 fields after comm: state ppid pgrp session tty_nr tpgid flags
    //   minflt cminflt majflt cmajflt → then utime stime
    int field = 0;
    while (*p && field < 11) {
        while (*p == ' ') p++;
        while (*p && *p != ' ') p++;
        field++;
    }
    long utime = 0, stime = 0;
    if (std::sscanf(p, " %ld %ld", &utime, &stime) != 2) {
        return 0.0;  // parse failed
    }

    uint64_t ticks = (uint64_t)utime + (uint64_t)stime;
    auto now = std::chrono::steady_clock::now();
    double elapsed = std::chrono::duration<double>(now - prev_time).count();

    float pct = 0;
    if (elapsed > 0.1 && prev_ticks > 0) {
        double delta = (double)(ticks - prev_ticks);
        pct = (float)(delta / (elapsed * clk_tck) * 100.0);
    }

    prev_ticks = ticks;
    prev_time = now;
    return pct;
}

static uint64_t read_self_rss_bytes() {
    FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return 0;

    char line[256];
    unsigned long rss_kb = 0;
    while (std::fgets(line, sizeof(line), f)) {
        if (std::strncmp(line, "VmRSS:", 6) == 0) {
            std::sscanf(line + 6, " %lu", &rss_kb);
            break;
        }
    }
    std::fclose(f);
    return (uint64_t)rss_kb * 1024;
}

int main(int argc, char* argv[]) {
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::signal(SIGUSR1, on_sigusr1);

    // CLI arguments
    std::string host = "127.0.0.1";
    uint16_t port = DEPTH_PROTO_PORT;
    float scale = 1.5f;
    bool headless = false;
    bool use_mqtt = true;
    bool use_drm = true;
    std::string drm_socket = "/tmp/drm.sock";

    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--host") && i + 1 < argc) host = argv[++i];
        else if (!std::strcmp(argv[i], "--port") && i + 1 < argc) port = (uint16_t)std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--scale") && i + 1 < argc) scale = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--headless")) headless = true;
        else if (!std::strcmp(argv[i], "--no-mqtt")) use_mqtt = false;
        else if (!std::strcmp(argv[i], "--no-drm")) use_drm = false;
        else if (!std::strcmp(argv[i], "--drm-socket") && i + 1 < argc) drm_socket = argv[++i];
        else if (!std::strcmp(argv[i], "--help")) {
            std::printf("Usage: passenger_counter [OPTIONS]\n");
            std::printf("  --host ADDR     Depth emitter host (default: 127.0.0.1)\n");
            std::printf("  --port N        Depth emitter port (default: %u)\n", DEPTH_PROTO_PORT);
            std::printf("  --scale N       SDL window scale (default: 1.5)\n");
            std::printf("  --headless      No SDL viewer\n");
            std::printf("  --no-mqtt       Disable MQTT publishing\n");
            std::printf("  --no-drm        Disable DRM registration\n");
            std::printf("  --drm-socket P  DRM socket path (default: /tmp/drm.sock)\n");
            std::printf("  Keys: SPACE=pause, Q/ESC=quit\n");
            return 0;
        }
    }

    // Env override for DRM socket
    const char* env_drm = std::getenv("DRM_SOCKET");
    if (env_drm) drm_socket = env_drm;

    const int W = DEPTH_WIDTH, H = DEPTH_HEIGHT;

    std::printf("============================================================\n");
    std::printf(" Passenger Counter (depth stream consumer)\n");
    std::printf("   Resolution : %dx%d\n", W, H);
    std::printf("   Server     : %s:%u\n", host.c_str(), port);
    std::printf("   Mode       : %s\n", headless ? "headless" : "SDL viewer");
#ifdef HAVE_MQTT
    std::printf("   MQTT       : %s\n", use_mqtt ? "enabled" : "disabled");
#else
    std::printf("   MQTT       : not compiled\n");
    use_mqtt = false;
#endif
    std::printf("   DRM        : %s\n", use_drm ? drm_socket.c_str() : "disabled");
    std::printf("   Keys       : SPACE=pause, Q/ESC=quit\n");
    std::printf("============================================================\n");

    // DRM registration
    bool drm_registered = false;
    if (use_drm) {
        int rc = drm_client_register(drm_socket.c_str(), getpid(),
                                      "counting", PROC_PRIO_LOW, 0);
        if (rc == 0) {
            drm_registered = true;
            std::printf("[DRM] Registered as 'counting' (LOW initial priority)\n");
        } else {
            std::printf("[DRM] Registration failed (DRM manager not running?)\n");
        }
    }

    // MQTT publisher
#ifdef HAVE_MQTT
    CountMqttPublisher mqtt;
    bool mqtt_ok = false;
    if (use_mqtt) {
        MqttConfig mqtt_cfg;
        mqtt_ok = mqtt.init(mqtt_cfg);
        if (!mqtt_ok) {
            std::printf("[MQTT] Init failed, continuing without MQTT\n");
        }
    }
#endif

    // Connect to depth emitter
    DepthClient client;
    std::printf("[COUNT] Connecting to %s:%u ...\n", host.c_str(), port);
    while (!g_stop.load()) {
        if (client.connect(host.c_str(), port)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    if (g_stop.load()) goto cleanup;
    std::printf("[COUNT] Connected!\n");

    {
    // Wait for CONFIG to get camera intrinsics
    DepthFrame frame{};
    std::printf("[COUNT] Waiting for CONFIG...\n");
    while (!g_stop.load() && !client.config_received()) {
        if (!client.next_frame(frame, g_stop)) {
            std::printf("[COUNT] Connection lost, reconnecting...\n");
            client.disconnect();
            while (!g_stop.load()) {
                if (client.connect(host.c_str(), port)) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
    }
    if (g_stop.load()) goto cleanup;

    float fx = frame.fx, fy = frame.fy, cx = frame.cx, cy = frame.cy;
    float cam_height = frame.mount_height_mm;
    float ortho_sx = frame.ortho_sx, ortho_sy = frame.ortho_sy;

    // Initialize pipeline components
    ForegroundConfig fg_cfg;
    // Only detect head + shoulder layer (depth < cam_height - 1000mm).
    // Exclude body circles (~1800mm) which cause unrealistic blob merging.
    // Real D457 overhead: heads are compact and never overlap.
    fg_cfg.max_depth_mm = (uint16_t)(cam_height - 1000.0f);
    fg_cfg.min_depth_mm = 200;
    fg_cfg.erode_radius = 1;
    fg_cfg.dilate_radius = 2;
    ForegroundDetector fg;
    fg.init(fg_cfg);

    BlobConfig blob_cfg;
    blob_cfg.min_pixels = 40;      // smaller with head-only detection
    blob_cfg.max_pixels = 25000;   // head+shoulder at depth 600mm ≈ 18000px
    BlobDetector blobs;
    blobs.init(blob_cfg);

    TrackerConfig trk_cfg;
    trk_cfg.max_match_dist_mm = 300.0f;   // tighter matching — reduce ID swaps
    trk_cfg.max_miss_frames = 15;          // ~1s at 15fps — reasonable track lifetime
    trk_cfg.velocity_ema = 0.3f;
    trk_cfg.position_ema = 0.5f;          // balanced smoothing (0.5 = 50% old + 50% new)
    trk_cfg.fps = 15.0f;
    CentroidTracker tracker;
    tracker.init(trk_cfg, fx, fy, cx, cy, ortho_sx, ortho_sy);

    LineCounter counter;
    counter.init(0.0f);

    GtValidator validator;

    // SDL viewer
    CountViewer viewer;
    if (!headless) {
        if (!viewer.init(W, H, scale)) {
            std::fprintf(stderr, "[COUNT] SDL init failed, falling back to headless\n");
            headless = true;
        }
    }

    // Buffers
    std::vector<uint8_t> fg_mask(W * H);
    std::vector<Blob> blob_list;
    std::vector<int> label_map;

    bool paused = false;
    bool salon_initialized = false;
    int prev_err_total = 0;                    // previous |in_error| + |out_error|
    std::vector<uint32_t> error_seq_ids;       // seq_num of erroneous crossings
    std::vector<CrossingEvent> last_events;    // crossing events from current frame
    std::vector<CrossingEvent> recent_events;  // rolling window of recent crossings for error attribution
    auto t_last_fps = std::chrono::steady_clock::now();
    int fps_counter = 0;
    float display_fps = 0;
    uint32_t drm_heartbeat_counter = 0;
    uint32_t drm_poll_counter = 0;

    // DRM display state (real data from DRM manager + /proc/self)
    DrmDisplayState drm_disp{};
    drm_disp.priority = PROC_PRIO_LOW;
    drm_disp.drm_connected = drm_registered;
    float self_cpu_pct = 0;
    uint64_t self_rss_bytes = 0;

    // Seed initial CPU measurement (first delta needs baseline)
    if (drm_registered) read_self_cpu_pct();

    // Bus context from GT (for DRM overlay display)
    int gt_current_stop = 0, gt_total_stops = 0;
    uint8_t gt_route_phase = 0;

    float line_y_px = cy;

    // Idle mode: skip heavy pipeline when doors are closed (bus moving)
    bool counting_active = true;  // assume active until we get bus context

    std::printf("[COUNT] Pipeline ready. Camera: fx=%.1f fy=%.1f cx=%.1f cy=%.1f height=%.0f\n",
                fx, fy, cx, cy, cam_height);
    if (ortho_sx > 0)
        std::printf("[COUNT] Orthographic mode: sx=%.3f sy=%.3f px/mm\n", ortho_sx, ortho_sy);
    std::printf("[COUNT] Foreground threshold: %u-%u mm\n", fg_cfg.min_depth_mm, fg_cfg.max_depth_mm);

    // Main loop
    while (!g_stop.load()) {
        // Poll SDL events
        if (!headless) {
            if (!viewer.poll_events(paused)) {
                g_stop.store(true);
                break;
            }
        }

        // Read next depth frame
        if (!client.next_frame(frame, g_stop)) {
            if (g_stop.load()) break;
            std::printf("[COUNT] Connection lost, reconnecting...\n");
            client.disconnect();
            while (!g_stop.load()) {
                if (client.connect(host.c_str(), port)) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
            if (g_stop.load()) break;
            std::printf("[COUNT] Reconnected!\n");
            continue;
        }

        if (paused) continue;

        // Determine doors state: GT (every frame) > DRM (every 5s)
        // GT is always present in simulation; DRM for real deployments.
        if (frame.has_gt) {
            gt_route_phase = frame.gt.route_phase;
            gt_current_stop = frame.gt.current_stop;
            gt_total_stops  = frame.gt.total_stops;
        }
        bool doors_open = frame.has_gt ? (gt_route_phase == 1)
                                       : drm_disp.doors_open;

        // Idle mode: skip heavy pipeline when doors are closed
        if (doors_open && !counting_active) {
            counting_active = true;
            std::printf("[COUNT] Doors opened — counting ACTIVE\n");
        } else if (!doors_open && counting_active) {
            counting_active = false;
            tracker.clear();  // stale tracks + graveyard useless after travel
            std::printf("[COUNT] Doors closed — counting IDLE (tracks cleared)\n");
        }

        if (counting_active) {
            // 1. Foreground detection
            fg.detect(frame.depth, fg_mask.data(), W, H);

            // 2. Blob detection
            blobs.detect(fg_mask.data(), frame.depth, W, H, blob_list, label_map);

            // 3. Centroid tracking
            tracker.update(blob_list);

            // 4. Line crossing detection
            auto events = counter.update(tracker.tracks());

            // 4b. Posthumous counting: DISABLED for baseline test
            // auto dead_events = counter.check_dead(tracker.dead_tracks());
            // events.insert(events.end(), dead_events.begin(), dead_events.end());

            // 5. Print crossing events + remember for error attribution
            last_events = events;
            for (const auto& ev : events)
                recent_events.push_back(ev);  // accumulate for error attribution
            for (const auto& ev : events) {
                const char* dir = (ev.direction == 1) ? "IN" : "OUT";
                auto stats = counter.stats();
                std::printf("[COUNT] %s seq#%u blob#%u (total: IN=%u OUT=%u salon=%d)\n",
                            dir, ev.seq_num, ev.display_id,
                            stats.total_in, stats.total_out,
                            stats.salon_count());
            }
        } else {
            blob_list.clear();  // no blobs in idle (for viewer/MQTT)
        }

        // 6. GT validation + initial salon count
        if (frame.has_gt) {
            // On first GT frame, initialize salon count from ground truth
            if (!salon_initialized) {
                int32_t gt_salon = frame.gt.salon_count;
                counter.set_initial_salon(gt_salon);
                salon_initialized = true;
                std::printf("[COUNT] Initial salon count from GT: %d\n", gt_salon);
            }
            if (counting_active) {
                // Full validation: spatial matching + cumulative counts
                validator.update(frame.gt, blob_list, counter.stats(), fx, fy, cx, cy, ortho_sx, ortho_sy);
            } else {
                // Idle: only update cumulative counts for accuracy metric
                validator.update_counts(frame.gt, counter.stats());
            }

            // 6b. Error tracking: sync error_ids with current error count
            // Error count can go up AND down as GT catches up with detections
            auto met = validator.metrics();
            int cur_err = std::abs(met.in_error()) + std::abs(met.out_error());
            if (cur_err > (int)error_seq_ids.size() && !recent_events.empty()) {
                // Error grew — blame most recent unblamed crossings (use display_id for bench)
                int need = cur_err - (int)error_seq_ids.size();
                for (int ei = (int)recent_events.size() - 1; ei >= 0 && need > 0; ei--) {
                    uint32_t did = recent_events[ei].display_id;
                    if (did == 0) continue; // skip noise tracks without display_id
                    bool already = false;
                    for (auto s : error_seq_ids) if (s == did) { already = true; break; }
                    if (already) continue;
                    error_seq_ids.push_back(did);
                    need--;
                }
            } else if (cur_err < (int)error_seq_ids.size()) {
                // Error shrank (GT caught up) — remove newest blame entries
                error_seq_ids.resize(cur_err);
            }
            // Keep recent_events bounded
            if (recent_events.size() > 32)
                recent_events.erase(recent_events.begin(), recent_events.end() - 32);
        }

        // 7. FPS
        fps_counter++;
        auto t_now = std::chrono::steady_clock::now();
        double elapsed = std::chrono::duration<double>(t_now - t_last_fps).count();
        if (elapsed >= 1.0) {
            display_fps = fps_counter / (float)elapsed;
            fps_counter = 0;
            t_last_fps = t_now;
        }

        // 8. MQTT publish
#ifdef HAVE_MQTT
        if (mqtt_ok) {
            auto stats = counter.stats();
            auto met = validator.metrics();
            CountingState cs;
            cs.frame_number  = frame.frame_number;
            cs.timestamp_us  = frame.timestamp_us;
            cs.total_in      = stats.total_in;
            cs.total_out     = stats.total_out;
            cs.salon_count   = stats.salon_count();
            cs.gt_total_in   = met.gt_total_in;
            cs.gt_total_out  = met.gt_total_out;
            cs.gt_salon_count = (int32_t)met.gt_total_in - (int32_t)met.gt_total_out;
            cs.detection_rate = met.detection_rate();
            cs.accuracy      = met.counting_accuracy();
            cs.blob_count    = (int)blob_list.size();
            cs.track_count   = (int)tracker.tracks().size();
            cs.in_error      = met.in_error();
            cs.out_error     = met.out_error();
            cs.fps           = display_fps;
            cs.error_ids     = error_seq_ids;
            // Pack active tracks for web visualization
            for (const auto& t : tracker.tracks()) {
                if (t.miss_count > 8) continue;  // skip lost tracks (~0.5s at 15fps)
                if (t.display_id == 0) continue; // skip noise tracks (not yet confirmed real)
                cs.tracks.push_back({t.display_id, t.x_mm, t.y_mm, t.counted, t.direction, t.pixel_count});
            }
            cs.line_y_mm = 0.0f;  // counting line at y=0 in world coords
            mqtt.update_state(cs);
            mqtt.tick();
        }
#endif

        // 9. DRM heartbeat (every ~30 frames = 2s) with real metrics
        if (drm_registered && ++drm_heartbeat_counter >= 30) {
            drm_heartbeat_counter = 0;
            self_cpu_pct = read_self_cpu_pct();
            self_rss_bytes = read_self_rss_bytes();
            drm_client_heartbeat(drm_socket.c_str(), getpid(),
                                 self_cpu_pct, self_rss_bytes);
            drm_disp.cpu_pct = self_cpu_pct;
            drm_disp.rss_mb = (float)self_rss_bytes / (1024.0f * 1024.0f);
        }

        // 9b. SIGUSR1 — DRM priority changed, query new state immediately
        if (g_drm_priority_changed.exchange(false) && drm_registered) {
            drm_process_info_t pinfo;
            if (drm_client_get_process_info(drm_socket.c_str(), "counting", &pinfo) == 0) {
                drm_disp.priority = pinfo.current_priority;
                drm_disp.cpu_quota_us = pinfo.cpu_quota_us;
                drm_disp.cpu_weight = pinfo.cpu_weight;
                std::printf("[DRM] Priority changed → %s (quota=%uus weight=%u)\n",
                            drm_prio_short(pinfo.current_priority),
                            pinfo.cpu_quota_us, pinfo.cpu_weight);
            }
        }

        // 9c. DRM state poll (every ~75 frames = 5s) — bus context + process info
        if (drm_registered && ++drm_poll_counter >= 75) {
            drm_poll_counter = 0;
            drm_state_info_t st;
            if (drm_client_get_state(drm_socket.c_str(), &st) == 0) {
                drm_disp.drm_connected = true;
                drm_disp.doors_open = st.context.doors_open;
                drm_disp.at_stop = st.context.at_stop;
                drm_disp.incident_active = st.context.incident_active;
                drm_disp.incident_severity = st.context.incident_severity;
                drm_disp.motion_state = st.context.motion_state;
                drm_disp.speed_kmh = st.context.speed_kmh;
            } else {
                drm_disp.drm_connected = false;
            }

            // Also refresh our process info (priority/quota may change without SIGUSR1)
            drm_process_info_t pinfo;
            if (drm_client_get_process_info(drm_socket.c_str(), "counting", &pinfo) == 0) {
                drm_disp.priority = pinfo.current_priority;
                drm_disp.cpu_quota_us = pinfo.cpu_quota_us;
                drm_disp.cpu_weight = pinfo.cpu_weight;
            }
        }

        // 10. Render
        if (!headless) {
            viewer.render(frame.depth, W, H,
                          blob_list, label_map,
                          tracker.tracks(),
                          counter.stats(),
                          validator.metrics(),
                          line_y_px,
                          frame.frame_number, display_fps,
                          drm_disp,
                          gt_current_stop, gt_total_stops, gt_route_phase);
        }

        // 11. Frame skip: if TCP buffer has queued frames, drain to latest.
        // Prevents falling behind and CPU overload.
        {
            int skipped = 0;
            struct pollfd pfd{};
            pfd.fd = client.socket_fd();
            pfd.events = POLLIN;
            while (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
                if (!client.next_frame(frame, g_stop)) break;
                skipped++;
                if (skipped > 30) break; // cap to avoid infinite loop
            }
        }
    }

    // Final report
    validator.print_report();

    if (!headless) viewer.destroy();
    client.disconnect();

    auto final_stats = counter.stats();
    std::printf("[COUNT] Stopped. IN=%u OUT=%u\n", final_stats.total_in, final_stats.total_out);
    }

cleanup:
    // DRM unregister
    if (drm_registered) {
        drm_client_unregister(drm_socket.c_str(), "counting");
        std::printf("[DRM] Unregistered\n");
    }

#ifdef HAVE_MQTT
    if (use_mqtt) mqtt.stop();
#endif

    return 0;
}
