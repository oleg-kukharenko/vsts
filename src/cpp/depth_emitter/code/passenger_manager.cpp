#include "passenger_manager.hpp"
#include <random>
#include <cmath>
#include <algorithm>

static thread_local std::mt19937 g_rng{std::random_device{}()};

static float rand_range(float lo, float hi) {
    return std::uniform_real_distribution<float>(lo, hi)(g_rng);
}

static float exponential_sample(float rate) {
    if (rate <= 0) return 1e9f;
    return std::exponential_distribution<float>(rate)(g_rng);
}

// ================================================================
// Init / common
// ================================================================

void PassengerManager::init(const SceneConfig& scene,
                             const PassengerRanges& adult_ranges,
                             const PassengerRanges& child_ranges,
                             float child_prob,
                             float min_spacing_mm,
                             float infant_prob) {
    scene_cfg_      = scene;
    adult_ranges_   = adult_ranges;
    child_ranges_   = child_ranges;
    child_prob_     = child_prob;
    infant_prob_    = infant_prob;
    min_spacing_mm_ = min_spacing_mm;
    passengers_.clear();
    passengers_.reserve(64);
    next_id_  = 1;
    total_in_ = total_out_ = 0;
    elapsed_s_ = 0;
    route_mode_ = false;
}

void PassengerManager::spawn(uint8_t direction, float group_prob) {
    // Realistic: bus door is narrow, passengers enter one by one.
    // Groups of 2 (pairs) are common, 3 is rare. No larger groups through a single door.
    int group_size = 1;
    if (rand_range(0, 1) < group_prob) {
        group_size = (int)rand_range(2.0f, 3.99f); // pairs or trios
    }

    for (int i = 0; i < group_size; i++) {
        Passenger p{};
        p.id = next_id_++;
        p.params = generate_passenger_params(adult_ranges_, child_ranges_, child_prob_, infant_prob_);
        p.direction = direction;
        p.active = true;
        p.crossed = false;
        p.counted = false;
        p.waypoint_idx = 0;
        p.segment_progress = 0;
        p.phase = rand_range(0, (float)(2.0 * M_PI));

        if (direction == 0) { // IN
            p.waypoints = generate_trajectory_in(
                scene_cfg_.door_width_mm, scene_cfg_.door_offset_x,
                scene_cfg_.door_center_y, scene_cfg_.exterior_y_min,
                scene_cfg_.interior_y_max, scene_cfg_.platform_width_mm);
        } else { // OUT
            p.waypoints = generate_trajectory_out(
                scene_cfg_.door_width_mm, scene_cfg_.door_offset_x,
                scene_cfg_.door_center_y, scene_cfg_.exterior_y_min,
                scene_cfg_.interior_y_max, scene_cfg_.platform_width_mm);
        }

        if (!p.waypoints.empty()) {
            p.x_mm = p.waypoints[0].x;
            p.y_mm = p.waypoints[0].y;

            // Group members stagger behind the leader in Y (not side-by-side)
            if (i > 0) {
                float y_offset = (direction == 0) ? -rand_range(400, 700) * i
                                                   : rand_range(400, 700) * i;
                p.y_mm += y_offset;
                p.x_mm += rand_range(-150, 150);
            }
        }

        passengers_.push_back(std::move(p));
    }
}

bool PassengerManager::in_door_zone(float y) const {
    float door_y = scene_cfg_.door_center_y;
    return y > (door_y - 400.0f) && y < (door_y + 600.0f);
}

int PassengerManager::count_nearby(float x, float y, float radius_mm) const {
    float r2 = radius_mm * radius_mm;
    int count = 0;
    for (auto& p : passengers_) {
        if (!p.active) continue;
        float dx = p.x_mm - x;
        float dy = p.y_mm - y;
        if (dx * dx + dy * dy < r2) count++;
    }
    return count; // includes self
}

float PassengerManager::crowd_speed_factor(const Passenger& p) const {
    int nearby = count_nearby(p.x_mm, p.y_mm, 500.0f) - 1;

    // Additive slowdown: each neighbor subtracts from speed
    float factor = 1.0f - std::min(nearby * 0.12f, 0.55f);

    // Door bottleneck: extra slowdown proportional to door zone density
    if (in_door_zone(p.y_mm)) {
        int door_crowd = count_nearby(p.x_mm, p.y_mm, 700.0f) - 1;
        float door_penalty = std::min(door_crowd * 0.06f, 0.35f);
        factor -= door_penalty;
    }

    // Counter-flow friction
    bool has_counterflow = false;
    for (auto& other : passengers_) {
        if (!other.active || other.id == p.id) continue;
        float dx = other.x_mm - p.x_mm;
        float dy = other.y_mm - p.y_mm;
        float d2 = dx * dx + dy * dy;
        if (d2 < 450.0f * 450.0f && other.direction != p.direction) {
            has_counterflow = true;
            break;
        }
    }
    if (has_counterflow) {
        factor -= in_door_zone(p.y_mm) ? 0.25f : 0.10f;
    }

    return std::max(factor, 0.15f);
}

void PassengerManager::apply_avoidance_steering(float dt_s) {
    // Anticipatory avoidance: passengers see oncoming traffic and steer
    // laterally BEFORE collision. Mimics real human behavior —
    // people adjust trajectory 1-2 body-widths before meeting.

    constexpr float LOOKAHEAD_MM   = 800.0f;   // detection range
    constexpr float STEER_STRENGTH = 200.0f;   // mm/s lateral speed
    constexpr float MIN_LATERAL_GAP = 300.0f;   // start steering when closer than this in X

    for (size_t i = 0; i < passengers_.size(); i++) {
        auto& pi = passengers_[i];
        if (!pi.active) continue;

        float steer_x = 0;

        for (size_t j = 0; j < passengers_.size(); j++) {
            if (i == j) continue;
            auto& pj = passengers_[j];
            if (!pj.active) continue;

            // Only steer for counter-flow (opposite direction)
            if (pi.direction == pj.direction) continue;

            float dx = pj.x_mm - pi.x_mm;
            float dy = pj.y_mm - pi.y_mm;
            float dist = std::sqrt(dx * dx + dy * dy);

            if (dist > LOOKAHEAD_MM || dist < 1.0f) continue;

            // Check if actually approaching (Y gap closing based on direction)
            bool approaching = false;
            if (pi.direction == 0) { // IN: moving +Y
                approaching = (pj.y_mm > pi.y_mm); // other is ahead
            } else { // OUT: moving -Y
                approaching = (pj.y_mm < pi.y_mm);
            }
            if (!approaching) continue;

            // Lateral gap — if already well separated in X, no need to steer
            float abs_dx = std::abs(dx);
            if (abs_dx > MIN_LATERAL_GAP + min_spacing_mm_ * 0.5f) continue;

            // Steer to the right of movement direction (convention: keep right)
            // IN passengers (moving +Y): steer towards -X (their right)
            // OUT passengers (moving -Y): steer towards +X (their right)
            float steer_dir = (pi.direction == 0) ? -1.0f : 1.0f;

            // If the other passenger is already to our left, steer right (and vice versa)
            // This prevents both choosing the same side
            if (dx > 0) {
                steer_dir = -1.0f;  // other is to our right → we go left
            } else {
                steer_dir = 1.0f;   // other is to our left → we go right
            }

            // Strength fades with distance (stronger when closer)
            float proximity = 1.0f - dist / LOOKAHEAD_MM;
            steer_x += steer_dir * STEER_STRENGTH * proximity * dt_s;
        }

        // Clamp steer — don't push outside visible camera area
        float head_depth = scene_cfg_.camera_height_mm - pi.params.height_mm;
        if (head_depth < 100.0f) head_depth = 100.0f;
        float x_limit = scene_cfg_.visible_x_max(head_depth, pi.params.head_radius_mm * 1.15f);
        float max_steer = std::max(0.0f, x_limit - std::abs(pi.x_mm));
        if (std::abs(steer_x) > max_steer) {
            steer_x = (steer_x > 0) ? max_steer : -max_steer;
        }
        pi.x_mm += steer_x;
    }
}

void PassengerManager::clamp_to_scene(Passenger& p) {
    float head_depth = scene_cfg_.camera_height_mm - p.params.height_mm;
    if (head_depth < 100.0f) head_depth = 100.0f;
    float head_r = p.params.head_radius_mm;

    float x_max = scene_cfg_.visible_x_max(head_depth, head_r);
    float half_plat = scene_cfg_.platform_width_mm / 2.0f;
    float x_limit = std::min(x_max, half_plat);

    // === CORRIDOR CONSTRAINT ===
    // Physical layout: door opening (1200mm) + handrail poles define a corridor.
    // The poles are the narrower bottleneck. ALL passengers must pass between poles.
    // Gap between pole and door frame is impassable (~125mm).

    // Find pole gap (the tightest passage constraint)
    float pole_half_gap = x_limit;
    float pole_y = 0;
    for (auto& obs : scene_cfg_.obstacles) {
        if (obs.type == Obstacle::POLE) {
            float inner = std::abs(obs.x_mm) - obs.radius_mm - head_r;
            if (inner < pole_half_gap) {
                pole_half_gap = inner;
                pole_y = obs.y_mm;
            }
        }
    }

    // Door opening constraint
    float door_half_w = scene_cfg_.door_width_mm / 2.0f - head_r;

    // The corridor width is the tighter of door and pole gap
    float corridor_half_w = std::min(door_half_w, pole_half_gap);
    if (corridor_half_w < 50.0f) corridor_half_w = 50.0f;

    // Corridor applies from exterior through door through poles.
    // Past the poles, gradually widen to full platform width.
    float corridor_y_end = pole_y + 400.0f;

    if (p.y_mm <= corridor_y_end) {
        // In corridor: strict X limit
        x_limit = std::min(x_limit, corridor_half_w);
    } else {
        // Past corridor: linearly widen over 500mm
        float t = std::min((p.y_mm - corridor_y_end) / 500.0f, 1.0f);
        float wide = x_limit;
        x_limit = corridor_half_w + t * (wide - corridor_half_w);
    }

    p.x_mm = std::max(-x_limit, std::min(x_limit, p.x_mm));

    // Y: passengers can exit through top/bottom (spawn/despawn zones)
    float y_min = scene_cfg_.exterior_y_min - 200.0f;
    float y_max = scene_cfg_.interior_y_max + 200.0f;
    p.y_mm = std::max(y_min, std::min(y_max, p.y_mm));
}

void PassengerManager::apply_obstacle_avoidance() {
    // Push passengers away from static obstacles (poles, door frames).
    constexpr float BODY_RADIUS = 200.0f;

    for (auto& p : passengers_) {
        if (!p.active) continue;

        for (auto& obs : scene_cfg_.obstacles) {
            if (obs.type == Obstacle::POLE) {
                float dx = p.x_mm - obs.x_mm;
                float dy = p.y_mm - obs.y_mm;
                float d = std::sqrt(dx * dx + dy * dy);
                float min_dist = obs.radius_mm + BODY_RADIUS;
                if (d < min_dist && d > 0.1f) {
                    float push = min_dist - d;
                    p.x_mm += (dx / d) * push;
                    p.y_mm += (dy / d) * push;
                }
            } else if (obs.type == Obstacle::DOOR_FRAME || obs.type == Obstacle::CABIN) {
                float ox = obs.x_mm, oy = obs.y_mm;
                float hw = obs.width_mm / 2.0f + BODY_RADIUS;
                float hd = obs.depth_mm / 2.0f + BODY_RADIUS;

                float dx = p.x_mm - ox;
                float dy = p.y_mm - oy;

                if (std::abs(dx) < hw && std::abs(dy) < hd) {
                    float overlap_x = hw - std::abs(dx);
                    float overlap_y = hd - std::abs(dy);
                    if (overlap_x < overlap_y) {
                        p.x_mm += (dx > 0 ? overlap_x : -overlap_x);
                    } else {
                        p.y_mm += (dy > 0 ? overlap_y : -overlap_y);
                    }
                }
            }
        }
    }
}

void PassengerManager::apply_crowd_dynamics(float dt_s) {
    // Hard collision resolution: passengers CANNOT overlap or pass through each other.
    // Iterative projection — resolve all overlaps until none remain.
    constexpr int MAX_ITERS = 20;
    for (int iter = 0; iter < MAX_ITERS; iter++) {
        bool any_overlap = false;

        for (size_t i = 0; i < passengers_.size(); i++) {
            if (!passengers_[i].active) continue;
            for (size_t j = i + 1; j < passengers_.size(); j++) {
                if (!passengers_[j].active) continue;

                float dx = passengers_[j].x_mm - passengers_[i].x_mm;
                float dy = passengers_[j].y_mm - passengers_[i].y_mm;
                float d2 = dx * dx + dy * dy;

                float spacing = min_spacing_mm_;
                float spacing_sq = spacing * spacing;

                if (d2 < spacing_sq) {
                    any_overlap = true;
                    float d = (d2 > 1.0f) ? std::sqrt(d2) : 1.0f;
                    float overlap = spacing - d;

                    // Moderate resolution: 60% of overlap per iteration
                    float resolve = (overlap / d) * 0.6f;

                    // Balanced X/Y resolution
                    float rx = dx * resolve;
                    float ry = dy * resolve * 0.4f;

                    // Counter-flow: gentle lateral push
                    if (passengers_[i].direction != passengers_[j].direction) {
                        float nx = -dy / d;  // perpendicular
                        float lateral = overlap * 0.2f;
                        passengers_[i].x_mm += nx * lateral;
                        passengers_[j].x_mm -= nx * lateral;
                        ry *= 0.3f;
                    }

                    passengers_[i].x_mm -= rx;
                    passengers_[i].y_mm -= ry;
                    passengers_[j].x_mm += rx;
                    passengers_[j].y_mm += ry;
                }
            }
        }

        // Clamp + obstacle avoidance after each iteration
        for (auto& p : passengers_) {
            if (!p.active) continue;
            clamp_to_scene(p);
        }
        apply_obstacle_avoidance();

        if (!any_overlap) break;
    }
}

// ================================================================
// Tick: dispatch to flow or route mode
// ================================================================

void PassengerManager::tick(float dt_s) {
    if (route_mode_) {
        tick_route(dt_s);
    } else {
        tick_flow(dt_s);
    }
}

// ================================================================
// Ground truth
// ================================================================

void PassengerManager::fill_ground_truth(GroundTruthFrame& gt, uint32_t frame_num, uint64_t timestamp_us) const {
    gt.magic = GT_FRAME_MAGIC;
    gt.frame_number = frame_num;
    gt.timestamp_us = timestamp_us;
    gt.total_in  = total_in_;
    gt.total_out = total_out_;
    gt.salon_count  = (int32_t)total_in_ - (int32_t)total_out_;
    gt.current_stop = route_mode_ ? (uint8_t)(current_stop_ + 1) : 0;
    gt.total_stops  = route_mode_ ? (uint8_t)route_.stops.size() : 0;
    gt.route_phase  = (uint8_t)route_phase_;
    gt.reserved2    = 0;

    int count = 0;
    for (auto& p : passengers_) {
        if (!p.active || count >= GT_MAX_PASSENGERS) break;

        auto& g = gt.passengers[count];
        g.id = p.id;
        g.x_mm = p.x_mm;
        g.y_mm = p.y_mm;

        float camera_h = scene_cfg_.camera_height_mm;
        float bob = p.params.head_bob_amp_mm * std::sin(p.phase);
        g.head_depth_mm = camera_h - p.params.height_mm + bob;
        g.speed_ms = p.params.walk_speed_ms;

        if (p.waypoint_idx < (int)p.waypoints.size() - 1) {
            Vec2 dir = p.waypoints[p.waypoint_idx + 1] - p.waypoints[p.waypoint_idx];
            g.heading_rad = std::atan2(dir.y, dir.x);
        } else {
            g.heading_rad = 0;
        }

        g.direction = p.direction;
        g.is_child = p.params.is_child ? 1 : 0;
        g.crossed_line = p.crossed ? 1 : 0;
        g.has_infant = p.params.has_infant ? 1 : 0;

        count++;
    }
    gt.passenger_count = count;
}

// ================================================================
// Continuous flow mode (legacy scenarios)
// ================================================================

void PassengerManager::set_scenario(const ScenarioConfig& scenario) {
    route_mode_ = false;
    scenario_ = scenario;
    elapsed_s_ = 0;

    float in_ppm, out_ppm, gp;
    get_current_rates(0, in_ppm, out_ppm, gp);

    float in_mean  = (in_ppm > 0)  ? 60.0f / in_ppm  : 1e9f;
    float out_mean = (out_ppm > 0) ? 60.0f / out_ppm : 1e9f;
    next_in_spawn_s_  = rand_range(0, std::min(in_mean, 1.0f));
    next_out_spawn_s_ = rand_range(0, std::min(out_mean, 1.5f));
}

void PassengerManager::get_current_rates(float time_s, float& in_ppm, float& out_ppm, float& group_prob) const {
    in_ppm = 0; out_ppm = 0; group_prob = 0;

    float t = time_s;
    if (scenario_.loop && scenario_.duration_sec > 0) {
        t = std::fmod(t, scenario_.duration_sec);
    } else if (t > scenario_.duration_sec) {
        return;
    }

    for (auto& ph : scenario_.phases) {
        if (t >= ph.time_sec && t < ph.time_sec + ph.duration_sec) {
            in_ppm = ph.in_ppm; out_ppm = ph.out_ppm; group_prob = ph.group_prob;
            return;
        }
    }

    if (!scenario_.phases.empty()) {
        auto& last = scenario_.phases.back();
        in_ppm = last.in_ppm; out_ppm = last.out_ppm; group_prob = last.group_prob;
    }
}

void PassengerManager::tick_flow(float dt_s) {
    elapsed_s_ += dt_s;

    float in_ppm, out_ppm, group_prob;
    get_current_rates(elapsed_s_, in_ppm, out_ppm, group_prob);

    // Spawn inbound
    next_in_spawn_s_ -= dt_s;
    while (next_in_spawn_s_ <= 0 && in_ppm > 0) {
        spawn(0, group_prob);
        next_in_spawn_s_ += exponential_sample(in_ppm / 60.0f);
    }

    // Spawn outbound
    next_out_spawn_s_ -= dt_s;
    while (next_out_spawn_s_ <= 0 && out_ppm > 0) {
        spawn(1, group_prob);
        next_out_spawn_s_ += exponential_sample(out_ppm / 60.0f);
    }

    // Move passengers with crowd-aware speed
    float counting_y = scene_cfg_.counting_line_y;

    // Save old Y positions for counting AFTER crowd dynamics
    struct OldState { float old_y; bool was_alive; };
    std::vector<OldState> old_states(passengers_.size());

    for (size_t i = 0; i < passengers_.size(); i++) {
        auto& p = passengers_[i];
        old_states[i] = {p.y_mm, true};
        if (!p.active) continue;

        float speed_factor = crowd_speed_factor(p);
        float effective_speed = p.params.walk_speed_ms * speed_factor;

        float heading = 0;

        bool alive = advance_along_waypoints(
            p.waypoints, p.waypoint_idx, p.segment_progress,
            effective_speed, dt_s, p.x_mm, p.y_mm, heading);

        p.phase += p.params.head_bob_freq_hz * 2.0f * (float)M_PI * dt_s * speed_factor;
        p.elapsed_s += dt_s;

        if (!alive) {
            p.active = false;
            old_states[i].was_alive = false;
        }
    }

    apply_avoidance_steering(dt_s);
    apply_obstacle_avoidance();
    apply_crowd_dynamics(dt_s);

    // Counting check AFTER crowd dynamics
    for (size_t i = 0; i < passengers_.size(); i++) {
        auto& p = passengers_[i];
        if (p.counted) continue;
        float old_y = old_states[i].old_y;

        p.crossed = false;
        if (p.direction == 0 && old_y <= counting_y && p.y_mm > counting_y) {
            p.crossed = true; p.counted = true; total_in_++;
        } else if (p.direction == 1 && old_y >= counting_y && p.y_mm < counting_y) {
            p.crossed = true; p.counted = true; total_out_++;
        }

        // Safety: if passenger reached end of trajectory without being counted, count now
        if (!old_states[i].was_alive && !p.counted) {
            p.counted = true;
            if (p.direction == 0) total_in_++;
            else                  total_out_++;
        }
    }

    passengers_.erase(
        std::remove_if(passengers_.begin(), passengers_.end(),
                        [](const Passenger& p) { return !p.active; }),
        passengers_.end());
}

// ================================================================
// Route mode (10 stops, realistic bus route)
// ================================================================

void PassengerManager::set_route(const RouteConfig& route) {
    route_mode_ = true;
    route_ = route;
    route_phase_ = RoutePhase::TRAVELING;
    current_stop_ = -1;
    route_timer_ = 0;
    elapsed_s_ = 0;

    // Pre-compute absolute door_open / door_close times for each stop.
    // This eliminates drift: phase transitions use absolute elapsed time
    // instead of relative timers that accumulate error.
    stop_abs_open_.clear();
    stop_abs_close_.clear();
    float t = 0;
    for (size_t i = 0; i < route_.stops.size(); i++) {
        float travel = route_.stops[i].travel_sec;
        if (travel <= 0) travel = route_.travel_sec;
        t += travel;
        stop_abs_open_.push_back(t);
        t += route_.stops[i].dwell_sec;
        stop_abs_close_.push_back(t);
    }

    // Legacy routes (no per-stop travel_sec): arrive at first stop in ~3s
    if (!route.stops.empty() && route.stops[0].travel_sec <= 0)
        route_timer_ = route_.travel_sec - 3.0f;
}

void PassengerManager::arrive_at_stop() {
    current_stop_++;
    if (current_stop_ >= (int)route_.stops.size()) {
        if (route_.loop) {
            current_stop_ = 0;
            // Do NOT reset total_in_/total_out_ — they must accumulate
            // across route cycles so GT validation stays consistent.
        } else {
            route_phase_ = RoutePhase::TRAVELING;
            route_timer_ = 0;
            return;
        }
    }

    route_phase_ = RoutePhase::AT_STOP;
    route_timer_ = 0;

    auto& stop = route_.stops[current_stop_];

    // Limit exits to actual salon occupancy
    int actual_out = std::min(stop.pax_out, salon_count());
    if (actual_out < 0) actual_out = 0;
    stop_actual_out_ = actual_out;

    out_spawned_  = 0;
    in_spawned_   = 0;
    out_complete_ = (actual_out <= 0);
    in_started_   = (actual_out <= 0); // if nobody exits, start entering immediately
    in_complete_  = (stop.pax_in <= 0);

    // First exit spawn after small delay
    next_out_spawn_ = 0.3f;

    // If entering starts immediately (no one to exit), set short delay
    if (in_started_ && !in_complete_) {
        next_in_spawn_ = rand_range(0.3f, 1.0f);
    } else {
        next_in_spawn_ = 999.0f; // will be set when in_started_ flips via overlap
    }
}

void PassengerManager::tick_route(float dt_s) {
    elapsed_s_ += dt_s;
    route_timer_ += dt_s;

    // --- Phase transitions (absolute timing for DRM-synchronized routes) ---
    if (route_phase_ == RoutePhase::TRAVELING) {
        int next_idx = current_stop_ + 1;

        // Route end handling
        if (next_idx >= (int)route_.stops.size()) {
            if (route_.loop) {
                float route_dur = stop_abs_close_.empty() ? 0 : stop_abs_close_.back();
                if (route_dur > 0 && elapsed_s_ >= route_dur) {
                    elapsed_s_ -= route_dur;
                    current_stop_ = -1;
                    next_idx = 0;
                }
            } else {
                // Route finished — remove stragglers
                passengers_.erase(
                    std::remove_if(passengers_.begin(), passengers_.end(),
                                    [](const Passenger& p) { return !p.active; }),
                    passengers_.end());
                return;
            }
        }

        // Absolute time: arrive at next stop when elapsed >= door_open time
        bool use_abs = !stop_abs_open_.empty() && next_idx < (int)stop_abs_open_.size();
        bool should_arrive = use_abs
            ? (elapsed_s_ >= stop_abs_open_[next_idx])
            : (route_timer_ >= route_.travel_sec);  // legacy fallback

        if (should_arrive) {
            arrive_at_stop();
            // Fall through to AT_STOP logic below
        } else {
            // Still traveling — remove inactive passengers
            passengers_.erase(
                std::remove_if(passengers_.begin(), passengers_.end(),
                                [](const Passenger& p) { return !p.active; }),
                passengers_.end());
            return;
        }
    }

    // --- AT_STOP ---
    auto& stop = route_.stops[current_stop_];

    // Adaptive spawn interval: fit all passengers within dwell time.
    // pace = dwell / total_passengers → spawn interval = 50-70% of pace, clamped [1.0, 4.0]
    float total_pax = (float)(stop_actual_out_ + stop.pax_in);
    float pace = (total_pax > 1) ? stop.dwell_sec / total_pax : 4.0f;
    float spawn_lo = std::max(1.0f, std::min(pace * 0.5f, 2.5f));
    float spawn_hi = std::max(1.2f, std::min(pace * 0.7f, 4.0f));
    if (spawn_lo >= spawn_hi) spawn_hi = spawn_lo + 0.2f;

    // --- Adaptive corridor gate ---
    // Gate width scales with pace: tight stops use narrow gate for throughput,
    // relaxed stops use wide gate for counting accuracy.
    // gate_half = clamp(pace * 100, 150, 600) mm
    float gate_half = std::min(600.0f, std::max(150.0f, pace * 100.0f));

    auto corridor_clear = [&](uint8_t direction) -> bool {
        float door_y = scene_cfg_.door_center_y;
        for (auto& p : passengers_) {
            if (!p.active || p.direction != direction) continue;
            if (p.y_mm > (door_y - gate_half) && p.y_mm < (door_y + gate_half))
                return false;
        }
        return true;
    };

    // 1. Spawn exiting passengers (strictly one by one, corridor-gated)
    if (!out_complete_) {
        next_out_spawn_ -= dt_s;
        if (next_out_spawn_ <= 0 && out_spawned_ < stop_actual_out_ && corridor_clear(1)) {
            spawn(1 /*OUT*/, 0.0f); // no groups — single file
            out_spawned_++;
            if (out_spawned_ >= stop_actual_out_) {
                out_complete_ = true;
            } else {
                next_out_spawn_ = rand_range(spawn_lo, spawn_hi);
            }
        }
    }

    // 2. Start entering after ALL exiting passengers have cleared the corridor.
    //    (Relaxed: don't wait for OUT to fully leave scene — just clear the door zone.)
    if (!in_started_) {
        if (out_complete_ || stop_actual_out_ == 0) {
            bool corridor_free = true;
            float door_y = scene_cfg_.door_center_y;
            for (auto& p : passengers_) {
                if (!p.active || p.direction != 1) continue;
                // OUT still in or above corridor → block IN
                if (p.y_mm > (door_y - gate_half)) {
                    corridor_free = false;
                    break;
                }
            }
            if (corridor_free) {
                in_started_ = true;
                next_in_spawn_ = rand_range(0.5f, 1.0f);
            }
        }
    }

    // 3. Spawn entering passengers (strictly one by one, corridor-gated, no groups)
    if (in_started_ && !in_complete_) {
        next_in_spawn_ -= dt_s;
        if (next_in_spawn_ <= 0 && in_spawned_ < stop.pax_in && corridor_clear(0)) {
            spawn(0 /*IN*/, 0.0f); // no groups — single file
            in_spawned_++;
            if (in_spawned_ >= stop.pax_in) {
                in_complete_ = true;
            } else {
                next_in_spawn_ = rand_range(spawn_lo, spawn_hi);
            }
        }
    }

    // 4. Move all passengers
    float counting_y = scene_cfg_.counting_line_y;

    // Save old Y positions for counting AFTER crowd dynamics
    struct OldState { float old_y; bool was_alive; };
    std::vector<OldState> old_states(passengers_.size());

    for (size_t i = 0; i < passengers_.size(); i++) {
        auto& p = passengers_[i];
        old_states[i] = {p.y_mm, true};
        if (!p.active) continue;

        float speed_factor = crowd_speed_factor(p);
        float effective_speed = p.params.walk_speed_ms * speed_factor;

        float heading = 0;

        bool alive = advance_along_waypoints(
            p.waypoints, p.waypoint_idx, p.segment_progress,
            effective_speed, dt_s, p.x_mm, p.y_mm, heading);

        p.phase += p.params.head_bob_freq_hz * 2.0f * (float)M_PI * dt_s * speed_factor;
        p.elapsed_s += dt_s;

        if (!alive) {
            p.active = false;
            old_states[i].was_alive = false;
        }
    }

    // 4b. Avoidance steering + obstacle avoidance + hard collision resolution
    apply_avoidance_steering(dt_s);
    apply_obstacle_avoidance();
    apply_crowd_dynamics(dt_s);

    // 4c. Counting check AFTER crowd dynamics
    for (size_t i = 0; i < passengers_.size(); i++) {
        auto& p = passengers_[i];
        if (p.counted) continue;
        float old_y = old_states[i].old_y;

        p.crossed = false;
        if (p.direction == 0 && old_y <= counting_y && p.y_mm > counting_y) {
            p.crossed = true; p.counted = true; total_in_++;
        } else if (p.direction == 1 && old_y >= counting_y && p.y_mm < counting_y) {
            p.crossed = true; p.counted = true; total_out_++;
        }

        // Safety: if passenger reached end of trajectory without being counted, count now
        if (!old_states[i].was_alive && !p.counted) {
            p.counted = true;
            if (p.direction == 0) total_in_++;
            else                  total_out_++;
        }
    }

    // Remove inactive
    passengers_.erase(
        std::remove_if(passengers_.begin(), passengers_.end(),
                        [](const Passenger& p) { return !p.active; }),
        passengers_.end());

    // 5. Absolute dwell check: stop spawning when past absolute close time
    bool use_abs = !stop_abs_close_.empty() && current_stop_ < (int)stop_abs_close_.size();
    bool past_close = use_abs
        ? (elapsed_s_ >= stop_abs_close_[current_stop_])
        : (route_timer_ > stop.dwell_sec);  // legacy fallback

    if (past_close) {
        out_complete_ = true;
        in_complete_  = true;
    }

    // 6. Transition to TRAVELING only when ALL of:
    //    (a) all passengers spawned, (b) scene clear, (c) absolute close time reached
    if (out_complete_ && in_complete_ && passengers_.empty() && past_close) {
        route_phase_ = RoutePhase::TRAVELING;
        route_timer_ = 0;
    }
}
