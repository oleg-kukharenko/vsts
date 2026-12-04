// emitter_telemetry.cpp
// C++ equivalent of emitter_telemetry.py :
//   GPS FIFO  : /tmp/telemetry_gps.fifo (UBX-NAV-PVT binary) 10 Hz
//   SENS JSON : /tmp/telemetry_sensors.json 10 Hz
//   CAN       : socketcan can0/vcan0, 10 Hz, 9 J1939 PGNs (CCVS,EEC1,EEC2,EBC1,DD,ET1,VDC2,Lighting,Door)
//
// Stop: SIGINT/SIGTERM

#include <atomic>
#include <cmath>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <thread>

#include <sys/stat.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

static const char* GPS_FIFO_PATH = "/tmp/telemetry_gps.fifo";
static const char* SENSORS_JSON  = "/tmp/telemetry_sensors.json";
static const char* RSSI_JSON     = "/tmp/telemetry_rssi.json";
static const char* CAN_IFACE_REAL = "can0";
static const char* CAN_IFACE_VIRT = "vcan0";
static const char* g_can_iface   = nullptr;  // will be set at runtime

static std::atomic<bool> g_stop{false};

// Shared vehicle state (GPS thread writes, sensor thread reads)
static std::atomic<double> g_vehicle_speed_kmh{0.0};
static std::atomic<double> g_vehicle_course_deg{0.0};
static std::atomic<double> g_vehicle_accel_x{0.0};  // longitudinal, m/s²
static std::atomic<double> g_vehicle_accel_y{0.0};  // lateral, m/s²

// GPS ↔ CAN synchronization (GPS is master in all modes)
static std::atomic<double> g_bus_speed_kmh{0.0};     // GPS writes, BusSim reads
static std::atomic<int>    g_bus_stopped{0};          // 1 when GPS speed < 0.5

// GPS → CAN: heading change rate for steering/turn signals
static std::atomic<double> g_gps_heading_rate{0.0};   // deg/s, GPS writes, CAN reads

static void on_signal(int) { g_stop.store(true); }

// Helper to suppress warn_unused_result for best-effort system() calls
static inline void system_ignore_result(const char* cmd) {
    if (::system(cmd) < 0) { /* ignore */ }
}

// ---------------- UBX helpers ----------------
// UBX-NAV-PVT: 100-byte binary frame
// [0xB5 0x62] sync  [0x01 0x07] class/id  [0x5C 0x00] len=92  [92 payload]  [CK_A CK_B]
static constexpr int UBX_FRAME_SIZE = 100;

static void ubx_checksum(const uint8_t *data, int len, uint8_t &ck_a, uint8_t &ck_b) {
    ck_a = 0; ck_b = 0;
    for (int i = 0; i < len; i++) {
        ck_a += data[i];
        ck_b += ck_a;
    }
}

static void ubx_build_nav_pvt(uint8_t frame[100],
                               double lat_deg, double lon_deg,
                               double speed_kmh, double course_deg) {
    // Sync
    frame[0] = 0xB5; frame[1] = 0x62;
    // Class=NAV, ID=PVT
    frame[2] = 0x01; frame[3] = 0x07;
    // Length=92 (little-endian)
    frame[4] = 92; frame[5] = 0;

    // Payload (92 bytes at frame[6..97])
    uint8_t *p = &frame[6];
    std::memset(p, 0, 92);

    // fixType (offset 20) — 3 = 3D fix
    p[20] = 3;
    // flags (offset 21) — gnssFixOK
    p[21] = 0x01;
    // numSV (offset 23) — 12 satellites
    p[23] = 12;

    // lon (offset 24) — int32, 1e-7 degrees
    int32_t lon_e7 = (int32_t)(lon_deg * 1e7);
    std::memcpy(&p[24], &lon_e7, 4);

    // lat (offset 28) — int32, 1e-7 degrees
    int32_t lat_e7 = (int32_t)(lat_deg * 1e7);
    std::memcpy(&p[28], &lat_e7, 4);

    // height (offset 32) — int32, mm (above ellipsoid)
    int32_t height = 45000 + 34000; // ~79m (ellipsoid = MSL + geoid)
    std::memcpy(&p[32], &height, 4);

    // hMSL (offset 36) — int32, mm above mean sea level
    int32_t hmsl = 45000; // 45.0 m
    std::memcpy(&p[36], &hmsl, 4);

    // hAcc (offset 40) — uint32, mm
    uint32_t hacc = 1500; // 1.5 m
    std::memcpy(&p[40], &hacc, 4);

    // vAcc (offset 44) — uint32, mm
    uint32_t vacc = 2500; // 2.5 m
    std::memcpy(&p[44], &vacc, 4);

    // gSpeed (offset 60) — int32, mm/s (ground speed)
    double speed_ms = speed_kmh / 3.6;
    int32_t gspeed = (int32_t)(speed_ms * 1000.0);
    std::memcpy(&p[60], &gspeed, 4);

    // headMot (offset 64) — int32, 1e-5 degrees
    int32_t headmot = (int32_t)(course_deg * 1e5);
    std::memcpy(&p[64], &headmot, 4);

    // sAcc (offset 68) — uint32, mm/s
    uint32_t sacc = 500; // 0.5 m/s
    std::memcpy(&p[68], &sacc, 4);

    // pDOP (offset 76) — uint16, 0.01
    uint16_t pdop = 120; // 1.20
    std::memcpy(&p[76], &pdop, 2);

    // Fletcher-8 checksum over class+id+length+payload (bytes 2..97)
    uint8_t ck_a, ck_b;
    ubx_checksum(&frame[2], 96, ck_a, ck_b);
    frame[98] = ck_a;
    frame[99] = ck_b;
}

static void demo_bus_loop(double time_sec,
                          double& lat, double& lon, double& speed_kmh, double& course_deg) {
    // City bus route: synthetic vertical ellipse around a fixed demo point
    const double lat0 = 46.0514;
    const double lon0 = 14.5060;

    // Vertically oriented ellipse (taller N-S than wide E-W)
    const double a_m = 500.0;   // semi-major axis (N-S), meters
    const double b_m = 250.0;   // semi-minor axis (E-W), meters
    const double cos_lat = std::cos(lat0 * M_PI / 180.0);
    const double radius_lat = a_m / 111100.0;             // N-S in degrees
    const double radius_lon = b_m / (111100.0 * cos_lat); // E-W in degrees

    // Ellipse perimeter (Ramanujan second approximation)
    const double target_speed_kmh = 30.0;
    const double h = std::pow(a_m - b_m, 2) / std::pow(a_m + b_m, 2);  // = 1/9
    const double circumference_m = M_PI * (a_m + b_m) *
        (1.0 + 3.0 * h / (10.0 + std::sqrt(4.0 - 3.0 * h)));  // ~2421m
    const double period_sec = circumference_m / (target_speed_kmh / 3.6);  // ~290.6s

    double angle = 2.0 * M_PI * std::fmod(time_sec, period_sec) / period_sec;
    lat = lat0 + radius_lat * std::sin(angle);
    lon = lon0 + radius_lon * std::cos(angle);

    // Instantaneous speed: v = (2π/T) * sqrt(a²cos²θ + b²sin²θ)
    double v_ms = (2.0 * M_PI / period_sec) *
        std::sqrt(a_m * a_m * std::cos(angle) * std::cos(angle) +
                  b_m * b_m * std::sin(angle) * std::sin(angle));
    speed_kmh = v_ms * 3.6;  // m/s → km/h

    // Course: tangent to ellipse. v_north ∝ a*cos(θ), v_east ∝ -b*sin(θ)
    course_deg = std::fmod(std::atan2(-b_m * std::sin(angle), a_m * std::cos(angle))
                           * 180.0 / M_PI + 360.0, 360.0);
}

static bool ensure_fifo(const char* path) {
    struct stat st{};
    if (stat(path, &st) == 0) {
        // Recreate if not a FIFO or not writable by current user
        bool need_recreate = !S_ISFIFO(st.st_mode);
        if (!need_recreate && access(path, W_OK) != 0)
            need_recreate = true;
        if (need_recreate) {
            if (::unlink(path) != 0 && errno != ENOENT) {
                std::cerr << "[GPS] unlink " << path << ": " << strerror(errno)
                          << " — trying sudo rm\n";
                char cmd[256];
                std::snprintf(cmd, sizeof(cmd), "sudo rm -f '%s' 2>/dev/null", path);
                system_ignore_result(cmd);
            }
            if (mkfifo(path, 0666) != 0) {
                std::cerr << "[GPS] mkfifo failed: " << strerror(errno) << "\n";
                return false;
            }
        }
    } else {
        if (mkfifo(path, 0666) != 0) {
            std::cerr << "[GPS] mkfifo failed: " << strerror(errno) << "\n";
            return false;
        }
    }
    std::cout << "[GPS] ✓ FIFO ready: " << path << "\n";
    return true;
}

// ---------------------------------------------------------------------------
// DRM scenario context reader (shared by CAN and GPS threads)
// ---------------------------------------------------------------------------
struct ScenarioContext {
    std::atomic<bool> active{false};
    std::atomic<int>  motion{0};       // 0=stop, 1=moving, 2=braking
    std::atomic<int>  doors{0};
    std::atomic<int>  at_stop{0};
    std::atomic<int>  incident{0};
    std::atomic<int>  scenario_id{0};
    // speed stored as int (x10) to use atomic
    std::atomic<int>  speed_x10{0};    // speed * 10
    // Collision spike: accel_override_g > 0 means generate a real IMU spike
    std::atomic<int>  accel_override_x100{0};  // accel_g * 100
    std::atomic<int>  accel_spike_remaining{0}; // samples remaining for spike
    std::atomic<int>  accel_spike_g_x100{0};    // stored g value for spike duration
    std::atomic<int>  accident_triggered{0};   // 1 = event recorder triggered

    double speed() const { return speed_x10.load() / 10.0; }
    double accel_override_g() const { return accel_override_x100.load() / 100.0; }
};

static ScenarioContext g_scenario_ctx;

// ---------------- Threads ----------------
static void gps_thread() {
    if (!ensure_fifo(GPS_FIFO_PATH)) return;

    double time_sec = 0.0;
    const double dt = 0.1; // 10 Hz
    double wall_sec = 0.0; // wall-clock time (always advances), for stop cycle

    // Persistent speed state for smooth rate-limited transitions.
    // Without this, each tick would start from demo_bus_loop() speed,
    // making the rate limiter unable to converge to the scenario target.
    double smooth_speed = 0.0;
    double prev_course_gps = 0.0;
    double frozen_lat = 0, frozen_lon = 0, frozen_course = 0;
    bool position_frozen = false;

    while (!g_stop.load()) {
        // Use O_NONBLOCK to avoid blocking forever on open
        int fd = -1;
        while (!g_stop.load() && fd < 0) {
            fd = ::open(GPS_FIFO_PATH, O_WRONLY | O_NONBLOCK);
            if (fd < 0) {
                if (errno == ENXIO) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    continue;
                }
                std::cerr << "[GPS] open failed: " << strerror(errno) << "\n";
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        }
        if (fd < 0 || g_stop.load()) {
            if (fd >= 0) ::close(fd);
            break;
        }

        // Switch back to blocking mode for writes
        int flags = fcntl(fd, F_GETFL);
        fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);

        std::cout << "[GPS] -> writing UBX-NAV-PVT to " << GPS_FIFO_PATH << " (10 Hz)\n";

        while (!g_stop.load()) {
            double lat, lon, demo_speed, course_deg;
            demo_bus_loop(time_sec, lat, lon, demo_speed, course_deg);

            // Determine target speed: scenario override or demo loop (GPS is master)
            double target_speed;
            if (g_scenario_ctx.active.load()) {
                double scn_speed = g_scenario_ctx.speed();
                target_speed = (scn_speed >= 0) ? scn_speed : demo_speed;
            } else {
                // Default mode: GPS is master, demo_bus_loop drives everything
                target_speed = demo_speed;
            }

            // Rate-limited speed (±3.0 m/s² = 0.3g max — realistic bus)
            constexpr double MAX_ACCEL_MPS2 = 3.0;
            const double MAX_DELTA_KPH = MAX_ACCEL_MPS2 * dt * 3.6; // ~1.08 km/h per tick
            double delta = target_speed - smooth_speed;
            if (delta >  MAX_DELTA_KPH) delta =  MAX_DELTA_KPH;
            if (delta < -MAX_DELTA_KPH) delta = -MAX_DELTA_KPH;
            smooth_speed += delta;
            if (smooth_speed < 0) smooth_speed = 0;

            // Compute accelerations directly (no cross-thread aliasing)
            double ax_mps2 = (delta / 3.6) / dt; // longitudinal: dv/dt
            double d_course = course_deg - prev_course_gps;
            if (d_course > 180.0)  d_course -= 360.0;
            if (d_course < -180.0) d_course += 360.0;
            double ay_mps2 = (smooth_speed / 3.6) * (d_course * M_PI / 180.0) / dt; // lateral
            prev_course_gps = course_deg;

            // Add road curvature / lane corrections: ±0.1g when moving
            // Two overlapping sinusoids for natural-looking variation
            double speed_frac = std::min(smooth_speed / 20.0, 1.0);
            double sway = 1.05 * (0.65 * std::sin(time_sec * 0.4)
                                + 0.35 * std::sin(time_sec * 1.1 + 0.7));
            ay_mps2 += sway * speed_frac;

            // Clamp to ±0.3g (realistic bus limit)
            constexpr double ACCEL_CLAMP = 2.94; // 0.3g in m/s²
            if (ax_mps2 >  ACCEL_CLAMP) ax_mps2 =  ACCEL_CLAMP;
            if (ax_mps2 < -ACCEL_CLAMP) ax_mps2 = -ACCEL_CLAMP;
            if (ay_mps2 >  ACCEL_CLAMP) ay_mps2 =  ACCEL_CLAMP;
            if (ay_mps2 < -ACCEL_CLAMP) ay_mps2 = -ACCEL_CLAMP;

            // Publish for sensor thread
            g_vehicle_accel_x.store(ax_mps2, std::memory_order_relaxed);
            g_vehicle_accel_y.store(ay_mps2, std::memory_order_relaxed);
            // Publish heading rate for CAN turn signals/steering
            g_gps_heading_rate.store(d_course / dt, std::memory_order_relaxed);

            // Freeze lat/lon when nearly stopped (avoid map drift at stops)
            if (smooth_speed < 0.5) {
                if (!position_frozen) {
                    frozen_lat = lat;
                    frozen_lon = lon;
                    frozen_course = course_deg;
                    position_frozen = true;
                }
                lat = frozen_lat;
                lon = frozen_lon;
                course_deg = frozen_course;
            } else {
                position_frozen = false;
            }

            // Publish vehicle state for sensor thread and CAN/BusSim
            // GPS is always master — both default and scenario modes
            g_vehicle_speed_kmh.store(smooth_speed, std::memory_order_relaxed);
            g_vehicle_course_deg.store(course_deg, std::memory_order_relaxed);
            g_bus_speed_kmh.store(smooth_speed, std::memory_order_relaxed);
            g_bus_stopped.store(smooth_speed < 0.5 ? 1 : 0, std::memory_order_relaxed);

            uint8_t frame[UBX_FRAME_SIZE];
            ubx_build_nav_pvt(frame, lat, lon, smooth_speed, course_deg);

            ssize_t wr = ::write(fd, frame, UBX_FRAME_SIZE);
            if (wr < 0) {
                if (errno == EPIPE) break;
                std::cerr << "[GPS] write error: " << strerror(errno) << "\n";
                break;
            }

            // Advance demo time proportionally to speed (freeze position at stops)
            if (demo_speed > 0.1)
                time_sec += dt * (smooth_speed / demo_speed);
            else
                time_sec += dt;
            wall_sec += dt; // always advances — used for stop cycle timing

            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }

        ::close(fd);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    std::cout << "[GPS] Stopped\n";
}

static void sensors_thread(double period_sec) {
    std::cout << "[SENS] Sensors JSON emitter -> " << SENSORS_JSON
              << " (" << (1.0 / period_sec) << " Hz)\n";

    // Simple PRNG state for repeatable vibration noise
    uint32_t rng = 12345;

    auto t0 = std::chrono::steady_clock::now();
    while (!g_stop.load()) {
        auto now_clk = std::chrono::steady_clock::now();
        double t = std::chrono::duration<double>(now_clk - t0).count();

        // Read vehicle dynamics from GPS thread (acceleration computed there,
        // no cross-thread derivative aliasing)
        double speed_kmh = g_vehicle_speed_kmh.load(std::memory_order_relaxed);
        double ax_base   = g_vehicle_accel_x.load(std::memory_order_relaxed);
        double ay_base   = g_vehicle_accel_y.load(std::memory_order_relaxed);

        // Vibration noise: xorshift32 -> uniform [-1,1] scaled
        auto noise = [&rng]() -> double {
            rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
            return ((double)(rng & 0xFFFF) / 32768.0 - 1.0);
        };
        // IMU vibration noise ±0.03g — always present (engine, road), scales with speed
        double vib_amp = 0.30 * (speed_kmh / 30.0 + 0.15);  // ~0.03g at 30 km/h
        double speed_f = std::min(speed_kmh / 15.0, 1.0);

        // IMU axes (vehicle frame): X=forward, Y=left, Z=up
        double ax = ax_base + vib_amp * noise();
        double ay = ay_base + vib_amp * noise();
        // Z: gravity + road bumps ±0.05g + jitter ±0.02g
        double road_bump = 0.49 * (0.6 * std::sin(t * 1.7 + 0.3)
                                 + 0.4 * std::sin(t * 3.1))
                           * speed_f;
        double az = 9.81 + road_bump + 0.20 * noise();

        // Collision spike: inject real high-g IMU data for event recorder trigger
        // Sustain spike for 10 samples (1s at 10Hz) so daemon reliably catches it
        double override_g = g_scenario_ctx.accel_override_g();
        if (override_g >= 0.6 && g_scenario_ctx.accel_spike_remaining.load() == 0) {
            std::fprintf(stderr, "[IMU] COLLISION SPIKE: %.1fg — generating 10 samples\n", override_g);
            g_scenario_ctx.accel_spike_g_x100.store((int)(override_g * 100));
            g_scenario_ctx.accel_spike_remaining.store(10);  // 10 samples = 1s
            g_scenario_ctx.accel_override_x100.store(0);
        }
        int spike_rem = g_scenario_ctx.accel_spike_remaining.load();
        if (spike_rem > 0) {
            double spike_g = g_scenario_ctx.accel_spike_g_x100.load() / 100.0;
            // Impact profile: full strength for first 5 samples, then decay
            // This ensures daemon sees collision-level magnitude reliably
            double decay = (spike_rem > 5) ? 1.0 : (double)spike_rem / 5.0;
            ax = -(spike_g * 9.81 * decay) + 1.0 * noise();
            ay += 2.0 * decay * noise();   // lateral disturbance
            az += 3.0 * decay * noise();   // vertical disturbance
            g_scenario_ctx.accel_spike_remaining.store(spike_rem - 1);
        }

        // Gyroscope (deg/s): small drift + vibration + cornering-induced yaw
        double course_deg = g_vehicle_course_deg.load(std::memory_order_relaxed);
        // Yaw rate: approximate from lateral acceleration → turning rate
        double yaw_rate = (speed_kmh > 1.0)
            ? (ay_base * 180.0 / M_PI)  // rad/s → deg/s approximation
            : 0.0;
        double gx = 0.5 * noise() + 0.1 * std::sin(t * 0.3);  // roll drift
        double gy = 0.3 * noise() + 0.1 * std::sin(t * 0.5);  // pitch drift
        double gz = yaw_rate + 0.2 * noise();                  // yaw = turning

        // Temperature: slow drift around 23°C
        double temp = 23.0 + 1.0 * std::sin(t / 3600.0) + 0.05 * noise();
        // Humidity: slow drift around 45%
        double hum = 45.0 + 5.0 * std::sin(t / 1800.0) + 0.1 * noise();
        // Atmospheric pressure: slow drift around 1013.25 hPa (standard atmosphere)
        double press = 1013.25 + 3.0 * std::sin(t / 7200.0) + 0.5 * std::sin(t / 600.0) + 0.05 * noise();

        // Timestamp (epoch ms)
        auto ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::system_clock::now().time_since_epoch()).count();

        // Atomic write: tmp file + rename
        std::string tmp = std::string(SENSORS_JSON) + ".tmp";
        bool write_ok = false;
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) {
                std::cerr << "[SENS] failed to open tmp: " << tmp << "\n";
            } else {
                f << std::fixed << std::setprecision(4)
                  << "{\"timestamp\":" << ms
                  << ",\"ax\":" << ax
                  << ",\"ay\":" << ay
                  << ",\"az\":" << az
                  << ",\"gx\":" << gx
                  << ",\"gy\":" << gy
                  << ",\"gz\":" << gz
                  << ",\"temp\":" << std::setprecision(2) << temp
                  << ",\"hum\":" << hum
                  << ",\"press\":" << std::setprecision(1) << press
                  << "}";
                f.flush();
                write_ok = f.good();
            }
        }

        if (!write_ok) {
            static int s_write_fail_count = 0;
            if (++s_write_fail_count <= 3) {
                std::cerr << "[SENS] write failed, tmp=" << tmp << "\n";
            }
        } else if (::rename(tmp.c_str(), SENSORS_JSON) != 0) {
            int err = errno;
            if (err == EACCES || err == EPERM) {
                if (::unlink(SENSORS_JSON) == 0) {
                    if (::rename(tmp.c_str(), SENSORS_JSON) != 0) {
                        std::cerr << "[SENS] rename failed after unlink: " << strerror(errno) << "\n";
                    }
                } else {
                    static uint64_t s_last_warn = 0;
                    auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
                    if (s_last_warn == 0 || (now_ns - s_last_warn) > 10000000000ULL) {
                        s_last_warn = now_ns;
                        std::cerr << "[SENS] WARNING: cannot update " << SENSORS_JSON
                                  << " (owned by another user?). Delete manually: sudo rm "
                                  << SENSORS_JSON << "\n";
                    }
                }
            } else {
                std::cerr << "[SENS] rename failed: " << strerror(err) << "\n";
            }
        }

        // Sleep in small slices for responsive shutdown
        double left = period_sec;
        while (left > 0.0 && !g_stop.load()) {
            double dt = (left > 0.01) ? 0.01 : left;
            std::this_thread::sleep_for(std::chrono::duration<double>(dt));
            left -= dt;
        }
    }

    std::cout << "[SENS] Stopped\n";
}

static int open_can_socket(const char* ifname) {
    int s = ::socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (s < 0) return -1;

    struct ifreq ifr{};
    std::strncpy(ifr.ifr_name, ifname, IFNAMSIZ-1);
    if (ioctl(s, SIOCGIFINDEX, &ifr) < 0) {
        ::close(s);
        return -1;
    }

    struct sockaddr_can addr{};
    addr.can_family = AF_CAN;
    addr.can_ifindex = ifr.ifr_ifindex;

    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        ::close(s);
        return -1;
    }
    return s;
}

// Setup ALSA Loopback module for audio capture by daemon
static bool setup_alsa_loopback() {
    // Check if Loopback already present
    FILE* f = fopen("/proc/asound/cards", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            if (strstr(line, "Loopback") != nullptr) {
                fclose(f);
                std::cout << "[AUDIO] ✓ ALSA Loopback already loaded\n";
                return true;
            }
        }
        fclose(f);
    }

    // Try to load snd_aloop module
    std::cout << "[AUDIO] Loading snd_aloop module...\n";
    if (::system("modprobe snd_aloop 2>/dev/null") != 0) {
        if (::system("sudo modprobe snd_aloop 2>/dev/null") != 0) {
            std::cerr << "[AUDIO] ⚠ Cannot load snd_aloop module.\n";
            std::cerr << "[AUDIO]   To load manually: sudo modprobe snd_aloop\n";
            std::cerr << "[AUDIO]   For auto-load: echo 'snd_aloop' | sudo tee /etc/modules-load.d/snd_aloop.conf\n";
            return false;
        }
    }

    // Verify
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    f = fopen("/proc/asound/cards", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            if (strstr(line, "Loopback") != nullptr) {
                fclose(f);
                std::cout << "[AUDIO] ✓ snd_aloop module loaded successfully\n";
                return true;
            }
        }
        fclose(f);
    }

    std::cerr << "[AUDIO] ⚠ snd_aloop loaded but Loopback device not found\n";
    return false;
}

static bool setup_vcan(const char* ifname) {
    char cmd[256];

    // Try to load vcan module (try without sudo first, then with)
    if (::system("modprobe vcan 2>/dev/null") != 0) {
        system_ignore_result("sudo modprobe vcan 2>/dev/null");
    }

    // Check if interface already exists
    std::snprintf(cmd, sizeof(cmd), "ip link show %s >/dev/null 2>&1", ifname);
    if (::system(cmd) == 0) {
        // Already exists, try to bring it up
        std::snprintf(cmd, sizeof(cmd), "ip link set %s up 2>/dev/null || sudo ip link set %s up 2>/dev/null", ifname, ifname);
        system_ignore_result(cmd);
        return true;
    }

    // Create vcan interface (try without sudo, then with)
    std::snprintf(cmd, sizeof(cmd), "ip link add dev %s type vcan 2>/dev/null || sudo ip link add dev %s type vcan 2>/dev/null", ifname, ifname);
    system_ignore_result(cmd);

    // Bring it up
    std::snprintf(cmd, sizeof(cmd), "ip link set %s up 2>/dev/null || sudo ip link set %s up 2>/dev/null", ifname, ifname);
    system_ignore_result(cmd);

    // Verify
    std::snprintf(cmd, sizeof(cmd), "ip link show %s >/dev/null 2>&1", ifname);
    return (::system(cmd) == 0);
}

static const char* find_or_create_can_interface() {
    // First try real CAN
    int s = open_can_socket(CAN_IFACE_REAL);
    if (s >= 0) {
        ::close(s);
        std::cout << "[CAN] ✓ Found real CAN interface: " << CAN_IFACE_REAL << "\n";
        return CAN_IFACE_REAL;
    }

    // Try existing vcan0
    s = open_can_socket(CAN_IFACE_VIRT);
    if (s >= 0) {
        ::close(s);
        std::cout << "[CAN] ✓ Found virtual CAN interface: " << CAN_IFACE_VIRT << "\n";
        return CAN_IFACE_VIRT;
    }

    // Try to create vcan0
    std::cout << "[CAN] No CAN interface found, trying to create " << CAN_IFACE_VIRT << "...\n";
    if (setup_vcan(CAN_IFACE_VIRT)) {
        s = open_can_socket(CAN_IFACE_VIRT);
        if (s >= 0) {
            ::close(s);
            std::cout << "[CAN] ✓ Created virtual CAN interface: " << CAN_IFACE_VIRT << "\n";
            return CAN_IFACE_VIRT;
        }
    }

    std::cerr << "[CAN] ❌ Cannot open/create CAN interface.\n";
    std::cerr << "[CAN]    To create manually: sudo modprobe vcan && sudo ip link add dev vcan0 type vcan && sudo ip link set vcan0 up\n";
    return nullptr;
}

// ---------------------------------------------------------------------------
// Realistic city-bus CAN driving simulator
// ---------------------------------------------------------------------------
// Finite-state machine: STOPPED → ACCELERATING → CRUISING → BRAKING → STOPPED
// with random turn maneuvers, traffic light stops, and sensor noise.
// Every tick (10 ms at 100 Hz) produces unique, physically-correlated values.

namespace can_sim {

enum DriveState { STOPPED, ACCELERATING, CRUISING, COASTING, BRAKING };

struct BusSim {
    std::mt19937 rng;

    // physical state
    double speed_kph    = 0;      // 0..80
    double throttle_pct = 0;      // 0..100
    double brake_pct    = 0;      // 0..100
    double steering_deg = 0;      // -45..+45
    uint32_t turn_signal = 0;     // 0=off, 1=left, 2=right, 3=hazard

    // J1939 derived signals
    double rpm            = 700;    // engine RPM (idle ~700, max ~3000)
    double coolant_temp_c = 60;     // starts cold, warms to ~92
    double oil_temp_c     = 40;     // starts cold, warms to ~85
    double fuel_pct       = 85;     // slowly decreasing
    uint8_t doors_open    = 0;      // bitmask: bit0=front, bit1=middle, bit2=rear
    double  door_timer    = 0;      // seconds since stop began (for sequential open/close)
    int     door_phase    = 0;      // 0=closed, 1=front, 2=front+mid, 3=all, 4+=closing
    bool    doors_active  = false;  // true when at a bus stop (not traffic light)
    int     stop_count    = 0;      // alternates door patterns

    // driving model
    DriveState state    = STOPPED;
    double state_timer  = 0;      // seconds remaining in current state
    double target_speed = 0;      // for ACCELERATING / CRUISING
    double accel_rate   = 0;      // m/s² (converted from km/h internally)
    double decel_rate   = 0;      // braking deceleration

    // turn maneuver
    double turn_target_deg  = 0;
    double turn_duration    = 0;
    double turn_timer       = 0;
    double turn_signal_lead = 0;  // seconds of signal before turn starts
    bool   in_turn          = false;

    // random micro-noise accumulators (Brownian walk)
    double noise_speed     = 0;
    double noise_throttle  = 0;
    double noise_steering  = 0;

    // Single incident per GPS loop (~7 min cycle at 20 km/h avg)
    double wall_time        = 0;       // total elapsed time
    double next_incident_at = 200.0;   // first incident ~3.5 min into first loop
    bool   incident_active  = false;
    double incident_timer   = 0;       // seconds into incident
    double incident_duration = 60.0;   // 1 minute incident
    bool   incident_spike_done = false;
    static constexpr double LOOP_PERIOD = 435.0;  // ~7.3 min at 20 km/h avg

    // Bus stop approach/departure turn signals
    double pre_stop_signal_timer = 0;  // countdown for right turn before stop
    double post_stop_signal_timer = 0; // countdown for left turn after stop

    BusSim() : rng(std::random_device{}()) {
        schedule_stop(uniform(1.0, 3.0));  // initial stop at bus station
    }

    double uniform(double lo, double hi) {
        return std::uniform_real_distribution<double>(lo, hi)(rng);
    }
    double gauss(double mean, double stddev) {
        return std::normal_distribution<double>(mean, stddev)(rng);
    }
    double clamp(double v, double lo, double hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    // --- state transitions ---

    void schedule_stop(double dur) {
        state = STOPPED;
        state_timer = dur;
        target_speed = 0;
        throttle_pct = 0;
        brake_pct = uniform(15, 40);  // holding brake while stopped
        door_timer = 0;
        door_phase = 0;
        stop_count++;
        doors_active = true;  // doors open at every stop (city bus route)
        pre_stop_signal_timer = 0;  // right signal already done
    }

    void schedule_accelerate() {
        state = ACCELERATING;
        target_speed = uniform(15, 30);       // dense city centre: 15-30 km/h, avg ~20
        accel_rate = uniform(0.8, 1.5);       // gentle city bus acceleration
        state_timer = 999;                     // until target reached
        brake_pct = 0;
        post_stop_signal_timer = 3.0;         // left turn signal for 3s when departing
    }

    void schedule_cruise() {
        state = CRUISING;
        state_timer = uniform(5, 25);          // cruise 5-25 seconds
    }

    void schedule_coast() {
        state = COASTING;
        state_timer = uniform(1.5, 4.0);
        throttle_pct = 0;
        brake_pct = 0;
    }

    void schedule_brake() {
        state = BRAKING;
        decel_rate = uniform(1.0, 2.5);        // gentle city deceleration
        state_timer = 999;                      // until stopped
        throttle_pct = 0;
        pre_stop_signal_timer = 5.0;           // right turn signal 5s before stop
    }

    void maybe_start_turn(double dt) {
        if (in_turn || speed_kph < 5) return;
        // ~5% chance per second — lane change maneuver every ~20s
        if (uniform(0, 1) < 0.05 * dt) {
            in_turn = true;
            // Lane change: subtle steering ±3-8 degrees
            turn_target_deg = uniform(0, 1) < 0.5 ? uniform(-8, -3) : uniform(3, 8);
            turn_duration = uniform(2.0, 4.0);
            turn_timer = 0;
            turn_signal_lead = uniform(1.5, 2.5);  // signal before lane change
            turn_signal = turn_target_deg < 0 ? 1 : 2;  // left or right
        }
    }

    // --- per-tick update (dt in seconds) ---

    void tick(double dt) {
        wall_time += dt;

        // === GPS is always master: BusSim derives all CAN signals from GPS speed ===
        {
            double gps_spd = g_bus_speed_kmh.load(std::memory_order_relaxed);
            bool scenario = g_scenario_ctx.active.load();
            bool scn_doors = scenario && g_scenario_ctx.doors.load();
            bool scn_at_stop = scenario && g_scenario_ctx.at_stop.load();
            bool scn_incident = scenario && g_scenario_ctx.incident.load();

            speed_kph = gps_spd;

            // --- Incident handling (scenario or default periodic) ---
            if (scn_incident) {
                // Scenario-driven incident
                if (!incident_active) {
                    incident_active = true;
                    incident_timer = 0;
                    incident_spike_done = false;
                }
                // No IMU spike here: an on-board incident (a fall, a fight)
                // is not a collision. Collisions and hard braking come from
                // the scenario's accel override (see above).
                incident_spike_done = true;
                turn_signal = 3;  // hazard
                in_turn = false;
                steering_deg = 0;
                brake_pct = 80;
                throttle_pct = 0;
            } else if (!scenario && !incident_active && wall_time >= next_incident_at
                       && gps_spd > 10) {
                // Default mode: periodic incident
                incident_active = true;
                incident_timer = 0;
                incident_spike_done = false;
                incident_duration = 60.0;
            }

            // Default-mode incident phases (only when no scenario)
            if (incident_active && !scenario) {
                incident_timer += dt;
                if (incident_timer < 2.0) {
                    if (!incident_spike_done) {
                        g_scenario_ctx.accel_spike_g_x100.store(150);
                        g_scenario_ctx.accel_spike_remaining.store(10);
                        incident_spike_done = true;
                    }
                    turn_signal = 3;
                    brake_pct = 95; throttle_pct = 0;
                } else if (incident_timer < incident_duration - 5.0) {
                    turn_signal = 3;
                    brake_pct = 60; throttle_pct = 0;
                    doors_open = 0x07;
                } else if (incident_timer < incident_duration) {
                    turn_signal = 1;  // left before departure
                    doors_open = 0;
                    brake_pct = 10; throttle_pct = 0;
                } else {
                    incident_active = false;
                    doors_open = 0;
                    turn_signal = 0;
                    next_incident_at = wall_time + LOOP_PERIOD;
                }
                // Update derived signals and return
                rpm = gps_spd < 1 ? 700 + gauss(0, 10) : 700 + gps_spd * 50;
                rpm = clamp(rpm, 600, 4000);
                if (coolant_temp_c < 93) coolant_temp_c += dt * 0.055;
                coolant_temp_c = clamp(coolant_temp_c + gauss(0, 0.3), 50, 95);
                if (oil_temp_c < 85) oil_temp_c += dt * 0.035;
                oil_temp_c = clamp(oil_temp_c + gauss(0, 0.2), 30, 95);
                fuel_pct -= dt * (0.5 / 3600.0);
                fuel_pct = clamp(fuel_pct, 0, 100);
                speed_kph = clamp(speed_kph, 0, 80);
                return;
            }
            // Clear incident when scenario stops sending it
            if (scenario && !scn_incident && incident_active) {
                incident_active = false;
                incident_spike_done = false;
                turn_signal = 0;  // hazard off
                doors_open = 0;
            }

            // --- Derive state from GPS speed ---
            if (gps_spd < 0.5) {
                if (state != STOPPED) {
                    schedule_stop(999);
                }
                door_timer += dt;
                // Doors: scenario overrides or auto-open after 3s
                if (scn_doors || (!scenario && door_timer > 3.0)) {
                    doors_open = 0x07;
                } else if (scenario && !scn_doors) {
                    doors_open = 0;
                }
                throttle_pct = 0;
                brake_pct = clamp(15 + noise_throttle, 5, 40);
            } else {
                if (state == STOPPED) {
                    doors_open = 0;
                    door_timer = 0;
                    post_stop_signal_timer = 3.0;
                    state = CRUISING;
                    state_timer = 20;
                }
                doors_open = scn_doors ? 0x07 : 0;
                throttle_pct = clamp(gps_spd * 2.5 + noise_throttle, 5, 80);
                brake_pct = 0;
            }

            // Hazard only during incident (not at regular stops)
            if (scn_incident || incident_active) {
                turn_signal = 3;
                in_turn = false;
            }

            // RPM proportional to speed
            rpm = 700 + gps_spd * 50 + gauss(0, 15);
            rpm = clamp(rpm, 600, 4000);

            // Temperatures and fuel
            if (coolant_temp_c < 93) coolant_temp_c += dt * 0.055;
            coolant_temp_c = clamp(coolant_temp_c + gauss(0, 0.3), 50, 95);
            if (oil_temp_c < 85) oil_temp_c += dt * 0.035;
            oil_temp_c = clamp(oil_temp_c + gauss(0, 0.2), 30, 95);
            fuel_pct -= dt * (0.5 / 3600.0);
            fuel_pct = clamp(fuel_pct, 0, 100);

            // Noise
            noise_speed    += gauss(0, 0.15) - noise_speed * 0.05;
            noise_throttle += gauss(0, 0.3)  - noise_throttle * 0.05;
            noise_steering += gauss(0, 0.2)  - noise_steering * 0.05;

            // Turn signals and lane changes (when moving, no hazard)
            if (turn_signal != 3) {
                if (gps_spd > 5) {
                    if (post_stop_signal_timer > 0) {
                        post_stop_signal_timer -= dt;
                        turn_signal = 1;
                    } else {
                        maybe_start_turn(dt);
                    }
                } else if (gps_spd < 2 && pre_stop_signal_timer <= 0 && !in_turn) {
                    turn_signal = 0;
                }
                if (gps_spd > 2 && gps_spd < 10 && state == CRUISING) {
                    pre_stop_signal_timer = 3.0;
                }
                if (pre_stop_signal_timer > 0) {
                    pre_stop_signal_timer -= dt;
                    turn_signal = 2;
                }
            }

            // Turn maneuver animation
            if (in_turn) {
                turn_timer += dt;
                double total_time = turn_signal_lead + turn_duration + 1.0;
                if (turn_timer < turn_signal_lead) {
                    steering_deg = noise_steering * 3;
                } else if (turn_timer < turn_signal_lead + turn_duration) {
                    double phase = (turn_timer - turn_signal_lead) / turn_duration;
                    double envelope = std::sin(phase * M_PI);
                    steering_deg = turn_target_deg * envelope + noise_steering * 2;
                } else if (turn_timer < total_time) {
                    steering_deg *= 0.85;
                    turn_signal = 0;
                } else {
                    in_turn = false;
                    turn_signal = 0;
                    steering_deg = 0;
                }
            }

            // Final clamps
            speed_kph    = clamp(speed_kph, 0, 80);
            throttle_pct = clamp(throttle_pct, 0, 100);
            brake_pct    = clamp(brake_pct, 0, 100);
            steering_deg = clamp(steering_deg, -45, 45);

            // Turn signal decided in CAN thread after GPS heading overlay
            return;  // skip old autonomous FSM below
        }

        // --- Legacy: Periodic incident (unreachable — handled above) ---
        if (!incident_active && !g_scenario_ctx.active.load() && wall_time >= next_incident_at
            && speed_kph > 10 && (state == CRUISING || state == COASTING)) {
            incident_active = true;
            incident_timer = 0;
            incident_spike_done = false;
            incident_duration = 60.0;  // 1 minute incident
        }
        if (incident_active) {
            incident_timer += dt;
            // Phase 1 (0-2s): collision spike + emergency braking, hazard ON immediately
            if (incident_timer < 2.0) {
                // No IMU spike here: an on-board incident (a fall, a fight)
                // is not a collision. Collisions and hard braking come from
                // the scenario's accel override (see above).
                incident_spike_done = true;
                brake_pct = 95;
                throttle_pct = 0;
                speed_kph = std::max(0.0, speed_kph - 8.0 * dt * 10);
                turn_signal = 3;  // hazard ON immediately
                doors_open = 0;
            }
            // Phase 2 (2-5s): stopped, hazard, doors opening sequentially
            else if (incident_timer < 5.0) {
                speed_kph = 0;
                brake_pct = 80;
                throttle_pct = 0;
                turn_signal = 3;
                double dt_door = incident_timer - 2.0;  // 0..3
                if (dt_door > 1.6)      doors_open = 0x07;
                else if (dt_door > 0.8) doors_open = 0x03;
                else                    doors_open = 0x01;
            }
            // Phase 3 (5-50s): stopped, hazard, all doors open (passengers evacuating)
            else if (incident_timer < incident_duration - 10.0) {
                speed_kph = 0;
                brake_pct = 60;
                throttle_pct = 0;
                turn_signal = 3;
                doors_open = 0x07;
            }
            // Phase 4 (50-55s): doors closing, hazard still on
            else if (incident_timer < incident_duration - 5.0) {
                double ct = incident_timer - (incident_duration - 10.0);  // 0..5
                if (ct > 3.5)      doors_open = 0x00;
                else if (ct > 2.0) doors_open = 0x01;
                else               doors_open = 0x03;
                turn_signal = 3;
                speed_kph = 0;
                brake_pct = 40;
            }
            // Phase 5 (55-57s): hazard OFF, left turn signal (preparing to depart)
            else if (incident_timer < incident_duration - 3.0) {
                doors_open = 0;
                turn_signal = 1;  // left turn signal before departing
                speed_kph = 0;
                brake_pct = 20;
            }
            // Phase 6 (57-60s): left signal continues, releasing brake
            else if (incident_timer < incident_duration) {
                doors_open = 0;
                turn_signal = 1;  // left
                speed_kph = 0;
                brake_pct = clamp(brake_pct - dt * 5, 0, 20);
            }
            // Incident over — resume with left signal for 3s
            else {
                incident_active = false;
                doors_open = 0;
                turn_signal = 0;
                next_incident_at = wall_time + LOOP_PERIOD;  // once per full GPS loop
                schedule_accelerate();
                post_stop_signal_timer = 3.0;  // left signal on departure
            }
            // Publish state to GPS
            g_bus_speed_kmh.store(speed_kph, std::memory_order_relaxed);
            g_bus_stopped.store(speed_kph < 0.5 ? 1 : 0, std::memory_order_relaxed);
            // Skip normal FSM during incident
            // Still update derived signals (RPM, temps, fuel)
            if (speed_kph < 1) rpm = 700 + gauss(0, 10);
            rpm = clamp(rpm, 600, 4000);
            if (coolant_temp_c < 93) coolant_temp_c += dt * 0.055;
            coolant_temp_c = clamp(coolant_temp_c + gauss(0, 0.3), 50, 95);
            if (oil_temp_c < 85) oil_temp_c += dt * 0.035;
            oil_temp_c = clamp(oil_temp_c + gauss(0, 0.2), 30, 95);
            fuel_pct -= dt * (0.5 / 3600.0);
            fuel_pct = clamp(fuel_pct, 0, 100);
            return;
        }

        // Brownian noise (random walk with mean-reversion)
        noise_speed    += gauss(0, 0.15) - noise_speed * 0.05;
        noise_throttle += gauss(0, 0.3)  - noise_throttle * 0.05;
        noise_steering += gauss(0, 0.08) - noise_steering * 0.1;

        state_timer -= dt;

        switch (state) {
        case STOPPED:
            speed_kph = 0;
            throttle_pct = 0;
            // gentle brake hold + noise
            brake_pct = clamp(brake_pct + gauss(0, 0.3), 10, 50);
            steering_deg = noise_steering * 2;  // tiny jitter

            // Sequential door open/close at bus stops
            if (doors_active) {
                door_timer += dt;
                // Open sequence: 0.8s → front, 1.6s → +middle, 2.4s → +rear
                // Close 2s before departure in reverse: rear, middle, front
                double close_start = state_timer + 2.0;  // state_timer counts DOWN
                if (state_timer > 2.0) {
                    // Opening phase
                    if (door_timer > 2.4)      doors_open = 0x07; // all three
                    else if (door_timer > 1.6) doors_open = 0x03; // front + middle
                    else if (door_timer > 0.8) doors_open = 0x01; // front only
                    else                       doors_open = 0x00;
                } else {
                    // Closing phase (2s before departure)
                    double ct = 2.0 - state_timer;  // 0..2
                    if (ct > 1.4)      doors_open = 0x00; // all closed
                    else if (ct > 0.7) doors_open = 0x01; // front only
                    else               doors_open = 0x03; // front + middle still open
                }
                // No hazard at bus stops — hazard is for emergencies only
                // Turn signals off while doors are operating
                if (doors_open > 0) turn_signal = 0;
            } else {
                doors_open = 0;
            }

            if (state_timer <= 0) {
                doors_open = 0;
                doors_active = false;
                schedule_accelerate();
            }
            break;

        case ACCELERATING: {
            double demand = (target_speed - speed_kph) / target_speed;
            throttle_pct = clamp(30 + demand * 50 + noise_throttle, 5, 85);
            brake_pct = 0;
            speed_kph += accel_rate * dt * 10 + noise_speed * 0.1;
            speed_kph = clamp(speed_kph, 0, 30);  // city centre max
            if (speed_kph >= target_speed * 0.95) {
                schedule_cruise();
            }
            break;
        }

        case CRUISING: {
            // maintain speed with small throttle adjustments
            double err = target_speed - speed_kph;
            throttle_pct = clamp(20 + err * 3 + noise_throttle, 5, 60);
            brake_pct = 0;
            speed_kph += err * 0.3 * dt + noise_speed * 0.05;
            speed_kph = clamp(speed_kph, 0, 30);
            if (state_timer <= 0) {
                // decide: coast then brake, or direct brake
                if (uniform(0, 1) < 0.4) {
                    schedule_coast();
                } else {
                    schedule_brake();
                }
            }
            break;
        }

        case COASTING:
            throttle_pct = clamp(0 + noise_throttle * 0.5, 0, 5);
            brake_pct = 0;
            speed_kph -= uniform(0.5, 1.5) * dt * 10;  // natural deceleration
            speed_kph = clamp(speed_kph, 0, 30);
            if (state_timer <= 0 || speed_kph < 15) {
                schedule_brake();
            }
            break;

        case BRAKING:
            throttle_pct = 0;
            brake_pct = clamp(20 + (decel_rate / 4.0) * 40 + noise_throttle, 10, 95);
            speed_kph -= decel_rate * dt * 10;
            // Right turn signal while approaching stop
            if (pre_stop_signal_timer > 0) {
                pre_stop_signal_timer -= dt;
                turn_signal = 2;  // right
            }
            if (speed_kph <= 0.5) {
                speed_kph = 0;
                schedule_stop(uniform(55, 65));  // ~1 minute bus stop
            }
            break;
        }

        // --- Turn signals: departure left signal, lane changes while moving ---
        // Left turn signal for 3s when departing from stop
        if (post_stop_signal_timer > 0) {
            post_stop_signal_timer -= dt;
            if (state == ACCELERATING) turn_signal = 1;  // left
        }
        // Lane change maneuvers while cruising (~every 15-25s)
        if (state == CRUISING || state == COASTING) {
            maybe_start_turn(dt);
        }
        if (in_turn) {
            turn_timer += dt;
            double total_time = turn_signal_lead + turn_duration + 1.0;
            if (turn_timer < turn_signal_lead) {
                steering_deg = noise_steering * 3;
            } else if (turn_timer < turn_signal_lead + turn_duration) {
                double phase = (turn_timer - turn_signal_lead) / turn_duration;
                double envelope = std::sin(phase * M_PI);
                steering_deg = turn_target_deg * envelope + noise_steering * 2;
            } else if (turn_timer < total_time) {
                steering_deg *= 0.85;
                turn_signal = 0;
            } else {
                in_turn = false;
                turn_signal = 0;
                steering_deg = 0;
            }
        } else if (state != BRAKING && state != STOPPED && post_stop_signal_timer <= 0) {
            // No active maneuver: tiny lane-keeping corrections
            steering_deg = clamp(noise_steering * 3, -5, 5);
            if (pre_stop_signal_timer <= 0) turn_signal = 0;
        }

        // Doors open at stop → no turn signals (already handled in STOPPED case)

        // final clamps
        speed_kph    = clamp(speed_kph, 0, 35);
        throttle_pct = clamp(throttle_pct, 0, 100);
        brake_pct    = clamp(brake_pct, 0, 100);
        steering_deg = clamp(steering_deg, -45, 45);

        // --- J1939 derived signals ---

        // RPM: rough model — idle ~700, proportional to speed with gear steps
        if (speed_kph < 1) {
            rpm = 700 + gauss(0, 10);
        } else {
            double gear_ratio;
            if (speed_kph < 15)      gear_ratio = 3.5;
            else if (speed_kph < 30) gear_ratio = 2.5;
            else if (speed_kph < 50) gear_ratio = 1.8;
            else                     gear_ratio = 1.2;
            rpm = 700 + speed_kph * gear_ratio * 8.0 + throttle_pct * 5.0;
            rpm += gauss(0, 15);
        }
        rpm = clamp(rpm, 600, 4000);

        // Coolant temperature: ramp 60→93°C over ~10 min, hold 90-95 with noise
        if (coolant_temp_c < 93) {
            coolant_temp_c += dt * 0.055;
        }
        coolant_temp_c += gauss(0, 0.3);
        coolant_temp_c = clamp(coolant_temp_c, 50, 95);

        // Oil temperature: ramp 40→85°C over ~15 min, slightly trails coolant
        if (oil_temp_c < 85) {
            oil_temp_c += dt * 0.035;
        }
        oil_temp_c += gauss(0, 0.2);
        oil_temp_c = clamp(oil_temp_c, 30, 95);

        // Fuel: decrease ~0.5% per hour with slight noise
        fuel_pct -= dt * (0.5 / 3600.0);
        fuel_pct += gauss(0, 0.001);
        fuel_pct = clamp(fuel_pct, 0, 100);

        // In default mode GPS is master — BusSim reads speed from GPS atomic.
        // BusSim only publishes speed in scenario mode (apply_scenario sets it).
    }

    // --- scenario-driven override ---
    // When DRM scenario is active, override the autonomous driving model
    // with commands from the scenario engine (motion state + target speed).
    void apply_scenario(int motion, int doors, int at_stop,
                        double scn_speed, int incident) {
        // Override speed/throttle/brake based on scenario motion state
        switch (motion) {
        case 0: // stopped
            if (state != STOPPED && state != BRAKING) {
                if (speed_kph > 5) {
                    schedule_brake();
                    decel_rate = speed_kph / 2.0;  // stop in ~2s
                } else {
                    schedule_stop(999);  // stay stopped until scenario says move
                }
            }
            if (state == STOPPED) {
                state_timer = 999;  // don't auto-depart
            }
            break;

        case 1: // moving
            if (state == STOPPED || state == BRAKING) {
                schedule_accelerate();
            }
            target_speed = scn_speed > 0 ? scn_speed : 35;
            if (state == CRUISING) {
                state_timer = 999;  // don't auto-brake
            }
            break;

        case 2: // braking
            if (state != BRAKING && state != STOPPED) {
                schedule_brake();
                decel_rate = clamp(speed_kph / 3.0, 3, 20);
            }
            break;
        }

        // Doors state from scenario (override autonomous door logic)
        if (doors && at_stop) {
            doors_open = 0x07;  // all doors open when scenario says so
            turn_signal = 3;    // hazard lights with open doors
            in_turn = false;
        } else if (!doors) {
            doors_open = 0x00;  // scenario says close doors
        }

        // Incident → emergency stop behavior (no turns)
        if (incident) {
            in_turn = false;
            turn_signal = 3;  // hazard
            // Emergency brake spike
            brake_pct = clamp(brake_pct + 30, 0, 100);
        }
    }
};

} // namespace can_sim

static void scenario_reader_thread() {
    const char *path = "/tmp/drm_bus_context.json";
    bool was_active = false;

    while (!g_stop.load()) {
        FILE *f = fopen(path, "r");
        if (f) {
            char buf[512];
            size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            if (n > 0) {
                buf[n] = '\0';
                int motion = 0, doors = 0, at_stop = 0, incident = 0, scn_id = 0;
                float speed = 0;
                // Simple sscanf-based parse (no JSON library in emitter)
                sscanf(buf, "{\"motion\":%d,\"doors\":%d,\"at_stop\":%d,"
                            "\"speed\":%f,", &motion, &doors, &at_stop, &speed);
                char *p;
                if ((p = strstr(buf, "\"incident\":")) != nullptr)
                    sscanf(p, "\"incident\":%d", &incident);
                if ((p = strstr(buf, "\"scenario\":")) != nullptr)
                    sscanf(p, "\"scenario\":%d", &scn_id);

                float accel_override = 0;
                if ((p = strstr(buf, "\"accel_override_g\":")) != nullptr)
                    sscanf(p, "\"accel_override_g\":%f", &accel_override);
                int acc_triggered = 0;
                if ((p = strstr(buf, "\"accident_triggered\":")) != nullptr)
                    sscanf(p, "\"accident_triggered\":%d", &acc_triggered);

                g_scenario_ctx.motion.store(motion);
                g_scenario_ctx.doors.store(doors);
                g_scenario_ctx.at_stop.store(at_stop);
                g_scenario_ctx.speed_x10.store((int)(speed * 10));
                g_scenario_ctx.incident.store(incident);
                g_scenario_ctx.scenario_id.store(scn_id);
                /* Only set accel override if no spike is currently in progress.
                   Without this guard, repeated reads of the same override value
                   would re-trigger the spike after the first one finishes. */
                int new_override = (int)(accel_override * 100);
                if (new_override > 0 && g_scenario_ctx.accel_spike_remaining.load() == 0 &&
                    g_scenario_ctx.accel_override_x100.load() == 0) {
                    std::fprintf(stderr, "[SCN] accel_override_g=%.2f → spike\n", accel_override);
                    g_scenario_ctx.accel_override_x100.store(new_override);
                } else if (new_override == 0 && g_scenario_ctx.accel_spike_remaining.load() == 0) {
                    g_scenario_ctx.accel_override_x100.store(0);
                }
                g_scenario_ctx.accident_triggered.store(acc_triggered);
                g_scenario_ctx.active.store(true);

                if (!was_active) {
                    std::cerr << "[SCN] Scenario context active (id="
                              << scn_id << ")\n";
                    was_active = true;
                }
            }
        } else {
            if (was_active) {
                std::cerr << "[SCN] Scenario context removed — free-running\n";
                was_active = false;
            }
            g_scenario_ctx.active.store(false);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
}

static void can_thread(double interval_sec) {
    if (!g_can_iface) {
        std::cerr << "[CAN] No CAN interface available, thread exiting.\n";
        return;
    }

    int s = open_can_socket(g_can_iface);
    if (s < 0) {
        std::cerr << "[CAN] ❌ Cannot open/bind " << g_can_iface
                  << " (is it up?): " << strerror(errno) << "\n";
        return;
    }

    std::cout << "[CAN] ✓ CAN emitter on " << g_can_iface
              << ", interval=" << interval_sec << "s (9 J1939 PGNs, 12 signals)\n";

    can_sim::BusSim sim;

    auto send_frame = [&](uint32_t can_id, uint8_t dlc, const uint8_t *data) -> bool {
        struct can_frame fr{};
        fr.can_id = can_id | CAN_EFF_FLAG;  /* 29-bit extended ID */
        fr.can_dlc = dlc;
        std::memcpy(fr.data, data, dlc);
        if (::write(s, &fr, sizeof(fr)) < 0) {
            std::cerr << "[CAN] write error (0x" << std::hex << can_id
                      << std::dec << "): " << strerror(errno) << "\n";
            return false;
        }
        return true;
    };

    while (!g_stop.load()) {
        sim.tick(interval_sec);

        // tick() handles both default and scenario modes (GPS is always master).
        // Add GPS heading-based steering overlay.
        {
            double hrate = g_gps_heading_rate.load(std::memory_order_relaxed);
            double gps_steer = sim.clamp(hrate * 0.25, -15, 15);
            if (!sim.in_turn && !sim.incident_active) {
                sim.steering_deg += gps_steer;
                sim.steering_deg = sim.clamp(sim.steering_deg, -45, 45);
            }
            // Turn signal follows final steering angle (after GPS overlay)
            // Only when no hazard, no maneuver, no stop signals
            if (sim.turn_signal != 3 && !sim.in_turn
                && sim.post_stop_signal_timer <= 0 && sim.pre_stop_signal_timer <= 0) {
                if (sim.steering_deg > 10.0)       sim.turn_signal = 2;
                else if (sim.steering_deg < -10.0) sim.turn_signal = 1;
                else                               sim.turn_signal = 0;
            }
        }

        uint8_t d[8];

        // CCVS (0x18FEF100): Vehicle Speed — SPN 84, bytes 1-2, LE, scale 1/256 km/h
        {
            std::memset(d, 0xFF, 8);
            uint16_t raw = (uint16_t)(sim.speed_kph * 256.0);
            d[1] = raw & 0xFF;
            d[2] = (raw >> 8) & 0xFF;
            if (!send_frame(0x18FEF100, 8, d)) break;
        }

        // EEC1 (0x0CF00400): Engine RPM — SPN 190, bytes 3-4, LE, scale 0.125 rpm
        {
            std::memset(d, 0xFF, 8);
            uint16_t raw = (uint16_t)(sim.rpm / 0.125);
            d[3] = raw & 0xFF;
            d[4] = (raw >> 8) & 0xFF;
            if (!send_frame(0x0CF00400, 8, d)) break;
        }

        // EEC2 (0x0CF00300): Throttle Position — SPN 91, byte 1, scale 0.4 %
        {
            std::memset(d, 0xFF, 8);
            d[1] = (uint8_t)(sim.throttle_pct / 0.4);
            if (!send_frame(0x0CF00300, 8, d)) break;
        }

        // EBC1 (0x18F00100): Brake Pedal Position — SPN 521, byte 1, scale 0.4 %
        {
            std::memset(d, 0xFF, 8);
            d[1] = (uint8_t)(sim.brake_pct / 0.4);
            if (!send_frame(0x18F00100, 8, d)) break;
        }

        // DD (0x18FEFC00): Fuel Level — SPN 96, byte 1, scale 0.4 %
        {
            std::memset(d, 0xFF, 8);
            d[1] = (uint8_t)(sim.fuel_pct / 0.4);
            if (!send_frame(0x18FEFC00, 8, d)) break;
        }

        // ET1 (0x18FEEE00): Coolant Temp (SPN 110, byte 0, offset -40) +
        //                    Oil Temp (SPN 175, bytes 2-3, LE, scale 0.03125, offset -273)
        {
            std::memset(d, 0xFF, 8);
            d[0] = (uint8_t)(sim.coolant_temp_c + 40.0);
            uint16_t oil_raw = (uint16_t)((sim.oil_temp_c + 273.0) / 0.03125);
            d[2] = oil_raw & 0xFF;
            d[3] = (oil_raw >> 8) & 0xFF;
            if (!send_frame(0x18FEEE00, 8, d)) break;
        }

        // VDC2 (0x18F00900): Steering Angle — SPN 1807, bytes 0-1, LE, scale 0.0078125, offset -31.374
        {
            std::memset(d, 0xFF, 8);
            uint16_t raw = (uint16_t)((sim.steering_deg + 31.374) / 0.0078125);
            d[0] = raw & 0xFF;
            d[1] = (raw >> 8) & 0xFF;
            if (!send_frame(0x18F00900, 8, d)) break;
        }

        // Lighting (0x18FDCC00): Turn Signals — bits 0=left, 1=right
        {
            std::memset(d, 0xFF, 8);
            uint8_t turn = 0;
            if (sim.turn_signal == 1) turn = 0x01;       // left
            else if (sim.turn_signal == 2) turn = 0x02;   // right
            else if (sim.turn_signal == 3) turn = 0x03;   // hazard (both)
            d[0] = turn;
            if (!send_frame(0x18FDCC00, 8, d)) break;
        }

        // Door Control (0x18FE5800): Door Status — SPN 3411
        {
            std::memset(d, 0xFF, 8);
            d[0] = sim.doors_open;
            if (!send_frame(0x18FE5800, 8, d)) break;
        }

        std::this_thread::sleep_for(std::chrono::duration<double>(interval_sec));
    }

    ::close(s);
    std::cout << "[CAN] Stopped\n";
}

static void rssi_thread() {
    std::cout << "[RSSI] RSSI emulator -> " << RSSI_JSON << " (1 Hz)\n";

    uint32_t rng = 54321;
    auto noise = [&rng]() -> double {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        return ((double)(rng & 0xFFFF) / 32768.0 - 1.0);
    };

    double drift = 0.0;
    auto t0 = std::chrono::steady_clock::now();

    while (!g_stop.load()) {
        double t = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - t0).count();

        /* Slow drift: ±8 dBm over ~60s cycle */
        drift = 8.0 * std::sin(t / 60.0);
        /* Fast noise: ±3 dBm */
        double fast = 3.0 * noise();

        int dbm = (int)(-75.0 + drift + fast);
        if (dbm > -30) dbm = -30;
        if (dbm < -120) dbm = -120;

        /* CSQ from dBm (reverse 3GPP formula) */
        int csq = (dbm + 113) / 2;
        if (csq < 0) csq = 0;
        if (csq > 31) csq = 31;

        auto ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                      std::chrono::system_clock::now().time_since_epoch()).count();

        /* Atomic write: tmp + rename */
        std::string tmp = std::string(RSSI_JSON) + ".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (f) {
                f << "{\"rssi_dbm\":" << dbm
                  << ",\"csq\":" << csq
                  << ",\"timestamp\":" << ms << "}";
                f.flush();
                if (f.good()) {
                    ::rename(tmp.c_str(), RSSI_JSON);
                }
            }
        }

        /* 1 Hz — sleep in 100ms slices for responsive shutdown */
        for (int i = 0; i < 10 && !g_stop.load(); i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    std::cout << "[RSSI] Stopped\n";
}

// Remove stale temp files that may be owned by root from a previous sudo run.
// Without this, the emitter (running as the recorder user) can't overwrite root-owned files.
static void cleanup_stale_files() {
    const char* files[] = {
        SENSORS_JSON, RSSI_JSON,
        "/tmp/telemetry_sensors.json.tmp", "/tmp/telemetry_rssi.json.tmp",
        "/tmp/drm_bus_context.json",
    };
    for (auto path : files) {
        if (access(path, W_OK) != 0 && access(path, F_OK) == 0) {
            if (::unlink(path) != 0) {
                char cmd[256];
                std::snprintf(cmd, sizeof(cmd), "sudo rm -f '%s' 2>/dev/null", path);
                system_ignore_result(cmd);
            }
        }
    }
}

int main() {
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    std::signal(SIGPIPE, SIG_IGN); // <--- IMPORTANT: otherwise a FIFO write can kill the process

    cleanup_stale_files();

    // Find or create CAN interface before starting threads
    g_can_iface = find_or_create_can_interface();

    std::thread tgps(gps_thread);
    std::thread tsens(sensors_thread, 0.1);
    std::thread tcan(can_thread, 0.01);  // 100 Hz (100 msg/sec)
    std::thread trssi(rssi_thread);
    std::thread tscn(scenario_reader_thread);

    std::cout << "============================================================\n";
    std::cout << " telemetry_emitter (C++) started:\n";
    std::cout << "   GPS     -> FIFO " << GPS_FIFO_PATH << " (UBX-NAV-PVT, 10 Hz)\n";
    std::cout << "   AUDIO   -> Microphone (captured by daemon from hw:1,0)\n";
    std::cout << "   CAN     -> " << (g_can_iface ? g_can_iface : "(disabled)") << " (10 Hz, 9 J1939 PGNs)\n";
    std::cout << "   SENSORS -> JSON " << SENSORS_JSON << " (10 Hz, ax/ay/az/temp/hum)\n";
    std::cout << "   RSSI    -> JSON " << RSSI_JSON << " (1 Hz, cellular signal emulator)\n";
    std::cout << "   SCN     -> /tmp/drm_bus_context.json reader (200ms poll)\n";
    std::cout << " Press Ctrl+C to stop\n";
    std::cout << "============================================================\n";

    while (!g_stop.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }

    std::cout << "\n[MAIN] Stopping threads...\n";

    // Give threads a moment to notice g_stop
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    if (tgps.joinable()) tgps.join();
    if (tsens.joinable()) tsens.join();
    if (tcan.joinable()) tcan.join();
    if (trssi.joinable()) trssi.join();
    if (tscn.joinable()) tscn.join();

    std::cout << "✅ telemetry_emitter stopped\n";
    return 0;
}
