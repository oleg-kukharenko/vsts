#pragma once
// passenger_manager.hpp — spawn/despawn, route model, crowd dynamics

#include "passenger.hpp"
#include "trajectory.hpp"
#include "scene.hpp"
#include "ground_truth.hpp"
#include <vector>
#include <cstdint>

// --- Continuous flow mode (legacy scenarios) ---

struct FlowPhase {
    float time_sec;
    float duration_sec;
    float in_ppm;      // inbound passengers per minute
    float out_ppm;     // outbound passengers per minute
    float group_prob;  // probability of group (2-4 pax)
};

struct ScenarioConfig {
    float duration_sec = 1200.0f;
    bool  loop = true;
    std::vector<FlowPhase> phases;
};

// --- Route mode (realistic bus route with stops) ---

struct RouteStop {
    int   pax_out;       // passengers exiting at this stop
    int   pax_in;        // passengers entering at this stop
    float dwell_sec;     // max door-open time
    float group_prob;    // group probability for entering passengers
    float travel_sec;    // travel time BEFORE this stop (0 = use RouteConfig::travel_sec)
};

struct RouteConfig {
    std::vector<RouteStop> stops;
    float travel_sec;    // travel time between stops (seconds)
    bool  loop;          // repeat route endlessly
};

enum class RoutePhase : uint8_t {
    TRAVELING = 0,
    AT_STOP   = 1
};

// ================================================================

class PassengerManager {
public:
    void init(const SceneConfig& scene,
              const PassengerRanges& adult_ranges,
              const PassengerRanges& child_ranges,
              float child_prob,
              float min_spacing_mm,
              float infant_prob = 0.06f);

    // Continuous flow mode
    void set_scenario(const ScenarioConfig& scenario);

    // Route mode (overrides scenario)
    void set_route(const RouteConfig& route);

    // Advance simulation by dt seconds
    void tick(float dt_s);

    // Fill ground truth for current frame
    void fill_ground_truth(GroundTruthFrame& gt, uint32_t frame_num, uint64_t timestamp_us) const;

    const std::vector<Passenger>& passengers() const { return passengers_; }

    uint32_t total_in()  const { return total_in_; }
    uint32_t total_out() const { return total_out_; }

    // Route info
    bool       is_route_mode()  const { return route_mode_; }
    int        salon_count()    const { return (int)total_in_ - (int)total_out_; }
    int        current_stop()   const { return current_stop_ + 1; } // 1-based
    int        total_stops()    const { return route_mode_ ? (int)route_.stops.size() : 0; }
    RoutePhase route_phase()    const { return route_phase_; }

private:
    SceneConfig      scene_cfg_;
    PassengerRanges  adult_ranges_;
    PassengerRanges  child_ranges_;
    float            child_prob_     = 0.15f;
    float            infant_prob_    = 0.06f;
    float            min_spacing_mm_ = 350.0f;

    std::vector<Passenger> passengers_;
    uint32_t next_id_   = 1;
    uint32_t total_in_  = 0;
    uint32_t total_out_ = 0;

    // --- Continuous flow mode ---
    ScenarioConfig   scenario_;
    float elapsed_s_        = 0;
    float next_in_spawn_s_  = 0;
    float next_out_spawn_s_ = 0;

    void tick_flow(float dt_s);
    void get_current_rates(float time_s, float& in_ppm, float& out_ppm, float& group_prob) const;

    // --- Route mode ---
    bool        route_mode_     = false;
    RouteConfig route_;
    RoutePhase  route_phase_    = RoutePhase::TRAVELING;
    int         current_stop_   = -1;  // 0-based index (-1 = not started)
    float       route_timer_    = 0;

    // Stop spawning state
    int   stop_actual_out_ = 0;    // pax_out capped to salon_count
    int   out_spawned_     = 0;
    int   in_spawned_      = 0;
    float next_out_spawn_  = 0;
    float next_in_spawn_   = 999.0f;
    bool  out_complete_    = false;
    bool  in_started_      = false;
    bool  in_complete_     = false;

    void tick_route(float dt_s);
    void arrive_at_stop();

    // Absolute timing for DRM-synchronized routes
    std::vector<float> stop_abs_open_;    // elapsed_s when doors open
    std::vector<float> stop_abs_close_;   // elapsed_s when doors close

    // --- Shared ---
    void spawn(uint8_t direction, float group_prob);
    void apply_avoidance_steering(float dt_s);  // anticipatory lateral dodge
    void apply_crowd_dynamics(float dt_s);       // hard collision resolution
    void apply_obstacle_avoidance();             // push away from poles/door frames
    void clamp_to_scene(Passenger& p);           // enforce scene boundaries
    float crowd_speed_factor(const Passenger& p) const;
    int count_nearby(float x, float y, float radius_mm) const;
    bool in_door_zone(float y) const;
};
