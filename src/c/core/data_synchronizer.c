#include "data_synchronizer.h"
#include "system_log.h"
#include "logger.h"
#include "storage_manager.h"
#include "common_utils.h"
#include "raw_storage.h"
#include "common.h"
#include "time_management.h"

#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <time.h>
#include <pthread.h>

static pthread_mutex_t g_audio_mon_mutex = PTHREAD_MUTEX_INITIALIZER;

// Forward declaration
static int data_synchronizer_calibrate(void);

static data_synchronizer_t g_synchronizer;
static int g_synchronizer_initialized = 0;
// Number of video frames (chunks) enqueued and actually written to raw_storage
static uint64_t g_video_enqueued[MAX_CAMERAS];
static uint64_t g_video_dequeued[MAX_CAMERAS];
static int g_audio_monitor_fd = -1;
// Number of video frames dropped by the synchronizer due to overflow/throttling per camera
static uint64_t g_video_dropped_overflow[MAX_CAMERAS];

// Minimum video frame duration (40 ms = 25 fps)
// Used when actual duration is unknown
#define VIDEO_FRAME_DURATION_MS 40

//============================================================================================
// Private functions
static int add_to_buffer(data_type_t type, uint64_t timestamp, const void *data,
                         uint32_t size, uint32_t camera_id);

// Check for pending data in queues.
// IMPORTANT: must be called under g_synchronizer.mutex!
static int synchronizer_has_pending_data_nolock(void)
{
    for (int cam = 0; cam < g_cfg->camera_count; cam++)
    {
        if (g_synchronizer.video_read_index[cam] != g_synchronizer.video_write_index[cam])
            return 1;
    }

    if (g_synchronizer.audio_read_index   != g_synchronizer.audio_write_index)   return 1;
    if (g_synchronizer.gps_read_index     != g_synchronizer.gps_write_index)     return 1;
    if (g_synchronizer.sensors_read_index != g_synchronizer.sensors_write_index) return 1;
    if (g_synchronizer.can_read_index     != g_synchronizer.can_write_index)     return 1;

    return 0;
}


// FIFO helper functions
static void audio_monitor_close_fifo(void)
{
    pthread_mutex_lock(&g_audio_mon_mutex);
    if (g_audio_monitor_fd >= 0)
    {
        close(g_audio_monitor_fd);
        g_audio_monitor_fd = -1;
    }
    pthread_mutex_unlock(&g_audio_mon_mutex);
}

static void audio_monitor_open_fifo_if_needed(void)
{
    pthread_mutex_lock(&g_audio_mon_mutex);
    if (g_audio_monitor_fd >= 0)
    {
        pthread_mutex_unlock(&g_audio_mon_mutex);
        return;
    }

    // Create FIFO if it does not exist yet
    if (mkfifo(AUDIO_MONITOR_FIFO_PATH, 0666) < 0 && errno != EEXIST)
    {
        log_error("AUDIO_MON: mkfifo(%s) failed: %s",
                  AUDIO_MONITOR_FIFO_PATH, strerror(errno));
        pthread_mutex_unlock(&g_audio_mon_mutex);
        return;
    }

    // Open for writing in non-blocking mode.
    // If no reader yet (ENXIO) — do not treat as an error.
    int fd = open(AUDIO_MONITOR_FIFO_PATH, O_WRONLY | O_NONBLOCK);
    if (fd < 0)
    {
        if (errno != ENXIO)
        {
            log_error("AUDIO_MON: open(%s) failed: %s",
                      AUDIO_MONITOR_FIFO_PATH, strerror(errno));
        }
        pthread_mutex_unlock(&g_audio_mon_mutex);
        return;
    }

    g_audio_monitor_fd = fd;
    pthread_mutex_unlock(&g_audio_mon_mutex);
}

static void audio_monitor_write(const uint8_t *data, uint32_t size)
{
    if (!data || size == 0)
    {
        return;
    }

    pthread_mutex_lock(&g_audio_mon_mutex);
    if (g_audio_monitor_fd < 0)
    {
        pthread_mutex_unlock(&g_audio_mon_mutex);
        audio_monitor_open_fifo_if_needed();
        pthread_mutex_lock(&g_audio_mon_mutex);
        if (g_audio_monitor_fd < 0)
        {
            pthread_mutex_unlock(&g_audio_mon_mutex);
            return;
        }
    }
    ssize_t wr = write(g_audio_monitor_fd, data, size);
    if (wr < 0)
    {
        if (errno == EPIPE)
        {
            // Reader closed the FIFO — close the descriptor until next attempt
            close(g_audio_monitor_fd);
            g_audio_monitor_fd = -1;
        }
        else
        {
            log_error("AUDIO_MON: write(%s) failed: %s",
                      AUDIO_MONITOR_FIFO_PATH, strerror(errno));
        }
    }
    pthread_mutex_unlock(&g_audio_mon_mutex);
}

// Initialize the synchronizer for incoming daemon data
int data_synchronizer_init(void)
{
    if (g_synchronizer_initialized)
    {
        return SUCCESS;
    }

    log_info("Initializing data synchronizer");

    // Zero-initialize the entire structure first to avoid
    // overwriting already-initialized primitives later.
    memset(&g_synchronizer, 0, sizeof(g_synchronizer));

    // Initialize mutex and condition variable
    if (pthread_mutex_init(&g_synchronizer.mutex, NULL) != 0)
    {
        log_error("Failed to initialize synchronizer mutex");
        return ERROR_STORAGE_INIT;
    }

    if (pthread_cond_init(&g_synchronizer.data_ready, NULL) != 0)
    {
        log_error("Failed to initialize synchronizer condition variable");
        pthread_mutex_destroy(&g_synchronizer.mutex);
        return ERROR_STORAGE_INIT;
    }

    for (int cam = 0; cam < MAX_CAMERAS; cam++)
    {
        for (int i = 0; i < SYNC_BUFFER_SIZE; i++)
        {
            g_synchronizer.video_buffers[cam][i].data = NULL;
            g_synchronizer.video_buffers[cam][i].size = 0;
        }
        g_synchronizer.video_write_index[cam] = 0;
        g_synchronizer.video_read_index[cam] = 0;

        // Per-camera counters
        g_video_enqueued[cam] = 0;
        g_video_dequeued[cam] = 0;
        g_video_dropped_overflow[cam] = 0;
    }

    for (int i = 0; i < SYNC_BUFFER_SIZE; i++)
    {
        g_synchronizer.audio_buffer[i].data = NULL;
        g_synchronizer.audio_buffer[i].size = 0;
        g_synchronizer.gps_buffer[i].data = NULL;
        g_synchronizer.gps_buffer[i].size = 0;
        g_synchronizer.sensors_buffer[i].data = NULL;
        g_synchronizer.sensors_buffer[i].size = 0;
        g_synchronizer.can_buffer[i].data = NULL;
        g_synchronizer.can_buffer[i].size = 0;
    }

    // Reference time (ms)
    timestamp_t_simple now = get_system_timestamp_ms();
    g_synchronizer.time_reference = now;

    // Reset time offsets for all data types
    for (int i = 0; i < 5; i++)
    {
        g_synchronizer.time_offsets[i] = 0;
    }

    g_synchronizer.calibration_done = false;
    g_synchronizer.calibration_start = 0;
    g_synchronizer.calibration_samples = 0;

    g_synchronizer.initialized = true;
    g_synchronizer_initialized = 1;

    // Start calibration
    data_synchronizer_calibrate();

    system_log_add_entry(EVENT_SYSTEM_START, 0, SEVERITY_INFO,
                         "Data synchronizer initialized successfully");
    log_info("Data synchronizer initialized successfully");

    return SUCCESS;
}

int data_synchronizer_cleanup(void)
{
    if (!g_synchronizer_initialized)
    {
        return SUCCESS;
    }

    log_info("Cleaning up data synchronizer");

    pthread_mutex_lock(&g_synchronizer.mutex);

    // Free all buffers
    for (int cam = 0; cam < MAX_CAMERAS; cam++)
    {
        for (int i = 0; i < SYNC_BUFFER_SIZE; i++)
        {
            if (g_synchronizer.video_buffers[cam][i].data)
            {
                free(g_synchronizer.video_buffers[cam][i].data);
                g_synchronizer.video_buffers[cam][i].data = NULL;
            }
        }
    }

    // Free all buffer types
    for (int i = 0; i < SYNC_BUFFER_SIZE; i++)
    {
        if (g_synchronizer.audio_buffer[i].data)
        {
            free(g_synchronizer.audio_buffer[i].data);
            g_synchronizer.audio_buffer[i].data = NULL;
        }
        if (g_synchronizer.gps_buffer[i].data)
        {
            free(g_synchronizer.gps_buffer[i].data);
            g_synchronizer.gps_buffer[i].data = NULL;
        }
        if (g_synchronizer.sensors_buffer[i].data)
        {
            free(g_synchronizer.sensors_buffer[i].data);
            g_synchronizer.sensors_buffer[i].data = NULL;
        }
        if (g_synchronizer.can_buffer[i].data)
        {
            free(g_synchronizer.can_buffer[i].data);
            g_synchronizer.can_buffer[i].data = NULL;
        }
    }

    g_synchronizer.initialized = false;
    g_synchronizer_initialized = 0;

    pthread_mutex_unlock(&g_synchronizer.mutex);

    // Close audio monitoring FIFO
    audio_monitor_close_fifo();

    pthread_cond_destroy(&g_synchronizer.data_ready);
    pthread_mutex_destroy(&g_synchronizer.mutex);

    log_info("Data synchronizer cleanup completed");
    return SUCCESS;
}

int data_synchronizer_write_video(uint32_t camera_id, const uint8_t *data,
                                  uint32_t size, uint64_t timestamp)
{
    if (!g_synchronizer_initialized)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    /* camera_id comes from rtp_receiver as 0..MAX_CAMERAS-1 */
    if (!CAMERA_ID_VALID(camera_id) || !data || size == 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    uint64_t corrected_timestamp = timestamp + g_synchronizer.time_offsets[DATA_TYPE_VIDEO];

    pthread_mutex_lock(&g_synchronizer.mutex);

    int result = add_to_buffer(DATA_TYPE_VIDEO, corrected_timestamp, data, size, camera_id);

    if (result == SUCCESS)
    {
        g_video_enqueued[camera_id]++;

        pthread_cond_signal(&g_synchronizer.data_ready);
    }
    else
    {
        log_error("SYNC: VIDEO ENQ FAILED cam=%u size=%u ts_ms=%llu rc=%d",
                  (unsigned)camera_id,
                  (unsigned)size,
                  (unsigned long long)corrected_timestamp,
                  result);
    }

    pthread_mutex_unlock(&g_synchronizer.mutex);

    return result;
}


int data_synchronizer_write_audio(const uint8_t *data, uint32_t size,
                                  uint64_t timestamp)
{
    if (!g_synchronizer_initialized)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    if (!data || size == 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    // Apply time correction
    uint64_t corrected_timestamp = timestamp + g_synchronizer.time_offsets[DATA_TYPE_AUDIO];

    pthread_mutex_lock(&g_synchronizer.mutex);

    int result = add_to_buffer(DATA_TYPE_AUDIO, corrected_timestamp, data, size, 0);

    if (result == SUCCESS)
    {
        pthread_cond_signal(&g_synchronizer.data_ready);
    }

    pthread_mutex_unlock(&g_synchronizer.mutex);

    return result;
}

int data_synchronizer_write_gps(const gps_data_t *gps_data)
{
    if (!g_synchronizer_initialized)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    if (!gps_data)
    {
        return ERROR_INVALID_PARAMETER;
    }

    // Apply time correction
    uint64_t corrected_timestamp = gps_data->timestamp + g_synchronizer.time_offsets[DATA_TYPE_GPS];

    pthread_mutex_lock(&g_synchronizer.mutex);

    int result = add_to_buffer(DATA_TYPE_GPS, corrected_timestamp, gps_data,
                               sizeof(gps_data_t), 0);

    if (result == SUCCESS)
    {
        pthread_cond_signal(&g_synchronizer.data_ready);
    }

    pthread_mutex_unlock(&g_synchronizer.mutex);

    return result;
}

int data_synchronizer_write_sensors(const sensors_data_t *sensors_data)
{
    if (!g_synchronizer_initialized)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    if (!sensors_data)
    {
        return ERROR_INVALID_PARAMETER;
    }

    // Apply time correction
    uint64_t corrected_timestamp = sensors_data->timestamp + g_synchronizer.time_offsets[DATA_TYPE_SENSORS];

    pthread_mutex_lock(&g_synchronizer.mutex);

    int result = add_to_buffer(DATA_TYPE_SENSORS, corrected_timestamp, sensors_data,
                               sizeof(sensors_data_t), 0);

    if (result == SUCCESS)
    {
        pthread_cond_signal(&g_synchronizer.data_ready);
    }

    pthread_mutex_unlock(&g_synchronizer.mutex);

    return result;
}

int data_synchronizer_write_can(const can_data_t *can_data)
{
    if (!g_synchronizer_initialized)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    if (!can_data)
    {
        return ERROR_INVALID_PARAMETER;
    }

    // Apply time correction (timestamp already in ms)
    uint64_t corrected_timestamp = (uint64_t)can_data->timestamp_ms + g_synchronizer.time_offsets[DATA_TYPE_CAN];

    pthread_mutex_lock(&g_synchronizer.mutex);

    int result = add_to_buffer(DATA_TYPE_CAN, corrected_timestamp, can_data,
                               sizeof(can_data_t), 0);

    if (result == SUCCESS)
    {
        pthread_cond_signal(&g_synchronizer.data_ready);
    }

    pthread_mutex_unlock(&g_synchronizer.mutex);

    return result;
}

static int data_synchronizer_calibrate(void)
{
    if (!g_synchronizer_initialized)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    log_info("Starting data synchronizer calibration");

    pthread_mutex_lock(&g_synchronizer.mutex);

    g_synchronizer.calibration_done = false;
    g_synchronizer.calibration_start = data_synchronizer_get_current_time();
    g_synchronizer.calibration_samples = 0;

    // Reset offsets
    for (int i = 0; i < 5; i++)
    {
        g_synchronizer.time_offsets[i] = 0;
    }

    pthread_mutex_unlock(&g_synchronizer.mutex);

    // In a real system there would be complex calibration logic here
    // For now a simple heuristic is used

    log_info("Data synchronizer calibration completed");
    return SUCCESS;
}

uint64_t data_synchronizer_get_current_time(void)
{
    timestamp_t_simple ts = get_system_timestamp_ms();
    return ts;
}

// ==================== PRIVATE FUNCTIONS ====================

static int add_to_buffer(data_type_t type, uint64_t timestamp, const void *data,
                         uint32_t size, uint32_t camera_id)
{
    data_buffer_t *buffer = NULL;
    uint32_t *write_index = NULL;
    uint32_t *read_index = NULL;
    int cam_index = -1; /* camera index 0..MAX_CAMERAS-1 for video statistics */

    // Select the corresponding buffer and indices
    switch (type)
    {
    case DATA_TYPE_VIDEO:
        if (!CAMERA_ID_VALID(camera_id))
        {
            return ERROR_INVALID_CAMERA;
        }
        cam_index = (int)camera_id;
        buffer = g_synchronizer.video_buffers[cam_index];
        write_index = &g_synchronizer.video_write_index[cam_index];
        read_index = &g_synchronizer.video_read_index[cam_index];
        break;

    case DATA_TYPE_AUDIO:
        buffer = g_synchronizer.audio_buffer;
        write_index = &g_synchronizer.audio_write_index;
        read_index = &g_synchronizer.audio_read_index;
        break;

    case DATA_TYPE_GPS:
        buffer = g_synchronizer.gps_buffer;
        write_index = &g_synchronizer.gps_write_index;
        read_index = &g_synchronizer.gps_read_index;
        break;

    case DATA_TYPE_SENSORS:
        buffer = g_synchronizer.sensors_buffer;
        write_index = &g_synchronizer.sensors_write_index;
        read_index = &g_synchronizer.sensors_read_index;
        break;

    case DATA_TYPE_CAN:
        buffer = g_synchronizer.can_buffer;
        write_index = &g_synchronizer.can_write_index;
        read_index = &g_synchronizer.can_read_index;
        break;

    default:
        return ERROR_INVALID_PARAMETER;
    }

    /* Current ring buffer occupancy */
    uint32_t cur_depth;
    if (*write_index >= *read_index)
        cur_depth = *write_index - *read_index;
    else
        cur_depth = SYNC_BUFFER_SIZE - *read_index + *write_index;

    uint32_t next_index = (*write_index + 1) % SYNC_BUFFER_SIZE;

    /* ---------- VIDEO policy: throttling and drop NEWEST ---------- */
    if (type == DATA_TYPE_VIDEO && cam_index >= 0)
    {
        /* High fill level: buffer is almost full.
         * Do not add a new frame to avoid pushing out history.
         *
         * IMPORTANT: At 95% massive drops occurred (50%+).
         * Raised to 99.5% — drop only when buffer is nearly full.
         * On complete overflow (below) drop-oldest will trigger.
         */
        uint32_t high_watermark = SYNC_BUFFER_SIZE - 32;  // 99.6% - only last 32 slots reserved

        if (cur_depth >= high_watermark)
        {
            g_video_dropped_overflow[cam_index]++;

            /* Log every 5000th drop (less frequent since drops should be rare) */
            if ((g_video_dropped_overflow[cam_index] % 5000ULL) == 1ULL)
            {
                log_warn("SYNC: VIDEO buffer CRITICAL for cam=%u depth=%u/%u, "
                         "dropping NEWEST frames (total_dropped=%llu)",
                         (unsigned)camera_id,
                         (unsigned)cur_depth,
                         (unsigned)SYNC_BUFFER_SIZE,
                         (unsigned long long)g_video_dropped_overflow[cam_index]);
            }

            /* Do not modify the buffer — simply skip enqueuing the frame.
             * Return SUCCESS so rtp_receiver does not treat this as an error.
             */
            return SUCCESS;
        }
    }

    /* ---------- Common overflow check for other data types ---------- */
    if (next_index == *read_index)
    {
        log_warn("Buffer overflow for data type %d, dropping oldest data", type);

        // For video, count this as an overflow drop
        if (type == DATA_TYPE_VIDEO && cam_index >= 0)
        {
            g_video_dropped_overflow[cam_index]++;
        }

        // Free the oldest element
        if (buffer[*read_index].data)
        {
            free(buffer[*read_index].data);
            buffer[*read_index].data = NULL;
        }
        *read_index = (*read_index + 1) % SYNC_BUFFER_SIZE;
    }

    // Write data to the buffer
    buffer[*write_index].data = malloc(size);
    if (!buffer[*write_index].data)
    {
        return ERROR_OUT_OF_MEMORY;
    }

    memcpy(buffer[*write_index].data, data, size);
    buffer[*write_index].size = size;
    buffer[*write_index].timestamp = timestamp;
    buffer[*write_index].camera_id = camera_id;

    *write_index = next_index;

    //    log_debug("Added data to buffer type %d: size=%u, timestamp=%lu, camera=%u",
    //              type, size, timestamp, camera_id);

    return SUCCESS;
}

int data_synchronizer_process(void)
{
    enum { SYNC_BATCH_MAX = 256 };  /* increased for better throughput */

    if (!g_synchronizer_initialized)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    /* ---------- VIDEO ---------- */
    /* ===================== VIDEO (batch dequeue) ===================== */
    for (int cam = 0; cam < g_cfg->camera_count; cam++)
    {
        while (1)
        {
            uint8_t  *ptr[SYNC_BATCH_MAX];
            uint32_t  sz[SYNC_BATCH_MAX];
            uint64_t  ts[SYNC_BATCH_MAX];
            int n = 0;

            /* Dequeue a batch under a single mutex */
            pthread_mutex_lock(&g_synchronizer.mutex);

            while (n < SYNC_BATCH_MAX)
            {
                uint32_t r = g_synchronizer.video_read_index[cam];
                uint32_t w = g_synchronizer.video_write_index[cam];

                if (r == w)
                    break; /* empty */

                data_buffer_t *slot = &g_synchronizer.video_buffers[cam][r];
                ptr[n] = slot->data;
                sz[n]  = slot->size;
                ts[n]  = slot->timestamp;

                /* release the slot */
                slot->data = NULL;
                slot->size = 0;
                slot->timestamp = 0;

                g_synchronizer.video_read_index[cam] =
                    (g_synchronizer.video_read_index[cam] + 1) % SYNC_BUFFER_SIZE;

                n++;
            }

            pthread_mutex_unlock(&g_synchronizer.mutex);

            if (n == 0)
                break;

            /* Write the batch without mutex */
            video_chunk_item_t items[SYNC_BATCH_MAX];
            int m = 0;

            for (int i = 0; i < n; i++)
            {
                if (ptr[i] && sz[i] > 0)
                {
                    items[m].data = ptr[i];
                    items[m].size = sz[i];
                    items[m].start_ts_ms = ts[i];
                    /* end_ts = start + frame_duration (40ms for 25fps)
                     * If next frame exists, use its timestamp as a more accurate end_ts
                     */
                    if (i + 1 < n && ts[i + 1] > ts[i]) {
                        items[m].end_ts_ms = ts[i + 1];
                    } else {
                        items[m].end_ts_ms = ts[i] + VIDEO_FRAME_DURATION_MS;
                    }
                    m++;
                }
            }

            if (m > 0)
            {
                /* raw_storage expects camera_id = 0..MAX_CAMERAS-1 */
                int rc = raw_storage_write_video_chunk_batch((uint8_t)cam, items, m);
                if (rc != SUCCESS)
                {
                    /* log 1..MAX_CAMERAS for human readability */
                    log_error("SYNC: VIDEO batch write failed cam=%d rc=%d count=%d", cam + 1, rc, m);
                }
                else
                {
                    __atomic_add_fetch(&g_video_dequeued[cam], (uint64_t)m, __ATOMIC_RELAXED);
                }
            }


            /* free the buffers */
            for (int i = 0; i < n; i++)
            {
                if (ptr[i]) free(ptr[i]);
            }

        }
    }


    /* ===================== AUDIO (batch dequeue) ===================== */
    while (1)
    {
        uint8_t  *ptr[SYNC_BATCH_MAX];
        uint32_t  sz[SYNC_BATCH_MAX];
        uint64_t  ts[SYNC_BATCH_MAX];
        int n = 0;

        pthread_mutex_lock(&g_synchronizer.mutex);

        while (n < SYNC_BATCH_MAX)
        {
            uint32_t r = g_synchronizer.audio_read_index;
            uint32_t w = g_synchronizer.audio_write_index;

            if (r == w)
                break;

            data_buffer_t *slot = &g_synchronizer.audio_buffer[r];
            ptr[n] = slot->data;
            sz[n]  = slot->size;
            ts[n]  = slot->timestamp;

            slot->data = NULL;
            slot->size = 0;
            slot->timestamp = 0;

            g_synchronizer.audio_read_index =
                (g_synchronizer.audio_read_index + 1) % SYNC_BUFFER_SIZE;

            n++;
        }

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (n == 0)
            break;

        audio_chunk_item_t items[SYNC_BATCH_MAX];
        int m = 0;

        for (int i = 0; i < n; i++)
        {
            if (ptr[i] && sz[i] > 0)
            {
                items[m].data = ptr[i];
                items[m].size = sz[i];
                items[m].ts_ms = ts[i];
                m++;
            }
        }

        if (m > 0)
        {
            int rc = raw_storage_write_audio_chunk_batch(items, m);
            if (rc != SUCCESS)
            {
                log_error("SYNC: AUDIO batch write failed rc=%d count=%d", rc, m);
            }
        }

        /* free the buffers */
        for (int i = 0; i < n; i++)
        {
            if (ptr[i]) free(ptr[i]);
        }

    }


    /* ---------- GPS ---------- */
    while (1)
    {
        pthread_mutex_lock(&g_synchronizer.mutex);
        uint32_t r = g_synchronizer.gps_read_index;
        uint32_t w = g_synchronizer.gps_write_index;
        if (r == w)
        {
            pthread_mutex_unlock(&g_synchronizer.mutex);
            break;
        }

        data_buffer_t *slot = &g_synchronizer.gps_buffer[r];
        void *blob = slot->data;
        uint32_t sz = slot->size;

        slot->data = NULL;
        slot->size = 0;
        slot->timestamp = 0;
        g_synchronizer.gps_read_index =
            (g_synchronizer.gps_read_index + 1) % SYNC_BUFFER_SIZE;

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (blob && sz == sizeof(gps_data_t))
        {
            gps_data_t gps;
            memcpy(&gps, blob, sizeof(gps_data_t));

            int rc = raw_storage_write_gps_data(&gps);
            if (rc != SUCCESS)
            {
                log_error("data_synchronizer_process: failed to write gps: %d", rc);
            }
            free(blob);
        }
        else if (blob)
        {
            /* unknown size — just discard */
            free(blob);
        }
    }

    /* ---------- SENSORS ---------- */
    while (1)
    {
        pthread_mutex_lock(&g_synchronizer.mutex);
        uint32_t r = g_synchronizer.sensors_read_index;
        uint32_t w = g_synchronizer.sensors_write_index;
        if (r == w)
        {
            pthread_mutex_unlock(&g_synchronizer.mutex);
            break;
        }

        data_buffer_t *slot = &g_synchronizer.sensors_buffer[r];
        void *blob = slot->data;
        uint32_t sz = slot->size;

        slot->data = NULL;
        slot->size = 0;
        slot->timestamp = 0;
        g_synchronizer.sensors_read_index =
            (g_synchronizer.sensors_read_index + 1) % SYNC_BUFFER_SIZE;

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (blob && sz == sizeof(sensors_data_t))
        {
            sensors_data_t sensors;
            memcpy(&sensors, blob, sizeof(sensors_data_t));

            int rc = raw_storage_write_sensors_data(&sensors);
            if (rc != SUCCESS)
            {
                log_error("data_synchronizer_process: failed to write sensors: %d", rc);
            }
            free(blob);
        }
        else if (blob)
        {
            free(blob);
        }
    }

    /* ---------- CAN ---------- */
    while (1)
    {
        pthread_mutex_lock(&g_synchronizer.mutex);
        uint32_t r = g_synchronizer.can_read_index;
        uint32_t w = g_synchronizer.can_write_index;
        if (r == w)
        {
            pthread_mutex_unlock(&g_synchronizer.mutex);
            break;
        }

        data_buffer_t *slot = &g_synchronizer.can_buffer[r];
        void *blob = slot->data;
        uint32_t sz = slot->size;

        slot->data = NULL;
        slot->size = 0;
        slot->timestamp = 0;
        g_synchronizer.can_read_index =
            (g_synchronizer.can_read_index + 1) % SYNC_BUFFER_SIZE;

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (blob && sz == sizeof(can_data_t))
        {
            can_data_t can;
            memcpy(&can, blob, sizeof(can_data_t));

            int rc = raw_storage_write_can_data(&can);
            if (rc != SUCCESS)
            {
                log_error("data_synchronizer_process: failed to write CAN: %d", rc);
            }
            free(blob);
        }
        else if (blob)
        {
            free(blob);
        }
    }

    return SUCCESS;
}

int data_synchronizer_get_video_counters(uint64_t *frames_enqueued,
                                               uint64_t *frames_written,
                                               uint64_t *frames_dropped)
{
    if (!g_synchronizer_initialized)
        return ERROR_STORAGE_NOT_READY;

    pthread_mutex_lock(&g_synchronizer.mutex);

    uint64_t enq = 0, wr = 0, dr = 0;

    for (int cam = 0; cam < g_cfg->camera_count; ++cam)
    {
        enq += g_video_enqueued[cam];
        wr  += g_video_dequeued[cam];
        dr  += g_video_dropped_overflow[cam];
    }

    pthread_mutex_unlock(&g_synchronizer.mutex);

    if (frames_enqueued) *frames_enqueued = enq;
    if (frames_written)  *frames_written  = wr;
    if (frames_dropped)  *frames_dropped  = dr;

    return SUCCESS;
}


// Multi-threaded processing: video only for cameras [cam_start..cam_end)
// Returns number of processed chunks (>0 if data was present, 0 if no data)
// or ERROR_STORAGE_NOT_READY if storage is not ready
int data_synchronizer_process_video_range(int cam_start, int cam_end)
{
    enum { SYNC_BATCH_MAX = 256 };  /* increased for better throughput */

    if (!g_synchronizer_initialized)
        return ERROR_STORAGE_NOT_READY;

    if (cam_start < 0) cam_start = 0;
    if (cam_end > g_cfg->camera_count) cam_end = g_cfg->camera_count;

    int total_processed = 0;

    for (int cam = cam_start; cam < cam_end; cam++)
    {
        while (1)
        {
            uint8_t  *ptr[SYNC_BATCH_MAX];
            uint32_t  sz[SYNC_BATCH_MAX];
            uint64_t  ts[SYNC_BATCH_MAX];
            int n = 0;

            pthread_mutex_lock(&g_synchronizer.mutex);

            while (n < SYNC_BATCH_MAX)
            {
                uint32_t r = g_synchronizer.video_read_index[cam];
                uint32_t w = g_synchronizer.video_write_index[cam];

                if (r == w)
                    break;

                data_buffer_t *slot = &g_synchronizer.video_buffers[cam][r];
                ptr[n] = slot->data;
                sz[n]  = slot->size;
                ts[n]  = slot->timestamp;

                slot->data = NULL;
                slot->size = 0;
                slot->timestamp = 0;

                g_synchronizer.video_read_index[cam] =
                    (g_synchronizer.video_read_index[cam] + 1) % SYNC_BUFFER_SIZE;

                n++;
            }

            pthread_mutex_unlock(&g_synchronizer.mutex);

            if (n == 0)
                break;

            video_chunk_item_t items[SYNC_BATCH_MAX];
            int m = 0;

            for (int i = 0; i < n; i++)
            {
                if (ptr[i] && sz[i] > 0)
                {
                    items[m].data = ptr[i];
                    items[m].size = sz[i];
                    items[m].start_ts_ms = ts[i];
                    /* end_ts = start + frame_duration (40ms for 25fps)
                     * If next frame exists, use its timestamp as a more accurate end_ts
                     */
                    if (i + 1 < n && ts[i + 1] > ts[i]) {
                        items[m].end_ts_ms = ts[i + 1];
                    } else {
                        items[m].end_ts_ms = ts[i] + VIDEO_FRAME_DURATION_MS;
                    }
                    m++;
                }
            }

            if (m > 0)
            {
                int rc = raw_storage_write_video_chunk_batch((uint8_t)cam, items, m);
                if (rc != SUCCESS)
                {
                    log_error("SYNC: VIDEO batch write failed cam=%d rc=%d count=%d", cam + 1, rc, m);
                }
                else
                {
                    pthread_mutex_lock(&g_synchronizer.mutex);
                    g_video_dequeued[cam] += (uint64_t)m;
                    pthread_mutex_unlock(&g_synchronizer.mutex);
                    total_processed += m;
                }
            }

            for (int i = 0; i < n; i++)
            {
                if (ptr[i]) free(ptr[i]);
            }

            /* One batch per camera per pass (round robin). Draining one
             * camera's queue before the next was fine while the device kept
             * up; on a slow one every camera waited for all the others and
             * its newest video reached the index minutes late, so recent
             * windows could not be exported. The caller loops while there
             * is data. */
            break;
        }
    }

    return total_processed;  // >0 if data was processed, 0 if buffers are empty
}


// Process telemetry only (audio/gps/sensors/can)
int data_synchronizer_process_telemetry(void)
{
    enum { SYNC_BATCH_MAX = 256 };  /* increased for better throughput */

    if (!g_synchronizer_initialized)
        return ERROR_STORAGE_NOT_READY;

    /* ===================== AUDIO (batch dequeue) ===================== */
    while (1)
    {
        uint8_t  *ptr[SYNC_BATCH_MAX];
        uint32_t  sz[SYNC_BATCH_MAX];
        uint64_t  ts[SYNC_BATCH_MAX];
        int n = 0;

        pthread_mutex_lock(&g_synchronizer.mutex);

        while (n < SYNC_BATCH_MAX)
        {
            uint32_t r = g_synchronizer.audio_read_index;
            uint32_t w = g_synchronizer.audio_write_index;

            if (r == w)
                break;

            data_buffer_t *slot = &g_synchronizer.audio_buffer[r];
            ptr[n] = slot->data;
            sz[n]  = slot->size;
            ts[n]  = slot->timestamp;

            slot->data = NULL;
            slot->size = 0;
            slot->timestamp = 0;

            g_synchronizer.audio_read_index =
                (g_synchronizer.audio_read_index + 1) % SYNC_BUFFER_SIZE;

            n++;
        }

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (n == 0)
            break;

        audio_chunk_item_t items[SYNC_BATCH_MAX];
        int m = 0;

        for (int i = 0; i < n; i++)
        {
            if (ptr[i] && sz[i] > 0)
            {
                items[m].data = ptr[i];
                items[m].size = sz[i];
                items[m].ts_ms = ts[i];
                m++;
            }
        }

        if (m > 0)
        {
            int rc = raw_storage_write_audio_chunk_batch(items, m);
            if (rc != SUCCESS)
            {
                log_error("SYNC: AUDIO batch write failed rc=%d count=%d", rc, m);
            }
        }

        for (int i = 0; i < n; i++)
        {
            if (ptr[i]) free(ptr[i]);
        }
    }

    /* ===================== GPS ===================== */
    while (1)
    {
        pthread_mutex_lock(&g_synchronizer.mutex);

        if (g_synchronizer.gps_read_index == g_synchronizer.gps_write_index)
        {
            pthread_mutex_unlock(&g_synchronizer.mutex);
            break;
        }

        data_buffer_t *slot = &g_synchronizer.gps_buffer[g_synchronizer.gps_read_index];
        uint8_t *data = slot->data;
        uint32_t size = slot->size;
        uint64_t ts = slot->timestamp;

        slot->data = NULL;
        slot->size = 0;
        slot->timestamp = 0;

        g_synchronizer.gps_read_index =
            (g_synchronizer.gps_read_index + 1) % SYNC_BUFFER_SIZE;

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (data && size == sizeof(gps_data_t))
        {
            gps_data_t *gps = (gps_data_t *)data;
            raw_storage_write_gps_data(gps);
        }

        if (data) free(data);
    }

    /* ===================== SENSORS ===================== */
    while (1)
    {
        pthread_mutex_lock(&g_synchronizer.mutex);

        if (g_synchronizer.sensors_read_index == g_synchronizer.sensors_write_index)
        {
            pthread_mutex_unlock(&g_synchronizer.mutex);
            break;
        }

        data_buffer_t *slot = &g_synchronizer.sensors_buffer[g_synchronizer.sensors_read_index];
        uint8_t *data = slot->data;
        uint32_t size = slot->size;
        uint64_t ts = slot->timestamp;

        slot->data = NULL;
        slot->size = 0;
        slot->timestamp = 0;

        g_synchronizer.sensors_read_index =
            (g_synchronizer.sensors_read_index + 1) % SYNC_BUFFER_SIZE;

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (data && size == sizeof(sensors_data_t))
        {
            sensors_data_t *sens = (sensors_data_t *)data;
            raw_storage_write_sensors_data(sens);
        }

        if (data) free(data);
    }

    /* ===================== CAN ===================== */
    while (1)
    {
        pthread_mutex_lock(&g_synchronizer.mutex);

        if (g_synchronizer.can_read_index == g_synchronizer.can_write_index)
        {
            pthread_mutex_unlock(&g_synchronizer.mutex);
            break;
        }

        data_buffer_t *slot = &g_synchronizer.can_buffer[g_synchronizer.can_read_index];
        uint8_t *data = slot->data;
        uint32_t size = slot->size;
        uint64_t ts = slot->timestamp;

        slot->data = NULL;
        slot->size = 0;
        slot->timestamp = 0;

        g_synchronizer.can_read_index =
            (g_synchronizer.can_read_index + 1) % SYNC_BUFFER_SIZE;

        pthread_mutex_unlock(&g_synchronizer.mutex);

        if (data && size == sizeof(can_data_t))
        {
            can_data_t *can = (can_data_t *)data;
            raw_storage_write_can_data(can);
        }

        if (data) free(data);
    }

    timeline_telemetry_heartbeat(get_system_timestamp_ms());
    return SUCCESS;
}


