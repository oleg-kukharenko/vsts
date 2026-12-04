#include "process_incoming_data.h"
#include "data_synchronizer.h"
#include "logger.h"
#include "system_log.h"
#include "common_utils.h"
#include "common.h"
#include "errors.h"
#include "time_management.h"
#include "can_reader.h"
#include "can_signals.h"
#include "event_recorder.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <math.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <linux/if.h>
#include <errno.h>
#include <termios.h>
#include <alsa/asoundlib.h>
#include <pthread.h>


// ============================================================================
// GLOBAL TIMERS
// ============================================================================

static snd_pcm_t *g_audio_pcm          = NULL;
static uint64_t   g_last_audio_time    = 0;
static uint64_t   g_last_gps_time      = 0;
static uint64_t   g_last_sensors_time  = 0;

/* backoff for audio initialization */
static uint64_t   g_last_audio_open_fail_ms = 0;

// Audio ring buffer for thread-safe capture
#define AUDIO_RING_SIZE (192000 * 2)  // 2 sec at 192KB/s
typedef struct {
    uint8_t data[AUDIO_RING_SIZE];
    volatile size_t write_pos;
    volatile size_t read_pos;
    pthread_mutex_t mutex;
    pthread_t thread;
    volatile int running;
    volatile int stop;
} audio_ring_t;

static audio_ring_t g_audio_ring = {
    .write_pos = 0,
    .read_pos = 0,
    .mutex = PTHREAD_MUTEX_INITIALIZER,
    .running = 0,
    .stop = 0
};

// CAN reader thread started flag
static int g_can_reader_started = 0;
// Event recorder started flag
static int g_event_recorder_started = 0;

// Live telemetry snapshot for monitoring clients
static live_telemetry_snapshot_t g_live_telemetry;
static pthread_mutex_t g_live_telemetry_mutex = PTHREAD_MUTEX_INITIALIZER;
 
int live_telemetry_get_snapshot(live_telemetry_snapshot_t *out)
{
    if (!out) {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&g_live_telemetry_mutex);
    *out = g_live_telemetry;
    pthread_mutex_unlock(&g_live_telemetry_mutex);

    // if no valid source at all — consider data unavailable
    if (!out->gps_valid && !out->sensors_valid && !out->can_valid) {
        return ERROR_NOT_AVAILABLE;
    }

    return SUCCESS;
}

void live_telemetry_update_gps(const gps_data_t *gps)
{
    if (!gps) {
        return;
    }

    pthread_mutex_lock(&g_live_telemetry_mutex);
    g_live_telemetry.snapshot_time_ms = get_current_timestamp_ms();
    g_live_telemetry.gps_valid = 1;
    g_live_telemetry.gps = *gps;
    pthread_mutex_unlock(&g_live_telemetry_mutex);
}

void live_telemetry_update_sensors(const sensors_data_t *s)
{
    if (!s) {
        return;
    }

    pthread_mutex_lock(&g_live_telemetry_mutex);
    g_live_telemetry.snapshot_time_ms = get_current_timestamp_ms();
    g_live_telemetry.sensors_valid = 1;
    g_live_telemetry.sensors = *s;
    pthread_mutex_unlock(&g_live_telemetry_mutex);
}

void live_telemetry_update_can(const can_data_t *c)
{
    if (!c) return;

    pthread_mutex_lock(&g_live_telemetry_mutex);
    g_live_telemetry.snapshot_time_ms = get_current_timestamp_ms();
    g_live_telemetry.can_valid = 1;
    g_live_telemetry.can = *c;
    pthread_mutex_unlock(&g_live_telemetry_mutex);
}

void live_telemetry_update_rssi(const rssi_data_t *r)
{
    if (!r) return;

    pthread_mutex_lock(&g_live_telemetry_mutex);
    g_live_telemetry.snapshot_time_ms = get_current_timestamp_ms();
    g_live_telemetry.rssi_valid = 1;
    g_live_telemetry.rssi = *r;
    pthread_mutex_unlock(&g_live_telemetry_mutex);
}

// ============================================================================
// AUDIO CAPTURE (raw PCM from Loopback card, ALSA)
// ============================================================================
static int audio_loopback_present(void)
{
    /* Spec requirement: try Loopback only if actually present */
    FILE *f = fopen("/proc/asound/cards", "r");
    if (!f) {
        return 0;
    }

    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "Loopback") != NULL) {
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

static int pulseaudio_running_quickcheck(void)
{
    /* If fallback = "default", ALSA often redirects to PulseAudio.
       When pulse is not running, this causes a noticeable connect() delay.
       Quick-check for socket presence. */
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    char path[256];

    if (xdg && xdg[0]) {
        snprintf(path, sizeof(path), "%s/pulse/native", xdg);
        if (access(path, F_OK) == 0) return 1;
    }

    /* Fallback to standard run/user/UID */
    uid_t uid = getuid();
    snprintf(path, sizeof(path), "/run/user/%u/pulse/native", (unsigned)uid);
    if (access(path, F_OK) == 0) return 1;

    return 0;
}

/* Apply HDA mixer fix to route capture to internal mic.
 * Returns 1 if internal mic is unmuted, 0 otherwise. */
static int apply_hda_mic_fix(int log_prefix)
{
    #define HDA_IOCTL_VERB_WRITE 0xc0084811u
    struct { uint32_t verb; uint32_t res; } hv;
    const char *pfx = log_prefix ? "AUDIO-FIX-DELAYED" : "AUDIO";

    int hwfd = open("/dev/snd/hwC1D0", O_RDWR);
    if (hwfd < 0) {
        log_warn("%s: cannot open /dev/snd/hwC1D0: %s", pfx, strerror(errno));
        return 0;
    }

    int ok = 1;
    int rc;

    /* Disable unsolicited response on Mic Jack pin 0x19 */
    hv.verb = (0x19u << 24) | (0x708u << 8) | 0x00u;
    hv.res = 0;
    rc = ioctl(hwfd, HDA_IOCTL_VERB_WRITE, &hv);
    if (rc < 0) { ok = 0; log_warn("%s: ioctl disable-unsol failed: %s", pfx, strerror(errno)); }

    /* Mute external mic (mixer 0x23 idx=1): SET_AMP payload=0x7180 */
    hv.verb = (0x23u << 24) | (0x371u << 8) | 0x80u;
    hv.res = 0;
    rc = ioctl(hwfd, HDA_IOCTL_VERB_WRITE, &hv);
    if (rc < 0) { ok = 0; log_warn("%s: ioctl mute-ext failed: %s", pfx, strerror(errno)); }

    /* Unmute internal mic (mixer 0x23 idx=5): SET_AMP payload=0x7500 */
    hv.verb = (0x23u << 24) | (0x375u << 8) | 0x00u;
    hv.res = 0;
    rc = ioctl(hwfd, HDA_IOCTL_VERB_WRITE, &hv);
    if (rc < 0) { ok = 0; log_warn("%s: ioctl unmute-int failed: %s", pfx, strerror(errno)); }

    /* Verify: GET_AMP on idx=5 (int mic), left channel */
    hv.verb = (0x23u << 24) | (0xB20u << 8) | 0x05u;
    hv.res = 0;
    int verified = 0;
    rc = ioctl(hwfd, HDA_IOCTL_VERB_WRITE, &hv);
    if (rc == 0 && (hv.res & 0x80) == 0) {
        verified = 1;
        log_info("%s: mixer routed to internal mic (int_mic_amp=0x%x)", pfx, hv.res);
    } else {
        log_warn("%s: internal mic still muted (rc=%d res=0x%x errno=%s)", pfx, rc, hv.res, strerror(errno));
    }

    /* Also read idx=1 (ext mic) to verify it's muted */
    hv.verb = (0x23u << 24) | (0xB20u << 8) | 0x01u;
    hv.res = 0;
    if (ioctl(hwfd, HDA_IOCTL_VERB_WRITE, &hv) == 0) {
        log_info("%s: ext_mic_amp=0x%x (%s)", pfx, hv.res, (hv.res & 0x80) ? "muted" : "UNMUTED!");
    }

    close(hwfd);
    return ok && verified;
    #undef HDA_IOCTL_VERB_WRITE
}

/* Background thread: re-applies HDA mic fix after WirePlumber settles.
 * WirePlumber overrides mixer routing when ALSA stream opens, so we
 * need to re-apply with delays. Also uses pactl to tell PipeWire. */
static void* hda_mic_fix_thread(void* arg)
{
    (void)arg;

    /* Step 0: Tell PipeWire to use internal mic port.
     * Find the invoking user's UID to set XDG_RUNTIME_DIR. */
    {
        uid_t real_uid = 1000; /* default fallback */
        const char *sudo_uid = getenv("SUDO_UID");
        const char *pkexec_uid = getenv("PKEXEC_UID");
        if (pkexec_uid && pkexec_uid[0])
            real_uid = (uid_t)atoi(pkexec_uid);
        else if (sudo_uid && sudo_uid[0])
            real_uid = (uid_t)atoi(sudo_uid);

        char cmd[512];
        snprintf(cmd, sizeof(cmd),
            "XDG_RUNTIME_DIR=/run/user/%u "
            "pactl set-source-port alsa_input.pci-0000_05_00.6.analog-stereo "
            "analog-input-internal-mic 2>/dev/null",
            (unsigned)real_uid);

        int rc = system(cmd);
        if (rc == 0)
            log_info("AUDIO-FIX: pactl set-source-port to internal mic (OK)");
        else
            log_debug("AUDIO-FIX: pactl set-source-port failed (rc=%d) — may not be needed", rc);
    }

    /* Re-apply HDA verbs with delays to overcome WirePlumber overrides.
     * Initial burst: 500ms, 1s, 2s, 5s, 10s. Then periodic: every 30s.
     * WirePlumber can re-override routing at any time (stream open, policy
     * change), so we must keep re-applying indefinitely. */
    int delays_ms[] = { 500, 1000, 2000, 5000, 10000 };
    for (int i = 0; i < 5; i++) {
        usleep((useconds_t)delays_ms[i] * 1000);
        if (apply_hda_mic_fix(1)) {
            log_info("AUDIO-FIX: delayed fix verified after %dms", delays_ms[i]);
        }
    }

    /* Periodic re-application every 30s */
    while (1) {
        sleep(30);
        apply_hda_mic_fix(1);
    }

    return NULL; /* unreachable */
}

static int init_audio_capture(void)
{
    if (g_audio_pcm) return SUCCESS;

    uint64_t now_ms = get_current_timestamp_ms();

    if (g_last_audio_open_fail_ms != 0 &&
        (now_ms - g_last_audio_open_fail_ms) < 2000)
    {
        return ERROR_DEVICE_OPEN;
    }

    const char* devs[16];
    int n = 0;

    // Primary device from common.h (e.g. "default" for PipeWire or "plughw:1,0" for direct ALSA)
    devs[n++] = AUDIO_CAPTURE_DEVICE_PRIMARY;
    devs[n++] = AUDIO_CAPTURE_DEVICE_FALLBACK;

    // Loopback devices (for system audio capture)
    if (audio_loopback_present()) {
        devs[n++] = "plughw:Loopback,1,0";
        devs[n++] = "hw:Loopback,1,0";
    }

    // Direct hardware fallbacks
    devs[n++] = "plughw:1,0";
    devs[n++] = "hw:1,0";
    devs[n++] = "plughw:0,0";
    devs[n++] = "hw:0,0";
    devs[n] = NULL;

    int last_rc = -1;

    for (int i = 0; devs[i]; ++i) {
        const char* dev = devs[i];

        snd_pcm_t *pcm = NULL;

        // Use BLOCKING mode - simpler and more reliable
        int open_flags = 0;  // blocking

        int rc = snd_pcm_open(&pcm, dev, SND_PCM_STREAM_CAPTURE, open_flags);
        if (rc < 0) { last_rc = rc; continue; }

        // Keep blocking mode

        // Small buffer (10ms) for fast blocking read
        // 10ms at 48kHz = 480 frames = 1920 bytes
        rc = snd_pcm_set_params(
            pcm,
            SND_PCM_FORMAT_S16_LE,
            SND_PCM_ACCESS_RW_INTERLEAVED,
            AUDIO_CHANNELS,
            AUDIO_SAMPLE_RATE,
            1,       // allow_resample
            10000    // latency_us (10ms buffer)
        );

        if (rc < 0) {
            log_warn("AUDIO: snd_pcm_set_params failed on %s: %s", dev, snd_strerror(rc));
            snd_pcm_close(pcm);
            last_rc = rc;
            continue;
        }

        g_audio_pcm = pcm;
        g_last_audio_open_fail_ms = 0;

        log_info("AUDIO: ALSA capture initialized on %s (%u Hz, %u ch, BLOCKING 10ms)",
                 dev, (unsigned)AUDIO_SAMPLE_RATE, (unsigned)AUDIO_CHANNELS);

        /* Set ALSA capture gain to avoid clipping on internal mic.
         * Default ALC257 settings: Capture=63(+30dB) + Boost=2(+20dB) = +50dB
         * — too high, everything clips, transients (claps) indistinguishable from noise.
         * Reasonable: Capture=50(+20dB) + Boost=1(+10dB) = +30dB total. */
        {
            /* snd_mixer_attach needs "hw:N" format, not "plughw:N,S".
             * Extract card number from PCM device name. */
            char mixer_dev[32] = "hw:1";  /* fallback */
            {
                const char *p = dev;
                /* skip "plughw:" or "hw:" prefix */
                if (strncmp(p, "plughw:", 7) == 0) p += 7;
                else if (strncmp(p, "hw:", 3) == 0) p += 3;
                if (p != dev && *p >= '0' && *p <= '9') {
                    snprintf(mixer_dev, sizeof(mixer_dev), "hw:%c", *p);
                }
            }
            snd_mixer_t *mixer = NULL;
            if (snd_mixer_open(&mixer, 0) == 0 &&
                snd_mixer_attach(mixer, mixer_dev) == 0 &&
                snd_mixer_selem_register(mixer, NULL, NULL) == 0 &&
                snd_mixer_load(mixer) == 0)
            {
                snd_mixer_selem_id_t *sid;
                snd_mixer_selem_id_alloca(&sid);

                /* Capture Volume → 50 (+20.25dB) */
                snd_mixer_selem_id_set_name(sid, "Capture");
                snd_mixer_elem_t *elem = snd_mixer_find_selem(mixer, sid);
                if (elem) {
                    snd_mixer_selem_set_capture_volume_all(elem, 50);
                    log_info("AUDIO: set Capture Volume = 50 (+20.25dB)");
                }

                /* Internal Mic Boost → 1 (+10dB) */
                snd_mixer_selem_id_set_name(sid, "Internal Mic Boost");
                elem = snd_mixer_find_selem(mixer, sid);
                if (elem) {
                    snd_mixer_selem_set_capture_volume_all(elem, 1);
                    log_info("AUDIO: set Internal Mic Boost = 1 (+10dB)");
                }

                snd_mixer_close(mixer);
                log_info("AUDIO: gain settings applied via mixer '%s'", mixer_dev);
            } else {
                log_warn("AUDIO: failed to set gain via mixer '%s'", mixer_dev);
                if (mixer) snd_mixer_close(mixer);
            }
        }

        /* Apply HDA mixer fix: force capture from internal mic.
         * On one bench laptop (Realtek ALC257), jack detection falsely reports Mic Jack as
         * present, routing capture to the external mic (silence/noise).
         *
         * Fix: 1) Tell PipeWire/PulseAudio to use internal mic port (so
         *         WirePlumber doesn't override our HDA changes).
         *      2) Disable unsolicited events on Mic Jack pin 0x19.
         *      3) Set mixer node 0x23: mute ext mic, unmute int mic.
         *      4) Re-apply with delay (WirePlumber may override immediately).
         *
         * HDA ioctl format: (nid << 24) | (verb << 8) | param
         * For 4-bit verbs with 16-bit payload (e.g. SET_AMP_GAIN_MUTE=0x3):
         *   ioctl = (nid<<24) | ((0x300 | payload_hi) << 8) | payload_lo
         *
         * The verbs are specific to that codec and pin layout; on other
         * hardware they would reconfigure an unrelated codec. Opt-in only:
         * TL_HDA_MIC_FIX=1. */
        const char *hda_fix = getenv("TL_HDA_MIC_FIX");
        if (hda_fix && strcmp(hda_fix, "1") == 0) {
            apply_hda_mic_fix(0);

            /* Re-apply after WirePlumber settles */
            pthread_t fix_thread;
            if (pthread_create(&fix_thread, NULL, hda_mic_fix_thread, NULL) == 0) {
                pthread_detach(fix_thread);
            }
        }

        return SUCCESS;
    }

    log_warn("AUDIO: failed to open ALSA capture device (no pulse/default): %s",
             (last_rc < 0) ? snd_strerror(last_rc) : "unknown");

    g_audio_pcm = NULL;
    g_last_audio_open_fail_ms = now_ms;
    return ERROR_DEVICE_OPEN;
}

// Audio capture thread - runs in background, reads ALSA and writes directly to timeline
static void* audio_capture_thread(void* arg) {
    (void)arg;
    uint8_t buf[4096];  // ~21ms at 48kHz stereo 16-bit
    const size_t bytes_per_frame = 2 * AUDIO_CHANNELS;
    uint64_t total_bytes = 0;
    uint64_t last_log_ms = 0;

    // Test tone mode: TL_AUDIO_TEST_TONE=1 generates 1kHz sine wave
    const char *test_tone_env = getenv("TL_AUDIO_TEST_TONE");
    int test_tone = (test_tone_env && atoi(test_tone_env) > 0);
    double tone_phase = 0.0;
    const double tone_freq = 1000.0;  // 1 kHz
    const double tone_amp = 800.0;    // ~-32 dBFS raw, ~-12 dBFS after +20dB boost
    const double phase_inc = 2.0 * M_PI * tone_freq / (double)AUDIO_SAMPLE_RATE;

    if (test_tone) {
        log_info("AUDIO: TEST TONE MODE (1 kHz sine wave, amp=%.0f)", tone_amp);
    }

    log_info("AUDIO: capture thread started (direct timeline write)");

    while (!g_audio_ring.stop) {
        if (test_tone) {
            // Generate sine wave test tone
            const snd_pcm_sframes_t frames = sizeof(buf) / bytes_per_frame;
            int16_t *samples = (int16_t *)buf;
            for (snd_pcm_sframes_t i = 0; i < frames; i++) {
                int16_t val = (int16_t)(tone_amp * sin(tone_phase));
                samples[i * AUDIO_CHANNELS]     = val;  // left
                samples[i * AUDIO_CHANNELS + 1] = val;  // right
                tone_phase += phase_inc;
                if (tone_phase > 2.0 * M_PI) tone_phase -= 2.0 * M_PI;
            }
            size_t bytes = (size_t)frames * bytes_per_frame;
            uint64_t now_ms = get_current_timestamp_ms();

            int wrc = data_synchronizer_write_audio(buf, (uint32_t)bytes, now_ms);
            if (wrc == SUCCESS) {
                total_bytes += bytes;
            }

            // Sleep to match real-time rate (~21ms per 1024 frames at 48kHz)
            usleep((useconds_t)(frames * 1000000 / AUDIO_SAMPLE_RATE));
        } else {
            // Real ALSA capture
            if (!g_audio_pcm) {
                usleep(100000);  // 100ms wait if not initialized
                continue;
            }

            snd_pcm_sframes_t frames = sizeof(buf) / bytes_per_frame;
            snd_pcm_sframes_t n = snd_pcm_readi(g_audio_pcm, buf, frames);

            if (n == -EPIPE) {
                snd_pcm_prepare(g_audio_pcm);
                continue;
            }
            if (n < 0) {
                usleep(10000);  // 10ms wait on error
                continue;
            }
            if (n == 0) continue;

            size_t bytes = (size_t)n * bytes_per_frame;
            uint64_t now_ms = get_current_timestamp_ms();

            int wrc = data_synchronizer_write_audio(buf, (uint32_t)bytes, now_ms);
            if (wrc == SUCCESS) {
                total_bytes += bytes;
            }
        }

        // Log stats every 5 seconds
        uint64_t now_log = get_current_timestamp_ms();
        if (now_log - last_log_ms >= 5000) {
            uint64_t rate = (last_log_ms > 0) ? (total_bytes * 1000 / (now_log - last_log_ms + 1)) : 0;
            log_debug("AUDIO: rate=%llu KB/s total=%llu KB%s",
                     (unsigned long long)(rate / 1024),
                     (unsigned long long)(total_bytes / 1024),
                     test_tone ? " [TEST TONE]" : "");
            last_log_ms = now_log;
            total_bytes = 0;
        }
    }

    log_info("AUDIO: capture thread stopped");
    return NULL;
}

static int start_audio_thread(void) {
    if (g_audio_ring.running) return SUCCESS;

    g_audio_ring.stop = 0;
    g_audio_ring.write_pos = 0;
    g_audio_ring.read_pos = 0;

    if (pthread_create(&g_audio_ring.thread, NULL, audio_capture_thread, NULL) != 0) {
        log_error("AUDIO: failed to create capture thread");
        return ERROR_THREAD_CREATE;
    }

    g_audio_ring.running = 1;
    return SUCCESS;
}

static void stop_audio_thread(void) {
    if (!g_audio_ring.running) return;
    g_audio_ring.stop = 1;
    pthread_join(g_audio_ring.thread, NULL);
    g_audio_ring.running = 0;
}

/**
 * Read audio from the ring buffer (filled by a separate thread).
 */
static int read_audio_frame(uint8_t *out_buf,
                            size_t   out_buf_size,
                            uint32_t *out_size)
{
    if (!out_buf || !out_size || out_buf_size == 0) {
        return ERROR_INVALID_PARAMETER;
    }

    // Initialize ALSA and start capture thread if needed
    int rc = init_audio_capture();
    if (rc != SUCCESS) {
        *out_size = 0;
        return rc;
    }

    // Start audio thread if not running
    if (!g_audio_ring.running) {
        start_audio_thread();
    }

    // Read from ring buffer
    pthread_mutex_lock(&g_audio_ring.mutex);

    size_t available = 0;
    if (g_audio_ring.write_pos >= g_audio_ring.read_pos) {
        available = g_audio_ring.write_pos - g_audio_ring.read_pos;
    } else {
        available = AUDIO_RING_SIZE - g_audio_ring.read_pos + g_audio_ring.write_pos;
    }

    if (available == 0) {
        pthread_mutex_unlock(&g_audio_ring.mutex);
        *out_size = 0;
        return ERROR_NOT_AVAILABLE;
    }

    size_t to_read = (available < out_buf_size) ? available : out_buf_size;

    for (size_t i = 0; i < to_read; i++) {
        out_buf[i] = g_audio_ring.data[g_audio_ring.read_pos];
        g_audio_ring.read_pos = (g_audio_ring.read_pos + 1) % AUDIO_RING_SIZE;
    }

    pthread_mutex_unlock(&g_audio_ring.mutex);

    *out_size = (uint32_t)to_read;
    return SUCCESS;
}


// ============================================================================
// GPS — UBX binary protocol (u-blox NAV-PVT)
// ============================================================================

#define UBX_SYNC1           0xB5
#define UBX_SYNC2           0x62
#define UBX_NAV_CLASS       0x01
#define UBX_NAV_PVT_ID     0x07
#define UBX_NAV_PVT_LEN    92
#define UBX_FRAME_SIZE      100  /* 2 sync + 2 cls/id + 2 len + 92 payload + 2 cksum */

/* Persistent state for binary GPS reader */
static int    gps_fd = -1;
static uint8_t gps_rxbuf[512];
static int    gps_rxlen = 0;

/* UBX Fletcher-8 checksum over class+id+length+payload */
static int ubx_verify_checksum(const uint8_t *frame, int frame_len)
{
    if (frame_len < 8) return 0;
    uint8_t ck_a = 0, ck_b = 0;
    /* Checksum covers bytes 2..frame_len-3 (class, id, length, payload) */
    for (int i = 2; i < frame_len - 2; i++) {
        ck_a += frame[i];
        ck_b += ck_a;
    }
    return (ck_a == frame[frame_len - 2] && ck_b == frame[frame_len - 1]);
}

/* Parse UBX-NAV-PVT payload (92 bytes) into gps_data_t */
static void ubx_parse_nav_pvt(const uint8_t *payload, gps_data_t *out)
{
    memset(out, 0, sizeof(*out));
    out->timestamp = get_current_timestamp_ms();

    /* payload offsets per u-blox protocol spec */
    int32_t  lon_1e7   = (int32_t)((uint32_t)payload[24] | ((uint32_t)payload[25] << 8) |
                          ((uint32_t)payload[26] << 16) | ((uint32_t)payload[27] << 24));
    int32_t  lat_1e7   = (int32_t)((uint32_t)payload[28] | ((uint32_t)payload[29] << 8) |
                          ((uint32_t)payload[30] << 16) | ((uint32_t)payload[31] << 24));
    int32_t  hMSL_mm   = (int32_t)((uint32_t)payload[36] | ((uint32_t)payload[37] << 8) |
                          ((uint32_t)payload[38] << 16) | ((uint32_t)payload[39] << 24));
    uint32_t hAcc_mm   = (uint32_t)payload[40] | ((uint32_t)payload[41] << 8) |
                          ((uint32_t)payload[42] << 16) | ((uint32_t)payload[43] << 24);
    uint32_t vAcc_mm   = (uint32_t)payload[44] | ((uint32_t)payload[45] << 8) |
                          ((uint32_t)payload[46] << 16) | ((uint32_t)payload[47] << 24);
    int32_t  gSpeed_mm = (int32_t)((uint32_t)payload[60] | ((uint32_t)payload[61] << 8) |
                          ((uint32_t)payload[62] << 16) | ((uint32_t)payload[63] << 24));
    int32_t  headMot   = (int32_t)((uint32_t)payload[64] | ((uint32_t)payload[65] << 8) |
                          ((uint32_t)payload[66] << 16) | ((uint32_t)payload[67] << 24));
    uint32_t sAcc_mm   = (uint32_t)payload[68] | ((uint32_t)payload[69] << 8) |
                          ((uint32_t)payload[70] << 16) | ((uint32_t)payload[71] << 24);
    uint16_t pDOP_001  = (uint16_t)payload[76] | ((uint16_t)payload[77] << 8);

    out->latitude       = (double)lat_1e7 * 1e-7;
    out->longitude      = (double)lon_1e7 * 1e-7;
    out->altitude       = (double)hMSL_mm / 1000.0;
    out->speed          = (double)gSpeed_mm * 3.6 / 1000.0;  /* mm/s → km/h */
    out->course         = (double)headMot * 1e-5;
    if (out->course < 0.0) out->course += 360.0;
    out->h_accuracy     = (float)hAcc_mm / 1000.0f;
    out->v_accuracy     = (float)vAcc_mm / 1000.0f;
    out->speed_accuracy = (float)sAcc_mm / 1000.0f;
    out->pdop           = (float)pDOP_001 * 0.01f;
    out->satellites     = payload[23];   /* numSV */
    out->fix_type       = payload[20];   /* fixType: 0=none,2=2D,3=3D,4=GNSS+DR */
}

static int read_gps_data(gps_data_t *out)
{
    if (!out) return ERROR_INVALID_PARAMETER;

    /* Open GPS device once (persistent fd, non-blocking).
       Try O_RDWR first: on a FIFO this prevents EOF when the writer
       disconnects between write cycles.  Fall back to O_RDONLY when
       O_RDWR fails (e.g. FIFO owned by root, reader has no write perm). */
    if (gps_fd < 0) {
        gps_fd = open(GPS_DEVICE_PRIMARY, O_RDWR | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
        if (gps_fd < 0)
            gps_fd = open(GPS_DEVICE_PRIMARY, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
        if (gps_fd < 0) {
            if (strcmp(GPS_DEVICE_FALLBACK, GPS_DEVICE_PRIMARY) != 0) {
                gps_fd = open(GPS_DEVICE_FALLBACK, O_RDWR | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
                if (gps_fd < 0)
                    gps_fd = open(GPS_DEVICE_FALLBACK, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
            }
            if (gps_fd < 0) {
                log_debug("GPS: cannot open %s", GPS_DEVICE_PRIMARY);
                return ERROR_FILE_NOT_FOUND;
            }
        }
        /* Configure serial port if this is a tty (UART), not a FIFO */
        if (isatty(gps_fd)) {
            struct termios tios;
            tcgetattr(gps_fd, &tios);
            cfmakeraw(&tios);
            speed_t baud;
            switch (GPS_BAUDRATE) {
                case 115200: baud = B115200; break;
                case 57600:  baud = B57600;  break;
                case 38400:  baud = B38400;  break;
                case 19200:  baud = B19200;  break;
                default:     baud = B9600;   break;
            }
            cfsetispeed(&tios, baud);
            cfsetospeed(&tios, baud);
            tios.c_cflag |= CS8 | CREAD | CLOCAL;
            tios.c_cc[VMIN]  = 0;
            tios.c_cc[VTIME] = 0;
            tcsetattr(gps_fd, TCSANOW, &tios);
            log_info("GPS: configured serial %s at %d baud fd=%d",
                     GPS_DEVICE_PRIMARY, GPS_BAUDRATE, gps_fd);
        } else {
            log_info("GPS: opened UBX device fd=%d (FIFO)", gps_fd);
        }
    }

    /* Read available bytes into buffer */
    if (gps_rxlen < (int)sizeof(gps_rxbuf)) {
        int n = read(gps_fd, gps_rxbuf + gps_rxlen,
                     sizeof(gps_rxbuf) - (size_t)gps_rxlen);
        if (n > 0) {
            gps_rxlen += n;
        } else if (n == 0) {
            /* EOF on FIFO means writer disconnected momentarily.
               Do NOT close+reopen — just treat as "no data yet" and
               let the next poll retry.  This avoids the race condition
               where daemon and emitter keep reconnecting out of sync. */
        }
        /* n < 0 && errno == EAGAIN → no data available, proceed with buffer */
    }

    /* Scan buffer for the last complete UBX-NAV-PVT frame */
    int found = -1;  /* offset of last complete frame */
    for (int i = 0; i <= gps_rxlen - UBX_FRAME_SIZE; i++) {
        if (gps_rxbuf[i]     == UBX_SYNC1 &&
            gps_rxbuf[i + 1] == UBX_SYNC2 &&
            gps_rxbuf[i + 2] == UBX_NAV_CLASS &&
            gps_rxbuf[i + 3] == UBX_NAV_PVT_ID &&
            gps_rxbuf[i + 4] == (UBX_NAV_PVT_LEN & 0xFF) &&
            gps_rxbuf[i + 5] == (UBX_NAV_PVT_LEN >> 8))
        {
            if (ubx_verify_checksum(&gps_rxbuf[i], UBX_FRAME_SIZE))
                found = i;
        }
    }

    if (found < 0) {
        /* No complete frame — keep tail that might be partial */
        if (gps_rxlen > UBX_FRAME_SIZE) {
            int keep = UBX_FRAME_SIZE - 1;
            memmove(gps_rxbuf, gps_rxbuf + gps_rxlen - keep, keep);
            gps_rxlen = keep;
        }
        return ERROR_INVALID_DATA;
    }

    /* Parse the last complete frame */
    const uint8_t *payload = &gps_rxbuf[found + 6]; /* skip sync+cls+id+len */
    ubx_parse_nav_pvt(payload, out);

    /* Discard consumed data (keep bytes after the parsed frame) */
    int consumed = found + UBX_FRAME_SIZE;
    if (consumed < gps_rxlen) {
        memmove(gps_rxbuf, gps_rxbuf + consumed, gps_rxlen - consumed);
        gps_rxlen -= consumed;
    } else {
        gps_rxlen = 0;
    }

    log_debug("GPS: UBX-NAV-PVT lat=%.6f lon=%.6f speed=%.1f sats=%u fix=%u hAcc=%.1f",
              out->latitude, out->longitude, out->speed,
              out->satellites, out->fix_type, out->h_accuracy);

    return SUCCESS;
}



// ============================================================================
// SENSORS
// ============================================================================

/* --- Linux IIO sysfs backend ---
 *
 * IIO devices appear at /sys/bus/iio/devices/iio:deviceN/.
 * The device number N is assigned by the kernel at boot and may change
 * between reboots depending on driver probe order.  To avoid fragile
 * hard-coded numbers the config stores the *chip name* (the string
 * returned by /sys/bus/iio/devices/iio:deviceN/name).  At first call
 * we scan sysfs to resolve name → "iio:deviceN" and cache the result.
 *
 * Typical production config:
 *   sensors_iio_accel_name: "icm42688"   → resolves to "iio:device0"
 *   sensors_iio_hum_name:   "bme280"     → resolves to "iio:device1"
 */

#include <dirent.h>

/* Scan /sys/bus/iio/devices/ for a device whose "name" file matches
 * chip_name.  On success writes "iio:deviceN" into out_dev and returns 0. */
static int iio_resolve_device(const char *chip_name, char *out_dev, size_t out_sz)
{
    static const char base[] = "/sys/bus/iio/devices";
    DIR *d = opendir(base);
    if (!d) {
        log_warn("IIO: cannot open %s: %s", base, strerror(errno));
        return -1;
    }

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        /* Only look at iio:device* entries */
        if (strncmp(ent->d_name, "iio:device", 10) != 0)
            continue;

        /* Read the "name" attribute */
        char path[384];
        snprintf(path, sizeof(path), "%s/%s/name", base, ent->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;

        char name[64] = {0};
        if (fgets(name, sizeof(name), f)) {
            /* Strip trailing newline */
            size_t len = strlen(name);
            if (len > 0 && name[len - 1] == '\n')
                name[len - 1] = '\0';
        }
        fclose(f);

        if (strcmp(name, chip_name) == 0) {
            snprintf(out_dev, out_sz, "%.*s", (int)(out_sz - 1), ent->d_name);
            closedir(d);
            log_info("IIO: resolved \"%s\" -> %s", chip_name, out_dev);
            return 0;
        }
    }

    closedir(d);
    log_warn("IIO: chip \"%s\" not found in %s", chip_name, base);
    return -1;
}

/* Read a single float value from an IIO sysfs channel file */
static float iio_read_float(const char *device, const char *channel)
{
    char path[384];
    snprintf(path, sizeof(path), "/sys/bus/iio/devices/%s/%s", device, channel);
    FILE *f = fopen(path, "r");
    if (!f) return 0.0f;
    float val = 0.0f;
    if (fscanf(f, "%f", &val) != 1)
        val = 0.0f;
    fclose(f);
    return val;
}

/* Resolved IIO device names (filled once on first read) */
static char s_iio_accel_dev[32];  /* e.g. "iio:device0" */
static char s_iio_hum_dev[32];    /* e.g. "iio:device1" or "" */
static int  s_iio_resolved = 0;

static int read_sensors_iio(sensors_data_t *out)
{
    /* Resolve chip names → iio:deviceN on first call */
    if (!s_iio_resolved) {
        s_iio_resolved = 1;
        s_iio_accel_dev[0] = '\0';
        s_iio_hum_dev[0]   = '\0';

        if (!SENSORS_IIO_ACCEL_NAME[0]) {
            log_error("IIO: sensors_iio_accel_name is empty in config");
            return ERROR_FILE_NOT_FOUND;
        }
        if (iio_resolve_device(SENSORS_IIO_ACCEL_NAME,
                               s_iio_accel_dev, sizeof(s_iio_accel_dev)) != 0)
            return ERROR_FILE_NOT_FOUND;

        /* Humidity sensor is optional */
        if (SENSORS_IIO_HUM_NAME[0]) {
            if (iio_resolve_device(SENSORS_IIO_HUM_NAME,
                                   s_iio_hum_dev, sizeof(s_iio_hum_dev)) != 0)
                log_warn("IIO: humidity chip \"%s\" not found, humidity will be 0",
                         SENSORS_IIO_HUM_NAME);
        }
    }

    if (!s_iio_accel_dev[0])
        return ERROR_FILE_NOT_FOUND;

    /* Scale factors are constant per device — cache after first successful read */
    static float accel_scale = 0, temp_scale = 0, temp_offset = 0;
    static float hum_scale = 0, press_scale = 0;
    static int scales_loaded = 0;
    if (!scales_loaded) {
        accel_scale = iio_read_float(s_iio_accel_dev, "in_accel_scale");
        temp_scale  = iio_read_float(s_iio_accel_dev, "in_temp_scale");
        temp_offset = iio_read_float(s_iio_accel_dev, "in_temp_offset");
        if (s_iio_hum_dev[0]) {
            hum_scale   = iio_read_float(s_iio_hum_dev, "in_humidityrelative_scale");
            press_scale = iio_read_float(s_iio_hum_dev, "in_pressure_scale");
        }
        /* Fallback: if scale is zero (missing attribute), assume 1.0 */
        if (accel_scale == 0.0f) accel_scale = 1.0f;
        if (temp_scale  == 0.0f) temp_scale  = 1.0f;
        if (hum_scale   == 0.0f) hum_scale   = 1.0f;
        if (press_scale == 0.0f) press_scale = 1.0f;
        scales_loaded = 1;
        log_info("IIO: scales accel=%.6f temp=%.6f offset=%.1f hum=%.6f press=%.6f",
                 accel_scale, temp_scale, temp_offset, hum_scale, press_scale);
    }

    /* Read raw values and apply calibration:
     *   value_si = raw * scale + offset */
    sensors_data_t s;
    memset(&s, 0, sizeof(s));
    s.timestamp      = get_current_timestamp_ms();
    s.acceleration_x = iio_read_float(s_iio_accel_dev, "in_accel_x_raw") * accel_scale;
    s.acceleration_y = iio_read_float(s_iio_accel_dev, "in_accel_y_raw") * accel_scale;
    s.acceleration_z = iio_read_float(s_iio_accel_dev, "in_accel_z_raw") * accel_scale;
    s.temperature    = iio_read_float(s_iio_accel_dev, "in_temp_raw") * temp_scale + temp_offset;
    if (s_iio_hum_dev[0]) {
        s.humidity = iio_read_float(s_iio_hum_dev, "in_humidityrelative_raw") * hum_scale;
        s.pressure = iio_read_float(s_iio_hum_dev, "in_pressure_raw") * press_scale;
    }
    s.sensor_count   = 0;

    *out = s;
    return SUCCESS;
}

/* --- JSON file backend (emulator) --- */

static int read_sensors_json(sensors_data_t *out)
{
    FILE *f = fopen(SENSORS_JSON_PATH, "r");
    if (!f) {
        return ERROR_FILE_NOT_FOUND;
    }

    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);

    if (n == 0) {
        return ERROR_INVALID_DATA;
    }
    buf[n] = '\0';

    sensors_data_t s;
    memset(&s, 0, sizeof(s));

    /* ---- timestamp normalization ----
    * Epoch-ms is required (same as video/audio/timeline).
    * Sources often provide:
    *  - epoch seconds (10 digits) -> multiply by 1000
    *  - relative time / small values -> replace with now_ms
    */
    uint64_t ts_ms = 0;
    char *p;

    p = strstr(buf, "\"timestamp\"");
    if (p) {
        unsigned long long tmp = 0;
        if (sscanf(p, "\"timestamp\"%*[^0-9]%llu", &tmp) == 1) {
            ts_ms = (uint64_t)tmp;
        }
    }

    uint64_t now_ms = get_current_timestamp_ms();

    if (ts_ms == 0) {
        ts_ms = now_ms;
    } else {
        /* if it looks like epoch seconds */
        if (ts_ms < 100000000000ULL) {          /* < ~1973 in ms, definitely not ms-epoch */
            ts_ms *= 1000ULL;
        }
        /* if still too small for modern epoch-ms — treat as relative */
        if (ts_ms < 1600000000000ULL) {         /* < 2020-09 in ms */
            ts_ms = now_ms;
        }
    }

    s.timestamp = ts_ms;

    /* ---- ax ---- */
    p = strstr(buf, "\"ax\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"ax\"%*[^-0-9]%f", &v) == 1) {
            s.acceleration_x = v;
        }
    }

    /* ---- ay ---- */
    p = strstr(buf, "\"ay\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"ay\"%*[^-0-9]%f", &v) == 1) {
            s.acceleration_y = v;
        }
    }

    /* ---- az ---- */
    p = strstr(buf, "\"az\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"az\"%*[^-0-9]%f", &v) == 1) {
            s.acceleration_z = v;
        }
    }

    /* ---- temp ---- */
    p = strstr(buf, "\"temp\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"temp\"%*[^-0-9]%f", &v) == 1) {
            s.temperature = v;
        }
    }

    /* ---- hum ---- */
    p = strstr(buf, "\"hum\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"hum\"%*[^-0-9]%f", &v) == 1) {
            s.humidity = v;
        }
    }

    /* ---- press (atmospheric pressure, hPa) ---- */
    p = strstr(buf, "\"press\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"press\"%*[^-0-9]%f", &v) == 1) {
            s.pressure = v;
        }
    }

    /* ---- gx (gyro roll rate, deg/s) ---- */
    p = strstr(buf, "\"gx\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"gx\"%*[^-0-9]%f", &v) == 1) {
            s.gyro_x = v;
        }
    }

    /* ---- gy (gyro pitch rate, deg/s) ---- */
    p = strstr(buf, "\"gy\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"gy\"%*[^-0-9]%f", &v) == 1) {
            s.gyro_y = v;
        }
    }

    /* ---- gz (gyro yaw rate, deg/s) ---- */
    p = strstr(buf, "\"gz\"");
    if (p) {
        float v = 0.0f;
        if (sscanf(p, "\"gz\"%*[^-0-9]%f", &v) == 1) {
            s.gyro_z = v;
        }
    }

    s.sensor_count = 0; /* no additional sensors yet */

    *out = s;
    return SUCCESS;
}

/* --- Dispatch: pick backend based on config --- */

static int read_sensors_data(sensors_data_t *out)
{
    if (!out) return ERROR_INVALID_PARAMETER;
    if (strcmp(SENSORS_SOURCE, "iio") == 0)
        return read_sensors_iio(out);
    return read_sensors_json(out);
}


// ============================================================================
// CAN (SocketCAN) — dedicated reader thread, see can_reader.c
// ============================================================================

static uint64_t g_can_retry_after_ms = 0;   /* backoff: don't retry until this time */

static void ensure_can_reader_started(void)
{
    if (g_can_reader_started) return;

    /* Retry every 5 seconds (interface may not be ready yet at startup) */
    uint64_t now = get_current_timestamp_ms();
    if (now < g_can_retry_after_ms) return;
    g_can_retry_after_ms = now + 5000;

    int rc = can_reader_start(g_cfg->can_interface,
                              g_cfg->can_filter_ids,
                              g_cfg->can_filter_count);
    if (rc == 0) {
        g_can_reader_started = 1;
        log_info("CAN: reader started successfully on '%s' with %d filter IDs",
                 g_cfg->can_interface, g_cfg->can_filter_count);
    }

    /* Initialize event recorder alongside CAN reader */
    if (!g_event_recorder_started && g_cfg->event_recorder_enabled) {
        event_recorder_config_t ecfg = {
            .brake_g       = g_cfg->event_brake_g,
            .collision_g   = g_cfg->event_collision_g,
            .accel_g       = g_cfg->event_accel_g,
            .rollover_deg  = g_cfg->event_rollover_deg,
            .debounce_ms   = g_cfg->event_debounce_ms,
            .enabled       = 1,
        };
        if (event_recorder_init(&ecfg) == 0) {
            g_event_recorder_started = 1;
        }
    }
}



// ============================================================================
// RSSI (cellular signal strength) — live only, not stored
// ============================================================================

/* Convert AT+CSQ raw value (0-31) to dBm using 3GPP formula */
static int16_t csq_to_dbm(uint8_t csq) {
    if (csq > 31) return 0;  /* 99 = unknown */
    return (int16_t)(-113 + 2 * csq);
}

/* Convert dBm to 0-5 signal bars */
static uint8_t dbm_to_bars(int16_t dbm) {
    if (dbm == 0)    return 0;
    if (dbm <= -110) return 0;
    if (dbm <= -100) return 1;
    if (dbm <= -90)  return 2;
    if (dbm <= -80)  return 3;
    if (dbm <= -70)  return 4;
    return 5;
}

/* JSON file backend (emulator) */
static int read_rssi_json(rssi_data_t *out)
{
    FILE *f = fopen(RSSI_JSON_PATH, "r");
    if (!f) return ERROR_FILE_NOT_FOUND;

    char buf[512];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);

    if (n == 0) return ERROR_INVALID_DATA;
    buf[n] = '\0';

    memset(out, 0, sizeof(*out));
    out->timestamp = get_current_timestamp_ms();

    /* parse rssi_dbm */
    char *p = strstr(buf, "\"rssi_dbm\"");
    if (p) {
        int v = 0;
        if (sscanf(p, "\"rssi_dbm\"%*[^-0-9]%d", &v) == 1) {
            out->rssi_dbm = (int16_t)v;
        }
    }

    /* parse csq (optional — may be absent in emulator) */
    p = strstr(buf, "\"csq\"");
    if (p) {
        int v = 0;
        if (sscanf(p, "\"csq\"%*[^0-9]%d", &v) == 1) {
            out->csq_raw = (uint8_t)v;
        }
    } else if (out->rssi_dbm != 0) {
        /* reverse-compute CSQ from dBm */
        int csq = (out->rssi_dbm + 113) / 2;
        if (csq < 0) csq = 0;
        if (csq > 31) csq = 31;
        out->csq_raw = (uint8_t)csq;
    }

    out->signal_bars = dbm_to_bars(out->rssi_dbm);
    return SUCCESS;
}

/* Serial modem backend (AT+CSQ via /dev/ttyUSBx) */
static int read_rssi_serial(rssi_data_t *out)
{
    if (RSSI_MODEM_DEVICE[0] == '\0') return ERROR_FILE_NOT_FOUND;

    int fd = open(RSSI_MODEM_DEVICE, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return ERROR_FILE_NOT_FOUND;

    /* Configure serial: 115200 8N1, no flow control */
    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) { close(fd); return ERROR_DEVICE_IO; }
    cfsetispeed(&tty, B115200);
    cfsetospeed(&tty, B115200);
    tty.c_cflag = (tty.c_cflag & ~CSIZE) | CS8;
    tty.c_cflag &= ~(PARENB | CSTOPB | CRTSCTS);
    tty.c_cflag |= CLOCAL | CREAD;
    tty.c_lflag = 0;
    tty.c_iflag = 0;
    tty.c_oflag = 0;
    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 10;  /* 1 second timeout */
    tcsetattr(fd, TCSANOW, &tty);
    tcflush(fd, TCIOFLUSH);

    /* Switch to blocking for read */
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);

    /* Send AT+CSQ */
    const char *cmd = "AT+CSQ\r";
    if (write(fd, cmd, strlen(cmd)) < 0) { close(fd); return ERROR_DEVICE_IO; }

    /* Read response (expect "+CSQ: N,M\r\nOK") */
    char resp[128];
    memset(resp, 0, sizeof(resp));
    size_t total = 0;
    for (int i = 0; i < 10 && total < sizeof(resp) - 1; i++) {
        ssize_t r = read(fd, resp + total, sizeof(resp) - 1 - total);
        if (r > 0) total += (size_t)r;
        if (strstr(resp, "OK")) break;
        if (strstr(resp, "ERROR")) break;
    }
    close(fd);

    /* Parse "+CSQ: N,M" */
    char *csq_str = strstr(resp, "+CSQ:");
    if (!csq_str) return ERROR_INVALID_DATA;

    int csq = 99, ber = 99;
    if (sscanf(csq_str, "+CSQ: %d,%d", &csq, &ber) < 1) return ERROR_INVALID_DATA;

    memset(out, 0, sizeof(*out));
    out->timestamp = get_current_timestamp_ms();
    out->csq_raw = (uint8_t)csq;
    out->rssi_dbm = csq_to_dbm(out->csq_raw);
    out->signal_bars = dbm_to_bars(out->rssi_dbm);

    return SUCCESS;
}

/* Dispatch based on config */
static int read_rssi_data(rssi_data_t *out)
{
    if (strcmp(RSSI_SOURCE, "serial") == 0) {
        return read_rssi_serial(out);
    }
    return read_rssi_json(out);
}

static uint64_t g_last_rssi_time = 0;

// ============================================================================
// MAIN ENTRY
// ============================================================================

int process_incoming_data(void)
{
    uint64_t now_ms = get_current_timestamp_ms();

    /* rate-limited diagnostics */
    static uint64_t s_last_gps_warn_ms     = 0;
    static uint64_t s_last_sensors_warn_ms = 0;
    static uint64_t s_last_can_warn_ms     = 0;
    static uint64_t s_last_rssi_warn_ms    = 0;

    static uint64_t s_last_gps_ok_ms       = 0;
    static uint64_t s_last_sensors_ok_ms   = 0;
    static uint64_t s_last_can_ok_ms       = 0;

    // --------------------------- AUDIO (~25 Hz) ----------------------------
    // Audio is captured by dedicated thread - just ensure it's running
    if (!g_audio_ring.running && now_ms - g_last_audio_time >= 1000) {
        int rc = init_audio_capture();
        if (rc == SUCCESS) {
            start_audio_thread();
        }
        g_last_audio_time = now_ms;
    }

    // --------------------------- GPS (10 Hz, UBX-NAV-PVT) ----------------------------
    if (now_ms - g_last_gps_time >= 100) {
        gps_data_t gps;
        int rc = read_gps_data(&gps);

        if (rc == SUCCESS) {
            int wrc = data_synchronizer_write_gps(&gps);
            if (wrc != SUCCESS) {
                log_error("GPS: data_synchronizer_write_gps failed: %d", wrc);
            } else {
                live_telemetry_update_gps(&gps);

                if (s_last_gps_ok_ms == 0 || (now_ms - s_last_gps_ok_ms) >= 2000) {
                    s_last_gps_ok_ms = now_ms;
                    log_debug("GPS: enqueued ok ts_ms=%llu lat=%.6f lon=%.6f fix=%u sats=%u",
                             (unsigned long long)gps.timestamp,
                             gps.latitude, gps.longitude,
                             (unsigned)gps.fix_type,
                             (unsigned)gps.satellites);
                }
            }
        } else {
            /* IMPORTANT: previously this was DEBUG and the cause was not visible */
            if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_INVALID_DATA) {
                if (s_last_gps_warn_ms == 0 || (now_ms - s_last_gps_warn_ms) >= 2000) {
                    s_last_gps_warn_ms = now_ms;
                    log_warn("GPS: read failed rc=%d (device primary='%s' fallback='%s')",
                             rc, GPS_DEVICE_PRIMARY, GPS_DEVICE_FALLBACK);
                }
            } else {
                log_warn("GPS: read failed rc=%d", rc);
            }
        }

        g_last_gps_time = now_ms;
    }

    // --------------------------- SENSORS (~10 Hz) ----------------------------
    if (now_ms - g_last_sensors_time >= 100) {
        sensors_data_t s;
        int rc = read_sensors_data(&s);

        if (rc == SUCCESS) {
            /* Deduplicate: skip if timestamp unchanged (emitter update < read rate) */
            static uint64_t s_prev_sensor_ts = 0;
            int is_dup = (s.timestamp == s_prev_sensor_ts);
            s_prev_sensor_ts = s.timestamp;

            if (is_dup) {
                /* Still update live view, but don't store or feed event recorder */
                live_telemetry_update_sensors(&s);
            } else {
                int wrc = data_synchronizer_write_sensors(&s);
                if (wrc != SUCCESS) {
                    log_error("SENSORS: data_synchronizer_write_sensors failed: %d", wrc);
                } else {
                    live_telemetry_update_sensors(&s);

                    /* Feed IMU data to event recorder at sensor rate */
                    if (g_event_recorder_started) {
                        event_recorder_feed_imu(
                            (uint32_t)(s.timestamp & 0xFFFFFFFF),
                            s.acceleration_x, s.acceleration_y, s.acceleration_z,
                            s.gyro_x, s.gyro_y, s.gyro_z);
                    }

                    if (s_last_sensors_ok_ms == 0 || (now_ms - s_last_sensors_ok_ms) >= 2000) {
                        s_last_sensors_ok_ms = now_ms;
                        log_debug("SENSORS: enqueued ok ts_ms=%llu ax=%.2f ay=%.2f az=%.2f T=%.1f H=%.1f P=%.1f",
                                 (unsigned long long)s.timestamp,
                                 s.acceleration_x, s.acceleration_y, s.acceleration_z,
                                 s.temperature, s.humidity, s.pressure);
                    }
                }
            }
        } else {
            if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_INVALID_DATA) {
                if (s_last_sensors_warn_ms == 0 || (now_ms - s_last_sensors_warn_ms) >= 2000) {
                    s_last_sensors_warn_ms = now_ms;
                    log_warn("SENSORS: read failed rc=%d (path='%s')", rc, SENSORS_JSON_PATH);
                }
            } else {
                log_warn("SENSORS: read_sensors_data() failed: %d", rc);
            }
        }

        g_last_sensors_time = now_ms;
    }

    // --------------------------- CAN (reader thread → snapshot) -----------
    {
        ensure_can_reader_started();

        /* Store at telemetry.can_rate_hz: the CAN area and the export's
         * read window are sized for that rate, while the bus delivers
         * snapshots much faster (the emulator sends every PGN at 100 Hz). */
        static uint64_t s_last_can_store_ms = 0;
        const uint64_t can_period_ms = CAN_UPDATE_RATE > 0 ? 1000u / (uint64_t)CAN_UPDATE_RATE : 100u;
        can_data_t c;
        if (now_ms - s_last_can_store_ms >= can_period_ms && can_reader_consume_snapshot(&c)) {
            s_last_can_store_ms = now_ms;
            int wrc = data_synchronizer_write_can(&c);
            if (wrc != SUCCESS) {
                log_error("CAN: data_synchronizer_write_can failed: %d", wrc);
            } else {
                live_telemetry_update_can(&c);

                if (s_last_can_ok_ms == 0 || (now_ms - s_last_can_ok_ms) >= 2000) {
                    s_last_can_ok_ms = now_ms;
                    log_debug("CAN: snapshot ok ts_ms=%u valid=0x%04x speed=%.1f rpm=%.0f",
                             (unsigned)c.timestamp_ms,
                             (unsigned)c.valid_mask,
                             c.speed_kmh, c.rpm);
                }
            }
        } else {
            if (!g_can_reader_started) {
                if (s_last_can_warn_ms == 0 || (now_ms - s_last_can_warn_ms) >= 5000) {
                    s_last_can_warn_ms = now_ms;
                    log_warn("CAN: reader not started (interface=%s). If you use vcan: ip link add dev vcan0 type vcan; ip link set vcan0 up",
                             g_cfg->can_interface);
                }
            }
        }
    }

    // --------------------------- RSSI (1 Hz) ----------------------------
    if (now_ms - g_last_rssi_time >= 1000) {
        rssi_data_t r;
        int rc = read_rssi_data(&r);
        if (rc == SUCCESS) {
            live_telemetry_update_rssi(&r);
            static uint64_t s_last_rssi_ok_ms = 0;
            if (s_last_rssi_ok_ms == 0 || (now_ms - s_last_rssi_ok_ms) >= 5000) {
                s_last_rssi_ok_ms = now_ms;
                log_info("RSSI: OK dBm=%d bars=%u csq=%u (source=%s)", r.rssi_dbm, r.signal_bars, r.csq_raw, RSSI_SOURCE);
            }
        } else {
            if (s_last_rssi_warn_ms == 0 || (now_ms - s_last_rssi_warn_ms) >= 10000) {
                s_last_rssi_warn_ms = now_ms;
                log_warn("RSSI: read failed rc=%d (source=%s)", rc, RSSI_SOURCE);
            }
        }
        g_last_rssi_time = now_ms;
    }

    return SUCCESS;
}

