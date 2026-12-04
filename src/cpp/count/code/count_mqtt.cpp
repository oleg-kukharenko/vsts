#include "count_mqtt.hpp"
#include <mosquitto.h>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <unistd.h>

// Simple JSON builder (no cJSON dependency for C++ module)
static std::string json_counting_state(const CountingState& s) {
    char hdr[512];
    std::snprintf(hdr, sizeof(hdr),
        "{"
        "\"timestamp_us\":%" PRIu64 ","
        "\"frame_number\":%u,"
        "\"total_in\":%u,"
        "\"total_out\":%u,"
        "\"salon_count\":%d,"
        "\"gt_total_in\":%u,"
        "\"gt_total_out\":%u,"
        "\"gt_salon_count\":%d,"
        "\"detection_rate\":%.3f,"
        "\"accuracy\":%.1f,"
        "\"blob_count\":%d,"
        "\"track_count\":%d,"
        "\"in_error\":%d,"
        "\"out_error\":%d,"
        "\"fps\":%.1f,"
        "\"line_y\":%.1f,",
        s.timestamp_us, s.frame_number,
        s.total_in, s.total_out, s.salon_count,
        s.gt_total_in, s.gt_total_out, s.gt_salon_count,
        s.detection_rate * 100.0f, s.accuracy * 100.0f,
        s.blob_count, s.track_count,
        s.in_error, s.out_error,
        s.fps, s.line_y_mm);

    std::string json(hdr);

    // error_ids array
    json += "\"error_ids\":[";
    for (size_t i = 0; i < s.error_ids.size(); i++) {
        if (i > 0) json += ',';
        char tmp[16]; std::snprintf(tmp, sizeof(tmp), "%u", s.error_ids[i]);
        json += tmp;
    }
    json += "],";

    // tracks array: [{id,x,y,c,d,s}, ...]
    json += "\"tracks\":[";
    char tb[128];
    for (size_t i = 0; i < s.tracks.size(); i++) {
        const auto& t = s.tracks[i];
        std::snprintf(tb, sizeof(tb),
            "%s{\"id\":%u,\"x\":%.0f,\"y\":%.0f,\"c\":%d,\"d\":%u,\"s\":%d}",
            i > 0 ? "," : "",
            t.id, t.x_mm, t.y_mm, t.counted ? 1 : 0, t.direction, t.pixel_count);
        json += tb;
    }
    json += "]}";
    return json;
}

CountMqttPublisher::~CountMqttPublisher() {
    stop();
}

bool CountMqttPublisher::init(const MqttConfig& cfg) {
    cfg_ = cfg;

    // Device ID from env or hostname
    if (cfg_.device_id.empty()) {
        const char* env = std::getenv("MQTT_DEVICE_ID");
        if (env) {
            cfg_.device_id = env;
        } else {
            char hostname[128];
            gethostname(hostname, sizeof(hostname));
            cfg_.device_id = hostname;
        }
    }

    // Override from env
    const char* env_host = std::getenv("MQTT_HOST");
    if (env_host) cfg_.host = env_host;
    const char* env_port = std::getenv("MQTT_PORT");
    if (env_port) cfg_.port = std::atoi(env_port);

    if (cfg_.client_id.empty()) {
        cfg_.client_id = "passenger_counter_" + cfg_.device_id;
    }

    // Topics
    topic_state_  = "telemetry/" + cfg_.device_id + "/counting/state";
    topic_events_ = "telemetry/" + cfg_.device_id + "/counting/events";

    // Initialize mosquitto
    mosquitto_lib_init();

    mosq_ = mosquitto_new(cfg_.client_id.c_str(), true, nullptr);
    if (!mosq_) {
        std::fprintf(stderr, "[MQTT] Failed to create client\n");
        return false;
    }

    int rc = mosquitto_connect(mosq_, cfg_.host.c_str(), cfg_.port, 60);
    if (rc != MOSQ_ERR_SUCCESS) {
        std::fprintf(stderr, "[MQTT] Connect failed: %s (continuing without MQTT)\n",
                     mosquitto_strerror(rc));
        mosquitto_destroy(mosq_);
        mosq_ = nullptr;
        return false;
    }

    // Start network loop in background thread
    mosquitto_loop_start(mosq_);
    connected_ = true;

    std::printf("[MQTT] Connected to %s:%d as %s\n",
                cfg_.host.c_str(), cfg_.port, cfg_.client_id.c_str());
    std::printf("[MQTT] Publishing to: %s\n", topic_state_.c_str());

    return true;
}

void CountMqttPublisher::stop() {
    if (mosq_) {
        mosquitto_loop_stop(mosq_, true);
        mosquitto_disconnect(mosq_);
        mosquitto_destroy(mosq_);
        mosq_ = nullptr;
    }
    mosquitto_lib_cleanup();
    connected_ = false;
}

void CountMqttPublisher::update_state(const CountingState& state) {
    state_ = state;
}

void CountMqttPublisher::tick() {
    if (!mosq_ || !connected_) return;

    auto now = std::chrono::steady_clock::now();
    uint64_t now_us = std::chrono::duration_cast<std::chrono::microseconds>(
        now.time_since_epoch()).count();

    uint64_t interval_us = (uint64_t)(cfg_.publish_interval_s * 1e6);
    if (now_us - last_publish_us_ >= interval_us) {
        publish_state();
        last_publish_us_ = now_us;
    }

    // Process any pending MQTT operations
    mosquitto_loop_misc(mosq_);
}

void CountMqttPublisher::publish_state() {
    if (!mosq_) return;

    std::string json = json_counting_state(state_);
    int rc = mosquitto_publish(mosq_, nullptr,
                                topic_state_.c_str(),
                                (int)json.size(), json.c_str(),
                                1, false); // QoS=1, no retain
    if (rc != MOSQ_ERR_SUCCESS) {
        std::fprintf(stderr, "[MQTT] Publish failed: %s\n", mosquitto_strerror(rc));
    }
}

void CountMqttPublisher::publish_event(const char* direction, uint32_t track_id) {
    if (!mosq_) return;

    char json[256];
    std::snprintf(json, sizeof(json),
        "{\"event\":\"%s\",\"track_id\":%u,\"total_in\":%u,\"total_out\":%u,\"salon_count\":%d}",
        direction, track_id,
        state_.total_in, state_.total_out, state_.salon_count);

    mosquitto_publish(mosq_, nullptr,
                      topic_events_.c_str(),
                      (int)std::strlen(json), json,
                      1, false);
}
