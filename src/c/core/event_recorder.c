/*
 * event_recorder.c — High-frequency ring buffer for incident capture.
 *
 * 10 Hz ring buffer (speed + accel + gyro) in RAM.
 * On trigger (hard brake, collision, rollover, manual): flush pre+post
 * samples to dedicated event storage area on disk.
 *
 * State machine:
 *   IDLE            → ring buffer circles, triggers evaluated each sample
 *   RECORDING_POST  → ring frozen (pre-part), accumulating post samples
 *                     after post_duration → flush to disk → IDLE
 */

#include "event_recorder.h"
#include "raw_storage.h"
#include "logger.h"

#include <string.h>
#include <math.h>
#include <pthread.h>
#include <time.h>

/* ---- State machine ---- */
typedef enum {
    EVR_IDLE,
    EVR_RECORDING_POST
} evr_state_t;

/* ---- Module state ---- */
static struct {
    pthread_mutex_t     mutex;
    event_recorder_config_t cfg;
    int                 initialized;

    /* Ring buffer (circular, EVENT_PRE_SAMPLES capacity for pre-trigger) */
    event_sample_t      ring[EVENT_PRE_SAMPLES];
    int                 ring_head;       /* next write position */
    int                 ring_count;      /* valid samples in ring */

    /* Latest speed from CAN (updated asynchronously) */
    float               latest_speed_mph;

    /* Complementary filter: integrated roll angle from gyro */
    float               roll_angle_deg;  /* current roll estimate */
    uint32_t            last_imu_ts_ms;  /* for dt calculation */

    /* State machine */
    evr_state_t         state;
    event_trigger_type_t trigger_type;
    uint8_t             trigger_severity;
    uint32_t            trigger_ts_ms;
    uint32_t            trigger_wall_sec;  /* wall clock at trigger moment */

    /* Post-trigger buffer */
    event_sample_t      post_buf[EVENT_POST_SAMPLES];
    int                 post_count;

    /* Debounce */
    uint32_t            last_trigger_ts_ms;

    /* Storage: next block index to write (circular within EVENT_MAX_BLOCKS) */
    int                 next_block_index;
    int                 total_events;    /* total events written (may wrap) */
} g_evr;

/* ---- Forward declarations ---- */
static void check_triggers(const event_sample_t *s);
static void flush_to_storage(void);
static uint8_t compute_severity(event_trigger_type_t type, float value);

/* ---- Public API ---- */

int event_recorder_init(const event_recorder_config_t *cfg)
{
    memset(&g_evr, 0, sizeof(g_evr));
    pthread_mutex_init(&g_evr.mutex, NULL);

    if (cfg) {
        g_evr.cfg = *cfg;
    } else {
        /* defaults */
        g_evr.cfg.brake_g     = 0.6f;
        g_evr.cfg.collision_g = 1.0f;
        g_evr.cfg.accel_g     = 0.6f;
        g_evr.cfg.rollover_deg = 30.0f;
        g_evr.cfg.debounce_ms = 30000;
        g_evr.cfg.enabled     = 1;
    }

    g_evr.state = EVR_IDLE;
    g_evr.initialized = 1;

    /* Recover event count from storage (survives daemon restart) */
    {
        int recovered = 0;
        for (int i = 0; i < EVENT_MAX_BLOCKS; i++) {
            event_block_header_t hdr;
            memset(&hdr, 0, sizeof(hdr));
            /* Just check if block has valid magic — don't read full samples */
            if (raw_storage_peek_event_header(i, &hdr) == 0) {
                recovered++;
            }
        }
        if (recovered > 0) {
            g_evr.total_events = recovered;
            g_evr.next_block_index = recovered % EVENT_MAX_BLOCKS;
            log_info("EVENT_RECORDER: recovered %d events from storage", recovered);
        }
    }

    log_info("EVENT_RECORDER: initialized (brake=%.1fg, collision=%.1fg, "
             "accel=%.1fg, rollover=%.0f°, debounce=%dms)",
             g_evr.cfg.brake_g, g_evr.cfg.collision_g,
             g_evr.cfg.accel_g, g_evr.cfg.rollover_deg,
             g_evr.cfg.debounce_ms);
    return 0;
}

void event_recorder_feed_speed(uint32_t timestamp_ms, float speed_mph)
{
    if (!g_evr.initialized || !g_evr.cfg.enabled) return;
    (void)timestamp_ms;

    pthread_mutex_lock(&g_evr.mutex);
    g_evr.latest_speed_mph = speed_mph;
    pthread_mutex_unlock(&g_evr.mutex);
}

void event_recorder_feed_imu(uint32_t timestamp_ms,
                             float accel_x, float accel_y, float accel_z,
                             float gyro_x, float gyro_y, float gyro_z)
{
    if (!g_evr.initialized || !g_evr.cfg.enabled) return;

    pthread_mutex_lock(&g_evr.mutex);

    /* Build sample */
    event_sample_t s;
    s.timestamp_ms = timestamp_ms;
    s.speed_mph    = g_evr.latest_speed_mph;
    s.accel_x      = accel_x;
    s.accel_y      = accel_y;
    s.accel_z      = accel_z;
    s.gyro_x       = gyro_x;
    s.gyro_y       = gyro_y;
    s.gyro_z       = gyro_z;

    /* Update roll angle estimate (complementary filter) */
    if (g_evr.last_imu_ts_ms > 0 && timestamp_ms > g_evr.last_imu_ts_ms) {
        float dt = (float)(timestamp_ms - g_evr.last_imu_ts_ms) / 1000.0f;
        if (dt > 0.0f && dt < 1.0f) {
            /* Gyro integration (primary) */
            float gyro_roll = g_evr.roll_angle_deg + gyro_x * dt;
            /* Accelerometer roll estimate (secondary) */
            float accel_roll = atan2f(accel_y, accel_z) * (180.0f / (float)M_PI);
            /* Complementary filter: 98% gyro, 2% accel (fast response, drift-corrected) */
            g_evr.roll_angle_deg = 0.98f * gyro_roll + 0.02f * accel_roll;
        }
    }
    g_evr.last_imu_ts_ms = timestamp_ms;

    switch (g_evr.state) {
    case EVR_IDLE:
        /* Write to ring buffer */
        g_evr.ring[g_evr.ring_head] = s;
        g_evr.ring_head = (g_evr.ring_head + 1) % EVENT_PRE_SAMPLES;
        if (g_evr.ring_count < EVENT_PRE_SAMPLES)
            g_evr.ring_count++;

        /* Check triggers */
        check_triggers(&s);
        break;

    case EVR_RECORDING_POST:
        /* Accumulate post-trigger samples (up to buffer capacity) */
        if (g_evr.post_count < EVENT_POST_SAMPLES) {
            g_evr.post_buf[g_evr.post_count++] = s;
        }
        /* Use wall-clock elapsed time, not sample count —
           real data rate may be much lower than EVENT_SAMPLE_RATE_HZ */
        if ((timestamp_ms - g_evr.trigger_ts_ms) >= (uint32_t)(EVENT_POST_SECONDS * 1000)) {
            /* Post recording complete — flush everything to disk */
            flush_to_storage();
            g_evr.state = EVR_IDLE;
            g_evr.roll_angle_deg = 0.0f; /* reset after event */
        }
        break;
    }

    pthread_mutex_unlock(&g_evr.mutex);
}

void event_recorder_manual_trigger(void)
{
    if (!g_evr.initialized || !g_evr.cfg.enabled) return;

    pthread_mutex_lock(&g_evr.mutex);

    if (g_evr.state != EVR_IDLE) {
        pthread_mutex_unlock(&g_evr.mutex);
        return;
    }

    uint32_t now_ms = g_evr.last_imu_ts_ms;

    /* Debounce check */
    if (g_evr.last_trigger_ts_ms > 0 &&
        (now_ms - g_evr.last_trigger_ts_ms) < (uint32_t)g_evr.cfg.debounce_ms) {
        pthread_mutex_unlock(&g_evr.mutex);
        return;
    }

    log_info("EVENT_RECORDER: MANUAL trigger");
    g_evr.trigger_type     = EVENT_TRIGGER_MANUAL;
    g_evr.trigger_severity = 0;
    g_evr.trigger_ts_ms    = now_ms;
    g_evr.trigger_wall_sec = (uint32_t)time(NULL);
    g_evr.last_trigger_ts_ms = now_ms;
    g_evr.state = EVR_RECORDING_POST;
    g_evr.post_count = 0;

    pthread_mutex_unlock(&g_evr.mutex);
}

void event_recorder_stop(void)
{
    if (!g_evr.initialized) return;

    pthread_mutex_lock(&g_evr.mutex);

    /* If recording post-trigger, flush what we have */
    if (g_evr.state == EVR_RECORDING_POST && g_evr.post_count > 0) {
        flush_to_storage();
    }

    g_evr.initialized = 0;
    pthread_mutex_unlock(&g_evr.mutex);
    pthread_mutex_destroy(&g_evr.mutex);

    log_info("EVENT_RECORDER: stopped (%d events recorded)", g_evr.total_events);
}

int event_recorder_get_event_count(void)
{
    return (g_evr.total_events < EVENT_MAX_BLOCKS)
           ? g_evr.total_events : EVENT_MAX_BLOCKS;
}

int event_recorder_read_event(int index,
                              event_block_header_t *header,
                              event_sample_t *samples,
                              int *actual_samples)
{
    if (index < 0 || index >= event_recorder_get_event_count())
        return -1;
    if (!header || !samples || !actual_samples)
        return -1;

    return raw_storage_read_event_block(index, header, samples, actual_samples);
}

/* ---- Internal: trigger evaluation ---- */

static void fire_trigger(event_trigger_type_t type, float value)
{
    uint32_t now_ms = g_evr.last_imu_ts_ms;

    /* Debounce */
    if (g_evr.last_trigger_ts_ms > 0 &&
        (now_ms - g_evr.last_trigger_ts_ms) < (uint32_t)g_evr.cfg.debounce_ms) {
        return;
    }

    const char *names[] = {"BRAKE", "COLLISION", "ACCEL", "ROLLOVER", "MANUAL"};
    log_info("EVENT_RECORDER: %s trigger fired (value=%.2f)",
             names[type], value);

    g_evr.trigger_type     = type;
    g_evr.trigger_severity = compute_severity(type, value);
    g_evr.trigger_ts_ms    = now_ms;
    g_evr.trigger_wall_sec = (uint32_t)time(NULL);
    g_evr.last_trigger_ts_ms = now_ms;
    g_evr.state = EVR_RECORDING_POST;
    g_evr.post_count = 0;
}

static void check_triggers(const event_sample_t *s)
{
    /* Must be in IDLE state (checked by caller) */
    float g = 9.81f;

    /* 1. Collision: vector magnitude of acceleration > threshold
          (checked FIRST — collision has priority over brake/accel) */
    float mag = sqrtf(s->accel_x * s->accel_x +
                      s->accel_y * s->accel_y +
                      (s->accel_z - g) * (s->accel_z - g));  /* subtract gravity */
    if (mag > (g_evr.cfg.collision_g * g)) {
        fire_trigger(EVENT_TRIGGER_COLLISION, mag / g);
        return;
    }

    /* 2. Hard braking: accel_x < -threshold (negative = deceleration) */
    if (s->accel_x < -(g_evr.cfg.brake_g * g)) {
        fire_trigger(EVENT_TRIGGER_BRAKE, -s->accel_x / g);
        return;
    }

    /* 3. Hard acceleration: accel_x > +threshold */
    if (s->accel_x > (g_evr.cfg.accel_g * g)) {
        fire_trigger(EVENT_TRIGGER_ACCEL, s->accel_x / g);
        return;
    }

    /* 4. Rollover: integrated roll angle > threshold */
    if (fabsf(g_evr.roll_angle_deg) > g_evr.cfg.rollover_deg) {
        fire_trigger(EVENT_TRIGGER_ROLLOVER, fabsf(g_evr.roll_angle_deg));
        return;
    }
}

static uint8_t compute_severity(event_trigger_type_t type, float value)
{
    /* Scale value to 0-255 range based on trigger type */
    float max_val;
    switch (type) {
    case EVENT_TRIGGER_BRAKE:
    case EVENT_TRIGGER_ACCEL:
        max_val = 10.0f;  /* 10g = max severity */
        break;
    case EVENT_TRIGGER_COLLISION:
        max_val = 20.0f;  /* 20g = max severity */
        break;
    case EVENT_TRIGGER_ROLLOVER:
        max_val = 90.0f;  /* 90 degrees = max severity */
        break;
    default:
        return 0;
    }
    float ratio = value / max_val;
    if (ratio > 1.0f) ratio = 1.0f;
    return (uint8_t)(ratio * 255.0f);
}

/* ---- Internal: flush ring + post buffer to disk ---- */

static void flush_to_storage(void)
{
    /* Build event block header */
    event_block_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic              = EVENT_BLOCK_MAGIC;
    hdr.trigger_type       = (uint8_t)g_evr.trigger_type;
    hdr.severity           = g_evr.trigger_severity;
    hdr.pre_samples        = (uint16_t)g_evr.ring_count;
    hdr.post_samples       = (uint16_t)g_evr.post_count;

    /* Compute actual sample rate from timestamps */
    {
        int total = g_evr.ring_count + g_evr.post_count;
        uint16_t actual_hz = EVENT_SAMPLE_RATE_HZ; /* fallback */
        if (total >= 2) {
            /* Get first and last sample timestamps */
            int first_idx = (g_evr.ring_count < EVENT_PRE_SAMPLES) ? 0 : g_evr.ring_head;
            uint32_t t_first = g_evr.ring[first_idx % EVENT_PRE_SAMPLES].timestamp_ms;
            uint32_t t_last = (g_evr.post_count > 0)
                ? g_evr.post_buf[g_evr.post_count - 1].timestamp_ms
                : g_evr.ring[(g_evr.ring_head + EVENT_PRE_SAMPLES - 1) % EVENT_PRE_SAMPLES].timestamp_ms;
            uint32_t span_ms = t_last - t_first;
            if (span_ms > 0) {
                actual_hz = (uint16_t)((uint32_t)(total - 1) * 1000 / span_ms);
                if (actual_hz == 0) actual_hz = 1;
            }
        }
        hdr.sample_rate_hz = actual_hz;
    }
    hdr.trigger_timestamp_ms = g_evr.trigger_ts_ms;
    hdr.trigger_wall_sec     = g_evr.trigger_wall_sec;

    /* Linearize ring buffer: oldest sample first */
    event_sample_t pre_buf[EVENT_PRE_SAMPLES];
    int start;
    if (g_evr.ring_count < EVENT_PRE_SAMPLES) {
        start = 0;
    } else {
        start = g_evr.ring_head;  /* head points to oldest when full */
    }
    for (int i = 0; i < g_evr.ring_count; i++) {
        pre_buf[i] = g_evr.ring[(start + i) % EVENT_PRE_SAMPLES];
    }

    /* Write to storage */
    int block_idx = g_evr.next_block_index;
    int rc = raw_storage_write_event_block(block_idx, &hdr, pre_buf,
                                           g_evr.ring_count,
                                           g_evr.post_buf,
                                           g_evr.post_count);
    if (rc == 0) {
        g_evr.next_block_index = (block_idx + 1) % EVENT_MAX_BLOCKS;
        g_evr.total_events++;
        log_info("EVENT_RECORDER: event #%d written to block %d "
                 "(pre=%d post=%d samples, type=%d severity=%d)",
                 g_evr.total_events, block_idx,
                 g_evr.ring_count, g_evr.post_count,
                 g_evr.trigger_type, g_evr.trigger_severity);
    } else {
        log_error("EVENT_RECORDER: failed to write event block %d: %d",
                  block_idx, rc);
    }

    /* Reset ring buffer for next event */
    g_evr.ring_head  = 0;
    g_evr.ring_count = 0;
}
