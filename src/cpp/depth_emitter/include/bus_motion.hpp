#pragma once
// bus_motion.hpp — Bus motion/vibration model for IMU simulation
// Primary scenario: bus stopped at stop, doors open, passengers boarding/exiting
// Secondary: bus arrival (braking) and departure (acceleration) phases

#include <cstdint>

struct ImuSample {
    float accel_x, accel_y, accel_z; // m/s^2 in camera frame
    float gyro_x, gyro_y, gyro_z;   // rad/s
    float temperature_c;
};

// Bus phase state machine
enum class BusPhase : uint8_t {
    ARRIVING,       // braking, approaching stop
    DOOR_OPENING,   // doors opening, suspension settling
    DOOR_OPEN,      // passengers boarding/exiting (main phase)
    DOOR_CLOSING,   // doors closing
    DEPARTING,      // accelerating away from stop
    CRUISING,       // steady speed between stops (brief)
};

class BusMotion {
public:
    void init(float imu_rate_hz = 200.0f);

    // Advance by dt seconds. Call at IMU rate (200Hz).
    void tick(float dt_s);

    // Get current IMU sample
    ImuSample sample() const;

    // Notify about passenger boarding/exiting (affects suspension)
    void on_passenger_step(float weight_kg, bool boarding);

    BusPhase phase() const { return phase_; }

    // Force phase externally (route mode controls bus state)
    void force_phase(BusPhase p);

private:
    float imu_rate_ = 200.0f;
    float elapsed_s_ = 0;
    float phase_timer_ = 0;
    float phase_duration_ = 0;

    BusPhase phase_ = BusPhase::DOOR_OPEN;

    // Gravity base (camera mounted looking down, slight pitch)
    // Camera frame: X=right, Y=down(into bus), Z=forward(from camera)
    // When camera looks straight down: gravity = (0, 0, 9.81) in camera Z
    float mount_pitch_rad_ = -1.5f; // ~-86 degrees (nearly straight down)

    // Bus body tilt from loading
    float roll_rad_  = 0;   // side-to-side tilt
    float pitch_rad_ = 0;   // front-back tilt
    float roll_target_  = 0;
    float pitch_target_ = 0;

    // Suspension spring model
    float susp_deflection_ = 0;   // mm, vertical
    float susp_velocity_   = 0;   // mm/s
    float susp_damping_    = 8.0f; // damping ratio
    float susp_stiffness_  = 40.0f; // spring constant

    // Engine vibration
    float vib_phase_1_ = 0; // engine RPM harmonic 1
    float vib_phase_2_ = 0; // engine RPM harmonic 2
    float engine_rpm_   = 700.0f; // idle RPM

    // Driving dynamics (for ARRIVING/DEPARTING phases)
    float linear_accel_ = 0; // m/s^2 forward

    // Passenger loading effect
    float total_load_kg_ = 0;
    float max_load_kg_   = 2000.0f; // fully loaded bus door side

    // Random vibration state
    uint64_t rng_state_[2];
    float rand_normal();
    float rand_uniform();

    void advance_phase();
};
