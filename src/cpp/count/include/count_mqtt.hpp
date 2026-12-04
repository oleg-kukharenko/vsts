#pragma once
// count_mqtt.hpp — MQTT publisher for passenger counting stats + DRM registration

#include "line_counter.hpp"
#include "gt_validator.hpp"
#include <cstdint>
#include <string>
#include <atomic>
#include <thread>

struct mosquitto; // forward decl

struct CountingState {
    uint32_t frame_number = 0;
    uint64_t timestamp_us = 0;

    // Our counts
    uint32_t total_in = 0;
    uint32_t total_out = 0;
    int32_t  salon_count = 0;

    // GT counts
    uint32_t gt_total_in = 0;
    uint32_t gt_total_out = 0;
    int32_t  gt_salon_count = 0;

    // Pipeline metrics
    float    detection_rate = 0;
    float    accuracy = 1.0f;       // counting accuracy (0..1)
    int      blob_count = 0;
    int      track_count = 0;
    int      in_error = 0;
    int      out_error = 0;
    float    fps = 0;

    // Error attribution: seq_nums of erroneous crossings
    std::vector<uint32_t> error_ids;

    // Active tracks for visualization (x_mm, y_mm, id, counted, direction)
    struct TrackInfo {
        uint32_t id;
        float    x_mm, y_mm;
        bool     counted;
        uint8_t  direction;  // 0=unknown, 1=IN, 2=OUT
        int      pixel_count;
    };
    std::vector<TrackInfo> tracks;
    float line_y_mm = 0;  // counting line position for visualization
};

struct MqttConfig {
    std::string host      = "localhost";  // overridden by MQTT_HOST env
    int         port      = 1884;         // overridden by MQTT_PORT env
    std::string device_id;          // from MQTT_DEVICE_ID env or hostname
    std::string client_id;          // auto-generated if empty
    float       publish_interval_s = 0.066f; // publish every frame (~15 Hz)
};

class CountMqttPublisher {
public:
    ~CountMqttPublisher();

    bool init(const MqttConfig& cfg);
    void stop();

    // Call from main loop to update current state
    void update_state(const CountingState& state);

    // Call from main loop to check if it's time to publish
    void tick();

    bool connected() const { return connected_; }

private:
    MqttConfig cfg_;
    struct mosquitto* mosq_ = nullptr;
    bool connected_ = false;

    CountingState state_;
    std::string topic_state_;       // telemetry/<device_id>/counting/state
    std::string topic_events_;      // telemetry/<device_id>/counting/events

    uint64_t last_publish_us_ = 0;

    void publish_state();
    void publish_event(const char* direction, uint32_t track_id);
};
