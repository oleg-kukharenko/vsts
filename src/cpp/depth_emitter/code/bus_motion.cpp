#include "bus_motion.hpp"
#include <cmath>
#include <algorithm>

void BusMotion::init(float imu_rate_hz) {
    imu_rate_ = imu_rate_hz;
    phase_ = BusPhase::DOOR_OPEN;
    phase_timer_ = 0;
    phase_duration_ = 30.0f; // default: 30s door open
    elapsed_s_ = 0;
    total_load_kg_ = 200.0f; // some initial passenger load
    rng_state_[0] = 0xABCDEF0123456789ULL;
    rng_state_[1] = 0x9876543210FEDCBAULL;
}

// xorshift128+
float BusMotion::rand_uniform() {
    uint64_t s1 = rng_state_[0];
    uint64_t s0 = rng_state_[1];
    uint64_t result = s0 + s1;
    rng_state_[0] = s0;
    s1 ^= s1 << 23;
    rng_state_[1] = s1 ^ s0 ^ (s1 >> 17) ^ (s0 >> 26);
    return (result >> 11) * (1.0 / 9007199254740992.0);
}

float BusMotion::rand_normal() {
    float u1 = rand_uniform();
    float u2 = rand_uniform();
    if (u1 < 1e-10f) u1 = 1e-10f;
    return std::sqrt(-2.0f * std::log(u1)) * std::cos(2.0f * (float)M_PI * u2);
}

void BusMotion::on_passenger_step(float weight_kg, bool boarding) {
    // Passenger stepping on/off causes suspension impulse
    float sign = boarding ? 1.0f : -1.0f;
    total_load_kg_ += sign * weight_kg;
    total_load_kg_ = std::max(0.0f, total_load_kg_);

    // Impulse on suspension (foot impact ~0.5-1.0 body weight over 0.2s)
    susp_velocity_ += sign * weight_kg * 0.8f; // mm/s impulse

    // Tilt: passengers board on one side → slight roll
    roll_target_ = -(total_load_kg_ / max_load_kg_) * 0.03f; // up to ~1.7 degrees
    // Pitch: front loading
    pitch_target_ = -(total_load_kg_ / max_load_kg_) * 0.02f; // up to ~1.1 degrees
}

void BusMotion::force_phase(BusPhase p) {
    phase_ = p;
    phase_timer_ = 0;
    phase_duration_ = 1e9f; // never auto-advance, external control
}

void BusMotion::advance_phase() {
    switch (phase_) {
        case BusPhase::DOOR_OPEN:
            phase_ = BusPhase::DOOR_CLOSING;
            phase_duration_ = 2.0f + rand_uniform() * 1.0f;
            break;
        case BusPhase::DOOR_CLOSING:
            phase_ = BusPhase::DEPARTING;
            phase_duration_ = 5.0f + rand_uniform() * 3.0f;
            break;
        case BusPhase::DEPARTING:
            phase_ = BusPhase::CRUISING;
            phase_duration_ = 8.0f + rand_uniform() * 15.0f;
            break;
        case BusPhase::CRUISING:
            phase_ = BusPhase::ARRIVING;
            phase_duration_ = 5.0f + rand_uniform() * 3.0f;
            break;
        case BusPhase::ARRIVING:
            phase_ = BusPhase::DOOR_OPENING;
            phase_duration_ = 2.0f + rand_uniform() * 1.0f;
            break;
        case BusPhase::DOOR_OPENING:
            phase_ = BusPhase::DOOR_OPEN;
            phase_duration_ = 20.0f + rand_uniform() * 40.0f; // 20-60s at stop
            break;
    }
    phase_timer_ = 0;
}

void BusMotion::tick(float dt_s) {
    elapsed_s_ += dt_s;
    phase_timer_ += dt_s;

    if (phase_timer_ >= phase_duration_) {
        advance_phase();
    }

    float t = phase_timer_ / std::max(phase_duration_, 0.01f); // normalized [0..1]

    // --- Linear acceleration based on phase ---
    switch (phase_) {
        case BusPhase::ARRIVING:
            // Braking: smooth deceleration -1.5 to 0 m/s^2
            linear_accel_ = -1.5f * (1.0f - t);
            break;
        case BusPhase::DEPARTING:
            // Acceleration: 0 to 1.0 m/s^2
            linear_accel_ = 1.0f * std::min(t * 2.0f, 1.0f);
            break;
        case BusPhase::CRUISING:
            linear_accel_ = 0;
            break;
        default: // stopped phases
            linear_accel_ = 0;
            break;
    }

    // --- Engine vibration ---
    float rpm = engine_rpm_;
    if (phase_ == BusPhase::DEPARTING || phase_ == BusPhase::CRUISING) {
        rpm = 1200.0f + 600.0f * t; // higher RPM when driving
    }
    float hz1 = rpm / 60.0f;         // fundamental (11.7 Hz at idle)
    float hz2 = hz1 * 2.0f;          // 2nd harmonic
    vib_phase_1_ += hz1 * 2.0f * (float)M_PI * dt_s;
    vib_phase_2_ += hz2 * 2.0f * (float)M_PI * dt_s;

    // Vibration amplitude: idle ~0.03g, driving ~0.05g
    float vib_amp = (phase_ == BusPhase::DOOR_OPEN || phase_ == BusPhase::DOOR_OPENING ||
                     phase_ == BusPhase::DOOR_CLOSING) ? 0.03f : 0.05f;

    // --- Suspension spring-damper ---
    float target_deflect = total_load_kg_ * 0.05f; // 0.05mm per kg load
    float spring_force = -susp_stiffness_ * (susp_deflection_ - target_deflect);
    float damp_force = -susp_damping_ * susp_velocity_;
    susp_velocity_ += (spring_force + damp_force) * dt_s;
    susp_deflection_ += susp_velocity_ * dt_s;

    // --- Tilt convergence ---
    float tilt_rate = 0.5f; // rad/s convergence
    roll_rad_  += (roll_target_ - roll_rad_)   * tilt_rate * dt_s;
    pitch_rad_ += (pitch_target_ - pitch_rad_) * tilt_rate * dt_s;
}

ImuSample BusMotion::sample() const {
    ImuSample s{};

    // Gravity vector in world frame (0, 0, -9.81) pointing down
    // Camera is mounted looking down with slight pitch
    // Camera frame: X=right, Y=forward, Z=down (optical axis)
    // Gravity in camera frame when perfectly vertical: (0, 0, 9.81)
    float g = 9.81f;

    // Apply bus tilt (roll and pitch affect gravity direction in camera frame)
    float gr_x = g * std::sin(roll_rad_);
    float gr_y = g * std::sin(pitch_rad_);
    float gr_z = g * std::cos(roll_rad_) * std::cos(pitch_rad_);

    // Accelerometer = gravity + linear + vibration + road noise
    s.accel_x = gr_x;
    s.accel_y = gr_y + linear_accel_; // forward acceleration in Y
    s.accel_z = gr_z;

    // Engine vibration (primarily vertical → Z axis)
    float vib_amp = (phase_ == BusPhase::DOOR_OPEN || phase_ == BusPhase::DOOR_OPENING ||
                     phase_ == BusPhase::DOOR_CLOSING) ? 0.3f : 0.5f; // m/s^2
    s.accel_z += vib_amp * std::sin(vib_phase_1_) * 0.7f;
    s.accel_z += vib_amp * std::sin(vib_phase_2_) * 0.3f;
    s.accel_x += vib_amp * 0.15f * std::sin(vib_phase_1_ * 1.3f); // cross-axis coupling

    // Suspension bounce effect
    s.accel_z += susp_velocity_ * 0.001f; // convert mm/s to small acceleration

    // Road surface noise (broadband, only when moving)
    // Since we use const, we can't call rand_normal(). Use deterministic noise.
    float noise_t = elapsed_s_;
    float road_noise = 0;
    if (phase_ == BusPhase::CRUISING || phase_ == BusPhase::DEPARTING || phase_ == BusPhase::ARRIVING) {
        // Pseudo-random from time (poor man's noise, but deterministic)
        road_noise = 0.3f * std::sin(noise_t * 37.1f) * std::sin(noise_t * 83.7f);
    }
    s.accel_z += road_noise;

    // Gyroscope: rotation rates from tilt changes + vibration coupling
    float roll_rate = (roll_target_ - roll_rad_) * 0.5f;
    float pitch_rate = (pitch_target_ - pitch_rad_) * 0.5f;

    s.gyro_x = roll_rate;  // roll around X
    s.gyro_y = pitch_rate;  // pitch around Y
    s.gyro_z = 0;           // yaw (turning, only when cruising)

    // Add gyro noise (~0.01 rad/s for BMI055)
    float gyro_noise = 0.01f * std::sin(noise_t * 127.3f);
    s.gyro_x += gyro_noise;
    s.gyro_y += gyro_noise * 0.7f;

    // Temperature: ~35-45°C inside bus camera housing
    s.temperature_c = 38.0f + 2.0f * std::sin(elapsed_s_ * 0.001f);

    return s;
}
