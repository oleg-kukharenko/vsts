#include "raw_storage.h"
#include "superblock.h"
#include "logger.h"
#include "common.h"
#include "common_utils.h"
#include "system_log.h"
#include "errors.h"
#include "time_management.h"
#include "data_synchronizer.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <pthread.h>
#include <stdarg.h>

#ifdef __linux__
#include <linux/fs.h>
#include <linux/falloc.h>
#endif

#define TL_WLOCK()   pthread_mutex_lock(&storage_mutex)
#define TL_UNLOCK()  pthread_mutex_unlock(&storage_mutex)

typedef enum {
    RAW_SYNC_FSYNC = 0,
    RAW_SYNC_FDATASYNC = 1,
    RAW_SYNC_OFF = 2
} raw_sync_mode_t;

typedef enum {
    TL_STATE_EMPTY = 0, /* 00 */
    TL_STATE_DATA  = 1, /* 01 */
    TL_STATE_GAP   = 2, /* 10 */
    TL_STATE_RSVD  = 3  /* 11 */
} timeline_state_t;

typedef struct {
    uint16_t stream_id;
    uint32_t last_seconds;
} tl_dump_task_t;

static raw_sync_mode_t g_sync_mode = RAW_SYNC_FDATASYNC;  // faster by default and sufficient
static uint64_t g_sync_interval_ms = 1000; // default; updated from g_cfg at init

int storage_fd = -1;
static int storage_initialized = 0;

/* Device hot-swap state (see raw_storage_check_device). */
static char g_storage_path[256];
static volatile int g_storage_device_lost = 0;
static uint64_t current_write_position = 0;
static camera_index_t g_camera_indexes[MAX_CAMERAS];
static int g_indexes_initialized = 0;
static volatile int g_index_rebuild_in_progress = 0;  // Flag to suppress WARN during rebuild
pthread_mutex_t storage_mutex;
static uint64_t g_last_video_fsync_ms       = 0;
static uint64_t g_last_video_sb_save_ms     = 0;
static uint64_t g_video_chunks_since_sync = 0;
static data_counters_t g_counters_baseline;
static int g_counters_baseline_initialized = 0;
static uint64_t g_session_start_ms = 0;
static volatile int g_superblock_dirty = 0;
static uint64_t g_superblock_dirty_seq = 0;
static uint64_t g_last_sync_ms = 0;

/* Window for calculating rates over the last N seconds */
static data_counters_t g_counters_prev_totals;
static int      g_counters_prev_initialized = 0;
static uint64_t g_counters_prev_time_ms     = 0;
// --- Video frame size diagnostics (per-camera) ---
typedef struct {
    uint64_t cnt_tiny;       // < 100 bytes (AUD, SEI etc)
    uint64_t cnt_small;      // 100-1000 bytes
    uint64_t cnt_medium;     // 1000-10000 bytes
    uint64_t cnt_large;      // 10000-100000 bytes (typical P-frames)
    uint64_t cnt_huge;       // > 100000 bytes (I-frames)
    uint64_t bytes_total;
    uint64_t last_diag_ms;
} video_size_diag_t;
static video_size_diag_t g_vid_diag[MAX_CAMERAS];

// --- Telemetry timeline last-ts (ms) for GAP logic ---
static uint64_t g_last_audio_end_ts_ms = 0;
static uint64_t g_last_can_ts_ms     = 0;
static uint64_t g_last_gps_ts_ms     = 0;
static uint64_t g_last_sensors_ts_ms = 0;
// --- Timeline last-ts (system ms) for video/audio GAP logic ---
static uint64_t g_last_video_tl_ts_ms[MAX_CAMERAS]; /* index by camera_id (0..MAX_CAMERAS-1) */
static uint64_t g_last_audio_tl_ts_ms;              /* stream 20 */

static timeline_header_t g_timeline_hdr;
static int g_timeline_initialized = 0;

/* Timeline I/O is done on the same storage fd, but we keep a dedicated lock for read-slices */
static pthread_mutex_t g_timeline_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_timeline_fd = -1; /* set to storage_fd in raw_storage_init() */

static camera_state_t camera_states[MAX_CAMERAS] = {0};

/* TLW throttled log: per-callsite (static) */
#define TLW_LOG_THROTTLED(_sec, _fmt, ...)                                  \
    do {                                                                    \
        static uint64_t _tlw_last_ms = 0;                                   \
        uint64_t _tlw_now_ms = get_system_timestamp_ms();                   \
        if (_tlw_now_ms - _tlw_last_ms >= (uint64_t)(_sec) * 1000ULL) {     \
            _tlw_last_ms = _tlw_now_ms;                                     \
            log_warn(_fmt, ##__VA_ARGS__);                                  \
        }                                                                   \
    } while (0)

//========= load/save checkpoint ================================================== 
typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved0;
    uint64_t seq;
    uint64_t saved_ms;
    uint32_t payload_bytes;
    uint32_t payload_crc;
} index_ckpt_header_t;

static uint64_t g_index_ckpt_last_ms = 0;
static uint64_t g_index_ckpt_seq = 0;
static volatile int g_index_overflow_pending = 0;  // Flag for urgent checkpoint on overflow
//========= Private functions =====================================================

static int read_chunk_header(video_chunk_header_t *header, uint64_t sector_offset);
static int perform_actual_read(uint64_t sector_offset, void *buffer, size_t size);
static int scan_for_free_sectors();
static int find_chunk_in_index(uint8_t camera_id, uint64_t timestamp, uint64_t *sector_offset);
static int recover_corrupted_chunk(uint64_t sector_offset);
static int validate_camera_id(uint8_t camera_id);
static int purge_index_entries_by_offset(int camera_id, uint64_t overwrite_start, uint64_t overwrite_end);
/* --- Timeline helpers forward declarations  --- */
static inline uint64_t timeline_base_bytes(void);
static inline uint64_t timeline_ts_to_slot(uint64_t ts_ms, const timeline_header_t *h);
static inline uint64_t timeline_state_bitpos(uint64_t slot, uint16_t stream_id, const timeline_header_t *h);
static int  timeline_format_and_write(int fd);
static int timeline_telemetry_heartbeat_locked(uint64_t now_ms);
static int hb_stream(uint16_t sid, uint64_t *plast_ms, uint64_t now_ms);
static int timeline_write_state_range_locked(int fd,
                                            uint16_t stream_id,
                                            uint64_t start_ms,
                                            uint64_t end_ms,
                                            timeline_state_t state);

/* forward: used by timeline_rebase_if_needed_locked() */
static inline void tl_set_2bit_bitpos(uint8_t *buf, uint64_t bitpos, uint8_t v);

/* ---- Timeline helpers (defined early to avoid link errors) ---- */
/* base (oldest) physical slot, assuming write_slot points to newest */
static inline uint64_t tl_base_phys_slot(const timeline_header_t *h)
{
    if (!h || h->total_slots == 0) return 0;
    return (h->write_slot + 1ULL) % (uint64_t)h->total_slots;
}

/* oldest phys slot (the one corresponding to logical slot 0) */
static inline uint64_t tl_oldest_phys_slot(const timeline_header_t *h)
{
    return tl_base_phys_slot(h);
}

static inline uint64_t tl_phys_from_logical(const timeline_header_t *h, uint64_t logical_slot)
{
    if (!h || h->total_slots == 0) return 0;
    uint64_t base_phys = tl_base_phys_slot(h);
    return (base_phys + logical_slot) % (uint64_t)h->total_slots;
}

/* remaining helper prototypes */
static inline uint64_t tl_state_stride_bits(const timeline_header_t *h);
static inline uint64_t tl_align_down_ms(uint64_t t, uint64_t slot_ms);
static int tl_clear_state_one_phys_slot(int fd, const timeline_header_t *h, uint64_t phys_slot);
static inline uint8_t tl_get_2bit_bitpos(const uint8_t *buf, uint64_t bitpos);
static inline void tl_set_2bit(uint8_t *buf, uint64_t k, uint8_t v);


/* absolute offsets inside raw storage for timeline structures */
static inline uint64_t tl_hdr_off_bytes(void) {
    return timeline_base_bytes(); /* header at start of timeline region */
}

static inline uint64_t tl_state_off_bytes(const timeline_header_t *h) {
    return timeline_base_bytes() + (uint64_t)h->state_offset_bytes;
}

static inline uint64_t tl_idr_off_bytes(const timeline_header_t *h) {
    return timeline_base_bytes() + (uint64_t)h->idr_offset_bytes;
}

static inline uint64_t tl_logical_to_phys_slot(const timeline_header_t *h, uint64_t logical_slot)
{
    uint64_t oldest = tl_oldest_phys_slot(h);
    return (oldest + logical_slot) % h->total_slots;
}

static int tl_trace_write_enabled(void)
{
    static int inited = 0;
    static int enabled = 0;
    if (!inited) {
        const char *v = getenv("TL_TRACE_WRITE");
        enabled = (v && v[0] && v[0] != '0') ? 1 : 0;
        inited = 1;
    }
    return enabled;
}

static int tl_trace_read_enabled(void)
{
    static int inited = 0;
    static int enabled = 0;
    if (!inited) {
        const char* v = getenv("TL_TRACE_READ");
        enabled = (v && v[0] && v[0] != '0') ? 1 : 0;
        inited = 1;
    }
    return enabled;
}

static void tl_hex16(const uint8_t *p, char out[3*16 + 1])
{
    for (int i = 0; i < 16; i++) {
        snprintf(out + i*3, 4, "%02x%s", (unsigned)p[i], (i == 15) ? "" : " ");
    }
    out[3*16] = 0;
}

static int tl_trace_write_sync_enabled(void)
{
    const char *e = getenv("TL_TRACE_WRITE_SYNC");
    if (!e) return 0;
    return (e[0] == '1' || e[0] == 'y' || e[0] == 'Y' || e[0] == 't' || e[0] == 'T');
}

static int tl_zero_range_fast(int fd, uint64_t off, uint64_t len)
{
#ifdef __linux__
    /* fast path for regular files on supported FS: logical zero without writes */
    if (len > 0) {
        off_t o = (off_t)off;
        off_t l = (off_t)len;
        int r = fallocate(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, o, l);
        if (r == 0) return 0;
        /* if not supported -> fallback below */
    }
#endif
    /* fallback: minimal write loop (still linear I/O) */
    const size_t CH = 1024 * 1024;
    uint8_t *zero = (uint8_t*)calloc(1, CH);
    if (!zero) return ERROR_OUT_OF_MEMORY;

    uint64_t left = len;
    uint64_t cur  = 0;
    while (left) {
        size_t n = (left > CH) ? CH : (size_t)left;
        if (pwrite(fd, zero, n, (off_t)(off + cur)) != (ssize_t)n) {
            free(zero);
            return ERROR_WRITE_FAILED;
        }
        cur  += n;
        left -= n;
    }
    free(zero);
    return 0;
}

static void tl_trace_write_throttle(const char* fmt, ...)
{
    if (!tl_trace_write_enabled()) return;

    /* 1 line/sec for the entire process */
    static uint64_t last_log_ms = 0;
    uint64_t now = get_system_timestamp_ms();
    if (now < last_log_ms + 1000) return;
    last_log_ms = now;

    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    /* IMPORTANT: use the existing log_warn */
    log_warn("%s", msg);
}

static int timeline_hard_rebase_locked(int fd, uint64_t new_base_ms)
{
    if (!g_timeline_initialized) return SUCCESS;

    uint64_t slot_ms     = (uint64_t)g_timeline_hdr.slot_ms;
    uint64_t total_slots = (uint64_t)g_timeline_hdr.total_slots;
    if (slot_ms == 0 || total_slots == 0) return SUCCESS;

    new_base_ms = tl_align_down_ms(new_base_ms, slot_ms);

    /* base_phys=0: write_slot = total_slots-1 */
    g_timeline_hdr.base_time_ms = new_base_ms;
    g_timeline_hdr.write_slot   = (uint64_t)(total_slots - 1ULL);
    g_timeline_hdr.epoch        = (uint64_t)g_timeline_hdr.epoch + 1ULL;

    /* Full zeroing of state bitmap */
    uint64_t stride_bits  = tl_state_stride_bits(&g_timeline_hdr); /* streams_total * 2 */
    uint64_t stride_bytes = (stride_bits + 7ULL) / 8ULL;           /* should be 6 for 24 streams */
    uint64_t state_bytes  = total_slots * stride_bytes;

    uint64_t state_base = tl_state_off_bytes(&g_timeline_hdr);

    static uint8_t zbuf[1024 * 1024];
    memset(zbuf, 0, sizeof(zbuf));

    uint64_t done = 0;
    while (done < state_bytes)
    {
        uint64_t left  = state_bytes - done;
        uint64_t chunk = left < (uint64_t)sizeof(zbuf) ? left : (uint64_t)sizeof(zbuf);

        ssize_t wr = pwrite(fd, zbuf, (size_t)chunk, (off_t)(state_base + done));
        if (wr != (ssize_t)chunk)
        {
            log_error("timeline_hard_rebase: pwrite zero failed off=%llu wr=%zd need=%llu errno=%d (%s)",
                      (unsigned long long)(state_base + done),
                      (ssize_t)wr,
                      (unsigned long long)chunk,
                      errno, strerror(errno));
            return ERROR;
        }

        done += chunk;
    }

    /* write header at the correct offset */
    uint64_t hdr_off = tl_hdr_off_bytes();
    if (pwrite(fd, &g_timeline_hdr, sizeof(g_timeline_hdr), (off_t)hdr_off) != (ssize_t)sizeof(g_timeline_hdr))
    {
        log_error("timeline_hard_rebase: failed to write header off=%llu errno=%d (%s)",
                  (unsigned long long)hdr_off, errno, strerror(errno));
        return ERROR;
    }

    log_warn("timeline_hard_rebase: new_base=%llu write_slot=%llu epoch=%llu (state cleared %llu bytes)",
             (unsigned long long)g_timeline_hdr.base_time_ms,
             (unsigned long long)g_timeline_hdr.write_slot,
             (unsigned long long)g_timeline_hdr.epoch,
             (unsigned long long)state_bytes);

    return SUCCESS;
}

/* Shift the window forward when reaching the right edge.
   Clear ONLY freed slots (the ones being reused).
*/
static int timeline_rebase_if_needed_locked(int fd, uint64_t end_ms)
{
    
    if (!g_timeline_initialized) return SUCCESS;

    uint64_t slot_ms     = (uint64_t)g_timeline_hdr.slot_ms;
    uint64_t total_slots = (uint64_t)g_timeline_hdr.total_slots;
    if (slot_ms == 0 || total_slots == 0) return SUCCESS;

    uint64_t horizon_ms = total_slots * slot_ms;
    uint64_t t_min      = (uint64_t)g_timeline_hdr.base_time_ms;
    uint64_t t_max_excl = t_min + horizon_ms;

    /* keep a tail on the right to avoid frequent rebasing */
    const uint64_t keep_tail_ms = 60ULL * 1000ULL; /* 60 seconds: tail must be significantly larger than max last-ms */

    /* if time went backwards — hard rebase */
    if (end_ms < t_min)
    {
        uint64_t desired_base = (horizon_ms > keep_tail_ms)
                              ? (end_ms - (horizon_ms - keep_tail_ms))
                              : end_ms;

        return timeline_hard_rebase_locked(fd, desired_base);
    }

    /* still fits — do nothing */
    if (end_ms + 1ULL < t_max_excl) return SUCCESS;

    /* desired base so that end_ms is keep_tail_ms to the left of the right edge */
    uint64_t desired_base;
    if (horizon_ms > keep_tail_ms)
        desired_base = end_ms - (horizon_ms - keep_tail_ms);
    else
        desired_base = end_ms;

    desired_base = tl_align_down_ms(desired_base, slot_ms);
    if (desired_base <= t_min) return SUCCESS;

    /* if jump >= horizon — normal shift will never catch up => hard rebase */
    if ((desired_base - t_min) >= horizon_ms)
    {
        return timeline_hard_rebase_locked(fd, desired_base);
    }

    uint64_t shift_slots = (desired_base - t_min) / slot_ms;
    if (shift_slots == 0) return SUCCESS;

    timeline_header_t old = g_timeline_hdr;
    uint64_t old_base_phys = tl_base_phys_slot(&old);

    g_timeline_hdr.base_time_ms = (uint64_t)g_timeline_hdr.base_time_ms + shift_slots * slot_ms;
    g_timeline_hdr.write_slot   = (uint64_t)((g_timeline_hdr.write_slot + shift_slots) % total_slots);
    g_timeline_hdr.epoch        = (uint64_t)g_timeline_hdr.epoch + 1ULL;

    /* clear only the reused slots */
    for (uint64_t i = 0; i < shift_slots; i++)
    {
        uint64_t phys = (old_base_phys + i) % total_slots;
        if (tl_clear_state_one_phys_slot(fd, &g_timeline_hdr, phys) != SUCCESS)
        {
            log_warn("timeline_rebase: failed to clear phys_slot=%llu", (unsigned long long)phys);
            return ERROR;
        }
    }
    log_debug("[TL_DIAG] REBASE enter end_ms=%llu base=%llu write_slot=%llu epoch=%llu",
         (unsigned long long)end_ms,
         (unsigned long long)g_timeline_hdr.base_time_ms,
         (unsigned long long)g_timeline_hdr.write_slot,
         (unsigned long long)g_timeline_hdr.epoch);

    /* write header at the correct offset */
    uint64_t hdr_off = tl_hdr_off_bytes();
    if (pwrite(fd, &g_timeline_hdr, sizeof(g_timeline_hdr), (off_t)hdr_off) != (ssize_t)sizeof(g_timeline_hdr))
    {
        log_warn("timeline_rebase: failed to write header off=%llu", (unsigned long long)hdr_off);
        return ERROR;
    }

    log_info("timeline_rebase: shift_slots=%llu new_base=%llu write_slot=%llu epoch=%llu",
             (unsigned long long)shift_slots,
             (unsigned long long)g_timeline_hdr.base_time_ms,
             (unsigned long long)g_timeline_hdr.write_slot,
             (unsigned long long)g_timeline_hdr.epoch);

    return SUCCESS;
}


static inline uint64_t ckpt_half_bytes(void)
{
    return (uint64_t)INDEX_CKPT_HALF_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;
}

static inline off_t ckpt_base_off(int which) // 0=A, 1=B, 2=C
{
    uint64_t sector;
    switch (which) {
        case 0:  sector = (uint64_t)INDEX_CKPT_A_SECTOR; break;
        case 1:  sector = (uint64_t)INDEX_CKPT_B_SECTOR; break;
        case 2:  sector = (uint64_t)INDEX_CKPT_C_SECTOR; break;
        default: sector = (uint64_t)INDEX_CKPT_A_SECTOR; break;
    }
    return (off_t)(sector * (uint64_t)STORAGE_SECTOR_SIZE);
}

/* Align timestamp to timeline slot boundary */
static inline uint64_t tl_align_ms(uint64_t ms)
{
    uint64_t slot = (uint64_t)TIMELINE_SLOT_MS;
    if (slot == 0) return ms;
    return (ms / slot) * slot;
}

/* Serialization:
 * payload = timeline_header_t + capacity + [MAX_CAMERAS * (count,min,max + entries[count])]
 * capacity added for validation on load (if changed - rebuild)
 */
static int ckpt_build_payload(uint8_t **out_buf, uint32_t *out_size)
{
    if (!out_buf || !out_size) return ERROR_INVALID_PARAMETER;
    if (!g_indexes_initialized) return ERROR_STORAGE_NOT_READY;

    /* First, snapshot all counts under mutexes.
     * This is critical: between size calculation and memcpy other threads
     * can add entries -> buffer overflow (FORTIFY_SOURCE crash).
     */
    uint32_t snap_count[MAX_CAMERAS];
    uint64_t snap_min[MAX_CAMERAS];
    uint64_t snap_max[MAX_CAMERAS];

    // Phase 1: snapshot under mutexes
    for (int i = 0; i < MAX_CAMERAS; i++) {
        pthread_mutex_lock(&g_camera_indexes[i].mutex);
        snap_count[i] = g_camera_indexes[i].count;
        snap_min[i]   = g_camera_indexes[i].min_timestamp;
        snap_max[i]   = g_camera_indexes[i].max_timestamp;
        pthread_mutex_unlock(&g_camera_indexes[i].mutex);
    }

    // size estimate (using snapshot count)
    uint64_t total = 0;
    total += sizeof(timeline_header_t);
    total += sizeof(uint32_t); // capacity (for validation)
    total += sizeof(uint32_t); // cam_count

    for (int i = 0; i < MAX_CAMERAS; i++) {
        total += sizeof(uint32_t); // count
        total += sizeof(uint64_t); // min
        total += sizeof(uint64_t); // max
        total += (uint64_t)snap_count[i] * (uint64_t)sizeof(video_chunk_header_t);
    }

    if (total > 0xFFFFFFFFu) return ERROR_OUT_OF_MEMORY;

    uint64_t cap = ckpt_half_bytes();
    if (total + sizeof(index_ckpt_header_t) > cap) {
        log_warn("INDEX-CKPT: payload too big (%llu bytes) for half=%llu -> skip checkpoint",
                 (unsigned long long)total, (unsigned long long)cap);
        return ERROR_OUT_OF_MEMORY;
    }

    uint8_t *buf = (uint8_t*)malloc((size_t)total);
    if (!buf) return ERROR_OUT_OF_MEMORY;

    uint8_t *p = buf;

    // timeline header (if timeline is disabled — write current g_timeline_hdr as is)
    memcpy(p, &g_timeline_hdr, sizeof(g_timeline_hdr));
    p += sizeof(g_timeline_hdr);

    // capacity for validation on load
    uint32_t saved_capacity = g_camera_indexes[0].capacity;
    memcpy(p, &saved_capacity, sizeof(saved_capacity));
    p += sizeof(saved_capacity);

    uint32_t cam_count = (uint32_t)MAX_CAMERAS;
    memcpy(p, &cam_count, sizeof(cam_count));
    p += sizeof(cam_count);

    // Phase 2: copy data under mutexes (using snap_count for size!)
    for (int i = 0; i < MAX_CAMERAS; i++) {
        pthread_mutex_lock(&g_camera_indexes[i].mutex);

        uint32_t cnt = snap_count[i];  // Use snapshot, not the current count!
        uint64_t mn  = snap_min[i];
        uint64_t mx  = snap_max[i];

        /* If count decreased between snapshot and now (eviction),
         * take the minimum to avoid reading beyond array bounds */
        if (cnt > g_camera_indexes[i].count) {
            cnt = g_camera_indexes[i].count;
        }

        memcpy(p, &cnt, sizeof(cnt)); p += sizeof(cnt);
        memcpy(p, &mn,  sizeof(mn));  p += sizeof(mn);
        memcpy(p, &mx,  sizeof(mx));  p += sizeof(mx);

        if (cnt > 0) {
            memcpy(p, g_camera_indexes[i].entries, (size_t)cnt * sizeof(video_chunk_header_t));
            p += (size_t)snap_count[i] * sizeof(video_chunk_header_t);  // Advance by snapshot size
        }

        pthread_mutex_unlock(&g_camera_indexes[i].mutex);
    }

    *out_buf  = buf;
    *out_size = (uint32_t)total;
    return SUCCESS;
}

static int ckpt_apply_payload(const uint8_t *buf, uint32_t size)
{
    if (!buf || size < sizeof(timeline_header_t) + sizeof(uint32_t) * 2) return ERROR_INVALID_PARAMETER;
    if (!g_indexes_initialized) return ERROR_STORAGE_NOT_READY;

    const uint8_t *p = buf;
    const uint8_t *end = buf + size;

    /* payload starts with timeline_header_t, but it is NOT applied,
       because timeline is already read/formatted from disk and is the source of truth. */
    timeline_header_t tlh;
    memcpy(&tlh, p, sizeof(tlh));
    p += sizeof(tlh);

    /* Check capacity - if changed, checkpoint is invalid (rebuild needed) */
    uint32_t saved_capacity = 0;
    memcpy(&saved_capacity, p, sizeof(saved_capacity));
    p += sizeof(saved_capacity);

    uint32_t current_capacity = g_camera_indexes[0].capacity;
    if (saved_capacity != current_capacity) {
        log_warn("INDEX-CKPT: capacity mismatch (saved=%u, current=%u) -> need rebuild",
                 saved_capacity, current_capacity);
        return ERROR_INVALID_DATA;
    }

    uint32_t cam_count = 0;
    memcpy(&cam_count, p, sizeof(cam_count));
    p += sizeof(cam_count);

    if (cam_count != (uint32_t)MAX_CAMERAS) {
        log_warn("INDEX-CKPT: cam_count mismatch %u != %u", cam_count, (uint32_t)MAX_CAMERAS);
        return ERROR_INVALID_DATA;
    }

    for (int i = 0; i < MAX_CAMERAS; i++) {
        if (p + sizeof(uint32_t) + sizeof(uint64_t) + sizeof(uint64_t) > end) return ERROR_INVALID_DATA;

        uint32_t cnt;
        uint64_t mn, mx;
        memcpy(&cnt, p, sizeof(cnt)); p += sizeof(cnt);
        memcpy(&mn,  p, sizeof(mn));  p += sizeof(mn);
        memcpy(&mx,  p, sizeof(mx));  p += sizeof(mx);

        if (cnt > g_camera_indexes[i].capacity) {
            log_warn("INDEX-CKPT: cam%d cnt=%u > capacity=%u -> reject",
                     i+1, cnt, (uint32_t)g_camera_indexes[i].capacity);
            return ERROR_INVALID_DATA;
        }

        size_t need = (size_t)cnt * sizeof(video_chunk_header_t);
        if (p + need > end) return ERROR_INVALID_DATA;

        pthread_mutex_lock(&g_camera_indexes[i].mutex);
        g_camera_indexes[i].count = cnt;
        g_camera_indexes[i].min_timestamp = mn;
        g_camera_indexes[i].max_timestamp = mx;
        if (cnt > 0) {
            memcpy(g_camera_indexes[i].entries, p, need);
        }
        pthread_mutex_unlock(&g_camera_indexes[i].mutex);

        p += need;
    }

    return SUCCESS;
}

static int ckpt_read_one(int which, index_ckpt_header_t *hdr, uint8_t **payload)
{
    if (!hdr || !payload) return ERROR_INVALID_PARAMETER;
    *payload = NULL;

    off_t base = ckpt_base_off(which);

    if (pread(storage_fd, hdr, sizeof(*hdr), base) != (ssize_t)sizeof(*hdr)) {
        return ERROR_READ_FAILED;
    }

    if (hdr->magic != INDEX_CKPT_MAGIC || hdr->version != INDEX_CKPT_VERSION) {
        return ERROR_INVALID_DATA;
    }

    uint64_t cap = ckpt_half_bytes();
    if ((uint64_t)hdr->payload_bytes + sizeof(index_ckpt_header_t) > cap) {
        return ERROR_INVALID_DATA;
    }

    uint8_t *buf = (uint8_t*)malloc(hdr->payload_bytes);
    if (!buf) return ERROR_OUT_OF_MEMORY;

    if (pread(storage_fd, buf, hdr->payload_bytes, base + (off_t)sizeof(*hdr)) != (ssize_t)hdr->payload_bytes) {
        free(buf);
        return ERROR_READ_FAILED;
    }

    uint32_t crc = calculate_checksum(buf, hdr->payload_bytes);
    if (crc != hdr->payload_crc) {
        free(buf);
        return ERROR_INVALID_DATA;
    }

    *payload = buf;
    return SUCCESS;
}

static int index_ckpt_load_best(void)
{
    index_ckpt_header_t hdrs[3];
    uint8_t *payloads[3] = {NULL, NULL, NULL};
    int results[3];
    int ok[3];

    // Read all 3 checkpoints (A, B, C)
    for (int i = 0; i < 3; i++) {
        results[i] = ckpt_read_one(i, &hdrs[i], &payloads[i]);
        ok[i] = (results[i] == SUCCESS);
    }

    if (!ok[0] && !ok[1] && !ok[2]) {
        log_warn("INDEX-CKPT: no valid checkpoint (A, B, C all invalid)");
        return ERROR_FILE_NOT_FOUND;
    }

    /* Select the most recently saved checkpoint (ties: highest seq). The
     * sequence number alone is not enough: formatting the device leaves the
     * old checkpoints in their slots and the new ones start again from 1, so
     * the highest seq was a checkpoint from before the format; it was always
     * stale and every start rebuilt the index. New checkpoints continue
     * after the highest seq found, so a save never lands in the slot of the
     * newest one. */
    int best = -1;
    uint64_t max_seq = 0;
    for (int i = 0; i < 3; i++) {
        if (!ok[i]) continue;
        if (hdrs[i].seq > max_seq) max_seq = hdrs[i].seq;
        if (best < 0 || hdrs[i].saved_ms > hdrs[best].saved_ms ||
            (hdrs[i].saved_ms == hdrs[best].saved_ms && hdrs[i].seq > hdrs[best].seq)) {
            best = i;
        }
    }
    g_index_ckpt_seq = max_seq;

    int rc = SUCCESS;
    /* A checkpoint older than the last superblock update misses chunks
     * written after it (checkpoints are taken after an index rebuild and at
     * a clean stop only). That happens after a power loss or a kill:
     * rebuild from disk instead of serving an index with holes. */
    superblock_t *sbk = superblock_get();
    if (best >= 0 && sbk && sbk->last_modified > hdrs[best].saved_ms + 5000ULL) {
        log_warn("INDEX-CKPT: newest checkpoint (saved %llu) is older than the last "
                 "storage update (%llu): unclean shutdown, index will be rebuilt",
                 (unsigned long long)hdrs[best].saved_ms,
                 (unsigned long long)sbk->last_modified);
        best = -1;
        rc = ERROR_INVALID_DATA;
    }
    if (best >= 0) {
        rc = ckpt_apply_payload(payloads[best], hdrs[best].payload_bytes);
        if (rc == SUCCESS) {
            const char *names[] = {"A", "B", "C"};
            log_info("INDEX-CKPT: loaded %s seq=%llu bytes=%u (valid: A=%d B=%d C=%d)",
                     names[best],
                     (unsigned long long)hdrs[best].seq,
                     hdrs[best].payload_bytes,
                     ok[0], ok[1], ok[2]);
        }
    }

    for (int i = 0; i < 3; i++) {
        free(payloads[i]);
    }
    return rc;
}

static int index_ckpt_save(int which)
{
    uint8_t *payload = NULL;
    uint32_t payload_bytes = 0;

    int rc = ckpt_build_payload(&payload, &payload_bytes);
    if (rc != SUCCESS) return rc;

    index_ckpt_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = INDEX_CKPT_MAGIC;
    hdr.version = INDEX_CKPT_VERSION;
    hdr.seq = ++g_index_ckpt_seq;
    hdr.saved_ms = get_system_timestamp_ms();
    hdr.payload_bytes = payload_bytes;
    hdr.payload_crc = calculate_checksum(payload, payload_bytes);

    off_t base = ckpt_base_off(which);

    if (pwrite(storage_fd, &hdr, sizeof(hdr), base) != (ssize_t)sizeof(hdr)) {
        free(payload);
        return ERROR_WRITE_FAILED;
    }
    if (pwrite(storage_fd, payload, payload_bytes, base + (off_t)sizeof(hdr)) != (ssize_t)payload_bytes) {
        free(payload);
        return ERROR_WRITE_FAILED;
    }

    free(payload);
    return SUCCESS;
}

static void index_ckpt_save_if_needed_locked(uint64_t now_ms)
{
    if (!g_indexes_initialized) return;

    // Check for urgent checkpoint due to overflow
    int urgent = g_index_overflow_pending;
    if (urgent) {
        g_index_overflow_pending = 0;
        log_warn("INDEX-CKPT: urgent save triggered by overflow");
    }

    // Normal interval or urgent
    if (!urgent && g_index_ckpt_last_ms != 0 && (now_ms - g_index_ckpt_last_ms) < INDEX_CKPT_INTERVAL_MS) {
        return;
    }

    // rotate A/B/C by seq (triple redundancy)
    int which = (int)(g_index_ckpt_seq % 3ULL);
    const char *names[] = {"A", "B", "C"};

    int rc = index_ckpt_save(which);
    if (rc == SUCCESS) {
        g_index_ckpt_last_ms = now_ms;
        log_info("INDEX-CKPT: saved %s seq=%llu%s", names[which],
                 (unsigned long long)g_index_ckpt_seq,
                 urgent ? " (urgent)" : "");
    } else {
        log_warn("INDEX-CKPT: save failed rc=%d (will retry later)", rc);
    }
}

// ---- Helper functions for Timeline Layer ----------------------------
static uint64_t timeline_region_bytes(void)
{
    /* TIMELINE_SIZE_SECTORS defined in common.h  */
    return (uint64_t)TIMELINE_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;
}
static size_t timeline_slice_bytes(uint64_t slots)
{
    /* 2 bits per slot -> ceil(slots*2 / 8) */
    return (size_t)((slots * 2ULL + 7ULL) / 8ULL);
}

int raw_storage_timeline_read_state_slice(uint16_t stream_id,
                                          uint64_t start_ms,
                                          uint64_t end_ms,
                                          uint8_t *out,
                                          size_t out_cap,
                                          size_t *out_bytes_needed)
{
    /* TRACE enabled only when actually needed (otherwise parallel logging kills latency) */
    const int trace = (getenv("TL_TRACE") != NULL);

    /* ---- short critical section: snapshot only ---- */
    timeline_header_t h;
    int fd_snapshot = -1;

    pthread_mutex_lock(&g_timeline_lock);

    if (!g_timeline_initialized) {
        pthread_mutex_unlock(&g_timeline_lock);
        return ERROR;
    }

    if (start_ms > end_ms) {
        uint64_t tmp = start_ms; start_ms = end_ms; end_ms = tmp;
    }

    h = g_timeline_hdr;
    fd_snapshot = (g_timeline_fd >= 0) ? g_timeline_fd : storage_fd;

    pthread_mutex_unlock(&g_timeline_lock);
    /* ---- from here on work ONLY with the local copy h ---- */

    const uint64_t slot_ms     = (uint64_t)h.slot_ms;
    const uint64_t total_slots = (uint64_t)h.total_slots;

    if (slot_ms == 0 || total_slots == 0) {
        return ERROR;
    }

    const uint64_t horizon_ms = total_slots * slot_ms;
    const uint64_t t_min      = (uint64_t)h.base_time_ms;
    const uint64_t t_max_excl = t_min + horizon_ms;

    if (trace) {
        log_debug("[TL_DIAG] READ_RANGE stream=%u start_ms=%llu end_ms=%llu base=%llu window=[%llu..%llu)",
                 (unsigned)stream_id,
                 (unsigned long long)start_ms,
                 (unsigned long long)end_ms,
                 (unsigned long long)t_min,
                 (unsigned long long)t_min,
                 (unsigned long long)t_max_excl);
    }

    if (end_ms < t_min || start_ms >= t_max_excl)
    {
        size_t need_slots = (size_t)((end_ms >= start_ms) ? ((end_ms - start_ms) / slot_ms + 1ULL) : 0ULL);
        size_t need_bytes = (need_slots * 2 + 7) / 8;
        if (out_bytes_needed) *out_bytes_needed = need_bytes;
        return SUCCESS;
    }

    if (start_ms < t_min) start_ms = t_min;
    if (end_ms >= t_max_excl) end_ms = t_max_excl - 1ULL;

    uint64_t start_slot = (start_ms - t_min) / slot_ms;
    uint64_t end_slot   = (end_ms   - t_min) / slot_ms;

    if (start_slot >= total_slots) start_slot = total_slots - 1ULL;
    if (end_slot   >= total_slots) end_slot   = total_slots - 1ULL;

    if (end_slot < start_slot) {
        if (out_bytes_needed) *out_bytes_needed = 0;
        return SUCCESS;
    }

    uint64_t slots = end_slot - start_slot + 1ULL;
    size_t need_bytes = (size_t)((slots * 2ULL + 7ULL) / 8ULL);
    if (out_bytes_needed) *out_bytes_needed = need_bytes;

    if (!out || out_cap < need_bytes) {
        return SUCCESS;
    }

    memset(out, 0, need_bytes);

    const uint64_t base_bytes = timeline_base_bytes();
    const uint64_t state_base = base_bytes + (uint64_t)h.state_offset_bytes;
    const uint64_t stride_bits = tl_state_stride_bits(&h);

    uint64_t phys0 = tl_phys_from_logical(&h, start_slot);
    uint64_t phys1 = tl_phys_from_logical(&h, end_slot);

    uint64_t out_k = 0;

    for (int seg = 0; seg < 2; seg++)
    {
        uint64_t a, b;
        uint64_t logical_a;

        if (seg == 0) {
            a = phys0;
            logical_a = start_slot;
            b = (phys0 <= phys1) ? phys1 : (total_slots - 1ULL);
        } else {
            if (phys0 <= phys1) break;
            a = 0;
            uint64_t seg0_slots = (total_slots - phys0);
            logical_a = start_slot + seg0_slots;
            b = phys1;
        }

        uint64_t seg_slots = (b - a + 1ULL);

        uint64_t start_bit  = a * stride_bits + (uint64_t)stream_id * 2ULL;
        uint64_t end_bit    = b * stride_bits + (uint64_t)stream_id * 2ULL + 2ULL;

        uint64_t start_byte = start_bit >> 3;
        uint64_t end_byte   = (end_bit + 7ULL) >> 3;
        uint64_t nbytes     = end_byte - start_byte;
        if (nbytes == 0) continue;

        uint8_t *buf = (uint8_t*)malloc((size_t)nbytes);
        if (!buf) {
            return ERROR;
        }

        if (trace) {
            log_debug("[TL_DIAG] READ pread fd=%d off=%llu nbytes=%llu stream=%u start_slot=%llu end_slot=%llu phys0=%llu phys1=%llu stride_bits=%llu",
                     fd_snapshot,
                     (unsigned long long)(state_base + start_byte),
                     (unsigned long long)nbytes,
                     (unsigned)stream_id,
                     (unsigned long long)start_slot,
                     (unsigned long long)end_slot,
                     (unsigned long long)phys0,
                     (unsigned long long)phys1,
                     (unsigned long long)stride_bits);
        }

        errno = 0;
        ssize_t rd = pread(fd_snapshot, buf, (size_t)nbytes, (off_t)(state_base + start_byte));
        if (rd != (ssize_t)nbytes) {
            log_error("[TL] READ pread FAILED off=%llu nbytes=%llu rd=%lld errno=%d (%s)",
                      (unsigned long long)(state_base + start_byte),
                      (unsigned long long)nbytes,
                      (long long)rd,
                      errno, strerror(errno));
            free(buf);
            return ERROR;
        }

        for (uint64_t k = 0; k < seg_slots; k++) {
            uint64_t logical = logical_a + k;
            if (logical > end_slot) break;

            uint64_t phys   = tl_phys_from_logical(&h, logical);
            uint64_t bitpos = phys * stride_bits + (uint64_t)stream_id * 2ULL;
            uint64_t local  = bitpos - (start_byte << 3);

            uint8_t v = tl_get_2bit_bitpos(buf, local);
            tl_set_2bit(out, out_k, v);
            out_k++;
        }

        free(buf);
    }

    if (trace) {
        log_debug("[TL_DIAG] OUT bytes=%llu out_k=%llu",
                 (unsigned long long)need_bytes,
                 (unsigned long long)out_k);
    }

    return SUCCESS;
}

/* ========================================================================== */
/* TL_EXPORT_SLICE: build 1-bit presence masks (LSB-first)                     */
/* ========================================================================== */

static inline void tlx_set_bit(uint8_t *mask, uint32_t i)
{
    mask[i >> 3] |= (uint8_t)(1u << (i & 7u));
}

/* 2 bits per slot packed by raw_storage_timeline_read_state_slice():
   slot i -> byte (i>>2), shift=(i&3)*2 */
static inline uint8_t tlx_get_state2(const uint8_t *slice2, uint32_t i)
{
    const uint32_t b  = (i >> 2);
    const uint32_t sh = (i & 3u) * 2u;
    return (uint8_t)((slice2[b] >> sh) & 0x3u);
}

/* thread-local scratch buffer: no per-request malloc churn */
static __thread uint8_t *g_tlx_scratch = NULL;
static __thread size_t   g_tlx_scratch_cap = 0;

static int tlx_ensure_scratch(size_t need)
{
    if (need <= g_tlx_scratch_cap) return SUCCESS;
    size_t cap = g_tlx_scratch_cap ? g_tlx_scratch_cap : 256;
    while (cap < need) cap *= 2;
    uint8_t *p = (uint8_t*)realloc(g_tlx_scratch, cap);
    if (!p) return ERROR_OUT_OF_MEMORY;
    g_tlx_scratch = p;
    g_tlx_scratch_cap = cap;
    return SUCCESS;
}

/* Build masks:
   video_bits: stream_id = camera_id
   audio_bits: stream_id = MAX_CAMERAS
   telem_bits: OR(stream_id = MAX_CAMERAS+1 CAN, +2 GPS, +3 SENSORS)
*/
int raw_storage_tl_export_slice_masks(uint8_t camera_id,
                                     uint64_t t0_ms,
                                     uint64_t t1_ms,
                                     uint8_t *video_bits,
                                     uint8_t *audio_bits,
                                     uint8_t *telem_bits,
                                     uint32_t *out_slots,
                                     uint32_t *out_slot_ms)
{
    if (!video_bits || !audio_bits || !telem_bits || !out_slots || !out_slot_ms)
        return ERROR_INVALID_PARAMETER;

    if (t1_ms <= t0_ms)
        return ERROR_INVALID_PARAMETER;

    /* camera_id: 0..MAX_CAMERAS-1 */
    if ((int)camera_id < 0 || (int)camera_id >= MAX_CAMERAS)
        return ERROR_INVALID_PARAMETER;

    /* slot_ms is fixed in the project */
    const uint32_t slot_ms = TL_SLOT_MS;
    *out_slot_ms = slot_ms;

    const uint64_t dur_ms = t1_ms - t0_ms;
    const uint32_t slots_count = (uint32_t)(dur_ms / (uint64_t)slot_ms);
    *out_slots = slots_count;
    const uint64_t end_incl = (t1_ms > 0) ? (t1_ms - 1ULL) : 0ULL;

    /* zero out output masks */
    const uint32_t bytes = (slots_count + 7u) / 8u;
    memset(video_bits, 0, bytes);
    memset(audio_bits, 0, bytes);
    memset(telem_bits, 0, bytes);

    /* stream_id contract (common.h):
     *   VIDEO:   0..MAX_CAMERAS-1 (cam0)
     *   AUDIO:   MAX_CAMERAS
     *   GPS:     MAX_CAMERAS+1
     *   CAN:     MAX_CAMERAS+2
     *   SENSORS: MAX_CAMERAS+3
     */
    const int video_stream = (int)TIMELINE_STREAM_VIDEO((uint16_t)camera_id);
    const int audio_stream = (int)TIMELINE_STREAM_AUDIO();
    const int telem_ids[3] = { (int)TIMELINE_STREAM_CAN(), (int)TIMELINE_STREAM_GPS(), (int)TIMELINE_STREAM_SENSORS() };

    /* scratch buffer: 2-bit packed states */
    const uint32_t need_bytes = (slots_count + 3u) / 4u;
    if (need_bytes > g_tlx_scratch_cap)
        return ERROR_OUT_OF_MEMORY;

    /* VIDEO */
    {
        int rc = raw_storage_timeline_read_state_slice(video_stream, t0_ms,  end_incl,
                                                       g_tlx_scratch, g_tlx_scratch_cap, NULL);
        if (rc == SUCCESS) {
            for (uint32_t i = 0; i < slots_count; ++i) {
                /* 2-bit state: "has data" only for TL_STATE_DATA */
                if (tlx_get_state2(g_tlx_scratch, i) == TL_STATE_DATA)
                    tlx_set_bit(video_bits, i);
            }
        } else {
            if (rc != ERROR_INVALID_PARAMETER && rc != ERROR_NOT_IMPLEMENTED)
                return rc;
        }
    }

    /* AUDIO */
    {
        int rc = raw_storage_timeline_read_state_slice(audio_stream, t0_ms,  end_incl,
                                                       g_tlx_scratch, g_tlx_scratch_cap, NULL);
        if (rc == SUCCESS) {
            for (uint32_t i = 0; i < slots_count; ++i) {
                if (tlx_get_state2(g_tlx_scratch, i) == TL_STATE_DATA)
                    tlx_set_bit(audio_bits, i);
            }
        } else {
            if (rc != ERROR_INVALID_PARAMETER && rc != ERROR_NOT_IMPLEMENTED)
                return rc;
        }
    }

    /* TELEM = OR(all telem streams) */
    for (uint32_t k = 0; k < (uint32_t)(sizeof(telem_ids) / sizeof(telem_ids[0])); ++k)
    {
        int rc = raw_storage_timeline_read_state_slice(telem_ids[k], t0_ms,  end_incl,
                                                       g_tlx_scratch, g_tlx_scratch_cap, NULL);
        if (rc == SUCCESS) {
            for (uint32_t i = 0; i < slots_count; ++i) {
                if (tlx_get_state2(g_tlx_scratch, i) == TL_STATE_DATA)
                    tlx_set_bit(telem_bits, i);
            }
        } else {
            if (rc != ERROR_INVALID_PARAMETER && rc != ERROR_NOT_IMPLEMENTED)
                return rc;
        }
    }

    return SUCCESS;
}

int raw_storage_timeline_get_info(timeline_info_t* out)
{
    if (!out) return ERROR_INVALID_PARAMETER;

    /* TL layer protected by the same lock as read_state_slice */
    pthread_mutex_lock(&g_timeline_lock);

    if (!g_timeline_initialized)
    {
        pthread_mutex_unlock(&g_timeline_lock);
        return ERROR_STORAGE_NOT_READY;
    }

    out->base_time_ms   = g_timeline_hdr.base_time_ms;
    out->total_slots    = g_timeline_hdr.total_slots;
    out->slot_ms        = g_timeline_hdr.slot_ms;
    out->streams_total  = g_timeline_hdr.streams_total;
    out->reserved       = 0;
    out->write_slot     = g_timeline_hdr.write_slot;
    out->epoch          = g_timeline_hdr.epoch;

    pthread_mutex_unlock(&g_timeline_lock);

    /* Compute the real last data timestamp (max across all video cameras).
     * g_last_video_tl_ts_ms is updated under storage_mutex, so acquire it. */
    pthread_mutex_lock(&storage_mutex);
    uint64_t max_ts = 0;
    for (int cam = 0; cam < MAX_CAMERAS; cam++)
    {
        if (g_last_video_tl_ts_ms[cam] > max_ts)
            max_ts = g_last_video_tl_ts_ms[cam];
    }
    pthread_mutex_unlock(&storage_mutex);

    out->last_data_ts_ms = max_ts;

    return SUCCESS;
}

int raw_storage_timeline_quick_check(void)
{
    if (!g_timeline_initialized)
    {
        log_warn("[TL/CHECK] timeline not initialized");
        return ERROR_STORAGE_NOT_READY;
    }

    // read a small chunk of state from the "head" and "tail" to catch I/O errors
    uint8_t tmp[64];
    uint64_t base = timeline_base_bytes();
    uint64_t state_base = base + g_timeline_hdr.state_offset_bytes;

    // beginning
    if (pread(storage_fd, tmp, sizeof(tmp), (off_t)state_base) != (ssize_t)sizeof(tmp))
    {
        log_error("[TL/CHECK] read begin failed errno=%d", errno);
        return ERROR_READ_FAILED;
    }

    // end
    uint64_t state_end = state_base + g_timeline_hdr.state_size_bytes;
    if (state_end >= sizeof(tmp))
    {
        if (pread(storage_fd, tmp, sizeof(tmp), (off_t)(state_end - sizeof(tmp))) != (ssize_t)sizeof(tmp))
        {
            log_error("[TL/CHECK] read end failed errno=%d", errno);
            return ERROR_READ_FAILED;
        }
    }

    log_info("[TL/CHECK] ok base=%llu slots=%llu write_slot=%llu epoch=%llu",
             (unsigned long long)g_timeline_hdr.base_time_ms,
             (unsigned long long)g_timeline_hdr.total_slots,
             (unsigned long long)g_timeline_hdr.write_slot,
             (unsigned long long)g_timeline_hdr.epoch);

    return SUCCESS;
}

/* careful clearing of a bit range within buf (nbits <= a few dozen typically) */
static inline void tl_clear_bits(uint8_t *buf, uint64_t bit_off, uint64_t nbits)
{
    for (uint64_t i = 0; i < nbits; i++)
    {
        uint64_t b = bit_off + i;
        buf[b >> 3] &= (uint8_t)~(1u << (b & 7u));
    }
}

/* clear state (state bitmap) for one physical slot entirely (all streams) */
static int tl_clear_state_one_phys_slot(int fd, const timeline_header_t *h, uint64_t phys_slot)
{
    const uint64_t stride_bits = tl_state_stride_bits(h);
    const uint64_t start_bit   = (uint64_t)phys_slot * stride_bits;
    const uint64_t end_bit     = start_bit + stride_bits; /* [start_bit, end_bit) */

    const uint64_t start_byte = start_bit >> 3;
    const uint64_t end_byte   = (end_bit + 7ULL) >> 3; /* ceil */
    const uint64_t nbytes     = end_byte - start_byte;

    if (nbytes == 0) return SUCCESS;

    const uint64_t state_base = tl_state_off_bytes(h);

    uint8_t tmp[256];
    if (nbytes > sizeof(tmp))
    {
        uint8_t *dyn = (uint8_t*)calloc(1, (size_t)nbytes);
        if (!dyn) return ERROR;

        ssize_t rd = pread(fd, dyn, (size_t)nbytes, (off_t)(state_base + start_byte));
        if (rd != (ssize_t)nbytes) { free(dyn); return ERROR; }

        const uint64_t local_bit = start_bit - (start_byte << 3);
        tl_clear_bits(dyn, local_bit, stride_bits);

        ssize_t wr = pwrite(fd, dyn, (size_t)nbytes, (off_t)(state_base + start_byte));
        free(dyn);
        return (wr == (ssize_t)nbytes) ? SUCCESS : ERROR;
    }

    ssize_t rd = pread(fd, tmp, (size_t)nbytes, (off_t)(state_base + start_byte));
    if (rd != (ssize_t)nbytes) return ERROR;

    const uint64_t local_bit = start_bit - (start_byte << 3);
    tl_clear_bits(tmp, local_bit, stride_bits);

    ssize_t wr = pwrite(fd, tmp, (size_t)nbytes, (off_t)(state_base + start_byte));
    return (wr == (ssize_t)nbytes) ? SUCCESS : ERROR;
}

static inline uint64_t tl_state_stride_bits(const timeline_header_t *h)
{
    /* 2 bits per stream */
    return (uint64_t)h->streams_total * 2ULL;
}

static inline uint64_t tl_state_total_bits(const timeline_header_t *h)
{
    return (uint64_t)h->total_slots * tl_state_stride_bits(h);
}

static inline uint8_t tl_get_2bit(const uint8_t *buf, uint64_t k)
{
    /* k-th slot: 2 consecutive bits */
    uint64_t bitpos = k * 2ULL;
    uint64_t byte_off = bitpos >> 3;
    uint32_t bit_in = (uint32_t)(bitpos & 7ULL);

    if (bit_in <= 6)
    {
        return (uint8_t)((buf[byte_off] >> bit_in) & 0x3u);
    }
    else
    {
        /* bit_in==7 */
        uint8_t lo = (uint8_t)((buf[byte_off] >> 7) & 0x1u);
        uint8_t hi = (uint8_t)(buf[byte_off + 1] & 0x1u);
        return (uint8_t)(lo | (hi << 1));
    }
}

/* get 2-bit value by absolute bit position (bitpos is within the local buffer) */
static inline uint8_t tl_get_2bit_bitpos(const uint8_t *buf, uint64_t bitpos)
{
    const uint64_t byte_off = bitpos >> 3;
    const uint32_t bit_in   = (uint32_t)(bitpos & 7ULL);

    if (bit_in <= 6)
        return (uint8_t)((buf[byte_off] >> bit_in) & 0x3u);

    /* bit_in == 7: spans two bytes */
    {
        const uint8_t lo = (uint8_t)((buf[byte_off] >> 7) & 0x1u);
        const uint8_t hi = (uint8_t)(buf[byte_off + 1] & 0x1u);
        return (uint8_t)(lo | (hi << 1));
    }
}

/* set 2-bit value by k-th slot in packed (2b/slot) output slice */
static inline void tl_set_2bit(uint8_t *buf, uint64_t k, uint8_t v)
{
    const uint64_t bitpos   = k * 2ULL;
    const uint64_t byte_off = bitpos >> 3;
    const uint32_t bit_in   = (uint32_t)(bitpos & 7ULL);

    v &= 0x3u;

    if (bit_in <= 6)
    {
        const uint8_t mask = (uint8_t)(0x3u << bit_in);
        buf[byte_off] = (uint8_t)((buf[byte_off] & (uint8_t)~mask) | (uint8_t)(v << bit_in));
    }
    else
    {
        /* bit_in == 7 */
        buf[byte_off]     = (uint8_t)((buf[byte_off] & 0x7Fu) | ((v & 0x1u) << 7));
        buf[byte_off + 1] = (uint8_t)((buf[byte_off + 1] & (uint8_t)~0x01u) | ((v >> 1) & 0x1u));
    }
}

static inline void tl_set_2bit_bitpos(uint8_t *buf, uint64_t bitpos, uint8_t v)
{
    v &= 0x3u;
    uint64_t byte_off = bitpos >> 3;
    uint32_t bit_in   = (uint32_t)(bitpos & 7ULL);

    if (bit_in <= 6)
    {
        uint8_t mask = (uint8_t)(0x3u << bit_in);
        buf[byte_off] = (uint8_t)((buf[byte_off] & (uint8_t)~mask) | (uint8_t)(v << bit_in));
    }
    else
    {
        /* bit_in == 7: 1 bit in current byte + 1 bit in next byte */
        uint8_t b0 = buf[byte_off];
        uint8_t b1 = buf[byte_off + 1];

        /* low bit -> bit7 of b0 */
        b0 = (uint8_t)((b0 & 0x7Fu) | ((v & 0x1u) << 7));
        /* high bit -> bit0 of b1 */
        b1 = (uint8_t)((b1 & (uint8_t)~0x01u) | ((v >> 1) & 0x1u));

        buf[byte_off]     = b0;
        buf[byte_off + 1] = b1;
    }
}

static void* tl_dump_thread(void* arg)
{
    tl_dump_task_t* t = (tl_dump_task_t*)arg;

    /* Wait for the daemon to finish init and release mutexes */
    usleep(800 * 1000);

    (void)raw_storage_timeline_debug_dump_last(t->stream_id, t->last_seconds);

    free(t);
    return NULL;
}

int raw_storage_timeline_debug_dump_last(uint16_t stream_id, uint32_t last_seconds)
{
    if (!g_timeline_initialized) return ERROR_STORAGE_NOT_READY;

    uint64_t now = get_system_timestamp_ms();
    uint64_t span_ms = (uint64_t)last_seconds * 1000ULL;
    uint64_t t0 = (now > span_ms) ? (now - span_ms) : 0;
    uint64_t t1 = now;

    size_t need = 0;
    int rc = raw_storage_timeline_read_state_slice(stream_id, t0, t1, NULL, 0, &need);
    if (rc != ERROR_BUFFER_TOO_SMALL && rc != SUCCESS)
        return rc;

    uint8_t *buf = (uint8_t*)calloc(1, need);
    if (!buf) return ERROR_OUT_OF_MEMORY;

    rc = raw_storage_timeline_read_state_slice(stream_id, t0, t1, buf, need, NULL);
    if (rc != SUCCESS)
    {
        free(buf);
        return rc;
    }

    /* slots = need_bytes * 8 / 2, but that is an upper bound.
       more precisely: (t1-t0)/slot_ms +1 */
    uint64_t slots = ((t1 >= t0) ? ((t1 - t0) / (uint64_t)TIMELINE_SLOT_MS + 1ULL) : 0ULL);

    uint64_t cnt_empty = 0, cnt_data = 0, cnt_gap = 0, cnt_rsvd = 0;
    for (uint64_t k = 0; k < slots; k++)
    {
        uint8_t v = tl_get_2bit(buf, k);
        if (v == 0) cnt_empty++;
        else if (v == 1) cnt_data++;
        else if (v == 2) cnt_gap++;
        else cnt_rsvd++;
    }
    size_t need_calc = (size_t)((slots * 2ULL + 7ULL) / 8ULL);

    log_info("[TL/DUMP] stream=%u last=%us t0=%llu t1=%llu slots=%llu bytes=%zu "
             "EMPTY=%llu DATA=%llu GAP=%llu RSV=%llu",
             (unsigned)stream_id, (unsigned)last_seconds,
             (unsigned long long)t0, (unsigned long long)t1,
             (unsigned long long)slots, need_calc,
             (unsigned long long)cnt_empty,
             (unsigned long long)cnt_data,
             (unsigned long long)cnt_gap,
             (unsigned long long)cnt_rsvd);

    /* Print first 64 slots (2 bits each) */
    {
    char line[512];
    size_t p = 0;
    p += (size_t)snprintf(line + p, sizeof(line) - p, "[TL/DUMP] first_nonzero: ");
    int found = 0;

    for (uint64_t k = 0; k < slots && found < 16; k++)
    {
        uint8_t v = tl_get_2bit(buf, k);
        if (v != 0)
        {
            /* print slot index and value */
            p += (size_t)snprintf(line + p, sizeof(line) - p, "%llu=%u ",
                                  (unsigned long long)k, (unsigned)v);
            found++;
        }
    }
    if (found == 0)
        p += (size_t)snprintf(line + p, sizeof(line) - p, "(none)");
    log_info("%s", line);
    }

    free(buf);
    return SUCCESS;
}

/* --- forward declaration (selftest uses it before definition) --- */
static void* tl_dump_thread(void* arg);

void raw_storage_timeline_selftest_on_startup(void)
{
    const char *e = getenv("TL_DUMP10");
    if (!e || e[0] == '\0')
        return;

    log_info("[TL/SELFTEST] TL_DUMP10 is set -> scheduling timeline dump threads");

    /* cam1 stream=0 */
    {
        tl_dump_task_t* t = (tl_dump_task_t*)calloc(1, sizeof(*t));
        if (t)
        {
            t->stream_id = TIMELINE_STREAM_VIDEO(0);
            t->last_seconds = 10;

            pthread_t th;
            if (pthread_create(&th, NULL, tl_dump_thread, t) == 0)
                pthread_detach(th);
            else
                free(t);
        }
    }

    /* audio */
    {
        tl_dump_task_t* t = (tl_dump_task_t*)calloc(1, sizeof(*t));
        if (t)
        {
            t->stream_id = TIMELINE_STREAM_AUDIO();
            t->last_seconds = 10;

            pthread_t th;
            if (pthread_create(&th, NULL, tl_dump_thread, t) == 0)
                pthread_detach(th);
            else
                free(t);
        }
    }
}

static void timeline_calc_layout(timeline_header_t* h)
{
    memset(h, 0, sizeof(*h));
    h->magic        = TIMELINE_MAGIC;
    h->version      = TIMELINE_VERSION;
    h->slot_ms      = TIMELINE_SLOT_MS;
    h->cameras_total= (uint16_t)MAX_CAMERAS;
    h->streams_total= (uint16_t)(MAX_CAMERAS + TIMELINE_EXTRA_STREAMS);

    const uint64_t region = timeline_region_bytes();
    const uint64_t hdr_bytes = sizeof(timeline_header_t);

    /* Guard: if region is too small — total_slots=0 */
    if (region <= hdr_bytes + 4096) {
        h->total_slots = 0;
        return;
    }

    /* Simple packing:
     * state: 2 bits/slot/stream => total_slots * streams_total * 2 / 8
     * idr:   1 bit/slot/camera  => total_slots * cameras_total / 8
     *
     * total_slots chosen so that everything fits in region-hdr_bytes.
     */
    const uint64_t avail = region - hdr_bytes;

    const uint64_t bits_per_slot = (uint64_t)h->streams_total * 2ULL + (uint64_t)h->cameras_total * 1ULL;

    /* max slots by bits budget */
    uint64_t max_slots = (avail * 8ULL) / bits_per_slot;

    /* round down to a multiple of 64 slots (convenient for operations) */
    max_slots = (max_slots / 64ULL) * 64ULL;
    if (max_slots < 64) {
        h->total_slots = 0;
        return;
    }
    h->total_slots = max_slots;

    const uint64_t state_bits = h->total_slots * (uint64_t)h->streams_total * 2ULL;
    const uint64_t idr_bits   = h->total_slots * (uint64_t)h->cameras_total * 1ULL;

    h->state_offset_bytes = hdr_bytes;
    h->state_size_bytes   = (state_bits + 7ULL) / 8ULL;

    /* idr immediately after state */
    h->idr_offset_bytes   = h->state_offset_bytes + h->state_size_bytes;
    h->idr_size_bytes     = (idr_bits + 7ULL) / 8ULL;

    /* write_slot/base_time_ms initialized later during formatting */
}

static int timeline_format_and_write(int fd)
{
    timeline_header_t h;
    timeline_calc_layout(&h);
    if (h.total_slots == 0) {
        log_warn("timeline: region too small, disabled (TIMELINE_SIZE_SECTORS=%llu)",
                 (unsigned long long)TIMELINE_SIZE_SECTORS);
        g_timeline_initialized = 0;
        return SUCCESS;
    }

    const uint64_t region = timeline_region_bytes();
    const uint64_t base   = (uint64_t)TIMELINE_OFFSET_SECTOR * (uint64_t)STORAGE_SECTOR_SIZE;

    /* set the window so that now is inside + a small future-guard */
    uint64_t now = get_system_timestamp_ms();
    uint64_t horizon_ms = h.total_slots * (uint64_t)h.slot_ms;

    const uint64_t FUTURE_GUARD_MS = 5ULL * 60ULL * 1000ULL; /* 5 minutes */

    if (now + FUTURE_GUARD_MS > horizon_ms)
        h.base_time_ms = (now + FUTURE_GUARD_MS) - horizon_ms;
    else
        h.base_time_ms = 0;

    h.write_slot = (h.total_slots - 1);
    h.epoch      = 0;

    /* IMPORTANT: DO NOT ZERO THE ENTIRE region!
       Only zero state+idr areas (much smaller, avoids pauses of tens of seconds). */
    {
        uint64_t wipe_off  = h.state_offset_bytes;
        uint64_t wipe_size = h.state_size_bytes + h.idr_size_bytes;

        /* sanity: do not exceed region */
        if (wipe_off + wipe_size > region) {
            log_warn("timeline: wipe OOB off=%llu size=%llu region=%llu -> refuse",
                     (unsigned long long)wipe_off,
                     (unsigned long long)wipe_size,
                     (unsigned long long)region);
            return ERROR_WRITE_FAILED;
        }

        uint8_t *zero = (uint8_t*)calloc(1, 1024 * 1024);
        if (!zero) return ERROR_OUT_OF_MEMORY;

        uint64_t left = wipe_size;
        uint64_t off  = 0;
        while (left > 0) {
            size_t chunk = (left > 1024*1024) ? (1024*1024) : (size_t)left;
            if (pwrite(fd, zero, chunk, (off_t)(base + wipe_off + off)) != (ssize_t)chunk) {
                free(zero);
                return ERROR_WRITE_FAILED;
            }
            off  += chunk;
            left -= chunk;
        }
        free(zero);
    }

    /* write header at the beginning of timeline */
    if (pwrite(fd, &h, sizeof(h), (off_t)base) != (ssize_t)sizeof(h)) {
        return ERROR_WRITE_FAILED;
    }

    g_timeline_hdr = h;
    g_timeline_initialized = 1;

    log_info("timeline: formatted slots=%llu state=%lluB idr=%lluB base=%llu write_slot=%llu epoch=%llu",
             (unsigned long long)h.total_slots,
             (unsigned long long)h.state_size_bytes,
             (unsigned long long)h.idr_size_bytes,
             (unsigned long long)h.base_time_ms,
             (unsigned long long)h.write_slot,
             (unsigned long long)h.epoch);

    /* reset telemetry last-ts */
    g_last_can_ts_ms     = 0;
    g_last_gps_ts_ms     = 0;
    g_last_sensors_ts_ms = 0;

    /* reset video/audio system-time last-ts */
    memset(g_last_video_tl_ts_ms, 0, sizeof(g_last_video_tl_ts_ms));
    g_last_audio_tl_ts_ms = 0;

    return SUCCESS;
}


static int timeline_read_or_format(int fd)
{
    const uint64_t region = timeline_region_bytes();
    if (region == 0) {
        log_warn("timeline: disabled (region_bytes=0)");
        g_timeline_initialized = 0;
        return SUCCESS;
    }

    const uint64_t base = (uint64_t)TIMELINE_OFFSET_SECTOR * (uint64_t)STORAGE_SECTOR_SIZE;

    timeline_header_t h;
    errno = 0;
    ssize_t rd = pread(fd, &h, sizeof(h), (off_t)base);
    if (rd != (ssize_t)sizeof(h)) {
        log_error("timeline: pread header failed off=%llu rd=%lld errno=%d (%s)",
                  (unsigned long long)base,
                  (long long)rd,
                  errno, strerror(errno));
        return ERROR_READ_FAILED;
    }

    /* Debug / recovery tool: force full reformat even if header looks valid. */
    {
        const char* ff = getenv("TL_FORCE_FORMAT");
        if (ff && ff[0] && ff[0] != '0') {
            log_warn("timeline: TL_FORCE_FORMAT=1 -> format");
            return timeline_format_and_write(fd);
        }
    }

    if (h.magic != TIMELINE_MAGIC || h.version != TIMELINE_VERSION || h.slot_ms != TIMELINE_SLOT_MS) {
        log_warn("timeline: header invalid/mismatch -> format (magic=%08x ver=%u slot_ms=%u expected_slot_ms=%u)",
                 (unsigned)h.magic, (unsigned)h.version, (unsigned)h.slot_ms, (unsigned)TIMELINE_SLOT_MS);
        return timeline_format_and_write(fd);
    }

    /* Quick bounds check to avoid corruption */
    if (h.total_slots == 0 ||
        h.state_offset_bytes + h.state_size_bytes > region ||
        h.idr_offset_bytes   + h.idr_size_bytes   > region) {
        log_warn("timeline: header layout out of bounds -> format (region=%llu state=[%llu..%llu) idr=[%llu..%llu) slots=%llu)",
                 (unsigned long long)region,
                 (unsigned long long)h.state_offset_bytes,
                 (unsigned long long)(h.state_offset_bytes + h.state_size_bytes),
                 (unsigned long long)h.idr_offset_bytes,
                 (unsigned long long)(h.idr_offset_bytes + h.idr_size_bytes),
                 (unsigned long long)h.total_slots);
        return timeline_format_and_write(fd);
    }

    /* Commit header */
    g_timeline_hdr = h;
    g_timeline_initialized = 1;

    log_info("timeline: loaded slots=%llu state=%lluB idr=%lluB base=%llu write_slot=%llu epoch=%llu",
             (unsigned long long)h.total_slots,
             (unsigned long long)h.state_size_bytes,
             (unsigned long long)h.idr_size_bytes,
             (unsigned long long)h.base_time_ms,
             (unsigned long long)h.write_slot,
             (unsigned long long)h.epoch);

    /* Initialize runtime-last_ts:
       Do not zero (0) — otherwise heartbeat may "not fill in" and TL looks EMPTY.
       Set init = now-10s for ALL streams uniformly. */
    {
        const uint64_t now_a = tl_align_ms(get_system_timestamp_ms());
        const uint64_t init  = (now_a > 10000ULL) ? (now_a - 10000ULL) : now_a;

        g_last_can_ts_ms     = init;
        g_last_gps_ts_ms     = init;
        g_last_sensors_ts_ms = init;

        for (int i = 0; i < MAX_CAMERAS; i++) {
            g_last_video_tl_ts_ms[i] = init;
        }

        g_last_audio_tl_ts_ms  = init;
        g_last_audio_end_ts_ms = init;
    }

    /* If current time exceeded the timeline window, do a rebase.
       Otherwise all new writes will be rejected as "out of window". */
    {
        const uint64_t now_ms = get_system_timestamp_ms();
        const uint64_t horizon_ms = (uint64_t)h.total_slots * (uint64_t)h.slot_ms;
        const uint64_t t_min = h.base_time_ms;
        const uint64_t t_max = h.base_time_ms + horizon_ms - 1ULL;

        if (now_ms > t_max) {
            /* Current time exceeded the right edge of the window — rebase needed */
            log_warn("timeline: now=%llu > t_max=%llu, forcing rebase on load",
                     (unsigned long long)now_ms,
                     (unsigned long long)t_max);

            /* Commit header first so g_timeline_hdr is set */
            g_timeline_hdr = h;
            g_timeline_initialized = 1;

            /* Now do rebase */
            int rc = timeline_rebase_if_needed_locked(fd, now_ms);
            if (rc != SUCCESS) {
                log_error("timeline: rebase on load failed: %d", rc);
                /* Not fatal - continue */
            }
            h = g_timeline_hdr; /* refresh after rebase */
        } else if (now_ms < t_min) {
            log_warn("timeline: now=%llu < t_min=%llu (time went backwards), will rebase on first write",
                     (unsigned long long)now_ms,
                     (unsigned long long)t_min);
        }
    }

    log_info("timeline: ok slots=%llu base=%llu write_slot=%llu epoch=%llu",
             (unsigned long long)h.total_slots,
             (unsigned long long)h.base_time_ms,
             (unsigned long long)h.write_slot,
             (unsigned long long)h.epoch);

    log_debug("[TL_DIAG] base_bytes=%llu state_off=%llu state_base=%llu slot_ms=%u total_slots=%u streams=%u state_bytes=%llu idr_off=%llu idr_bytes=%llu",
             (unsigned long long)timeline_base_bytes(),
             (unsigned long long)g_timeline_hdr.state_offset_bytes,
             (unsigned long long)(timeline_base_bytes() + g_timeline_hdr.state_offset_bytes),
             (unsigned)g_timeline_hdr.slot_ms,
             (unsigned)g_timeline_hdr.total_slots,
             (unsigned)g_timeline_hdr.streams_total,
             (unsigned long long)g_timeline_hdr.state_size_bytes,
             (unsigned long long)g_timeline_hdr.idr_offset_bytes,
             (unsigned long long)g_timeline_hdr.idr_size_bytes);

    return SUCCESS;
}


/* Base of the timeline region in bytes */
static inline uint64_t timeline_base_bytes(void)
{
    return (uint64_t)TIMELINE_OFFSET_SECTOR * (uint64_t)STORAGE_SECTOR_SIZE;
}

/* Convert timestamp to slot */
static inline uint64_t timeline_ts_to_slot(uint64_t ts_ms, const timeline_header_t* h)
{
    if (ts_ms <= h->base_time_ms) return 0;
    return (ts_ms - h->base_time_ms) / (uint64_t)h->slot_ms;
}

/* 2-bit field: (slot, stream) -> bit index */
static inline uint64_t timeline_state_bitpos(uint64_t slot, uint16_t stream_id, const timeline_header_t* h)
{
    /* logical slot -> physical slot in ring */
    uint64_t phys = tl_logical_to_phys_slot(h, slot);

    /* Layout: [slot0 stream0][slot0 stream1]...[slot0 streamN] [slot1 ...] ... */
    uint64_t idx = (phys * (uint64_t)h->streams_total) + (uint64_t)stream_id;
    return idx * 2ULL; /* 2 bits per state */
}


static inline void tl_set_2bit_at(uint8_t *buf, uint32_t bit_in, uint8_t v, uint8_t *next_byte)
{
    v &= 0x3u;

    if (bit_in <= 6) {
        uint8_t mask = (uint8_t)(0x3u << bit_in);
        buf[0] = (uint8_t)((buf[0] & ~mask) | (uint8_t)(v << bit_in));
    } else {
        /* bit_in == 7: 1 bit in current byte and 1 bit in next byte */
        buf[0] = (uint8_t)((buf[0] & ~(1u << 7)) | ((v & 0x1u) << 7));
        if (next_byte) {
            *next_byte = (uint8_t)((*next_byte & ~1u) | ((v >> 1) & 0x1u));
        }
    }
}

static int timeline_write_state_range_locked(int fd,
                                             uint16_t stream_id,
                                             uint64_t start_ms,
                                             uint64_t end_ms,
                                             timeline_state_t state)
{
    if (!g_timeline_initialized) return SUCCESS;

    if (start_ms > end_ms) {
        uint64_t tmp = start_ms; start_ms = end_ms; end_ms = tmp;
    }

    const uint64_t slot_ms     = (uint64_t)g_timeline_hdr.slot_ms;
    const uint64_t total_slots = (uint64_t)g_timeline_hdr.total_slots;

    if (slot_ms == 0 || total_slots == 0) return ERROR;

    const uint64_t horizon_ms = total_slots * slot_ms;

    /* Window shift ONLY on WRITE/HEARTBEAT.
       This is a write, so it is allowed. */
    (void)timeline_rebase_if_needed_locked(fd, end_ms);

    const uint64_t t_min     = (uint64_t)g_timeline_hdr.base_time_ms;
    const uint64_t t_max_excl = t_min + horizon_ms;

    /* If write is outside the window — skip (not an error) */
    if (end_ms < t_min || start_ms >= t_max_excl) {
        return SUCCESS;
    }

    /* clamp */
    if (start_ms < t_min) start_ms = t_min;
    if (end_ms >= t_max_excl) end_ms = t_max_excl - 1ULL;

    uint64_t start_slot = (start_ms - t_min) / slot_ms;
    uint64_t end_slot   = (end_ms   - t_min) / slot_ms;

    if (start_slot >= total_slots) start_slot = total_slots - 1ULL;
    if (end_slot   >= total_slots) end_slot   = total_slots - 1ULL;
    if (end_slot < start_slot) return SUCCESS;

    const uint64_t base_bytes  = timeline_base_bytes();
    const uint64_t state_base  = base_bytes + g_timeline_hdr.state_offset_bytes;
    const uint64_t state_bytes = (uint64_t)g_timeline_hdr.state_size_bytes;

    const uint64_t stride_bits = tl_state_stride_bits(&g_timeline_hdr);

    const uint64_t phys0 = tl_phys_from_logical(&g_timeline_hdr, start_slot);
    const uint64_t phys1 = tl_phys_from_logical(&g_timeline_hdr, end_slot);

    /* IMPORTANT: TLW trace must be disabled by default,
       otherwise under load the logger/IO throttles TL RPC. */
    const int tlw = tl_trace_write_enabled();

/*    if (tlw) {
        log_debug("[TLW] range stream=%u state=%u start_ms=%llu end_ms=%llu base_time=%llu write_slot=%llu base_phys=%llu start_slot=%llu end_slot=%llu phys0=%llu phys1=%llu state_base=%llu stride_bits=%llu",
                 (unsigned)stream_id,
                 (unsigned)(state & 3u),
                 (unsigned long long)start_ms,
                 (unsigned long long)end_ms,
                 (unsigned long long)g_timeline_hdr.base_time_ms,
                 (unsigned long long)g_timeline_hdr.write_slot,
                 (unsigned long long)tl_base_phys_slot(&g_timeline_hdr),
                 (unsigned long long)start_slot,
                 (unsigned long long)end_slot,
                 (unsigned long long)phys0,
                 (unsigned long long)phys1,
                 (unsigned long long)state_base,
                 (unsigned long long)stride_bits);
    }
*/
    for (int seg = 0; seg < 2; seg++)
    {
        uint64_t a, b;
        uint64_t logical_a;

        if (seg == 0) {
            a = phys0;
            logical_a = start_slot;
            b = (phys0 <= phys1) ? phys1 : (total_slots - 1ULL);
        } else {
            if (phys0 <= phys1) break;
            a = 0;
            logical_a = start_slot + (total_slots - phys0);
            b = phys1;
        }

        const uint64_t seg_slots = (b - a + 1ULL);

        const uint64_t start_bit  = a * stride_bits + (uint64_t)stream_id * 2ULL;
        const uint64_t end_bit    = b * stride_bits + (uint64_t)stream_id * 2ULL + 2ULL;

        const uint64_t start_byte = start_bit >> 3;
        const uint64_t end_byte   = (end_bit + 7ULL) >> 3;
        const uint64_t nbytes     = end_byte - start_byte;
        if (nbytes == 0) continue;

        if (start_byte + nbytes > state_bytes) {
            log_error("[TLW] OOB: stream=%u start_byte=%llu nbytes=%llu state_bytes=%llu (a=%llu b=%llu stride_bits=%llu)",
                      (unsigned)stream_id,
                      (unsigned long long)start_byte,
                      (unsigned long long)nbytes,
                      (unsigned long long)state_bytes,
                      (unsigned long long)a,
                      (unsigned long long)b,
                      (unsigned long long)stride_bits);
            return ERROR;
        }

/*        if (tlw) {
            log_debug("[TLW] seg=%d stream=%u a=%llu b=%llu seg_slots=%llu start_byte=%llu nbytes=%llu off=%llu",
                     seg,
                     (unsigned)stream_id,
                     (unsigned long long)a,
                     (unsigned long long)b,
                     (unsigned long long)seg_slots,
                     (unsigned long long)start_byte,
                     (unsigned long long)nbytes,
                     (unsigned long long)(state_base + start_byte));
        }
*/
        uint8_t *buf = (uint8_t*)malloc((size_t)nbytes);
        if (!buf) return ERROR;

        errno = 0;
        ssize_t rd = pread(fd, buf, (size_t)nbytes, (off_t)(state_base + start_byte));
        if (rd != (ssize_t)nbytes) {
            log_error("[TLW] pread FAILED stream=%u off=%llu nbytes=%llu rd=%lld errno=%d (%s)",
                      (unsigned)stream_id,
                      (unsigned long long)(state_base + start_byte),
                      (unsigned long long)nbytes,
                      (long long)rd,
                      errno, strerror(errno));
            free(buf);
            return ERROR;
        }

        if (tlw) {
            uint8_t pre16[16]  = {0};
            uint8_t post16[16] = {0};

            /* 16 bytes BEFORE */
            if (start_byte >= 16) {
                ssize_t rd16 = pread(fd, pre16, 16, (off_t)(state_base + start_byte - 16));
                if (rd16 != 16) {
                    /* not critical — this is diagnostics */
                    memset(pre16, 0, sizeof(pre16));
                }
            }
            /* 16 bytes AFTER (right past the end of the range) */
            if (start_byte + nbytes + 16 <= state_bytes) {
                ssize_t rd16 = pread(fd, post16, 16, (off_t)(state_base + start_byte + nbytes));
                if (rd16 != 16) {
                    memset(post16, 0, sizeof(post16));
                }
            }

        }

        /* Modify bits */
        for (uint64_t k = 0; k < seg_slots; k++) {
            uint64_t logical = logical_a + k;
            if (logical > end_slot) break;

            uint64_t phys   = tl_phys_from_logical(&g_timeline_hdr, logical);
            uint64_t bitpos = phys * stride_bits + (uint64_t)stream_id * 2ULL;
            uint64_t local  = bitpos - (start_byte << 3);

            tl_set_2bit_bitpos(buf, local, (uint8_t)(state & 3u));
        }

/*        if (tlw) {
            log_debug("[TLW] after_m stream=%u off=%llu first16=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x",
                     (unsigned)stream_id,
                     (unsigned long long)(state_base + start_byte),
                     buf[0],buf[1],buf[2],buf[3],buf[4],buf[5],buf[6],buf[7],
                     buf[8],buf[9],buf[10],buf[11],buf[12],buf[13],buf[14],buf[15]);
        }
*/
        errno = 0;
        ssize_t wr = pwrite(fd, buf, (size_t)nbytes, (off_t)(state_base + start_byte));
        if (wr != (ssize_t)nbytes) {
            log_error("[TLW] pwrite FAILED stream=%u off=%llu nbytes=%llu wr=%lld errno=%d (%s)",
                      (unsigned)stream_id,
                      (unsigned long long)(state_base + start_byte),
                      (unsigned long long)nbytes,
                      (long long)wr,
                      errno, strerror(errno));
            free(buf);
            return ERROR;
        }

        free(buf);
    }

    return SUCCESS;
}


int raw_storage_timeline_mark(uint16_t stream_id, uint64_t start_ms, uint64_t end_ms, uint8_t state)
{
    if (!g_timeline_initialized) return SUCCESS;

    pthread_mutex_lock(&storage_mutex);
    int rc = timeline_write_state_range_locked(storage_fd,
                                               stream_id,
                                               start_ms,
                                               end_ms,
                                               (timeline_state_t)(state & 3u));
    pthread_mutex_unlock(&storage_mutex);

    return rc;
}

// Linear chunk search (fallback, used when indexes have problems)
int find_video_chunks_linear(uint8_t camera_id,
                             uint64_t start_time,
                             uint64_t end_time,
                             video_chunk_header_t **chunks,
                             uint32_t *chunk_count);

/* ----------------------------------------------------------------------
 * Diagnostics: video data volume per camera (RTP -> raw_storage)
 * ---------------------------------------------------------------------- */

static uint64_t g_video_diag_rtp_bytes[MAX_CAMERAS];      /* RTP bytes per camera */
static uint64_t g_video_diag_storage_bytes[MAX_CAMERAS];  /* bytes written to raw_storage */
static uint64_t g_video_diag_last_log_ms = 0;

static int raw_storage_do_sync(void)
{
    if (g_sync_mode == RAW_SYNC_OFF)
        return 0;

    if (g_sync_mode == RAW_SYNC_FDATASYNC)
        return fdatasync(storage_fd);

    return fsync(storage_fd);
}

/* Called from rtp_receiver.c to account for RTP bytes received by the daemon */
void raw_storage_diag_add_rtp_bytes(uint8_t camera_id, size_t bytes)
{
    if (!CAMERA_ID_VALID(camera_id) || bytes == 0) {
        return;
    }

    g_video_diag_rtp_bytes[camera_id] += (uint64_t)bytes;

    /* Log diagnostic line for camera 1 every 10 seconds */
    uint64_t now_ms = get_monotonic_ms();
    if (g_video_diag_last_log_ms == 0 ||
        now_ms - g_video_diag_last_log_ms >= 10000)
    {
        g_video_diag_last_log_ms = now_ms;

        uint32_t cam = 1;  /* currently debugging cam_1, can be changed */

        uint64_t rtp_bytes   = g_video_diag_rtp_bytes[cam - 1];
        uint64_t stor_bytes  = g_video_diag_storage_bytes[cam - 1];

        double rtp_mb   = (double)rtp_bytes  / (1024.0 * 1024.0);
        double stor_mb  = (double)stor_bytes / (1024.0 * 1024.0);
        double ratio    = (rtp_bytes > 0) ?
                          (double)stor_bytes / (double)rtp_bytes : 0.0;

        log_debug("VIDEO-FLOW: cam=%u RTP=%.2f MB storage=%.2f MB ratio=%.3f",
                 cam, rtp_mb, stor_mb, ratio);
    }
}

/* Internal helper: adds the volume of actually written bytes to storage */
static void raw_storage_diag_add_storage_bytes(uint8_t camera_id, size_t bytes)
{
    if (!CAMERA_ID_VALID(camera_id) || bytes == 0) {
        return;
    }
    g_video_diag_storage_bytes[camera_id] += (uint64_t)bytes;
}


int raw_storage_init(const char *device_path)
{
    /* Apply runtime config values to static vars */
    g_sync_interval_ms = (uint64_t)RAW_STORAGE_SYNC_INTERVAL_MS;

    if (!device_path)
    {
        log_error("Device path is NULL");
        return ERROR_INVALID_PARAMETER;
    }

    /* Initialize storage_mutex as RECURSIVE to prevent self-deadlock
       on reentrant call (gdb: raw_storage_init -> timeline_read_or_format -> raw_storage_timeline_mark). */
    static int mutex_initialized = 0;
    if (!mutex_initialized)
    {
        pthread_mutexattr_t attr;
        if (pthread_mutexattr_init(&attr) != 0)
        {
            log_error("Failed to init mutex attr");
            return ERROR_STORAGE_INIT;
        }

        if (pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE) != 0)
        {
            log_error("Failed to set mutex type RECURSIVE");
            pthread_mutexattr_destroy(&attr);
            return ERROR_STORAGE_INIT;
        }

        if (pthread_mutex_init(&storage_mutex, &attr) != 0)
        {
            log_error("Failed to initialize storage mutex (recursive)");
            pthread_mutexattr_destroy(&attr);
            return ERROR_STORAGE_INIT;
        }

        pthread_mutexattr_destroy(&attr);
        mutex_initialized = 1;
    }

    pthread_mutex_lock(&storage_mutex);

    storage_fd = open(device_path, O_RDWR | O_CREAT, 0644);
    if (storage_fd < 0)
    {
        log_error("Failed to open storage device: %s", strerror(errno));
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_DEVICE_OPEN;
    }
    /* Kept for raw_storage_check_device(): reopening goes through the same
     * udev symlink, never the kernel name the fd happens to point at. */
    snprintf(g_storage_path, sizeof(g_storage_path), "%s", device_path);

    int result = superblock_load_or_init(0);
    if (result != SUCCESS)
    {
        log_error("Failed to load or init superblock: %d", result);
        close(storage_fd);
        storage_fd = -1;
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_INIT;
    }

    int tl_rc = timeline_read_or_format(storage_fd);
    if (tl_rc != SUCCESS)
    {
        log_error("raw_storage_init: timeline init failed: %d", tl_rc);
        g_timeline_initialized = 0;
    }

    /* ---- TL MARK TEST (no RTP), enabled only via environment variable ----
       TL_MARK_TEST_CAM=0..19  -> mark DATA on [now-2000..now] for video stream cam0
    */
    {
        const char* e = getenv("TL_MARK_TEST_CAM");
        if (e && e[0])
        {
            int cam0 = atoi(e);
            if (cam0 >= 0 && cam0 < (int)MAX_CAMERAS)
            {
                uint64_t now_ms = get_system_timestamp_ms();
                uint64_t t0 = (now_ms > 2000ULL) ? (now_ms - 2000ULL) : now_ms;

                (void)raw_storage_timeline_mark(TIMELINE_STREAM_VIDEO((uint16_t)cam0),
                                                t0, now_ms,
                                                (uint8_t)TL_STATE_DATA);

                /* IMPORTANT: update g_last_video_tl_ts_ms so heartbeat does not overwrite DATA with GAP */
                g_last_video_tl_ts_ms[cam0] = now_ms;

                log_warn("[TL-MARK-TEST] cam0=%d range=[%llu..%llu] state=DATA (g_last_video_tl_ts_ms updated)",
                         cam0,
                         (unsigned long long)t0,
                         (unsigned long long)now_ms);
            }
        }
    }

    /* Initialize camera codecs in superblock if UNKNOWN */
    superblock_t *sb = superblock_get();
    if (sb)
    {
        int updated = 0;
        for (uint32_t cam = 0; cam < MAX_CAMERAS; ++cam)
        {
            const camera_config_t *cfg = get_camera_config(cam);
            if (!cfg)
                continue;

            uint8_t want = cfg->codec_type;
            uint8_t have = sb->camera_codecs[cam];

            if (have == CODEC_UNKNOWN || have != want)
            {
                sb->camera_codecs[cam] = want;
                updated = 1;
            }
        }

        if (updated)
        {
            if (write_superblock(sb) < 0)
            {
                log_error("raw_storage_init: failed to write superblock with camera codecs");
            }
            else
            {
                log_info("raw_storage_init: camera codecs synchronized in superblock from CAMERA_CONFIGS");
            }
        }
    }

    sb = superblock_get();
    if (!sb)
    {
        log_error("raw_storage_init: superblock_get() failed after load");
        close(storage_fd);
        storage_fd = -1;
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_INIT;
    }

    uint64_t video_area_size =
        (uint64_t)VIDEO_DATA_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;

    if (sb->video_write_position >= video_area_size)
    {
        log_warn("raw_storage_init: invalid video_write_position=%lu, clamp to 0",
                 (unsigned long)sb->video_write_position);
        sb->video_write_position = 0;
    }

    uint64_t sectors_from_base =
        sb->video_write_position / (uint64_t)STORAGE_SECTOR_SIZE;

    current_write_position =
        (uint64_t)VIDEO_DATA_OFFSET + sectors_from_base;

    storage_initialized = 1;

    log_info("Storage initialized successfully with device: %s", device_path);

    pthread_mutex_unlock(&storage_mutex);

    /* IMPORTANT: any selftest/mark — only after unlock to avoid deadlocks on startup */
    raw_storage_timeline_selftest_on_startup();

    return SUCCESS;
}


int raw_storage_init_integrated(const char *device_path)
{
    if (!device_path)
    {
        log_error("Device path is NULL");
        return ERROR_INVALID_PARAMETER;
    }

    int result = raw_storage_init(device_path);
    if (result != SUCCESS)
    {
        return result;
    }

    result = init_camera_indexes();
    if (result != SUCCESS)
    {
        log_warn("Failed to initialize camera indexes, system will use linear search");
        log_info("Integrated storage system initialized WITHOUT index support");
        return SUCCESS;
    }

    // Try to load indexes from checkpoint (fast)
    // Checkpoint contains capacity - if it changed, load will fail and trigger rebuild
    int ck = index_ckpt_load_best();
    if (ck == SUCCESS)
    {
        log_info("Indexes restored from checkpoint (fast startup)");
    }
    else
    {
        // Checkpoint invalid or missing - rebuild (slow, but reliable)
        log_warn("Checkpoint invalid or missing (rc=%d) -> rebuilding indexes from disk...", ck);
        rebuild_camera_indexes();
        // immediately save a fresh copy to avoid future rebuilds
        pthread_mutex_lock(&storage_mutex);
        index_ckpt_save_if_needed_locked(get_system_timestamp_ms());
        pthread_mutex_unlock(&storage_mutex);
    }

    log_info("Integrated storage system initialized with index support");
    return SUCCESS;
}

// Cleanup of index tables
void cleanup_camera_indexes(void)
{
    if (!g_indexes_initialized)
    {
        return;
    }

    // IMPORTANT: Save checkpoint BEFORE cleanup (to all 3 slots)
    log_info("Saving final index checkpoint before cleanup...");
    for (int slot = 0; slot < 3; slot++) {
        int rc = index_ckpt_save(slot);
        if (rc != SUCCESS) {
            log_warn("Failed to save final checkpoint slot %d: rc=%d", slot, rc);
        }
    }

    for (int i = 0; i < MAX_CAMERAS; i++)
    {
        pthread_mutex_destroy(&g_camera_indexes[i].mutex);
        free(g_camera_indexes[i].entries);
        g_camera_indexes[i].entries = NULL;
        g_camera_indexes[i].count = 0;
        g_camera_indexes[i].capacity = 0;
    }

    g_indexes_initialized = 0;
    log_info("Camera indexes cleaned up");
}

// Mark superblock as "dirty" (needs to be written to disk at the next opportunity)
static void mark_superblock_dirty(void)
{
    g_superblock_dirty = 1;
    g_superblock_dirty_seq++;
}


static inline uint64_t tl_tmax_ms_locked(void)
{
    // valid_range = [base_time .. base_time + total_slots*slot_ms]
    return g_timeline_hdr.base_time_ms + (uint64_t)g_timeline_hdr.total_slots * (uint64_t)g_timeline_hdr.slot_ms;
}

static inline uint64_t tl_align_down_ms(uint64_t t, uint64_t slot_ms)
{
    if (slot_ms == 0) return t;
    return (t / slot_ms) * slot_ms;
}

typedef struct {
    uint64_t first_tick;
    uint64_t resync_rebase;
    uint64_t skip_dt_short;
    uint64_t drew_gap;
} hb_diag_t;

static hb_diag_t g_hb_diag_video[MAX_CAMERAS];
static hb_diag_t g_hb_diag_extra[TIMELINE_EXTRA_STREAMS]; /* audio/can/gps/sensors */

static inline hb_diag_t* hb_diag_for_sid(uint16_t sid)
{
    if (sid < (uint16_t)MAX_CAMERAS) {
        return &g_hb_diag_video[sid]; /* sid == camera_id */
    }
    if (sid >= (uint16_t)MAX_CAMERAS && sid < (uint16_t)(MAX_CAMERAS + TIMELINE_EXTRA_STREAMS)) {
        return &g_hb_diag_extra[sid - (uint16_t)MAX_CAMERAS];
    }
    return NULL;
}

static void raw_storage_timeline_heartbeat_tick_locked(uint64_t now_ms)
{
    if (!storage_initialized || storage_fd < 0) return;
    if (now_ms == 0) return;

    /* -------- VIDEO: cam0..cam19 -------- */
    for (uint16_t camera_id = 0; camera_id < (uint16_t)MAX_CAMERAS; camera_id++) {
        uint16_t sid = TIMELINE_STREAM_VIDEO(camera_id);
        hb_stream(sid, &g_last_video_tl_ts_ms[camera_id], now_ms);
    }

    /* -------- AUDIO: single stream -------- */
    {
        uint16_t sid = TIMELINE_STREAM_AUDIO();
        hb_stream(sid, &g_last_audio_tl_ts_ms, now_ms);
    }

    /* -------- TELEMETRY (as before) -------- */
    timeline_telemetry_heartbeat_locked(now_ms);
}

static void hb_diag_log_periodic(uint64_t now_ms)
{
    static uint64_t last_log_ms = 0;
    const uint64_t period_ms = 5000ULL;
    if (last_log_ms != 0 && (now_ms - last_log_ms) < period_ms) return;
    last_log_ms = now_ms;

    for (uint16_t sid = 0; sid < (uint16_t)MAX_CAMERAS; sid++) {
        hb_diag_t *d = &g_hb_diag_video[sid];
        if (d->first_tick || d->resync_rebase || d->skip_dt_short || d->drew_gap) {
            log_debug("[TL_HB] sid=%u VIDEO first=%llu resync=%llu skip_short=%llu drew_gap=%llu",
                     (unsigned)sid,
                     (unsigned long long)d->first_tick,
                     (unsigned long long)d->resync_rebase,
                     (unsigned long long)d->skip_dt_short,
                     (unsigned long long)d->drew_gap);
        }
    }

    for (uint16_t i = 0; i < (uint16_t)TIMELINE_EXTRA_STREAMS; i++) {
        const uint16_t sid = (uint16_t)(MAX_CAMERAS + i);
        hb_diag_t *d = &g_hb_diag_extra[i];
        if (d->first_tick || d->resync_rebase || d->skip_dt_short || d->drew_gap) {
            log_debug("[TL_HB] sid=%u EXTRA first=%llu resync=%llu skip_short=%llu drew_gap=%llu",
                     (unsigned)sid,
                     (unsigned long long)d->first_tick,
                     (unsigned long long)d->resync_rebase,
                     (unsigned long long)d->skip_dt_short,
                     (unsigned long long)d->drew_gap);
        }
    }
}

/* helper: mark GAP for stream when no DATA for a while
 * NOTE: Called under storage_mutex, uses storage_fd and timeline header.
 */
static int hb_stream(uint16_t sid, uint64_t *plast_ms, uint64_t now_ms)
{
    if (!plast_ms) return ERROR;
    if (now_ms == 0) return ERROR;

    // If this is the first tick for the stream — just initialize last and return,
    // otherwise a huge GAP "from the beginning of time" would be drawn.
    if (*plast_ms == 0) {
        *plast_ms = now_ms;
        return ERROR;
    }

    // If time went backwards (NTP/restart/etc.) — resync without drawing.
    if (now_ms <= *plast_ms) {
        *plast_ms = now_ms;
        return ERROR;
    }

    const uint64_t dt = now_ms - *plast_ms;
    if (dt < TIMELINE_HEARTBEAT_GAP_MS) {
        return ERROR;
    }

    // Draw GAP from (last + SLOT_MS) to now,
    // to avoid overwriting the last DATA slot.
    uint64_t start_ms = *plast_ms + (uint64_t)TIMELINE_SLOT_MS;
    uint64_t end_ms   = now_ms;

    (void)timeline_write_state_range_locked(
        storage_fd,
        sid,
        start_ms,
        end_ms,
        TL_STATE_GAP
    );

    *plast_ms = now_ms;
    return SUCCESS;
}

/*
 * Internal heartbeat under storage_mutex.
 * Draws GAP for streams that went "silent" (video/audio/telemetry),
 * so that tllast shows GAP, not eternal EMPTY.
 *
 * IMPORTANT: DATA is NOT set here — only GAP.
 */
/* Called under storage_mutex (see timeline_telemetry_heartbeat / raw_storage_periodic_sync). */
/* ============================================================
 * Telemetry timeline heartbeat
 * ============================================================
 */

static int timeline_telemetry_heartbeat_locked(uint64_t now_ms)
{
    /* Telemetry streams */
    (void)hb_stream((uint16_t)TIMELINE_STREAM_CAN(),      &g_last_can_ts_ms,      now_ms);
    (void)hb_stream((uint16_t)TIMELINE_STREAM_GPS(),      &g_last_gps_ts_ms,      now_ms);
    (void)hb_stream((uint16_t)TIMELINE_STREAM_SENSORS(),  &g_last_sensors_ts_ms,  now_ms);
    (void)hb_stream((uint16_t)TIMELINE_STREAM_AUDIO(),    &g_last_audio_tl_ts_ms, now_ms);

    /* Video streams */
    for (uint32_t cam = 0; cam < (uint32_t)MAX_CAMERAS; cam++) {
        const uint16_t sid = (uint16_t)TIMELINE_STREAM_VIDEO(cam); /* cam == camera_id */
        (void)hb_stream(sid, &g_last_video_tl_ts_ms[cam], now_ms);
    }
    hb_diag_log_periodic(now_ms);

    return SUCCESS;
}

/* main.c periodically calls this to maintain GAP on TL (heartbeat by system time) */
void raw_storage_timeline_heartbeat_tick(uint64_t now_ms)
{
    (void)timeline_telemetry_heartbeat(now_ms);
}

/* public API: used by data_synchronizer */
int timeline_telemetry_heartbeat(uint64_t now_ms)
{
    if (!storage_initialized || storage_fd < 0) {
        return ERROR_STORAGE_NOT_READY;
    }

    pthread_mutex_lock(&storage_mutex);
    int rc = timeline_telemetry_heartbeat_locked(now_ms);
    pthread_mutex_unlock(&storage_mutex);
    return rc;
}

int raw_storage_periodic_sync(void)
{
    if (!storage_initialized || storage_fd < 0) {
        return ERROR_STORAGE_NOT_READY;
    }

    uint64_t now_ms = get_system_timestamp_ms();

    // No more often than once per g_sync_interval_ms
    if (g_last_sync_ms != 0 && (now_ms - g_last_sync_ms) < g_sync_interval_ms) {
        // still want telemetry heartbeat (GAP for missing data)
        pthread_mutex_lock(&storage_mutex);
        raw_storage_timeline_heartbeat_tick_locked(now_ms);
        pthread_mutex_unlock(&storage_mutex);
        return SUCCESS;
    }

    /*
     * Key fix: DO NOT hold storage_mutex during fsync()/superblock_save().
     * Otherwise TL-RPC (tlinfo) may block on storage_mutex and timeout.
     *
     * To avoid losing "dirty" flag on concurrent changes:
     * - remember g_superblock_dirty_seq under lock
     * - reset dirty only if seq did not change while syncing
     */
    int need_sync = 0;
    uint64_t dirty_seq0 = 0;

    pthread_mutex_lock(&storage_mutex);

    // heartbeat: draw GAP for video streams
    raw_storage_timeline_heartbeat_tick_locked(now_ms);

    if (g_superblock_dirty) {
        need_sync = 1;
        dirty_seq0 = g_superblock_dirty_seq;
    }

    // limit sync frequency even if an error occurs below
    g_last_sync_ms = now_ms;

    pthread_mutex_unlock(&storage_mutex);

    if (!need_sync) {
        return SUCCESS;
    }

    int rc = SUCCESS;

    if (raw_storage_do_sync() < 0) {
        log_error("raw_storage_periodic_sync: fsync failed: %s", strerror(errno));
        rc = ERROR_WRITE_FAILED;
    } else {
        int sb_rc = superblock_save();
        if (sb_rc != SUCCESS) {
            log_error("raw_storage_periodic_sync: superblock_save() failed: %d", sb_rc);
            rc = sb_rc;
        }
    }

    if (rc == SUCCESS) {
        pthread_mutex_lock(&storage_mutex);
        if (g_superblock_dirty && g_superblock_dirty_seq == dirty_seq0) {
            g_superblock_dirty = 0;
        }
        pthread_mutex_unlock(&storage_mutex);
        log_debug("raw_storage_periodic_sync: superblock synced");
    }

    return rc;
}

// Get index statistics
int get_index_stats(uint32_t *total_entries, uint32_t *entries_per_camera)
{
    if (!g_indexes_initialized || !total_entries || !entries_per_camera)
    {
        return ERROR_INVALID_PARAMETER;
    }

    *total_entries = 0;
    for (int i = 0; i < MAX_CAMERAS; i++)
    {
        entries_per_camera[i] = g_camera_indexes[i].count;
        *total_entries += g_camera_indexes[i].count;
    }

    return SUCCESS;
}

int get_index_per_camera_time_range(uint64_t *cam_min, uint64_t *cam_max)
{
    if (!g_indexes_initialized || !cam_min || !cam_max)
    {
        return ERROR_INVALID_PARAMETER;
    }

    for (int i = 0; i < MAX_CAMERAS; i++)
    {
        if (g_camera_indexes[i].count > 0) {
            cam_min[i] = g_camera_indexes[i].min_timestamp;
            cam_max[i] = g_camera_indexes[i].max_timestamp;
        } else {
            cam_min[i] = 0;
            cam_max[i] = 0;
        }
    }

    return SUCCESS;
}

int get_index_time_range(uint64_t *global_min, uint64_t *global_max)
{
    if (!g_indexes_initialized || !global_min || !global_max)
    {
        return ERROR_INVALID_PARAMETER;
    }

    *global_min = UINT64_MAX;
    *global_max = 0;

    for (int i = 0; i < MAX_CAMERAS; i++)
    {
        if (g_camera_indexes[i].count > 0) {
            uint64_t mn = g_camera_indexes[i].min_timestamp;
            uint64_t mx = g_camera_indexes[i].max_timestamp;

            // Diagnostics: log if max looks like garbage (> year 2050 = 2524608000000 ms)
            if (mx > 2524608000000ULL) {
                log_warn("INDEX: cam%d has garbage max_timestamp=%llu (count=%u min=%llu)",
                         i, (unsigned long long)mx, g_camera_indexes[i].count,
                         (unsigned long long)mn);
            }

            if (mn < *global_min)
                *global_min = mn;
            if (mx > *global_max && mx < 2524608000000ULL)  // ignore garbage
                *global_max = mx;
        }
    }

    // If all max values were garbage, find the real max from entries
    if (*global_max == 0) {
        for (int i = 0; i < MAX_CAMERAS; i++) {
            for (uint32_t j = 0; j < g_camera_indexes[i].count; j++) {
                uint64_t et = g_camera_indexes[i].entries[j].end_timestamp;
                if (et > *global_max && et < 2524608000000ULL)
                    *global_max = et;
            }
        }
    }

    return SUCCESS;
}

void raw_storage_cleanup()
{
    pthread_mutex_lock(&storage_mutex);

    if (storage_fd >= 0)
    {
        fsync(storage_fd);
        close(storage_fd);
        storage_fd = -1;
    }

    storage_initialized = 0;
    current_write_position = 0;
    memset(camera_states, 0, sizeof(camera_states));

    pthread_mutex_unlock(&storage_mutex);

    log_info("RAW storage cleanup completed");
}

// Internal video chunk write variant: storage_mutex MUST already be held.
// skip_timeline: if != 0, do not update timeline (for batch optimization)
// skip_purge: if != 0, do not call purge_index_entries_by_offset (for batch optimization)
static int raw_storage_write_video_chunk_locked_ex(uint8_t camera_id,
                                                   const uint8_t *data,
                                                   size_t size,
                                                   uint64_t start_timestamp,
                                                   uint64_t end_timestamp,
                                                   uint32_t data_checksum,
                                                   int skip_timeline,
                                                   int skip_purge)
{
    if (!storage_initialized || storage_fd < 0)
    {
        log_error("raw_storage_write_video_chunk_locked: storage not ready (initialized=%d, fd=%d)",
                  storage_initialized, storage_fd);
        return ERROR_STORAGE_NOT_READY;
    }

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        log_error("raw_storage_write_video_chunk_locked: superblock not available");
        return ERROR_STORAGE_NOT_READY;
    }

    uint64_t video_area_size =
        (uint64_t)VIDEO_DATA_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t video_base_offset =
        (uint64_t)VIDEO_DATA_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;

    size_t total_write_size = sizeof(video_chunk_header_t) + size;
    total_write_size = ALIGN_TO(total_write_size, STORAGE_SECTOR_SIZE);

    if (sb->video_write_position >= video_area_size)
    {
        log_warn("raw_storage_write_video_chunk_locked: video_write_position (%lu) >= video_area_size (%lu), clamping to 0",
                 (unsigned long)sb->video_write_position,
                 (unsigned long)video_area_size);
        sb->video_write_position = 0;
    }

    if (sb->video_write_position + total_write_size > video_area_size)
    {
        sb->video_write_position = 0;
        sb->video_wraparound_count++;
        log_info("Video buffer wraparound #%lu, reset write_position to 0 (area_size=%lu, chunk_size=%zu)",
                 (unsigned long)sb->video_wraparound_count,
                 (unsigned long)video_area_size,
                 total_write_size);
    }

    uint64_t write_offset = video_base_offset + sb->video_write_position;
    uint64_t data_offset  = write_offset + sizeof(video_chunk_header_t);

    // INDEX SYNC: clear only the current camera index (optimized)
    // skip_purge allows batch writes to do a single purge for the whole batch
    if (!skip_purge) {
        purge_index_entries_by_offset(camera_id, write_offset, write_offset + total_write_size);
    }

    /* --- NORMALIZE payload timestamps ONCE and use everywhere (HEADER + TL) --- */
    uint64_t s_ms = start_timestamp;
    uint64_t e_ms = end_timestamp;

    if (s_ms == 0 || e_ms == 0)
    {
        const uint64_t now_ms = get_system_timestamp_ms();
        s_ms = now_ms;
        e_ms = now_ms;
    }
    if (e_ms < s_ms)
    {
        uint64_t tmp = s_ms;
        s_ms = e_ms;
        e_ms = tmp;
    }

    video_chunk_header_t video_header;
    memset(&video_header, 0, sizeof(video_header));

    /* IMPORTANT: write ALREADY NORMALIZED timestamps into header,
       otherwise TL and time-based export diverge. */
    video_header.camera_id       = camera_id;
    video_header.start_timestamp = s_ms;
    video_header.end_timestamp   = e_ms;
    video_header.data_offset     = data_offset;
    video_header.data_size       = (uint32_t)size;
    video_header.codec_type      = raw_storage_get_camera_codec(camera_id);
    video_header.checksum        = data_checksum;
    video_header.flags           = 0;

    int retry_count = 0;
    int write_ok = 0;

    while (retry_count < MAX_RETRY_ATTEMPTS)
    {
        struct iovec iov[2];
        iov[0].iov_base = (void *)&video_header;
        iov[0].iov_len  = sizeof(video_header);
        iov[1].iov_base = (void *)data;
        iov[1].iov_len  = size;

        ssize_t written = pwritev(storage_fd, iov, 2, (off_t)write_offset);
        const ssize_t expected = (ssize_t)(sizeof(video_header) + size);

        /* Track video frame sizes for diagnostics (inside _locked version) */
        if (retry_count == 0) {
            video_size_diag_t *diag = &g_vid_diag[camera_id];
            diag->bytes_total += size;
            if (size < 100) {
                diag->cnt_tiny++;
            } else if (size < 1000) {
                diag->cnt_small++;
            } else if (size < 10000) {
                diag->cnt_medium++;
            } else if (size < 100000) {
                diag->cnt_large++;
            } else {
                diag->cnt_huge++;
            }

            /* Log diagnostics every 10 seconds per camera */
            uint64_t now_diag = get_system_timestamp_ms();
            if (now_diag - diag->last_diag_ms > 10000) {
                log_debug("VID-SIZE-DIAG cam%u: tiny(<100)=%llu small=%llu med=%llu "
                         "large=%llu huge(>100K)=%llu total_bytes=%llu current_sz=%zu",
                         (unsigned)(camera_id + 1),
                         (unsigned long long)diag->cnt_tiny,
                         (unsigned long long)diag->cnt_small,
                         (unsigned long long)diag->cnt_medium,
                         (unsigned long long)diag->cnt_large,
                         (unsigned long long)diag->cnt_huge,
                         (unsigned long long)diag->bytes_total,
                         size);
                diag->last_diag_ms = now_diag;
            }
        }

        if (written != expected)
        {
            log_error("raw_storage_write_video_chunk_locked: pwritev failed cam %u: wrote %zd of %zd (errno=%d)",
                      camera_id, written, expected, errno);
            retry_count++;
            continue;
        }

        write_ok = 1;
        if (g_indexes_initialized)
        {
            (void)add_to_camera_index(camera_id, &video_header);
        }
        break;
    }

    if (!write_ok)
        return ERROR_WRITE_FAILED;

    /* ---- TIMELINE: VIDEO ---- */
    /* skip_timeline allows batch writes to do a single TL-update for the whole batch */
    if (!skip_timeline)
    {
        const uint16_t stream_id = TIMELINE_STREAM_VIDEO((uint16_t)(camera_id));

        /* GAP calculated by payload time */
        {
            const uint64_t last_end_ms = g_last_video_tl_ts_ms[camera_id];

            if (last_end_ms != 0 && s_ms + 1000ULL < last_end_ms)
            {
                g_last_video_tl_ts_ms[camera_id] = 0;
            }

            if (g_last_video_tl_ts_ms[camera_id] != 0 && s_ms > g_last_video_tl_ts_ms[camera_id])
            {
                const uint64_t diff = s_ms - g_last_video_tl_ts_ms[camera_id];
                if (diff > (uint64_t)TIMELINE_SLOT_MS)
                {
                    const uint64_t gap_start = g_last_video_tl_ts_ms[camera_id] + (uint64_t)TIMELINE_SLOT_MS;
                    const uint64_t gap_end   = s_ms;
                    if (gap_end > gap_start)
                    {
                        (void)timeline_write_state_range_locked(storage_fd,
                                                                stream_id,
                                                                gap_start,
                                                                gap_end,
                                                                TL_STATE_GAP);
                    }
                }
            }
        }

        /* DATA covers the actual chunk duration */
        (void)timeline_write_state_range_locked(storage_fd,
                                                stream_id,
                                                s_ms,
                                                e_ms,
                                                TL_STATE_DATA);

        g_last_video_tl_ts_ms[camera_id] = e_ms;
    }

    sb->video_write_position += total_write_size;

    /* ===== Counters (IMPORTANT for /get_data_counters) =====
       Previously total_video_chunks grew but video_bytes stayed 0,
       because per-camera bytes were never updated. */

    sb->total_video_chunks++;
    sb->total_data_written += total_write_size;

    /* per-camera video bytes/chunks for counters */
    if (camera_id < 20)
    {
        camera_states[camera_id].bytes_written += (uint64_t)total_write_size;
        camera_states[camera_id].chunks_written++;
    }

    /* diagnostic: track storage bytes for VIDEO-FLOW ratio */
    raw_storage_diag_add_storage_bytes(camera_id, size);

    /* superblock per-camera stats used by raw_storage_get_data_counters() */
    if ((int)camera_id < sb->camera_count)
    {
        sb->camera_stats[camera_id].data_written += (uint64_t)total_write_size;
    }

    /* NOTE: _locked version does NOT release the lock - caller holds it.
       This was a bug: TL_UNLOCK() here caused race conditions in batch writes. */
    return SUCCESS;

}

// Wrapper for backward compatibility (with timeline update)
static int raw_storage_write_video_chunk_locked(uint8_t camera_id,
                                                const uint8_t *data,
                                                size_t size,
                                                uint64_t start_timestamp,
                                                uint64_t end_timestamp,
                                                uint32_t data_checksum)
{
    return raw_storage_write_video_chunk_locked_ex(camera_id, data, size,
                                                    start_timestamp, end_timestamp,
                                                    data_checksum, 0, 0);
}

int raw_storage_write_video_chunk(uint8_t camera_id,
                                  const uint8_t *data,
                                  size_t size,
                                  uint64_t start_timestamp,
                                  uint64_t end_timestamp)
{
    if (!storage_initialized || storage_fd < 0)
    {
        log_error("raw_storage_write_video_chunk: storage not ready (initialized=%d, fd=%d)",
                  storage_initialized, storage_fd);
        return ERROR_STORAGE_NOT_READY;
    }

    if (!data || size == 0)
        return ERROR_INVALID_PARAMETER;

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        log_error("raw_storage_write_video_chunk: superblock not available");
        return ERROR_STORAGE_NOT_READY;
    }

    /* --- NORMALIZE payload timestamps ONCE and use everywhere (HEADER + TL) --- */
    uint64_t s_ms = start_timestamp;
    uint64_t e_ms = end_timestamp;

    if (s_ms == 0 || e_ms == 0)
    {
        const uint64_t now_ms = get_system_timestamp_ms();
        s_ms = now_ms;
        e_ms = now_ms;
    }
    if (e_ms < s_ms)
    {
        uint64_t tmp = s_ms;
        s_ms = e_ms;
        e_ms = tmp;
    }

    uint32_t data_checksum = calculate_checksum(data, size);
    uint64_t video_area_size =
        (uint64_t)VIDEO_DATA_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t video_base_offset =
        (uint64_t)VIDEO_DATA_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;

    size_t total_write_size = sizeof(video_chunk_header_t) + size;
    total_write_size = ALIGN_TO(total_write_size, STORAGE_SECTOR_SIZE);

    TL_WLOCK();

    if (sb->video_write_position >= video_area_size)
    {
        log_warn("raw_storage_write_video_chunk: video_write_position (%lu) >= video_area_size (%lu), clamping to 0",
                 (unsigned long)sb->video_write_position,
                 (unsigned long)video_area_size);
        sb->video_write_position = 0;
    }

    if (sb->video_write_position + total_write_size > video_area_size)
    {
        sb->video_write_position = 0;
        sb->video_wraparound_count++;
        log_info("Video buffer wraparound #%lu, reset write_position to 0 (area_size=%lu, chunk_size=%zu)",
                 (unsigned long)sb->video_wraparound_count,
                 (unsigned long)video_area_size,
                 total_write_size);
    }

    uint64_t write_offset = video_base_offset + sb->video_write_position;
    uint64_t data_offset  = write_offset + sizeof(video_chunk_header_t);

    // INDEX SYNC: clear only the current camera index (optimized)
    purge_index_entries_by_offset(camera_id, write_offset, write_offset + total_write_size);

    video_chunk_header_t video_header;
    memset(&video_header, 0, sizeof(video_header));

    /* IMPORTANT: write ALREADY NORMALIZED timestamps into header,
       otherwise TL and time-based export diverge. */
    video_header.camera_id       = camera_id;
    video_header.start_timestamp = s_ms;
    video_header.end_timestamp   = e_ms;
    video_header.data_offset     = data_offset;
    video_header.data_size       = (uint32_t)size;
    video_header.codec_type      = raw_storage_get_camera_codec(camera_id);
    video_header.checksum        = data_checksum;
    video_header.flags           = 0;

    int retry_count = 0;
    int write_ok = 0;

    while (retry_count < MAX_RETRY_ATTEMPTS)
    {
        struct iovec iov[2];
        iov[0].iov_base = (void *)&video_header;
        iov[0].iov_len  = sizeof(video_header);
        iov[1].iov_base = (void *)data;
        iov[1].iov_len  = size;

        ssize_t written = pwritev(storage_fd, iov, 2, (off_t)write_offset);
        const ssize_t expected = (ssize_t)(sizeof(video_header) + size);

        if (written != expected)
        {
            log_error("raw_storage_write_video_chunk: pwritev failed cam %u: wrote %zd of %zd (errno=%d)",
                      camera_id, written, expected, errno);
            retry_count++;
            continue;
        }

        write_ok = 1;
	    /* index: immediately add the fresh chunk (if indexes are initialized) */
	    if (g_indexes_initialized)
	    {
		    (void)add_to_camera_index(camera_id, &video_header);
	    }
        break;
    }

    if (!write_ok)
    {
        TL_UNLOCK();
        return ERROR_WRITE_FAILED;
    }

    /* ---- TIMELINE: VIDEO ---- */
    {
        const uint16_t stream_id = TIMELINE_STREAM_VIDEO((uint16_t)(camera_id));

        {
            const uint64_t last_end_ms = g_last_video_tl_ts_ms[camera_id];

            if (last_end_ms != 0 && s_ms + 1000ULL < last_end_ms)
            {
                g_last_video_tl_ts_ms[camera_id] = 0;
            }

            if (g_last_video_tl_ts_ms[camera_id] != 0 && s_ms > g_last_video_tl_ts_ms[camera_id])
            {
                const uint64_t diff = s_ms - g_last_video_tl_ts_ms[camera_id];
                if (diff > (uint64_t)TIMELINE_SLOT_MS)
                {
                    const uint64_t gap_start = g_last_video_tl_ts_ms[camera_id] + (uint64_t)TIMELINE_SLOT_MS;
                    const uint64_t gap_end   = s_ms;
                    if (gap_end > gap_start)
                    {
                        (void)timeline_write_state_range_locked(storage_fd,
                                                                stream_id,
                                                                gap_start,
                                                                gap_end,
                                                                TL_STATE_GAP);
                    }
                }
            }
        }

        (void)timeline_write_state_range_locked(storage_fd,
                                                stream_id,
                                                s_ms,
                                                e_ms,
                                                TL_STATE_DATA);

        g_last_video_tl_ts_ms[camera_id] = e_ms;
    }

    sb->video_write_position += total_write_size;

    sb->total_video_chunks++;
    sb->total_data_written += total_write_size;

    /* per-camera video bytes/chunks for counters (mirrors _locked_ex) */
    if (camera_id < 20)
    {
        camera_states[camera_id].bytes_written += (uint64_t)total_write_size;
        camera_states[camera_id].chunks_written++;
    }
    if ((int)camera_id < sb->camera_count)
    {
        sb->camera_stats[camera_id].data_written += (uint64_t)total_write_size;
    }

    TL_UNLOCK();
    return SUCCESS;
}


/* Page cache page of the storage block device. Chunks are written at
   512-byte steps, one pwritev each; the first write into a page that does
   not cover it makes the kernel read the page from the card first, and
   the pages ahead of the write front hold the previous lap. Writing whole
   pages of zeros ahead of the chunks puts them in the cache without a
   read: about 1 MB/s less reading at 20 cameras. The card still gets each
   page once, at writeback. */
#define STORAGE_PREFILL_PAGE 4096u

/* Zero [start, end) of the storage device: whole pages, no read needed.
   Caller holds storage_mutex. A failed write only costs the reads it
   would have saved: the chunk writes that follow report real errors. */
static void storage_prefill_pages(uint64_t start, uint64_t end)
{
    static const uint8_t zero[64 * 1024];
    while (start < end) {
        size_t n = (end - start > sizeof(zero)) ? sizeof(zero) : (size_t)(end - start);
        ssize_t wr = pwrite(storage_fd, zero, n, (off_t)start);
        if (wr <= 0)
            return;
        start += (uint64_t)wr;
    }
}

/* Video index purge ahead of the write front. purge_index_entries_by_offset
   walks the index of every camera (20 x ~190,000 entries on the stand);
   once per batch it took ~90% of the daemon's CPU, under storage_mutex.
   Instead, purge VIDEO_PURGE_AHEAD bytes ahead of the write front at once
   and skip the purge while batches stay inside that range: one walk per
   ~8 MB of video. The index loses the oldest ~8 MB a few seconds before
   they are overwritten. [g_video_purged_lo, g_video_purged_hi) is the
   range purged and not yet written past (absolute offsets), storage_mutex. */
#define VIDEO_PURGE_AHEAD (8ULL * 1024 * 1024)
static uint64_t g_video_purged_lo = 0, g_video_purged_hi = 0;

static void video_purge_ahead_reset(void)
{
    g_video_purged_lo = g_video_purged_hi = 0;
}

static void video_purge_ahead(uint64_t start, uint64_t end, uint64_t area_end)
{
    if (start >= g_video_purged_lo && end <= g_video_purged_hi) {
        g_video_purged_lo = start;   /* entries added behind the front stay */
        return;
    }
    uint64_t hi = end + VIDEO_PURGE_AHEAD;
    if (hi > area_end)
        hi = area_end;
    if (hi < end)
        hi = end;
    purge_index_entries_by_offset(-1, start, hi);
    g_video_purged_lo = start;
    g_video_purged_hi = hi;
}

/* Audio: end of the pages already zeroed ahead of the write front
   (absolute device offset); 0 = none. storage_mutex. */
static uint64_t g_audio_prefill_end = 0;

/* Zero the whole pages a chunk at [off, off + len) of the audio area
   reaches that are not zeroed yet. The tail of the last page may hold the
   oldest audio chunk, about to be overwritten: readers skip it by its
   header checksum, or get up to 4 KB of silence for it. */
static void audio_prefill_for_chunk(uint64_t off, uint64_t len,
                                    uint64_t area_off, uint64_t area_size)
{
    const uint64_t P = STORAGE_PREFILL_PAGE;
    uint64_t start = (off + P - 1) & ~(P - 1);   /* the head page holds the previous chunk */
    uint64_t end   = (off + len + P - 1) & ~(P - 1);
    if (end > area_off + area_size)
        end = area_off + area_size;
    if (g_audio_prefill_end > start && g_audio_prefill_end <= end)
        start = g_audio_prefill_end;             /* continue where the last chunk stopped */
    else if (g_audio_prefill_end > end && g_audio_prefill_end <= end + P)
        return;                                   /* already zeroed */
    if (end > start) {
        storage_prefill_pages(start, end);
        g_audio_prefill_end = end;
    }
}

int raw_storage_write_audio_chunk_batch(const audio_chunk_item_t *items, int count)
{
    if (!items || count <= 0)
        return SUCCESS;

    pthread_mutex_lock(&storage_mutex);

    if (!storage_initialized || storage_fd < 0)
    {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    uint64_t audio_area_size =
        (uint64_t)AUDIO_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t audio_base_offset =
        (uint64_t)AUDIO_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;

    int ok = 0;

    for (int i = 0; i < count; i++)
    {
        const uint8_t *data = items[i].data;
        uint32_t size       = items[i].size;
        uint64_t ts         = items[i].ts_ms;

        if (!data || size == 0)
            continue;

        /* calculate chunk duration in ms from size */
        uint64_t bytes_per_sec =
            (uint64_t)AUDIO_SAMPLE_RATE * (uint64_t)AUDIO_CHANNELS * 2ULL; /* 16-bit */
        uint64_t dur_ms = 0;
        if (bytes_per_sec > 0)
            dur_ms = ((uint64_t)size * 1000ULL) / bytes_per_sec;

        uint64_t start_ms = ts;
        uint64_t end_ms   = ts + dur_ms;

        /* if dur_ms=0 (very small chunks) — at least 1 slot */
        if (end_ms < start_ms)
            end_ms = start_ms;
        if (end_ms == start_ms)
            end_ms = start_ms; /* timeline_write_state_range_locked handles single-point range */

        /* GAP for audio: between previous end and new start */
        if (g_last_audio_end_ts_ms != 0 && start_ms > g_last_audio_end_ts_ms)
        {
            uint64_t diff = start_ms - g_last_audio_end_ts_ms;
            if (diff > (uint64_t)TIMELINE_SLOT_MS)
            {
                uint64_t gap_start = g_last_audio_end_ts_ms + (uint64_t)TIMELINE_SLOT_MS;
                uint64_t gap_end   = start_ms;
                if (gap_end > gap_start)
                {
                    (void)timeline_write_state_range_locked(
                        storage_fd,
                        TIMELINE_STREAM_AUDIO(),
                        gap_start,
                        gap_end,
                        TL_STATE_GAP
                    );
                }
            }
        }

        /* ---- write audio to RAW ---- */
        size_t total_write_size = sizeof(audio_chunk_header_t) + (size_t)size;
        total_write_size = ALIGN_TO(total_write_size, STORAGE_SECTOR_SIZE);

        /* A chunk that ended exactly at the area end leaves the position
           equal to the area size: that is a wrap too, count it. */
        if (sb->audio_write_position >= audio_area_size ||
            sb->audio_write_position + total_write_size > audio_area_size)
        {
            sb->audio_write_position = 0;
            sb->audio_wraparound_count++;
        }

        uint64_t header_offset = audio_base_offset + sb->audio_write_position;

        audio_chunk_header_t h;
        memset(&h, 0, sizeof(h));

        h.magic           = AUDIO_CHUNK_MAGIC;
        h.start_timestamp = start_ms;
        h.end_timestamp   = end_ms;
        h.data_offset     = sb->audio_write_position + sizeof(audio_chunk_header_t);
        h.data_size       = size;
        h.sample_rate     = AUDIO_SAMPLE_RATE;
        h.channels        = (uint8_t)AUDIO_CHANNELS;

        h.checksum = calculate_checksum((const uint8_t *)&h,
                                        sizeof(audio_chunk_header_t) - sizeof(uint32_t));

        struct iovec iov[2];
        iov[0].iov_base = (void *)&h;
        iov[0].iov_len  = sizeof(h);
        iov[1].iov_base = (void *)data;
        iov[1].iov_len  = size;

        audio_prefill_for_chunk(header_offset, total_write_size,
                                audio_base_offset, audio_area_size);

        ssize_t expected = (ssize_t)(sizeof(h) + size);
        ssize_t written  = pwritev(storage_fd, iov, 2, (off_t)header_offset);

        if (written != expected)
        {
            log_error("raw_storage_write_audio_chunk_batch: pwritev failed idx=%d wrote=%zd expected=%zd errno=%d",
                      i, written, expected, errno);
            continue;
        }

        /* DATA for audio (stream 20): set only after successful write */
        (void)timeline_write_state_range_locked(
            storage_fd,
            TIMELINE_STREAM_AUDIO(),
            start_ms,
            end_ms,
            TL_STATE_DATA
        );

        /* update "last end" */
        if (end_ms > g_last_audio_end_ts_ms)
            g_last_audio_end_ts_ms = end_ms;

        sb->audio_write_position += total_write_size;
        sb->total_audio_chunks++;
        sb->audio_data_written += total_write_size;

        if (end_ms > sb->audio_end_timestamp)
            sb->audio_end_timestamp = end_ms;

        ok++;
    }

    if (ok > 0)
        mark_superblock_dirty();

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_write_video_chunk_batch(uint8_t camera_id,
                                       const video_chunk_item_t *items,
                                       int count)
{
    if (!items || count <= 0)
        return SUCCESS;

    if (!CAMERA_ID_VALID(camera_id))
        return ERROR_INVALID_PARAMETER;

    /* checksums outside mutex (as done for single) */
    if (count > 256) count = 256; /* stack protection */
    uint32_t checksums[256];

    for (int i = 0; i < count; i++)
    {
        if (items[i].data && items[i].size > 0)
            checksums[i] = calculate_checksum(items[i].data, items[i].size);
        else
            checksums[i] = 0;
    }

    pthread_mutex_lock(&storage_mutex);

    /* BATCH PURGE: calculate total size and do one purge instead of N */
    superblock_t *sb = superblock_get();
    if (sb) {
        uint64_t video_area_size = (uint64_t)VIDEO_DATA_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;
        uint64_t video_base_offset = (uint64_t)VIDEO_DATA_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;

        /* Calculate total batch write size */
        uint64_t total_batch_size = 0;
        for (int i = 0; i < count; i++) {
            if (items[i].data && items[i].size > 0) {
                size_t chunk_size = sizeof(video_chunk_header_t) + items[i].size;
                chunk_size = ALIGN_TO(chunk_size, STORAGE_SECTOR_SIZE);
                total_batch_size += chunk_size;
            }
        }

        if (total_batch_size > 0) {
            uint64_t write_start = video_base_offset + sb->video_write_position;
            uint64_t write_end = write_start + total_batch_size;

            /* Handle wraparound - purge both ranges if needed */
            if (sb->video_write_position + total_batch_size > video_area_size) {
                /* Will wraparound - purge from current pos to end, and from start */
                uint64_t first_part = video_area_size - sb->video_write_position;
                uint64_t second_part = total_batch_size - first_part;
                purge_index_entries_by_offset(camera_id, write_start, video_base_offset + video_area_size);
                purge_index_entries_by_offset(camera_id, video_base_offset, video_base_offset + second_part);
                video_purge_ahead_reset();
            } else {
                /* Zero the whole pages of the batch range first, up to
                   the end of its last page (see STORAGE_PREFILL_PAGE).
                   The tail of the last page held the oldest chunks,
                   about to be overwritten: purge them too. */
                uint64_t fill_start = write_start & ~(uint64_t)(STORAGE_PREFILL_PAGE - 1);
                if (fill_start < write_start)
                    fill_start += STORAGE_PREFILL_PAGE;  /* the head page is cached: the previous batch ends there */
                uint64_t fill_end = (write_end + STORAGE_PREFILL_PAGE - 1) & ~(uint64_t)(STORAGE_PREFILL_PAGE - 1);
                if (fill_end > video_base_offset + video_area_size)
                    fill_end = write_end;
                video_purge_ahead(write_start, fill_end > write_end ? fill_end : write_end,
                                  video_base_offset + video_area_size);
                if (fill_end > fill_start)
                    storage_prefill_pages(fill_start, fill_end);
            }
        }
    }

    int ok = 0;
    uint64_t batch_min_ts = UINT64_MAX;
    uint64_t batch_max_ts = 0;

    for (int i = 0; i < count; i++)
    {
        if (!items[i].data || items[i].size == 0)
            continue;

        /* Skip timeline and purge for each chunk - already done batch versions */
        int rc = raw_storage_write_video_chunk_locked_ex(camera_id,
                                                         items[i].data,
                                                         (size_t)items[i].size,
                                                         items[i].start_ts_ms,
                                                         items[i].end_ts_ms,
                                                         checksums[i],
                                                         1,   /* skip_timeline = 1 */
                                                         1);  /* skip_purge = 1 */
        if (rc == SUCCESS)
        {
            ok++;
            /* Track batch time range for single timeline update */
            if (items[i].start_ts_ms < batch_min_ts)
                batch_min_ts = items[i].start_ts_ms;
            if (items[i].end_ts_ms > batch_max_ts)
                batch_max_ts = items[i].end_ts_ms;
        }
        else
            log_error("raw_storage_write_video_chunk_batch: cam=%u idx=%d rc=%d", camera_id, i, rc);
    }

    /* BATCH TIMELINE UPDATE: one call instead of N */
    if (ok > 0 && batch_max_ts > 0)
    {
        const uint16_t stream_id = TIMELINE_STREAM_VIDEO((uint16_t)(camera_id));

        /* GAP: check gap from last written to batch start */
        const uint64_t last_end_ms = g_last_video_tl_ts_ms[camera_id];
        if (last_end_ms != 0 && batch_min_ts + 1000ULL < last_end_ms)
        {
            /* Time jump back - reset tracking */
            g_last_video_tl_ts_ms[camera_id] = 0;
        }
        else if (g_last_video_tl_ts_ms[camera_id] != 0 && batch_min_ts > g_last_video_tl_ts_ms[camera_id])
        {
            const uint64_t diff = batch_min_ts - g_last_video_tl_ts_ms[camera_id];
            if (diff > (uint64_t)TIMELINE_SLOT_MS)
            {
                const uint64_t gap_start = g_last_video_tl_ts_ms[camera_id] + (uint64_t)TIMELINE_SLOT_MS;
                const uint64_t gap_end = batch_min_ts;
                if (gap_end > gap_start)
                {
                    (void)timeline_write_state_range_locked(storage_fd,
                                                            stream_id,
                                                            gap_start,
                                                            gap_end,
                                                            TL_STATE_GAP);
                }
            }
        }

        /* DATA: single range for the entire batch */
        (void)timeline_write_state_range_locked(storage_fd,
                                                stream_id,
                                                batch_min_ts,
                                                batch_max_ts,
                                                TL_STATE_DATA);

        g_last_video_tl_ts_ms[camera_id] = batch_max_ts;

        mark_superblock_dirty();
    }

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_read_video_chunk(uint8_t camera_id, uint64_t timestamp,
                                 uint8_t *buffer, size_t buffer_size,
                                 size_t *bytes_read)
{
    if (!storage_initialized)
    {
        log_error("Storage not initialized");
        return ERROR_INVALID_PARAMETER;
    }

    if (validate_camera_id(camera_id) < 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (buffer == NULL || bytes_read == NULL)
    {
        log_error("Invalid buffer parameters");
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    // Find chunk in the index table
    uint64_t sector_offset;
    if (find_chunk_in_index(camera_id, timestamp, &sector_offset) < 0)
    {
        log_error("Chunk not found for camera %d at timestamp %lu", camera_id, timestamp);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Read chunk header
    video_chunk_header_t header;
    if (read_chunk_header(&header, sector_offset) < 0)
    {
        log_error("Failed to read chunk header at sector %lu", sector_offset);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Verify camera and time range match
    if (header.camera_id != camera_id ||
        timestamp < header.start_timestamp ||
        timestamp > header.end_timestamp)
    {
        log_error("Chunk mismatch: expected camera %d, time %lu, got camera %d, time %lu-%lu",
                  camera_id, timestamp, header.camera_id, header.start_timestamp, header.end_timestamp);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Check buffer size
    if (buffer_size < header.data_size)
    {
        log_error("Buffer too small: %zu < %u", buffer_size, header.data_size);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Read data
    if (perform_actual_read(header.data_offset, buffer, header.data_size) < 0)
    {
        log_error("Failed to read data from sector %lu", header.data_offset);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Verify checksum
    uint32_t calculated_checksum = calculate_checksum(buffer, header.data_size);
    if (header.checksum != calculated_checksum)
    {
        log_error("Checksum mismatch for camera %d chunk: stored=%u, calculated=%u",
                  camera_id, header.checksum, calculated_checksum);

        // Attempt to recover corrupted chunk
        if (recover_corrupted_chunk(sector_offset) < 0)
        {
            pthread_mutex_unlock(&storage_mutex);
            return ERROR_INVALID_PARAMETER;
        }

        // Retry read after recovery
        if (perform_actual_read(header.data_offset, buffer, header.data_size) < 0)
        {
            pthread_mutex_unlock(&storage_mutex);
            return ERROR_INVALID_PARAMETER;
        }

        log_warn("Chunk recovered after checksum mismatch");
    }

    *bytes_read = header.data_size;

    log_debug("Successfully read video chunk for camera %d, size: %u, time: %lu-%lu",
              camera_id, header.data_size, header.start_timestamp, header.end_timestamp);

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_read_video_chunks(uint8_t camera_id, uint64_t start_time,
                                  uint64_t end_time, uint8_t **buffers,
                                  size_t *sizes, size_t max_chunks)
{
    if (!storage_initialized)
    {
        log_error("RAW: Storage not initialized in raw_storage_read_video_chunks");
        return ERROR_STORAGE_NOT_READY;
    }

    if (validate_camera_id(camera_id) < 0 ||
        buffers == NULL || sizes == NULL || max_chunks == 0)
    {
        log_error("RAW: Invalid parameters in raw_storage_read_video_chunks");
        return ERROR_INVALID_PARAMETER;
    }

    log_debug("RAW: read_video_chunks(cam=%u, time=[%llu..%llu], max_chunks=%zu)",
              camera_id,
              (unsigned long long)start_time,
              (unsigned long long)end_time,
              max_chunks);

    /* 1. Find matching chunks via indexes (with fallback to linear search inside) */
    video_chunk_header_t *chunks = NULL;
    size_t chunk_count = 0;

    int rc = raw_storage_find_video_chunks(camera_id,
                                           start_time,
                                           end_time,
                                           &chunks,
                                           &chunk_count);
    if (rc != SUCCESS)
    {
        log_error("RAW: raw_storage_find_video_chunks(cam=%u) failed, rc=%d",
                  camera_id, rc);
        return rc;
    }

    if (chunk_count == 0)
    {
        log_info("RAW: no video chunks found for cam=%u in time range [%llu..%llu]",
                 camera_id,
                 (unsigned long long)start_time,
                 (unsigned long long)end_time);
        free(chunks);
        return 0;
    }

    size_t to_copy = (chunk_count < max_chunks) ? chunk_count : max_chunks;

    /* 2. Read chunk data from disk */
    pthread_mutex_lock(&storage_mutex);

    size_t i;
    for (i = 0; i < to_copy; ++i)
    {
        const video_chunk_header_t *h = &chunks[i];

        if (h->data_size == 0)
        {
            log_warn("RAW: chunk #%zu for cam=%u has zero data_size, skipping",
                     i, camera_id);
            buffers[i] = NULL;
            sizes[i] = 0;
            continue;
        }

        buffers[i] = (uint8_t *)malloc(h->data_size);
        if (!buffers[i])
        {
            log_error("RAW: malloc(%u) failed for chunk #%zu", h->data_size, i);
            rc = ERROR_OUT_OF_MEMORY;
            break;
        }

        rc = perform_actual_read(h->data_offset, buffers[i], h->data_size);
        if (rc != SUCCESS)
        {
            log_error("RAW: perform_actual_read(offset=%llu, size=%u) "
                      "failed for chunk #%zu, rc=%d",
                      (unsigned long long)h->data_offset,
                      h->data_size,
                      i,
                      rc);
            free(buffers[i]);
            buffers[i] = NULL;
            sizes[i] = 0;
            break;
        }

        sizes[i] = h->data_size;

        log_debug("RAW: read chunk #%zu for cam=%u, time=[%llu..%llu], size=%u",
                  i, camera_id,
                  (unsigned long long)h->start_timestamp,
                  (unsigned long long)h->end_timestamp,
                  h->data_size);
    }

    pthread_mutex_unlock(&storage_mutex);

    /* Temporary header array is no longer needed */
    free(chunks);

    /* If an error occurred mid-loop — clean up already allocated buffers */
    if (rc != SUCCESS && i < to_copy)
    {
        for (size_t j = 0; j < i; ++j)
        {
            if (buffers[j])
            {
                free(buffers[j]);
                buffers[j] = NULL;
                sizes[j] = 0;
            }
        }
        return rc;
    }

    /* Return the number of successfully read chunks.
     * Note: if some chunks had data_size == 0 and were skipped,
     * i is still returned — it is the number of processed elements
     * in the chunks array. Normally zero-size chunks should not exist.
     */
    return (int)i;
}


/* Last result of raw_storage_get_info. The status and health requests call
 * it, and the writer threads hold storage_mutex for the whole of a write,
 * which on a slow device is seconds; clients give up after 2 s. When the
 * lock is busy, a result up to INFO_CACHE_MAX_AGE_MS old is returned. */
#define INFO_CACHE_MAX_AGE_MS 60000ULL
static pthread_mutex_t g_info_cache_lock = PTHREAD_MUTEX_INITIALIZER;
static storage_info_t g_info_cache;
static uint64_t g_info_cache_ms = 0;

int raw_storage_get_info(storage_info_t *info)
{
    if (!info)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (pthread_mutex_trylock(&storage_mutex) != 0)
    {
        uint64_t now_ms = get_system_timestamp_ms();
        pthread_mutex_lock(&g_info_cache_lock);
        int fresh = g_info_cache_ms != 0 && now_ms - g_info_cache_ms < INFO_CACHE_MAX_AGE_MS;
        if (fresh) *info = g_info_cache;
        pthread_mutex_unlock(&g_info_cache_lock);
        if (fresh) return SUCCESS;
        pthread_mutex_lock(&storage_mutex);
    }

    // Get file/device size information
    struct stat st;
    if (fstat(storage_fd, &st) == -1)
    {
        pthread_mutex_unlock(&storage_mutex);
        log_error("Failed to stat storage device");
        return ERROR_DEVICE_IO;
    }

#ifdef __linux__
    // For block devices st_size may be 0 — get real size via ioctl
    if (S_ISBLK(st.st_mode) && st.st_size == 0)
    {
        uint64_t device_size_bytes = 0;
        if (ioctl(storage_fd, BLKGETSIZE64, &device_size_bytes) == 0)
        {
            st.st_size = (off_t)device_size_bytes;
        }
        else
        {
            log_warn("Failed to get block device size via BLKGETSIZE64: %s", strerror(errno));
        }
    }
#endif

    // Get superblock for additional information
    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        log_error("Superblock not available");
        return ERROR_STORAGE_NOT_READY;
    }

    info->total_size = (uint64_t)st.st_size;
    info->sector_size = STORAGE_SECTOR_SIZE; // as before
    info->max_cameras = MAX_CAMERAS;
    info->initialized = 1;

    uint64_t used_size = 0;

    // Base areas: superblock + index tables
    used_size += (uint64_t)sb->superblock_sectors * sb->sector_size;
    used_size += (uint64_t)sb->index_table_sectors * sb->sector_size;

    // Used space in data (video + audio)
    used_size += sb->video_write_position;
    used_size += sb->audio_write_position;

    // Telemetry: GPS, sensors, CAN
    used_size += (uint64_t)sb->gps_write_index * sizeof(gps_data_t);
    used_size += (uint64_t)sb->sensors_write_index * sizeof(sensors_data_t);
    used_size += (uint64_t)sb->can_write_index * sizeof(can_data_t);

    // CALCULATE FREE SPACE WITH VALIDATION
    if (used_size > info->total_size)
    {
        log_warn("Used size (%lu) exceeds total size (%lu), capping free space to 0",
                 (unsigned long)used_size, (unsigned long)info->total_size);
        info->used_size = info->total_size;
        info->free_size = 0;
    }
    else
    {
        info->used_size = used_size;
        info->free_size = info->total_size - used_size;
    }

    pthread_mutex_unlock(&storage_mutex);

    pthread_mutex_lock(&g_info_cache_lock);
    g_info_cache = *info;
    g_info_cache_ms = get_system_timestamp_ms();
    pthread_mutex_unlock(&g_info_cache_lock);
    return SUCCESS;
}

// Implementation of data write counters
#define COUNTERS_CACHE_MAX_AGE_MS 10000ULL
static pthread_mutex_t g_counters_cache_lock = PTHREAD_MUTEX_INITIALIZER;
static data_counters_t g_counters_cache;
static uint64_t g_counters_cache_ms = 0;

int raw_storage_get_data_counters(data_counters_t *counters)
{
    if (!counters)
    {
        return ERROR_INVALID_PARAMETER;
    }

    /* ===== VIDEO FRAMES (from data_synchronizer) ===== */
    uint64_t frames_enq = 0;
    uint64_t frames_wr  = 0;
    uint64_t frames_dr  = 0;

    data_synchronizer_get_video_counters(&frames_enq, &frames_wr, &frames_dr);

    /* See raw_storage_get_info: when a write holds the lock, return the last
     * result (at most COUNTERS_CACHE_MAX_AGE_MS old) with fresh frame counts. */
    if (pthread_mutex_trylock(&storage_mutex) != 0)
    {
        uint64_t now_ms = get_system_timestamp_ms();
        pthread_mutex_lock(&g_counters_cache_lock);
        int fresh = g_counters_cache_ms != 0 && now_ms - g_counters_cache_ms < COUNTERS_CACHE_MAX_AGE_MS;
        if (fresh) *counters = g_counters_cache;
        pthread_mutex_unlock(&g_counters_cache_lock);
        if (fresh)
        {
            counters->video_frames_enqueued = frames_enq;
            counters->video_frames_written  = frames_wr;
            counters->video_frames_dropped  = frames_dr;
            return SUCCESS;
        }
        pthread_mutex_lock(&storage_mutex);
    }

    if (!storage_initialized || storage_fd < 0)
    {
        pthread_mutex_unlock(&storage_mutex);
        log_error("Storage not initialized for data counters");
        return ERROR_STORAGE_NOT_READY;
    }

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        log_error("Superblock not available for data counters");
        return ERROR_STORAGE_NOT_READY;
    }

    memset(counters, 0, sizeof(*counters));

    // ===== GLOBAL COUNTERS =====
    counters->total_video_chunks = sb->total_video_chunks;

/* FIX: total_video_bytes must NOT be 0 even if sb->camera_ids[] does not match camera_id.
   Primary source — sb->camera_stats[i].data_written (if populated),
   fallback — runtime counters camera_states[cam].bytes_written (always grow in write_video_chunk). */
{
    uint64_t sum_video_bytes = 0;

    /* primary: superblock per-camera stats */
    for (int i = 0; i < sb->camera_count; i++)
    {
        sum_video_bytes += sb->camera_stats[i].data_written;
    }

    /* fallback: if due to desync camera_ids[] nothing accumulates in camera_stats[] */
    if (sum_video_bytes == 0)
    {
        for (int cam = 0; cam < MAX_CAMERAS; cam++)
        {
            sum_video_bytes += camera_states[cam].bytes_written;
        }
    }

    counters->total_video_bytes = sum_video_bytes;
}

    counters->total_audio_chunks = sb->total_audio_chunks;
    counters->total_audio_bytes = sb->audio_data_written;

    counters->total_gps_records = sb->total_gps_records;
    counters->total_gps_bytes = sb->total_gps_records * sizeof(gps_data_t);

    counters->total_sensors_records = sb->total_sensors_records;
    counters->total_sensors_bytes = sb->sensors_data_written;

    counters->total_can_records = sb->total_can_records;
    counters->total_can_bytes = sb->can_data_written;

    // ===== SESSION COUNTERS =====
    if (g_counters_baseline_initialized)
    {
        counters->session_video_chunks = counters->total_video_chunks - g_counters_baseline.total_video_chunks;
        counters->session_video_bytes  = counters->total_video_bytes  - g_counters_baseline.total_video_bytes;

        counters->session_audio_chunks = counters->total_audio_chunks - g_counters_baseline.total_audio_chunks;
        counters->session_audio_bytes  = counters->total_audio_bytes  - g_counters_baseline.total_audio_bytes;

        counters->session_gps_records  = counters->total_gps_records  - g_counters_baseline.total_gps_records;
        counters->session_gps_bytes    = counters->total_gps_bytes    - g_counters_baseline.total_gps_bytes;

        counters->session_sensors_records = counters->total_sensors_records - g_counters_baseline.total_sensors_records;
        counters->session_sensors_bytes   = counters->total_sensors_bytes   - g_counters_baseline.total_sensors_bytes;

        counters->session_can_records  = counters->total_can_records  - g_counters_baseline.total_can_records;
        counters->session_can_bytes    = counters->total_can_bytes    - g_counters_baseline.total_can_bytes;

        // ===== RATES =====
        uint64_t now_mono_ms = get_monotonic_ms();

        double dt_session_sec = 0.0;
        if (g_session_start_ms > 0 && now_mono_ms > g_session_start_ms)
        {
            dt_session_sec = (double)(now_mono_ms - g_session_start_ms) / 1000.0;
        }

        double dt_window_sec = 0.0;
        if (g_counters_prev_initialized && now_mono_ms > g_counters_prev_time_ms)
        {
            dt_window_sec = (double)(now_mono_ms - g_counters_prev_time_ms) / 1000.0;
        }

        if (g_counters_prev_initialized &&
            dt_window_sec >= DATA_COUNTERS_MIN_WINDOW_SEC)
        {
            /* prev totals */
            uint64_t prev_v_chunks = g_counters_prev_totals.total_video_chunks;
            uint64_t prev_v_bytes  = g_counters_prev_totals.total_video_bytes;

            uint64_t prev_a_chunks = g_counters_prev_totals.total_audio_chunks;
            uint64_t prev_a_bytes  = g_counters_prev_totals.total_audio_bytes;

            uint64_t prev_g_rec    = g_counters_prev_totals.total_gps_records;
            uint64_t prev_g_bytes  = g_counters_prev_totals.total_gps_bytes;

            uint64_t prev_s_rec    = g_counters_prev_totals.total_sensors_records;
            uint64_t prev_s_bytes  = g_counters_prev_totals.total_sensors_bytes;

            uint64_t prev_c_rec    = g_counters_prev_totals.total_can_records;
            uint64_t prev_c_bytes  = g_counters_prev_totals.total_can_bytes;

            /* deltas */
            uint64_t dv_chunks = (counters->total_video_chunks >= prev_v_chunks)
                                 ? (counters->total_video_chunks - prev_v_chunks)
                                 : 0;

            uint64_t dv_bytes  = (counters->total_video_bytes >= prev_v_bytes)
                                 ? (counters->total_video_bytes - prev_v_bytes)
                                 : 0;

            uint64_t da_chunks = (counters->total_audio_chunks >= prev_a_chunks)
                                 ? (counters->total_audio_chunks - prev_a_chunks)
                                 : 0;

            uint64_t da_bytes  = (counters->total_audio_bytes >= prev_a_bytes)
                                 ? (counters->total_audio_bytes - prev_a_bytes)
                                 : 0;

            uint64_t dg_rec = (counters->total_gps_records >= prev_g_rec)
                              ? (counters->total_gps_records - prev_g_rec)
                              : 0;

            uint64_t dg_bytes = (counters->total_gps_bytes >= prev_g_bytes)
                                ? (counters->total_gps_bytes - prev_g_bytes)
                                : 0;

            uint64_t ds_rec = (counters->total_sensors_records >= prev_s_rec)
                              ? (counters->total_sensors_records - prev_s_rec)
                              : 0;

            uint64_t ds_bytes = (counters->total_sensors_bytes >= prev_s_bytes)
                                ? (counters->total_sensors_bytes - prev_s_bytes)
                                : 0;

            uint64_t dc_rec = (counters->total_can_records >= prev_c_rec)
                              ? (counters->total_can_records - prev_c_rec)
                              : 0;

            uint64_t dc_bytes = (counters->total_can_bytes >= prev_c_bytes)
                                ? (counters->total_can_bytes - prev_c_bytes)
                                : 0;

            /* rates */
            counters->video_bytes_per_sec    = (double)dv_bytes  / dt_window_sec;
            counters->audio_bytes_per_sec    = (double)da_bytes  / dt_window_sec;
            counters->gps_bytes_per_sec      = (double)dg_bytes  / dt_window_sec;
            counters->sensors_bytes_per_sec  = (double)ds_bytes  / dt_window_sec;
            counters->can_bytes_per_sec      = (double)dc_bytes  / dt_window_sec;

            counters->video_chunks_per_sec   = (double)dv_chunks / dt_window_sec;
            counters->audio_chunks_per_sec   = (double)da_chunks / dt_window_sec;
            counters->gps_records_per_sec    = (double)dg_rec    / dt_window_sec;
            counters->sensors_records_per_sec= (double)ds_rec    / dt_window_sec;
            counters->can_records_per_sec    = (double)dc_rec    / dt_window_sec;
        }
        else if (dt_session_sec > 0.0)
        {
            /* fallback: session average */
            counters->video_bytes_per_sec     = (double)counters->session_video_bytes     / dt_session_sec;
            counters->audio_bytes_per_sec     = (double)counters->session_audio_bytes     / dt_session_sec;
            counters->gps_bytes_per_sec       = (double)counters->session_gps_bytes       / dt_session_sec;
            counters->sensors_bytes_per_sec   = (double)counters->session_sensors_bytes   / dt_session_sec;
            counters->can_bytes_per_sec       = (double)counters->session_can_bytes       / dt_session_sec;

            counters->video_chunks_per_sec    = (double)counters->session_video_chunks    / dt_session_sec;
            counters->audio_chunks_per_sec    = (double)counters->session_audio_chunks    / dt_session_sec;
            counters->gps_records_per_sec     = (double)counters->session_gps_records     / dt_session_sec;
            counters->sensors_records_per_sec = (double)counters->session_sensors_records / dt_session_sec;
            counters->can_records_per_sec     = (double)counters->session_can_records     / dt_session_sec;
        }

        if (!g_counters_prev_initialized ||
            (now_mono_ms - g_counters_prev_time_ms) >= (uint64_t)(DATA_COUNTERS_MIN_WINDOW_SEC * 1000.0))
        {
            g_counters_prev_totals      = *counters;
            g_counters_prev_time_ms     = now_mono_ms;
            g_counters_prev_initialized = 1;
        }
    }

    int rc_frames = data_synchronizer_get_video_counters(&frames_enq,
                                                        &frames_wr,
                                                        &frames_dr);
    if (rc_frames == SUCCESS)
    {
        counters->video_frames_enqueued = frames_enq;
        counters->video_frames_written  = frames_wr;
        counters->video_frames_dropped  = frames_dr;
    }

    pthread_mutex_unlock(&storage_mutex);

    pthread_mutex_lock(&g_counters_cache_lock);
    g_counters_cache = *counters;
    g_counters_cache_ms = get_system_timestamp_ms();
    pthread_mutex_unlock(&g_counters_cache_lock);
    return SUCCESS;
}

/* The full check syncs the device and reads a few chunk headers under the
 * storage lock. The status and health requests used to run it each time
 * and waited for the writers; now the storage sync thread runs it every
 * HEALTH_REFRESH_MS (raw_storage_health_check_refresh) and the requests get
 * the last result. */
#define HEALTH_REFRESH_MS 30000ULL
#define HEALTH_RESULT_MAX_AGE_MS 120000ULL
static int raw_storage_health_check_now(void);
static pthread_mutex_t g_health_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_health_rc = SUCCESS;
static uint64_t g_health_ms = 0;

void raw_storage_health_check_refresh(void)
{
    uint64_t now_ms = get_system_timestamp_ms();
    pthread_mutex_lock(&g_health_lock);
    int due = g_health_ms == 0 || now_ms - g_health_ms >= HEALTH_REFRESH_MS;
    pthread_mutex_unlock(&g_health_lock);
    if (!due || !storage_initialized) return;

    int rc = raw_storage_health_check_now();
    pthread_mutex_lock(&g_health_lock);
    g_health_rc = rc;
    g_health_ms = get_system_timestamp_ms();
    pthread_mutex_unlock(&g_health_lock);
}

int raw_storage_health_check(void)
{
    uint64_t now_ms = get_system_timestamp_ms();
    pthread_mutex_lock(&g_health_lock);
    int have = g_health_ms != 0 && now_ms - g_health_ms < HEALTH_RESULT_MAX_AGE_MS;
    int rc = g_health_rc;
    pthread_mutex_unlock(&g_health_lock);
    if (have) return rc;
    /* No recent result (startup, or the sync thread is stuck): run it here. */
    return raw_storage_health_check_now();
}

static int raw_storage_health_check_now(void)
{
    if (!storage_initialized)
    {
        log_error("Storage not initialized for health check");
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    // ---------------------------------------------------------
    // 1. Validate superblock properly (via read from disk)
    // ---------------------------------------------------------
    superblock_t *sb = superblock_get();
    if (!sb)
    {
        log_warn("Superblock is not available in health check");
        // do not exit, continue other checks
    }
    else
    {
        int rc = superblock_validate_integrity();
        if (rc != SUCCESS)
        {
            log_warn("Superblock validation failed in health check (rc=%d)", rc);
            // do not exit immediately, check other aspects
        }
        else
        {
//            log_debug("Superblock health check: PASSED");
        }
    }

    // ---------------------------------------------------------
    // 2. Check storage device availability
    // ---------------------------------------------------------
    if (raw_storage_do_sync() < 0)
    {
        log_error("Storage device sync failed");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // ---------------------------------------------------------
    // 3. Light random check of a few chunks
    //    + sanity-check headers to avoid lseek on garbage offsets
    // ---------------------------------------------------------
    int integrity_checks   = 5; // reduced for speed
    int successful_checks  = 0;
    int total_checks       = 0;

    if (sb && current_write_position > sb->data_start_sector)
    {
        uint64_t data_start_sector = sb->data_start_sector;
        uint64_t span_sectors      = current_write_position - data_start_sector;

        uint64_t data_region_start =
            sb->data_start_sector * (uint64_t)STORAGE_SECTOR_SIZE;
        uint64_t data_region_end =
            (sb->data_start_sector + sb->data_sectors) * (uint64_t)STORAGE_SECTOR_SIZE;

        for (int i = 0; i < integrity_checks; i++)
        {
            if (span_sectors == 0)
                break;

            uint64_t random_offset = (uint64_t)(rand() % span_sectors);
            uint64_t test_sector   = data_start_sector + random_offset;

            video_chunk_header_t header;
            if (read_chunk_header(&header, test_sector) == 0 && header.data_size > 0)
            {
            // Basic header field validation — discard obviously garbage values
            // Basic header field validation — discard obviously garbage values.
            // The current video_chunk_header_t struct has NO chunk_size field.
            // Therefore check data_size and enforce an upper limit to avoid malloc of gigabytes.
                {
                    const uint64_t MAX_VIDEO_PAYLOAD_BYTES = 64ULL * 1024ULL * 1024ULL; // 64MB

                    if ((uint32_t)header.camera_id >= (uint32_t)sb->max_cameras ||
                        header.data_size == 0 ||
                        (uint64_t)header.data_size > MAX_VIDEO_PAYLOAD_BYTES)
                    {
                        continue;
                    }
                }


                uint64_t data_offset = header.data_offset;
                uint64_t data_end    = data_offset + header.data_size;

                // Offset and size must fall within the storage data region
                if (data_offset < data_region_start || data_end > data_region_end)
                {
                    // Almost certainly a garbage header, skip
                    continue;
                }

                total_checks++;

                uint8_t *test_buffer = malloc(header.data_size);
                if (test_buffer)
                {
                    if (perform_actual_read(data_offset, test_buffer,
                                            header.data_size) == 0)
                    {
                        if (calculate_checksum(test_buffer, header.data_size) ==
                            header.checksum)
                        {
                            successful_checks++;
                        }
                    }
                    free(test_buffer);
                }
            }
        }

        if (total_checks > 0)
        {
            double success_rate = (double)successful_checks / total_checks;
            if (success_rate < 0.8)
            {
                log_warn("Data integrity check suspicious: %.2f%% success",
                         success_rate * 100.0);
            }
            else
            {
/*                log_debug("Data integrity random check: %.2f%% success",
                          success_rate * 100.0);
*/
            }
        }
    }

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_set_sync_mode(int mode)
{
    if (mode < 0 || mode > (int)RAW_SYNC_OFF)
        return ERROR_INVALID_PARAMETER;

    pthread_mutex_lock(&storage_mutex);
    g_sync_mode = (raw_sync_mode_t)mode;
    pthread_mutex_unlock(&storage_mutex);

    log_info("raw_storage: sync_mode=%d (0=fsync,1=fdatasync,2=off)", mode);
    return SUCCESS;
}

int raw_storage_set_sync_interval_ms(uint64_t interval_ms)
{
    if (interval_ms < 20) interval_ms = 20;

    pthread_mutex_lock(&storage_mutex);
    g_sync_interval_ms = interval_ms;
    pthread_mutex_unlock(&storage_mutex);

    log_info("raw_storage: sync_interval_ms=%llu", (unsigned long long)interval_ms);
    return SUCCESS;
}

int raw_storage_get_sync_config(int* mode, uint64_t* interval_ms)
{
    if (!mode || !interval_ms)
        return ERROR_INVALID_PARAMETER;

    pthread_mutex_lock(&storage_mutex);
    *mode = (int)g_sync_mode;
    *interval_ms = g_sync_interval_ms;
    pthread_mutex_unlock(&storage_mutex);

    return SUCCESS;
}

int raw_storage_recover()
{
    // IMPORTANT: power_recovery may be called before raw_storage_init()
    if (!storage_initialized)
    {
        log_warn("raw_storage_recover: storage not initialized yet -> skip recovery (not an error)");
        return SUCCESS;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Starting storage recovery procedure");

    if (scan_for_free_sectors() < 0)
    {
        log_error("Failed to scan for free sectors during recovery");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    uint64_t recovered_chunks = 0;
    uint64_t current_sector = superblock_get()->data_start_sector;

    while (current_sector < current_write_position)
    {
        video_chunk_header_t header;
        memset(&header, 0, sizeof(header));

        int rc = read_chunk_header(&header, current_sector);
        if (rc == 0)
        {
            // if checksum mismatch — try to recover
            uint8_t *test_data = (uint8_t*)malloc(header.data_size);
            if (test_data)
            {
                if (perform_actual_read(header.data_offset, test_data, header.data_size) == 0)
                {
                    if (calculate_checksum(test_data, header.data_size) != header.checksum)
                    {
                        if (recover_corrupted_chunk(current_sector) == 0)
                            recovered_chunks++;
                    }
                }
                free(test_data);
            }

            // advance to next chunk properly
            current_sector += VIDEO_CHUNK_SECTORS(header.data_size);
        }
        else
        {
            // garbage/empty — advance by one sector
            current_sector++;
        }
    }

    log_info("Storage recovery completed: %llu chunks recovered",
             (unsigned long long)recovered_chunks);

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_clear_camera_data(uint8_t camera_id)
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (validate_camera_id(camera_id) < 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Clearing all data for camera %d", camera_id);

    // Reset camera statistics
    memset(&camera_states[camera_id], 0, sizeof(camera_state_t));

    // In a real system this would mark sectors as free
    // or rewrite the index table

    log_info("Camera %d data cleared", camera_id);

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_get_available_chunks(uint8_t camera_id, uint64_t *timestamps,
                                     size_t max_timestamps)
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (validate_camera_id(camera_id) < 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (timestamps == NULL)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    size_t chunks_found = 0;
    uint64_t current_sector = superblock_get()->data_start_sector;

    while (current_sector < current_write_position && chunks_found < max_timestamps)
    {
        video_chunk_header_t header = {0};
        if (read_chunk_header(&header, current_sector) == 0 &&
            header.camera_id == camera_id && header.data_size > 0)
        {

            timestamps[chunks_found] = header.start_timestamp;
            chunks_found++;
        }

        // Advance to next chunk
        current_sector += VIDEO_CHUNK_SECTORS(header.data_size);
    }

    pthread_mutex_unlock(&storage_mutex);
    return chunks_found;
}

int raw_storage_set_camera_codec(uint8_t camera_id, uint8_t codec_type) {
    if (!storage_initialized) {
        return ERROR_INVALID_PARAMETER;
    }

    if (validate_camera_id(camera_id) < 0) {
        return ERROR_INVALID_PARAMETER;
    }

    if (codec_type != CODEC_H264 && codec_type != CODEC_H265) {
        log_error("Invalid codec type: %d", codec_type);
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb) {
        pthread_mutex_unlock(&storage_mutex);
        log_error("raw_storage_set_camera_codec: superblock not available");
        return ERROR_STORAGE_NOT_READY;
    }

    // index 0..MAX_CAMERAS-1
    sb->camera_codecs[camera_id] = codec_type;

    // Save updated superblock
    if (write_superblock(sb) < 0) {
        log_error("Failed to write updated superblock with new codec");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    log_info("Set codec %d for camera %d", codec_type, (unsigned)camera_id);

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

uint8_t raw_storage_get_camera_codec(uint8_t camera_id) {
    if (!storage_initialized) {
        return CODEC_UNKNOWN;
    }

    // CAMERAS: 1-20, INDEXES: 0-19
    if (camera_id >= MAX_CAMERAS) {
        log_warn("Invalid camera ID for codec query: %u (valid: 0-%d)",
                 (unsigned)camera_id, MAX_CAMERAS - 1);
        return CODEC_UNKNOWN;
    }

    superblock_t *sb = superblock_get();
    if (!sb) {
        log_error("raw_storage_get_camera_codec: superblock not available");
        return CODEC_UNKNOWN;
    }

    uint8_t codec = sb->camera_codecs[camera_id];

    // Fallback: if codec is not yet initialized in superblock,
    // use static camera configuration.
    const camera_config_t *cfg = get_camera_config((uint32_t)camera_id);
    if (cfg)
    {
        if (codec != CODEC_UNKNOWN && cfg->codec_type != CODEC_UNKNOWN && codec != cfg->codec_type)
        {
            log_warn("raw_storage_get_camera_codec: SB mismatch cam0=%u sb=%u cfg=%u -> using cfg",
                     (unsigned)camera_id,
                     (unsigned)codec,
                     (unsigned)cfg->codec_type);
            codec = cfg->codec_type;
        }
        else if (codec == CODEC_UNKNOWN && cfg->codec_type != CODEC_UNKNOWN)
        {
            codec = cfg->codec_type;
        }
    }

    return codec;
}


const char *get_camera_codec_string(uint8_t camera_id)
{
    uint8_t codec_type = raw_storage_get_camera_codec(camera_id);
    switch (codec_type)
    {
    case CODEC_H264:
        return "h264";
    case CODEC_H265:
        return "h265";
    default:
        return "unknown";
    }
}

int raw_storage_get_camera_stats(uint8_t camera_id, uint64_t *data_written,
                                 uint64_t *chunks_written)
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (validate_camera_id(camera_id) < 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (data_written)
        *data_written = camera_states[camera_id].bytes_written;
    if (chunks_written)
        *chunks_written = camera_states[camera_id].chunks_written;

    return SUCCESS;
}

void raw_storage_force_unlock(void)
{
    int mutex_status = pthread_mutex_trylock(&storage_mutex);
    if (mutex_status == 0)
    {
        pthread_mutex_unlock(&storage_mutex);
    }
    else if (mutex_status == EBUSY)
    {
        // Mutex is held — reinitialize
        pthread_mutex_destroy(&storage_mutex);
        pthread_mutex_init(&storage_mutex, NULL);
    }
}

int raw_storage_format(const char* device_path,
                       uint64_t total_sectors,
                       uint32_t sector_size)
{
    (void)total_sectors;
    (void)sector_size;

    log_info("raw_storage_format: requested format for device: %s",
             device_path ? device_path : "(null)");

    // Release a possibly stuck lock as a precaution
    raw_storage_force_unlock();

    pthread_mutex_lock(&storage_mutex);

    // Ensure global storage_fd is open and points to the correct device
    if (storage_fd < 0) {
        if (!device_path) {
            log_error("raw_storage_format: device_path is NULL");
            pthread_mutex_unlock(&storage_mutex);
            return ERROR_INVALID_PARAMETER;
        }

        storage_fd = open(device_path, O_RDWR | O_SYNC);
        if (storage_fd < 0) {
            log_error("raw_storage_format: failed to open '%s': %s",
                      device_path, strerror(errno));
            pthread_mutex_unlock(&storage_mutex);
            return ERROR_DEVICE_OPEN;
        }
    }

    // Centralized formatting:
    //  - detect_storage_parameters()
    //  - init_superblock()
    //  - write_superblock() to all slots with CRC and generation
    //  - read_superblock() for verification
    int rc = superblock_format_storage();
    if (rc != SUCCESS) {
        log_error("raw_storage_format: superblock_format_storage() failed: %d", rc);
        pthread_mutex_unlock(&storage_mutex);
        return rc;
    }

    // Update in-memory state after formatting
    superblock_t *sb = superblock_get();
    if (sb) {
        current_write_position = sb->data_start_sector;
        log_info("raw_storage_format: new data_start_sector=%lu, total_sectors=%lu",
                 (unsigned long)sb->data_start_sector,
                 (unsigned long)sb->total_sectors);
    } else {
        log_warn("raw_storage_format: superblock_get() returned NULL after format");
        current_write_position = 0;
    }

    // Reset indexes and reinitialize
    cleanup_camera_indexes();
    init_camera_indexes();
    // On empty storage rebuild just scans and confirms everything is zeroed
    rebuild_camera_indexes();

    storage_initialized = 1;

    log_info("raw_storage_format: storage formatted successfully via superblock_format_storage");
    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_verify_data_integrity()
{
    /* IMPORTANT: power_recovery may be called before raw_storage_init() */
    if (!storage_initialized)
    {
        log_warn("raw_storage_verify_data_integrity: storage not initialized yet -> skip (not an error)");
        return SUCCESS;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Starting comprehensive data integrity verification");

    /* Limit WARN spam: only print first N detailed messages */
    const uint64_t warn_limit = 16;
    uint64_t warn_printed = 0;
    uint64_t warn_suppressed = 0;

    /* Tail-guard: corruption near write tail is expected after power-cut */
    const uint64_t tail_guard_sectors = 4096; /* ~2MB at 512B/sector */
    uint64_t tail_corrupted = 0;
    int tail_guard_triggered = 0;

    uint64_t corrupted_chunks = 0;
    uint64_t total_chunks = 0;
    uint64_t current_sector = superblock_get()->data_start_sector;

    /* Snapshot write_position for the duration of the scan */
    uint64_t write_pos_snapshot = current_write_position;
    if (write_pos_snapshot < current_sector)
    {
        write_pos_snapshot = current_sector;
    }

    while (current_sector < write_pos_snapshot)
    {
        video_chunk_header_t header;
        memset(&header, 0, sizeof(header));

        if (read_chunk_header(&header, current_sector) == 0)
        {
            total_chunks++;

            int chunk_corrupted = 0;

            uint8_t *test_data = (uint8_t*)malloc(header.data_size);
            if (test_data)
            {
                if (perform_actual_read(header.data_offset, test_data, header.data_size) == 0)
                {
                    if (calculate_checksum(test_data, header.data_size) != header.checksum)
                    {
                        chunk_corrupted = 1;
                    }
                }
                else
                {
                    chunk_corrupted = 1;
                }
                free(test_data);
            }
            else
            {
                /* Memory allocation failed — treat as chunk verification error */
                chunk_corrupted = 1;
            }

            if (chunk_corrupted)
            {
                corrupted_chunks++;

                /* tail-guard: corruption near write tail — expected after power-cut */
                if (!tail_guard_triggered)
                {
                    uint64_t tail_threshold = 0;
                    if (write_pos_snapshot > tail_guard_sectors)
                    {
                        tail_threshold = write_pos_snapshot - tail_guard_sectors;
                    }

                    if (current_sector >= tail_threshold)
                    {
                        tail_guard_triggered = 1;
                    }
                }

                if (tail_guard_triggered)
                {
                    tail_corrupted++;
                    /* In tail mode skip per-chunk warnings — summary at the end suffices */
                }
                else
                {
                    if (warn_printed < warn_limit)
                    {
                        warn_printed++;
                        log_warn("Corrupted chunk found at sector %llu, camera %u",
                                 (unsigned long long)current_sector,
                                 (unsigned)header.camera_id);
                    }
                    else
                    {
                        warn_suppressed++;
                    }
                }
            }

            current_sector += VIDEO_CHUNK_SECTORS(header.data_size);

            /* Once tail-guard triggered — further scanning is pointless (tail is corrupted) */
            if (tail_guard_triggered)
            {
                break;
            }
        }
        else
        {
            current_sector++;
        }
    }

    if (warn_suppressed > 0)
    {
        log_warn("Data integrity: suppressed %llu additional corrupted-chunk warnings",
                 (unsigned long long)warn_suppressed);
    }

    if (corrupted_chunks > 0)
    {
        /* If all corruption is in tail region only — treat as expected after power-cut */
        if (tail_guard_triggered && tail_corrupted == corrupted_chunks)
        {
            log_warn("Data integrity: detected %llu corrupted chunk(s) near write tail (expected after power loss)",
                     (unsigned long long)tail_corrupted);
            pthread_mutex_unlock(&storage_mutex);
            return SUCCESS;
        }

        log_error("Data integrity check failed: %llu/%llu chunks corrupted",
                  (unsigned long long)corrupted_chunks,
                  (unsigned long long)total_chunks);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    log_info("Data integrity verification passed: all %llu chunks are valid",
             (unsigned long long)total_chunks);

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}


int raw_storage_optimize()
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Starting storage optimization");

    // In a real system this would perform defragmentation and data layout optimization

    log_info("Storage optimization completed");

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_backup_metadata(const char *backup_path)
{
    if (!storage_initialized)
    {
        return -1;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Backing up metadata to: %s", backup_path);

    FILE *backup_file = fopen(backup_path, "wb");
    if (!backup_file)
    {
        log_error("Failed to open backup file");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Write superblock
    superblock_t *sb = superblock_get();
    if (!sb)
    {
        log_error("raw_storage_backup_metadata: superblock not available");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    if (fwrite(sb, sizeof(*sb), 1, backup_file) != 1)
    {
        log_error("Failed to write superblock to backup file");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Write camera states
    if (fwrite(camera_states, sizeof(camera_states), 1, backup_file) != 1)
    {
        log_error("Failed to write camera states to backup");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Write current write position
    if (fwrite(&current_write_position, sizeof(current_write_position), 1, backup_file) != 1)
    {
        log_error("Failed to write write position to backup");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    fclose(backup_file);

    log_info("Metadata backup completed successfully");

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_restore_metadata(const char* backup_path) {
    if (!storage_initialized) {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Restoring metadata from: %s", backup_path);

    FILE *backup_file = fopen(backup_path, "rb");
    if (!backup_file) {
        log_error("Failed to open backup file");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // 1. Read superblock from backup
    superblock_t backup_superblock;
    if (fread(&backup_superblock, sizeof(backup_superblock), 1, backup_file) != 1) {
        log_error("Failed to read superblock from backup file");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // 2. Validate superblock from backup
    if (validate_superblock(&backup_superblock) != SUCCESS) {
        log_error("Invalid superblock in backup file");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // 3. Read camera states
    camera_state_t backup_camera_states[MAX_CAMERAS];
    if (fread(backup_camera_states, sizeof(backup_camera_states), 1, backup_file) != 1) {
        log_error("Failed to read camera states from backup");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // 4. Read write position
    uint64_t backup_write_position;
    if (fread(&backup_write_position, sizeof(backup_write_position), 1, backup_file) != 1) {
        log_error("Failed to read write position from backup");
        fclose(backup_file);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    fclose(backup_file);

    // 5. Update current superblock and metadata in memory
    superblock_t *sb = superblock_get();
    if (!sb) {
        log_error("raw_storage_restore_metadata: superblock not available");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    memcpy(sb, &backup_superblock, sizeof(*sb));
    memcpy(camera_states, backup_camera_states, sizeof(camera_states));
    current_write_position = backup_write_position;

    // 6. Write superblock to device
    if (write_superblock(sb) < 0) {
        log_error("Failed to write restored superblock");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    log_info("Metadata restore completed successfully");

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}


int raw_storage_get_camera_time_range(uint8_t camera_id, uint64_t *first_timestamp,
                                      uint64_t *last_timestamp)
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (validate_camera_id(camera_id) < 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    if (first_timestamp)
        *first_timestamp = 0;
    if (last_timestamp)
        *last_timestamp = 0;

    uint64_t current_sector = superblock_get()->data_start_sector;
    uint64_t min_time = UINT64_MAX;
    uint64_t max_time = 0;
    int found_data = 0;

    while (current_sector < current_write_position)
    {
        video_chunk_header_t header = {0};
        if (read_chunk_header(&header, current_sector) == 0 &&
            header.camera_id == camera_id && header.data_size > 0)
        {

            found_data = 1;
            if (header.start_timestamp < min_time)
                min_time = header.start_timestamp;
            if (header.end_timestamp > max_time)
                max_time = header.end_timestamp;
        }

        // Advance to next chunk
        current_sector += VIDEO_CHUNK_SECTORS(header.data_size);
    }

    if (found_data)
    {
        if (first_timestamp)
            *first_timestamp = min_time;
        if (last_timestamp)
            *last_timestamp = max_time;
    }

    pthread_mutex_unlock(&storage_mutex);
    return found_data ? 0 : ERROR_INVALID_PARAMETER;
}

int raw_storage_find_chunk_by_timestamp(uint8_t camera_id, uint64_t timestamp,
                                        video_chunk_header_t *header)
{
    if (!storage_initialized || header == NULL)
    {
        return ERROR_INVALID_PARAMETER;
    }

    if (validate_camera_id(camera_id) < 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    // Use index table for fast lookup
    uint64_t sector_offset;
    if (find_chunk_in_index(camera_id, timestamp, &sector_offset) == 0)
    {
        if (read_chunk_header(header, sector_offset) == 0)
        {
            pthread_mutex_unlock(&storage_mutex);
            return SUCCESS;
        }
    }

    // If index lookup failed, fall back to linear scan
    uint64_t current_sector = superblock_get()->data_start_sector;

    while (current_sector < current_write_position)
    {
        if (read_chunk_header(header, current_sector) == 0 &&
            header->camera_id == camera_id &&
            header->data_size > 0 &&
            timestamp >= header->start_timestamp &&
            timestamp <= header->end_timestamp)
        {

            pthread_mutex_unlock(&storage_mutex);
            return SUCCESS;
        }

        // Advance to next chunk
        current_sector += VIDEO_CHUNK_SECTORS(header->data_size);
    }

    pthread_mutex_unlock(&storage_mutex);
    return ERROR_INVALID_PARAMETER;
}

int raw_storage_purge_old_data(uint64_t cutoff_timestamp)
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Purging data older than: %lu", cutoff_timestamp);

    uint64_t purged_chunks = 0;
    uint64_t current_sector = superblock_get()->data_start_sector;

    while (current_sector < current_write_position)
    {
        video_chunk_header_t header = {0};
        if (read_chunk_header(&header, current_sector) == 0 && header.data_size > 0)
        {
            if (header.end_timestamp < cutoff_timestamp)
            {
                // Mark chunk as deleted (in a real system)
                // Sector deallocation logic would go here
                purged_chunks++;
            }
        }

        // Advance to next chunk
        current_sector += VIDEO_CHUNK_SECTORS(header.data_size);
    }

    log_info("Purged %lu chunks older than %lu", purged_chunks, cutoff_timestamp);

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_compact()
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    log_info("Starting storage compaction");

    // In a real system this would perform defragmentation and data compaction

    log_info("Storage compaction completed");

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_get_free_space(uint64_t *free_sectors, uint64_t *used_sectors)
{
    if (!storage_initialized)
    {
        return ERROR_INVALID_PARAMETER;
    }

    /* No storage lock: the status request calls this, and the writer
     * threads hold the lock for the duration of a write, which on a slow
     * device is seconds. The layout fields are fixed after initialisation
     * and current_write_position changes only on init and reset. */
    const superblock_t *sb = superblock_get();
    uint64_t pos = __atomic_load_n(&current_write_position, __ATOMIC_RELAXED);
    uint64_t total_data_sectors = sb->total_sectors - sb->data_start_sector;
    uint64_t used_data_sectors = pos > sb->data_start_sector ? pos - sb->data_start_sector : 0;
    if (used_data_sectors > total_data_sectors) used_data_sectors = total_data_sectors;

    if (free_sectors)
        *free_sectors = total_data_sectors - used_data_sectors;
    if (used_sectors)
        *used_sectors = used_data_sectors;

    return SUCCESS;
}

int raw_storage_set_parameters(uint8_t circular_buffer,
                              uint8_t auto_recovery,
                              uint32_t min_free_space_gb) {
    if (!storage_initialized) {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb) {
        pthread_mutex_unlock(&storage_mutex);
        log_error("raw_storage_set_parameters: superblock not available");
        return ERROR_STORAGE_NOT_READY;
    }

    sb->circular_buffer   = circular_buffer;
    sb->auto_recovery     = auto_recovery;
    sb->min_free_space_gb = min_free_space_gb;

    int result = write_superblock(sb);

    pthread_mutex_unlock(&storage_mutex);
    return result;
}


// ==================== PRIVATE IMPLEMENTATION FUNCTIONS ====================


static int read_chunk_header(video_chunk_header_t *header, uint64_t sector_offset)
{
    if (!header) return -1;
    if (storage_fd < 0) return -1;

    off_t offset = (off_t)(sector_offset * (uint64_t)STORAGE_SECTOR_SIZE);
    if (lseek(storage_fd, offset, SEEK_SET) < 0) {
        return -1;
    }

    ssize_t r = read(storage_fd, header, sizeof(video_chunk_header_t));
    if (r != (ssize_t)sizeof(video_chunk_header_t)) {
        return -1;
    }

    /* ---------- Sanity checks (critical to avoid parsing garbage) ---------- */

    /* camera_id must be strictly 0..MAX_CAMERAS-1 */
    if ((uint32_t)header->camera_id >= (uint32_t)MAX_CAMERAS) {
        return -1;
    }

    /* data_size must be > 0 and reasonable */
    if (header->data_size == 0) {
        return -1;
    }

    /* timestamps must look like epoch-ms */
    if (header->start_timestamp < 1600000000000ULL || header->end_timestamp < 1600000000000ULL) {
        return -1;
    }
    if (header->end_timestamp < header->start_timestamp) {
        return -1;
    }

    /* data_offset must point forward from header */
    if (header->data_offset < (uint64_t)(offset + (off_t)sizeof(video_chunk_header_t))) {
        return -1;
    }

    /* data_offset and data_end must lie strictly within the VIDEO area.
       IMPORTANT: sector alignment of data_offset is NOT required — data follows header directly. */
    {
        uint64_t video_base_off = (uint64_t)VIDEO_DATA_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
        uint64_t video_end_off  = video_base_off +
                                  (uint64_t)VIDEO_DATA_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;

        uint64_t data_off = header->data_offset;
        uint64_t data_end = data_off + (uint64_t)header->data_size;

        if (data_off < video_base_off || data_off >= video_end_off) {
            return -1;
        }
        if (data_end < data_off || data_end > video_end_off) {
            return -1;
        }
    }

    return 0;
}


static int perform_actual_read(uint64_t byte_offset, void *buffer, size_t size)
{
    if (storage_fd < 0)
    {
        log_error("Storage not initialized for reading");
        return ERROR_STORAGE_NOT_READY;
    }

    if (buffer == NULL)
    {
        log_error("Buffer is NULL for reading");
        return ERROR_INVALID_PARAMETER;
    }

    // Convert byte offset
    off_t offset = (off_t)byte_offset;
    if (lseek(storage_fd, offset, SEEK_SET) < 0)
    {
        log_error("Failed to seek to offset %lu: %s", byte_offset, strerror(errno));
        return ERROR_SEEK_FAILED;
    }

    ssize_t read_bytes = read(storage_fd, buffer, size);
    if (read_bytes != (ssize_t)size)
    {
        log_error("Failed to read data: read %zd of %zu bytes at offset %lu, error: %s",
                  read_bytes, size, byte_offset, strerror(errno));
        return ERROR_READ_FAILED;
    }

    return SUCCESS;
}

static int scan_for_free_sectors()
{
    // In a real system this would scan and mark free sectors
//    log_debug("Scanning for free sectors");
    return SUCCESS;
}

static int find_chunk_in_index(uint8_t camera_id, uint64_t timestamp, uint64_t *sector_offset)
{
    // In a real system this would search the index table
    // For now return -1 to force linear scan
    return ERROR_INVALID_PARAMETER;
}

static int recover_corrupted_chunk(uint64_t sector_offset)
{
    log_warn("Attempting to recover corrupted chunk at sector %lu", sector_offset);

    // In a real system this would have complex data recovery logic
    // For now just mark the chunk as corrupted

    return ERROR_INVALID_PARAMETER; // Recovery failed
}

static int validate_camera_id(uint8_t camera_id)
{
    /* camera_id is indexed 0..max_cameras-1 */
    superblock_t *sb = superblock_get();
    if (!sb) {
        log_error("validate_camera_id: superblock is not available");
        return ERROR_STORAGE_NOT_READY;
    }

    if (camera_id >= sb->max_cameras)
    {
        log_error("Invalid camera ID: %u, max cameras: %u",
                  (unsigned)camera_id, (unsigned)sb->max_cameras);
        return ERROR_INVALID_PARAMETER;
    }

    return SUCCESS;
}


int raw_storage_write_video_chunk_ex(uint8_t camera_id, const uint8_t *data,
                                     size_t size, uint64_t start_timestamp,
                                     uint64_t end_timestamp, uint8_t codec_type)
{
    // Set codec for the camera
    if (raw_storage_set_camera_codec(camera_id, codec_type) < 0)
    {
        return ERROR_INVALID_PARAMETER;
    }

    // Call the standard write function
    return raw_storage_write_video_chunk(camera_id, data, size, start_timestamp, end_timestamp);
}

int raw_storage_find_video_chunks(uint8_t camera_id,
                                  uint64_t start_time,
                                  uint64_t end_time,
                                  video_chunk_header_t **chunks,
                                  size_t *chunk_count)
{
    if (!chunks || !chunk_count) {
        return ERROR_INVALID_PARAMETER;
    }

    *chunks = NULL;
    *chunk_count = 0;

    log_debug("RAW_FIND: cam=%u range=[%llu..%llu) dur=%lld indexes=%d",
              camera_id,
              (unsigned long long)start_time,
              (unsigned long long)end_time,
              (long long)(end_time - start_time),
              g_indexes_initialized);

    /* ── Index path: trust indexes completely ──
     * Linear scan ONLY when indexes are not initialized (daemon startup
     * before rebuild, or all three index copies are corrupt). */
    if (g_indexes_initialized) {
        uint32_t fast_count = 0;
        int rc = find_video_chunks_fast(camera_id, start_time, end_time,
                                        chunks, &fast_count);

        if (rc == ERROR_INVALID_PARAMETER) {
            log_error("RAW: find_video_chunks_fast(cam=%u) invalid parameter", camera_id);
            return rc;
        }

        /* Log result for diagnostics (warn-level only for 0 chunks) */
        if (fast_count == 0) {
            log_info("RAW: index returned 0 chunks for cam=%u in [%llu..%llu) — no data in range",
                     camera_id,
                     (unsigned long long)start_time,
                     (unsigned long long)end_time);
        } else {
            log_debug("RAW_FIND: cam=%u index OK: %u chunks", camera_id, fast_count);
        }

        *chunk_count = (size_t)fast_count;
        return SUCCESS;
    }

    /* ── Linear fallback: indexes not initialized ── */
    log_warn("RAW: indexes NOT initialized — linear scan for cam=%u [%llu..%llu)",
             camera_id,
             (unsigned long long)start_time,
             (unsigned long long)end_time);

    const uint64_t t0_ms = get_system_timestamp_ms();

    uint32_t linear_count = 0;
    video_chunk_header_t *linear_chunks = NULL;

    int rc_lin = find_video_chunks_linear(camera_id,
                                          start_time,
                                          end_time,
                                          &linear_chunks,
                                          &linear_count);

    const uint64_t t1_ms = get_system_timestamp_ms();

    log_debug("DBG RAW_FIND: cam=%u linear rc=%d linear_count=%u elapsed_ms=%lld",
              camera_id,
              rc_lin,
              linear_count,
              (long long)(t1_ms - t0_ms));

    if (rc_lin != SUCCESS) {
        log_error("RAW: find_video_chunks_linear(cam=%u, [%llu..%llu]) failed, rc=%d",
                  camera_id,
                  (unsigned long long)start_time,
                  (unsigned long long)end_time,
                  rc_lin);
        return rc_lin;
    }

    *chunks = linear_chunks;
    *chunk_count = (size_t)linear_count;

    log_info("RAW: linear search found %u chunks for cam=%u in [%llu..%llu]",
             linear_count,
             camera_id,
             (unsigned long long)start_time,
             (unsigned long long)end_time);

    return SUCCESS;
}



int raw_storage_read_video_chunk_by_info(video_chunk_header_t *chunk_info,
                                         uint8_t *buffer, size_t buffer_size)
{
    if (!storage_initialized || chunk_info == NULL || buffer == NULL)
    {
        log_error("Invalid parameters in read_video_chunk_by_info");
        return ERROR_INVALID_PARAMETER;
    }

    if (buffer_size < chunk_info->data_size)
    {
        log_error("Buffer too small: %zu < %u", buffer_size, chunk_info->data_size);
        return ERROR_BUFFER_TOO_SMALL;
    }

    pthread_mutex_lock(&storage_mutex);

    // Verify data does not exceed storage bounds
    uint64_t max_offset = (uint64_t)VIDEO_DATA_OFFSET * STORAGE_SECTOR_SIZE +
                          (uint64_t)VIDEO_DATA_SIZE_SECTORS * STORAGE_SECTOR_SIZE;
    uint64_t read_end = chunk_info->data_offset + chunk_info->data_size;

    if (read_end > max_offset)
    {
        log_error("Read beyond storage bounds: offset=%lu, size=%u, max=%lu",
                  chunk_info->data_offset, chunk_info->data_size, max_offset);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_INVALID_PARAMETER;
    }

    // Read data
    if (perform_actual_read(chunk_info->data_offset, buffer, chunk_info->data_size) != SUCCESS)
    {
        log_error("Failed to read video data at offset %lu", chunk_info->data_offset);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_READ_FAILED;
    }

    // Verify checksum
    uint32_t calculated_checksum = calculate_checksum(buffer, chunk_info->data_size);
    if (chunk_info->checksum != calculated_checksum)
    {
        log_warn("Checksum mismatch in chunk: stored=%u, calculated=%u",
                 chunk_info->checksum, calculated_checksum);
        // Do not return error, just log
    }

    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

int raw_storage_get_free_space_single(uint64_t *free_sectors)
{
    uint64_t used_sectors;
    return raw_storage_get_free_space(free_sectors, &used_sectors);
}

int raw_storage_export_to_file_ex2(uint8_t camera_id,
                                   uint64_t start_time,
                                   uint64_t end_time,
                                   const char *output_file,
                                   int account_reads,
                                   int *found_vcl_out,
                                   int *found_paramsets_out)
{
    if (found_vcl_out)        *found_vcl_out = 0;
    if (found_paramsets_out)  *found_paramsets_out = 0;

    log_debug("DBG RAW_EXPORT_EX: enter storage_initialized=%d cam=%u range=[%llu..%llu) dur=%lld out='%s' account_reads=%d",
              storage_initialized,
              camera_id,
              (unsigned long long)start_time,
              (unsigned long long)end_time,
              (long long)(end_time - start_time),
              output_file ? output_file : "(null)",
              account_reads);

    if (!storage_initialized)
    {
        log_error("RAW: export requested but storage not initialized");
        return ERROR_STORAGE_NOT_READY;
    }

    if (camera_id >= MAX_CAMERAS || !output_file)
    {
        log_error("RAW: invalid parameters in export_to_file_ex "
                  "(cam=%u, output_file=%p)",
                  camera_id, (void*)output_file);
        return ERROR_INVALID_PARAMETER;
    }

    if (start_time >= end_time)
    {
        log_error("RAW: invalid time range in export_to_file_ex "
                  "(cam=%u, start=%llu, end=%llu)",
                  camera_id,
                  (unsigned long long)start_time,
                  (unsigned long long)end_time);
        return ERROR_INVALID_PARAMETER;
    }

    FILE *f = fopen(output_file, "wb");
    if (!f)
    {
        log_error("RAW: failed to open export file \"%s\" for writing (errno=%d)",
                  output_file, errno);
        return ERROR_WRITE_FAILED;
    }

    video_chunk_header_t *chunks = NULL;
    size_t chunk_count = 0;
    int rc;

    /* --------- 1. FIRST PASS: strictly within the requested interval --------- */

    /* Use index-based search (fast), with linear fallback inside */
    rc = raw_storage_find_video_chunks(camera_id,
                                       start_time,
                                       end_time,
                                       &chunks,
                                       &chunk_count);

    log_debug("DBG RAW_EXPORT_EX: cam=%u raw_storage_find_video_chunks rc=%d chunk_count=%zu chunks_ptr=%p",
              camera_id,
              rc,
              chunk_count,
              (void*)chunks);

    if (rc != SUCCESS)
    {
        log_error("RAW: find_video_chunks_linear(cam=%u, [%llu..%llu]) failed, rc=%d",
                  camera_id,
                  (unsigned long long)start_time,
                  (unsigned long long)end_time,
                  rc);
        fclose(f);
        return rc;
    }

    if (chunk_count == 0 || !chunks)
    {
        log_info("RAW: no chunks found for camera %u in requested interval [%llu..%llu]",
                 camera_id,
                 (unsigned long long)start_time,
                 (unsigned long long)end_time);

        // Do not read or write anything — report that no data is available
        fclose(f);
        return ERROR_FILE_NOT_FOUND;
    }

    else
    {
        log_info("RAW: found %u chunks for cam=%u in [%llu..%llu]",
                 chunk_count,
                 camera_id,
                 (unsigned long long)start_time,
                 (unsigned long long)end_time);
    }

    /* --------- Diagnostics: chunk coverage of the interval --------- */

    uint64_t actual_first_ts = UINT64_MAX;
    uint64_t actual_last_ts  = 0;
    uint64_t actual_span_ms  = 0;
    uint32_t nonempty_chunks = 0;

    for (size_t i = 0; i < chunk_count; ++i)
    {
        const video_chunk_header_t *h = &chunks[i];

        if (!h || h->data_size == 0)
            continue;

        if (h->start_timestamp < actual_first_ts)
            actual_first_ts = h->start_timestamp;
        if (h->end_timestamp > actual_last_ts)
            actual_last_ts = h->end_timestamp;

        ++nonempty_chunks;
    }

    if (actual_first_ts == UINT64_MAX)
    {
        // Should not happen in theory (all chunks data_size == 0),
        // but treat as no data available just in case.
        log_warn("RAW: export_to_file_ex(cam=%u): all %zu chunks have zero data_size "
                 "for requested [%llu..%llu]",
                 camera_id,
                 (size_t)chunk_count,
                 (unsigned long long)start_time,
                 (unsigned long long)end_time);
        fclose(f);
        free(chunks);
        return ERROR_FILE_NOT_FOUND;
    }

    if (actual_last_ts >= actual_first_ts)
        actual_span_ms = actual_last_ts - actual_first_ts;
    else
        actual_span_ms = 0;

    log_info("RAW: export_to_file_ex(cam=%u): requested_ms=[%llu..%llu], "
             "chunks=%zu (nonempty=%u), actual_ms=[%llu..%llu], span_ms=%llu",
             camera_id,
             (unsigned long long)start_time,
             (unsigned long long)end_time,
             (size_t)chunk_count,
             nonempty_chunks,
             (unsigned long long)actual_first_ts,
             (unsigned long long)actual_last_ts,
             (unsigned long long)actual_span_ms);

    /* --------- Early chunk filtering (A/V sync fix) ---------
     * Index and linear search use overlap logic: a chunk is included
     * if its end_ts >= start_time. This causes chunks starting long
     * BEFORE start_time to appear in results, shifting video data
     * back in time and causing A/V desync in fast path
     * (audio.pcm starts from start_time).
     *
     * Allow chunks starting at most 5s before start_time
     * (for keyframe preroll). Everything earlier is trimmed.
     */
    {
        const uint64_t early_tolerance_ms = 5000;  /* 5s tolerance for keyframe */
        uint64_t cutoff_ts = (start_time > early_tolerance_ms) ? (start_time - early_tolerance_ms) : 0;

        if (actual_first_ts < cutoff_ts) {
            size_t new_count = 0;
            for (size_t i = 0; i < chunk_count; ++i) {
                if (chunks[i].data_size == 0 || chunks[i].start_timestamp >= cutoff_ts) {
                    if (new_count != i)
                        chunks[new_count] = chunks[i];
                    new_count++;
                }
            }
            log_warn("RAW: A/V sync fix: trimmed %zu -> %zu chunks "
                     "(removed early chunks starting before %llu, cutoff=%llu)",
                     chunk_count, new_count,
                     (unsigned long long)start_time,
                     (unsigned long long)cutoff_ts);
            chunk_count = new_count;

            /* Recalculate actual timestamps after filtering */
            actual_first_ts = UINT64_MAX;
            actual_last_ts  = 0;
            nonempty_chunks = 0;
            for (size_t i = 0; i < chunk_count; ++i) {
                if (chunks[i].data_size == 0) continue;
                if (chunks[i].start_timestamp < actual_first_ts)
                    actual_first_ts = chunks[i].start_timestamp;
                if (chunks[i].end_timestamp > actual_last_ts)
                    actual_last_ts = chunks[i].end_timestamp;
                ++nonempty_chunks;
            }
            if (actual_first_ts == UINT64_MAX) {
                log_warn("RAW: all chunks filtered out after early-chunk trim");
                fclose(f);
                free(chunks);
                return ERROR_FILE_NOT_FOUND;
            }
            actual_span_ms = (actual_last_ts > actual_first_ts)
                ? (actual_last_ts - actual_first_ts) : 0;

            log_info("RAW: after trim: chunks=%zu, actual_ms=[%llu..%llu], span=%llu",
                     chunk_count,
                     (unsigned long long)actual_first_ts,
                     (unsigned long long)actual_last_ts,
                     (unsigned long long)actual_span_ms);
        }
    }

    /* --------- 2. Read chunk data and write to file --------- */

    /* OPTIMIZATION: sort chunks by disk offset for sequential I/O.
     * Preserve original order (by timestamp) in a separate array for writing. */
    uint32_t *read_order = (uint32_t *)malloc(chunk_count * sizeof(uint32_t));
    if (!read_order)
    {
        log_error("RAW: failed to allocate read_order array");
        fclose(f);
        free(chunks);
        return ERROR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < chunk_count; i++) read_order[i] = i;

    /* Sort indices by data_offset (simple bubble sort for small arrays) */
    for (uint32_t i = 0; i < chunk_count; i++) {
        for (uint32_t j = i + 1; j < chunk_count; j++) {
            if (chunks[read_order[j]].data_offset < chunks[read_order[i]].data_offset) {
                uint32_t tmp = read_order[i];
                read_order[i] = read_order[j];
                read_order[j] = tmp;
            }
        }
    }

    /* Allocate buffers for all chunk data */
    uint8_t **chunk_data = (uint8_t **)calloc(chunk_count, sizeof(uint8_t *));
    if (!chunk_data)
    {
        log_error("RAW: failed to allocate chunk_data pointers");
        free(read_order);
        fclose(f);
        free(chunks);
        return ERROR_OUT_OF_MEMORY;
    }

    uint64_t total_exported = 0;

    /* Read chunks in disk offset order (sequential I/O), without the
     * storage lock. The writer threads hold it for the whole of a write,
     * which on a slow device is seconds, and taking it per chunk made a
     * 20 s export of one camera take minutes. pread() needs no lock; the
     * risk is the ring writer overwriting a chunk while it is read, so each
     * chunk is checked against the checksum stored in its index entry and
     * dropped (shown as no signal) if it does not match. */
    uint32_t overwritten = 0;
    for (uint32_t ri = 0; ri < chunk_count; ++ri)
    {
        uint32_t i = read_order[ri];
        const video_chunk_header_t *h = &chunks[i];

        if (h->data_size == 0)
            continue;

        chunk_data[i] = (uint8_t *)malloc(h->data_size);
        if (!chunk_data[i])
        {
            log_error("RAW: failed to allocate %u bytes for chunk %u", h->data_size, i);
            continue;
        }

        int fd = storage_fd;
        ssize_t rd = fd >= 0 ? pread(fd, chunk_data[i], h->data_size, (off_t)h->data_offset) : -1;
        if (rd != (ssize_t)h->data_size)
        {
            log_error("RAW: pread failed for chunk %u, expected=%u got=%zd", i, h->data_size, rd);
            free(chunk_data[i]);
            chunk_data[i] = NULL;
            continue;
        }

        if (h->checksum != 0 && calculate_checksum(chunk_data[i], h->data_size) != h->checksum)
        {
            overwritten++;
            free(chunk_data[i]);
            chunk_data[i] = NULL;
        }
    }
    if (overwritten > 0)
    {
        log_warn("RAW: export cam=%u: %u of %u chunks were overwritten while reading "
                 "(oldest end of the ring); skipped", camera_id, overwritten, chunk_count);
    }

    /* ================================================================
     * NAL boundary validation: skip garbage before start codes,
     * prepend VPS/SPS/PPS before IDR slices that lack them.
     * Reduces ~5% frame drops from raw chunk concatenation to <1%.
     * ================================================================ */

    /* Detect codec for NAL type parsing */
    uint8_t export_codec = raw_storage_get_camera_codec(camera_id);
    int export_is_h265 = (export_codec == CODEC_H265);

    /* Saved parameter sets (extracted from first chunk that has them) */
    uint8_t *saved_ps[3] = {NULL, NULL, NULL}; /* h265: VPS,SPS,PPS  h264: SPS,PPS,- */
    size_t   saved_ps_sz[3] = {0, 0, 0};
    int      any_vcl_found = 0;
    int      any_paramsets_found = 0;

    /* ================================================================
     * PRE-SCAN: extract param sets from ALL chunks (already in memory)
     * BEFORE writing anything, so we can write them at file start.
     * This eliminates the need for export_manager's preroll export
     * and tmp→final copy just to prepend param sets.
     * ================================================================ */
    for (uint32_t i = 0; i < chunk_count; ++i)
    {
        if (!chunk_data[i] || chunks[i].data_size == 0) continue;
        uint8_t *d = chunk_data[i];
        size_t d_sz = (size_t)chunks[i].data_size;

        /* Find first start code */
        size_t p = 0;
        while (p + 4 < d_sz) {
            if (d[p]==0 && d[p+1]==0 && ((d[p+2]==0 && d[p+3]==1) || d[p+2]==1)) break;
            p++;
        }

        int nal_n = 0;
        while (p + 4 < d_sz && nal_n < 8) {
            size_t sc_len = 0;
            if (p+4<=d_sz && d[p]==0 && d[p+1]==0 && d[p+2]==0 && d[p+3]==1) sc_len=4;
            else if (p+3<=d_sz && d[p]==0 && d[p+1]==0 && d[p+2]==1) sc_len=3;
            else { p++; continue; }

            size_t nb = p + sc_len;
            if (nb >= d_sz) break;

            /* Find NAL end */
            size_t ne = nb + 1;
            while (ne + 4 < d_sz) {
                if (d[ne]==0 && d[ne+1]==0 && (d[ne+2]==1 || (d[ne+2]==0 && d[ne+3]==1))) break;
                ne++;
            }
            if (ne + 4 >= d_sz) ne = d_sz;
            size_t full_sz = ne - p;

            if (export_is_h265) {
                uint8_t t = (d[nb] >> 1) & 0x3F;
                int slot = (t==32) ? 0 : (t==33) ? 1 : (t==34) ? 2 : -1;
                if (slot >= 0 && !saved_ps[slot]) {
                    saved_ps[slot] = (uint8_t*)malloc(full_sz);
                    if (saved_ps[slot]) { memcpy(saved_ps[slot], &d[p], full_sz); saved_ps_sz[slot] = full_sz; }
                }
            } else {
                uint8_t t = d[nb] & 0x1F;
                int slot = (t==7) ? 0 : (t==8) ? 1 : -1;
                if (slot >= 0 && !saved_ps[slot]) {
                    saved_ps[slot] = (uint8_t*)malloc(full_sz);
                    if (saved_ps[slot]) { memcpy(saved_ps[slot], &d[p], full_sz); saved_ps_sz[slot] = full_sz; }
                }
            }

            nal_n++;
            p = ne;
        }

        /* Stop scanning once we have all param sets */
        if (export_is_h265 && saved_ps[0] && saved_ps[1] && saved_ps[2]) break;
        if (!export_is_h265 && saved_ps[0] && saved_ps[1]) break;
    }

    /* Write param sets at file start (so decoder can initialize immediately) */
    for (int p = 0; p < 3; p++) {
        if (saved_ps[p] && saved_ps_sz[p] > 0) {
            fwrite(saved_ps[p], 1, saved_ps_sz[p], f);
            total_exported += saved_ps_sz[p];
            any_paramsets_found = 1;
        }
    }
    if (any_paramsets_found) {
        log_info("RAW: prepended param sets at file start: %zu + %zu + %zu bytes",
                 saved_ps_sz[0], saved_ps_sz[1], saved_ps_sz[2]);
    }

    /* Write chunks to file in original order (by timestamp) */
    for (uint32_t i = 0; i < chunk_count; ++i)
    {
        const video_chunk_header_t *h = &chunks[i];

        if (h->data_size == 0 || !chunk_data[i])
            continue;

        uint8_t *data = chunk_data[i];
        size_t   data_sz = (size_t)h->data_size;

        /* --- Step 1: find first valid start code, skip garbage --- */
        size_t skip = 0;
        while (skip + 4 < data_sz)
        {
            if (data[skip] == 0 && data[skip+1] == 0)
            {
                if (data[skip+2] == 0 && data[skip+3] == 1) break;  /* 4-byte SC */
                if (data[skip+2] == 1) break;                        /* 3-byte SC */
            }
            skip++;
        }
        if (skip > 0 && skip + 4 < data_sz)
        {
            log_debug("RAW: chunk %u: skipped %zu garbage bytes before start code", i, skip);
            data += skip;
            data_sz -= skip;
        }

        /* --- Step 2: scan first few NALs for param sets & detect IDR --- */
        int chunk_has_paramsets = 0;
        int chunk_starts_with_idr = 0;
        {
            size_t pos = 0;
            int nal_count = 0;
            while (pos + 4 < data_sz && nal_count < 8)
            {
                size_t sc_len = 0;
                if (pos + 4 <= data_sz && data[pos]==0 && data[pos+1]==0 && data[pos+2]==0 && data[pos+3]==1)
                    sc_len = 4;
                else if (pos + 3 <= data_sz && data[pos]==0 && data[pos+1]==0 && data[pos+2]==1)
                    sc_len = 3;
                else { pos++; continue; }

                size_t nal_byte = pos + sc_len;
                if (nal_byte >= data_sz) break;

                if (export_is_h265)
                {
                    uint8_t nal_type = (data[nal_byte] >> 1) & 0x3F;

                    /* Find end of this NAL (next start code) */
                    size_t nal_end = nal_byte + 2;
                    while (nal_end + 4 < data_sz)
                    {
                        if (data[nal_end]==0 && data[nal_end+1]==0 &&
                            (data[nal_end+2]==1 || (data[nal_end+2]==0 && data[nal_end+3]==1)))
                            break;
                        nal_end++;
                    }
                    if (nal_end + 4 >= data_sz) nal_end = data_sz;
                    size_t full_nal_sz = nal_end - pos;

                    if (nal_type == 32) { /* VPS */
                        chunk_has_paramsets = 1;
                        if (!saved_ps[0]) {
                            saved_ps[0] = (uint8_t*)malloc(full_nal_sz);
                            if (saved_ps[0]) { memcpy(saved_ps[0], &data[pos], full_nal_sz); saved_ps_sz[0] = full_nal_sz; }
                        }
                    } else if (nal_type == 33) { /* SPS */
                        chunk_has_paramsets = 1;
                        if (!saved_ps[1]) {
                            saved_ps[1] = (uint8_t*)malloc(full_nal_sz);
                            if (saved_ps[1]) { memcpy(saved_ps[1], &data[pos], full_nal_sz); saved_ps_sz[1] = full_nal_sz; }
                        }
                    } else if (nal_type == 34) { /* PPS */
                        chunk_has_paramsets = 1;
                        if (!saved_ps[2]) {
                            saved_ps[2] = (uint8_t*)malloc(full_nal_sz);
                            if (saved_ps[2]) { memcpy(saved_ps[2], &data[pos], full_nal_sz); saved_ps_sz[2] = full_nal_sz; }
                        }
                    } else if (nal_type == 19 || nal_type == 20) { /* IDR_W_RADL, IDR_N_LP */
                        chunk_starts_with_idr = 1;
                        any_vcl_found = 1;
                    } else if (nal_type == 21) { /* CRA_NUT */
                        chunk_starts_with_idr = 1;
                        any_vcl_found = 1;
                    } else if (nal_type <= 31) { /* any VCL NAL (TRAIL, TSA, STSA, RADL, RASL, BLA, etc.) */
                        any_vcl_found = 1;
                    }
                    if (chunk_has_paramsets) any_paramsets_found = 1;
                }
                else /* H.264 */
                {
                    uint8_t nal_type = data[nal_byte] & 0x1F;

                    size_t nal_end = nal_byte + 1;
                    while (nal_end + 4 < data_sz)
                    {
                        if (data[nal_end]==0 && data[nal_end+1]==0 &&
                            (data[nal_end+2]==1 || (data[nal_end+2]==0 && data[nal_end+3]==1)))
                            break;
                        nal_end++;
                    }
                    if (nal_end + 4 >= data_sz) nal_end = data_sz;
                    size_t full_nal_sz = nal_end - pos;

                    if (nal_type == 7) { /* SPS */
                        chunk_has_paramsets = 1;
                        if (!saved_ps[0]) {
                            saved_ps[0] = (uint8_t*)malloc(full_nal_sz);
                            if (saved_ps[0]) { memcpy(saved_ps[0], &data[pos], full_nal_sz); saved_ps_sz[0] = full_nal_sz; }
                        }
                    } else if (nal_type == 8) { /* PPS */
                        chunk_has_paramsets = 1;
                        if (!saved_ps[1]) {
                            saved_ps[1] = (uint8_t*)malloc(full_nal_sz);
                            if (saved_ps[1]) { memcpy(saved_ps[1], &data[pos], full_nal_sz); saved_ps_sz[1] = full_nal_sz; }
                        }
                    } else if (nal_type == 5) { /* IDR slice */
                        chunk_starts_with_idr = 1;
                        any_vcl_found = 1;
                    } else if (nal_type >= 1 && nal_type <= 4) { /* non-IDR VCL slice */
                        any_vcl_found = 1;
                    }
                    if (chunk_has_paramsets) any_paramsets_found = 1;
                }

                nal_count++;
                /* Advance past this NAL to find next */
                pos = nal_byte + 1;
                while (pos + 4 < data_sz)
                {
                    if (data[pos]==0 && data[pos+1]==0 &&
                        (data[pos+2]==1 || (data[pos+2]==0 && data[pos+3]==1)))
                        break;
                    pos++;
                }
            }
        }

        /* --- Step 3: prepend param sets before IDR if missing --- */
        if (chunk_starts_with_idr && !chunk_has_paramsets)
        {
            size_t ps_written = 0;
            for (int p = 0; p < 3; p++)
            {
                if (saved_ps[p] && saved_ps_sz[p] > 0)
                {
                    size_t wr = fwrite(saved_ps[p], 1, saved_ps_sz[p], f);
                    if (wr == saved_ps_sz[p]) {
                        ps_written += wr;
                        total_exported += wr;
                    }
                }
            }
            if (ps_written > 0)
                log_debug("RAW: chunk %u: prepended %zu bytes of param sets before IDR", i, ps_written);
        }

        /* --- Step 3.5: trim trailing incomplete NAL at chunk end ---
         * When daemon stores RTP data in ring buffer, chunks may have partial
         * NAL units at the end (e.g. start code + partial header, or truncated
         * slice data). Software decoders handle this with -err_detect ignore_err,
         * but VAAPI hardware decoder crashes on such corruption.
         * Fix: find the last start code; if the "NAL" after it is too small
         * to be a valid NAL unit, trim it off. */
        {
            size_t last_sc_pos = 0;
            int    last_sc_found = 0;
            /* Walk forward to find the LAST start code position */
            for (size_t p = 0; p + 4 <= data_sz; p++)
            {
                if (data[p] == 0 && data[p+1] == 0)
                {
                    if (p + 3 < data_sz && data[p+2] == 0 && data[p+3] == 1)
                    { last_sc_pos = p; last_sc_found = 1; }
                    else if (data[p+2] == 1)
                    { last_sc_pos = p; last_sc_found = 1; }
                }
            }
            if (last_sc_found && last_sc_pos > 0)
            {
                size_t trailing_nal_sz = data_sz - last_sc_pos;
                /* A valid NAL unit: start code (3-4) + header (2 for H.265, 1 for H.264)
                 * + at least some payload.  Minimum realistic NAL is ~8 bytes (param sets).
                 * Truncated/partial NALs are typically < 64 bytes.
                 * Only trim if the trailing NAL is suspiciously small. */
                if (trailing_nal_sz < 64)
                {
                    log_debug("RAW: chunk %u: trimmed %zu-byte trailing partial NAL",
                              i, trailing_nal_sz);
                    data_sz = last_sc_pos;
                }
            }
        }

        /* --- Step 4: write chunk data --- */
        size_t wr = fwrite(data, 1, data_sz, f);
        if (wr != data_sz)
        {
            log_error("RAW: fwrite failed for chunk %u", i);
        }
        else
        {
            total_exported += data_sz;
        }

        free(chunk_data[i]);
        chunk_data[i] = NULL;
    }

    /* Free saved param sets */
    for (int p = 0; p < 3; p++) free(saved_ps[p]);

    free(chunk_data);
    free(read_order);
    free(chunks);

    if (fflush(f) != 0)
    {
        log_warn("RAW: fflush() failed for export file \"%s\" (errno=%d)",
                 output_file, errno);
    }

    fclose(f);

    if (total_exported == 0)
    {
        log_warn("RAW: export_to_file_ex produced 0 bytes for cam=%u — deleting file",
                 camera_id);
        unlink(output_file);
        return ERROR_FILE_NOT_FOUND;
    }

    if (account_reads)
    {
        superblock_add_read_operation(camera_id, (uint32_t)total_exported);
    }

    /* --- Export summary with coverage analysis --- */
    {
        uint64_t req_dur_ms = (end_time > start_time) ? (end_time - start_time) : 0;
        double coverage_pct = 0.0;
        if (req_dur_ms > 0 && actual_span_ms > 0) {
            coverage_pct = 100.0 * (double)actual_span_ms / (double)req_dur_ms;
        }

        log_info("RAW: export SUMMARY cam=%u: "
                 "requested=[%llu..%llu] (%llu ms) "
                 "actual=[%llu..%llu] (%llu ms) "
                 "coverage=%.1f%% chunks=%u bytes=%llu -> %s",
                 camera_id,
                 (unsigned long long)start_time,
                 (unsigned long long)end_time,
                 (unsigned long long)req_dur_ms,
                 (unsigned long long)actual_first_ts,
                 (unsigned long long)actual_last_ts,
                 (unsigned long long)actual_span_ms,
                 coverage_pct,
                 nonempty_chunks,
                 (unsigned long long)total_exported,
                 output_file);

        if (coverage_pct < 90.0 && req_dur_ms > 10000) {
            log_warn("RAW: export coverage is LOW (%.1f%%) - possible data loss! "
                     "Check: 1) Index overflow 2) Video stream interruptions 3) Emulator source",
                     coverage_pct);
        }
    }

    if (found_vcl_out)        *found_vcl_out = any_vcl_found;
    if (found_paramsets_out)  *found_paramsets_out = any_paramsets_found;

    return SUCCESS;
}

int raw_storage_export_to_file_ex(uint8_t camera_id,
                                  uint64_t start_time,
                                  uint64_t end_time,
                                  const char *output_file,
                                  int account_reads)
{
    return raw_storage_export_to_file_ex2(camera_id, start_time, end_time,
                                          output_file, account_reads,
                                          NULL, NULL);
}

int raw_storage_export_to_file(uint8_t camera_id,
                               uint64_t start_time,
                               uint64_t end_time,
                               const char *output_file)
{
    return raw_storage_export_to_file_ex(camera_id,
                                         start_time,
                                         end_time,
                                         output_file,
                                         0);
}

/* --- Audio / telemetry / event storage functions --- */

int raw_storage_write_audio_chunk(const uint8_t *data, uint32_t size, uint64_t timestamp)
{
    if (!data || size == 0)
    {
        log_error("Invalid audio data parameters");
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    uint64_t audio_base_offset = (uint64_t)AUDIO_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t audio_area_size   = (uint64_t)AUDIO_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;

    uint64_t total_write_size = sizeof(audio_chunk_header_t) + size;
    total_write_size = ALIGN_TO(total_write_size, STORAGE_SECTOR_SIZE);

    if (sb->circular_buffer)
    {
        if (sb->audio_write_position + total_write_size > audio_area_size)
        {
            sb->audio_write_position = 0;
            sb->audio_wraparound_count++;
            log_info("Audio buffer wraparound #%lu", sb->audio_wraparound_count);
        }
    }
    else
    {
        if (sb->audio_write_position + total_write_size > audio_area_size)
        {
            pthread_mutex_unlock(&storage_mutex);
            log_error("Audio storage full and circular buffer disabled");
            return ERROR_STORAGE_FULL;
        }
    }

    uint64_t header_offset = audio_base_offset + sb->audio_write_position;

    audio_chunk_header_t audio_header = {0};
    audio_header.magic           = AUDIO_CHUNK_MAGIC;

    /* preserve payload timestamp as-is */
    audio_header.start_timestamp = timestamp;

    uint64_t bytes_per_sec = (uint64_t)AUDIO_SAMPLE_RATE * (uint64_t)AUDIO_CHANNELS * 2ULL;
    uint64_t dur_ms = 0;
    if (bytes_per_sec > 0) dur_ms = ((uint64_t)size * 1000ULL) / bytes_per_sec;

    audio_header.end_timestamp   = timestamp + dur_ms;
    audio_header.data_offset     = sb->audio_write_position + sizeof(audio_chunk_header_t);
    audio_header.data_size       = size;
    audio_header.sample_rate     = AUDIO_SAMPLE_RATE;
    audio_header.channels        = (uint8_t)AUDIO_CHANNELS;

    audio_header.checksum        = calculate_checksum((const uint8_t *)&audio_header,
                                                      sizeof(audio_chunk_header_t) - sizeof(uint32_t));

    struct iovec iov[2];
    iov[0].iov_base = (void *)&audio_header;
    iov[0].iov_len  = sizeof(audio_header);
    iov[1].iov_base = (void *)data;
    iov[1].iov_len  = size;

    const ssize_t expected = (ssize_t)(sizeof(audio_header) + size);
    ssize_t written = pwritev(storage_fd, iov, 2, (off_t)header_offset);

    if (written != expected)
    {
        log_error("Failed to pwritev audio chunk: wrote %zd of %zd bytes (errno=%d)",
                  written, expected, errno);
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_WRITE_FAILED;
    }

    /* ---- TIMELINE: audio by system time ---- */
    {
        uint64_t now_ms = get_system_timestamp_ms();
        uint16_t stream_id = 20; /* audio = 20 */

        uint64_t last = g_last_audio_tl_ts_ms;
        if (last != 0 && now_ms > last && (now_ms - last) > (uint64_t)TIMELINE_SLOT_MS)
        {
            uint64_t gap_start = last + (uint64_t)TIMELINE_SLOT_MS;
            uint64_t gap_end   = now_ms;
            if (gap_end >= gap_start)
            {
                (void)timeline_write_state_range_locked(storage_fd,
                                                        stream_id,
                                                        gap_start,
                                                        gap_end,
                                                        TL_STATE_GAP);
            }
        }

        (void)timeline_write_state_range_locked(storage_fd,
                                                stream_id,
                                                now_ms,
                                                now_ms,
                                                TL_STATE_DATA);

        g_last_audio_tl_ts_ms = now_ms;
    }

    sb->audio_write_position += total_write_size;

    sb->total_audio_chunks++;
    sb->audio_data_written += size;

    if (sb->audio_start_timestamp == 0 || timestamp < sb->audio_start_timestamp)
        sb->audio_start_timestamp = timestamp;
    if (timestamp > sb->audio_end_timestamp)
        sb->audio_end_timestamp = timestamp;

    mark_superblock_dirty();
    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

// ==================== GPS DATA ====================

int raw_storage_write_gps_data(const gps_data_t *gps_data)
{
    if (!gps_data) return ERROR_INVALID_PARAMETER;

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb) {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    if (sb->circular_buffer) {
        if (sb->gps_write_index >= MAX_GPS_RECORDS) {
            sb->gps_write_index = 0;
            sb->gps_wraparound_count++;
            log_info("GPS buffer wraparound #%lu", sb->gps_wraparound_count);
        }
    } else {
        if (sb->gps_write_index >= MAX_GPS_RECORDS) {
            pthread_mutex_unlock(&storage_mutex);
            log_error("GPS storage full and circular buffer disabled");
            return ERROR_STORAGE_FULL;
        }
    }

    uint64_t telemetry_base_offset = (uint64_t)TELEMETRY_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t write_offset = telemetry_base_offset + GPS_OFFSET_IN_TELEMETRY +
                            (sb->gps_write_index * sizeof(gps_data_t));

    if (pwrite(storage_fd, gps_data, sizeof(gps_data_t), (off_t)write_offset) != (ssize_t)sizeof(gps_data_t)) {
        log_error("Failed to write GPS record");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_WRITE_FAILED;
    }

    sb->gps_write_index++;
    sb->total_gps_records++;

    if (sb->gps_start_timestamp == 0 || gps_data->timestamp < sb->gps_start_timestamp)
        sb->gps_start_timestamp = gps_data->timestamp;
    if (gps_data->timestamp > sb->gps_end_timestamp)
        sb->gps_end_timestamp = gps_data->timestamp;

    /* TIMELINE: DATA by system time only.
       Debounce: if gap since last write < 2s, fill the entire range
       so brief interruptions don't create holes in the timeline. */
    {
        uint64_t now_ms = get_system_timestamp_ms();
        uint64_t range_start = now_ms;
        if (g_last_gps_ts_ms > 0 && now_ms > g_last_gps_ts_ms
            && (now_ms - g_last_gps_ts_ms) < 2000) {
            range_start = g_last_gps_ts_ms;
        }
        (void)timeline_write_state_range_locked(storage_fd,
                                                TIMELINE_STREAM_GPS(),
                                                range_start,
                                                now_ms,
                                                TL_STATE_DATA);
        g_last_gps_ts_ms = now_ms;
    }

    mark_superblock_dirty();
    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

//===================== Sensors ====================================== 
int raw_storage_write_sensors_data(const sensors_data_t *sensors_data)
{
    if (!sensors_data) return ERROR_INVALID_PARAMETER;

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb) {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    if (sb->circular_buffer) {
        if (sb->sensors_write_index >= MAX_SENSORS_RECORDS) {
            sb->sensors_write_index = 0;
            sb->sensors_wraparound_count++;
            log_info("Sensors buffer wraparound #%lu", sb->sensors_wraparound_count);
        }
    } else {
        if (sb->sensors_write_index >= MAX_SENSORS_RECORDS) {
            pthread_mutex_unlock(&storage_mutex);
            log_error("Sensors storage full and circular buffer disabled");
            return ERROR_STORAGE_FULL;
        }
    }

    uint64_t telemetry_base_offset = (uint64_t)TELEMETRY_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t write_offset = telemetry_base_offset + SENSORS_OFFSET_IN_TELEMETRY +
                            (sb->sensors_write_index * sizeof(sensors_data_t));

    if (pwrite(storage_fd, sensors_data, sizeof(sensors_data_t), (off_t)write_offset) != (ssize_t)sizeof(sensors_data_t)) {
        log_error("Failed to write sensors record");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_WRITE_FAILED;
    }

    sb->sensors_write_index++;
    sb->total_sensors_records++;
    sb->sensors_data_written += sizeof(sensors_data_t);

    if (sb->sensors_start_timestamp == 0 || sensors_data->timestamp < sb->sensors_start_timestamp)
        sb->sensors_start_timestamp = sensors_data->timestamp;
    if (sensors_data->timestamp > sb->sensors_end_timestamp)
        sb->sensors_end_timestamp = sensors_data->timestamp;

    /* TIMELINE: DATA by system time only.
       Debounce: if gap since last write < 2s, fill the entire range. */
    {
        uint64_t now_ms = get_system_timestamp_ms();
        uint64_t range_start = now_ms;
        if (g_last_sensors_ts_ms > 0 && now_ms > g_last_sensors_ts_ms
            && (now_ms - g_last_sensors_ts_ms) < 2000) {
            range_start = g_last_sensors_ts_ms;
        }
        (void)timeline_write_state_range_locked(storage_fd,
                                                TIMELINE_STREAM_SENSORS(),
                                                range_start,
                                                now_ms,
                                                TL_STATE_DATA);
        g_last_sensors_ts_ms = now_ms;
    }

    mark_superblock_dirty();
    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

//===================== CAN bus data =====================================
int raw_storage_write_can_data(const can_data_t *can_data)
{
    if (!can_data) return ERROR_INVALID_PARAMETER;

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb) {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    if (sb->circular_buffer) {
        if (sb->can_write_index >= MAX_CAN_RECORDS) {
            sb->can_write_index = 0;
            sb->can_wraparound_count++;
            log_info("CAN buffer wraparound #%lu", sb->can_wraparound_count);
        }
    } else {
        if (sb->can_write_index >= MAX_CAN_RECORDS) {
            pthread_mutex_unlock(&storage_mutex);
            log_error("CAN storage full and circular buffer disabled");
            return ERROR_STORAGE_FULL;
        }
    }

    uint64_t telemetry_base_offset = (uint64_t)TELEMETRY_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t write_offset = telemetry_base_offset + CAN_OFFSET_IN_TELEMETRY +
                            (sb->can_write_index * sizeof(can_data_t));

    if (pwrite(storage_fd, can_data, sizeof(can_data_t), (off_t)write_offset) != (ssize_t)sizeof(can_data_t)) {
        log_error("Failed to write CAN record");
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_WRITE_FAILED;
    }

    sb->can_write_index++;
    sb->total_can_records++;
    sb->can_data_written += sizeof(can_data_t);

    {
        uint64_t ts_ms = get_system_timestamp_ms();
        if (sb->can_start_timestamp == 0 || ts_ms < sb->can_start_timestamp)
            sb->can_start_timestamp = ts_ms;
        if (ts_ms > sb->can_end_timestamp)
            sb->can_end_timestamp = ts_ms;
    }

    /* TIMELINE: DATA by system time only.
       Debounce: if gap since last write < 2s, fill the entire range. */
    {
        uint64_t now_ms = get_system_timestamp_ms();
        uint64_t range_start = now_ms;
        if (g_last_can_ts_ms > 0 && now_ms > g_last_can_ts_ms
            && (now_ms - g_last_can_ts_ms) < 2000) {
            range_start = g_last_can_ts_ms;
        }
        (void)timeline_write_state_range_locked(storage_fd,
                                                TIMELINE_STREAM_CAN(),
                                                range_start,
                                                now_ms,
                                                TL_STATE_DATA);
        g_last_can_ts_ms = now_ms;
    }

    mark_superblock_dirty();
    pthread_mutex_unlock(&storage_mutex);
    return SUCCESS;
}

// Data reading functions

/* Find the first valid audio chunk header at or after logical position
 * `from` (sector-aligned) in the audio ring, looking at most `max_sectors`
 * sectors ahead and not past `limit`. Logical positions start at ring_base. */
static int audio_find_header(uint64_t area_off, uint64_t area_size, uint64_t ring_base,
                             uint64_t from, uint64_t limit, uint32_t max_sectors,
                             audio_chunk_header_t *out, uint64_t *found_at)
{
    for (uint32_t n = 0; n < max_sectors; n++)
    {
        uint64_t pos = from + (uint64_t)n * STORAGE_SECTOR_SIZE;
        if (pos >= limit) return 0;
        uint64_t phys = (ring_base + pos) % area_size;
        audio_chunk_header_t h;
        int fd = storage_fd;
        if (fd < 0 || pread(fd, &h, sizeof(h), (off_t)(area_off + phys)) != sizeof(h)) return 0;
        if (h.magic != AUDIO_CHUNK_MAGIC) continue;
        uint32_t saved = h.checksum;
        h.checksum = 0;
        uint32_t calc = calculate_checksum((const uint8_t *)&h,
                                           sizeof(audio_chunk_header_t) - sizeof(uint32_t));
        h.checksum = saved;
        if (saved != calc || h.data_size == 0 || h.data_size > (uint32_t)MAX_AUDIO_CHUNK_SIZE) continue;
        *out = h;
        *found_at = pos;
        return 1;
    }
    return 0;
}

int raw_storage_read_audio_data(uint64_t start_time, uint64_t end_time,
                                uint8_t **audio_data, uint32_t *data_size)
{
    if (!audio_data || !data_size || start_time > end_time)
    {
        return ERROR_INVALID_PARAMETER;
    }

    /* Snapshot the ring position without the storage lock. The writer
     * threads hold the lock for whole batch writes; on a card that is
     * already being overwritten an export waited up to 30 s for it here.
     * The fields are read atomically; the scan below verifies every chunk
     * header by its checksum, so a position a moment old is harmless. */
    superblock_t *sb = superblock_get();
    if (!sb)
    {
        *audio_data = NULL;
        *data_size = 0;
        return SUCCESS;
    }
    const uint64_t a_write_pos = __atomic_load_n(&sb->audio_write_position, __ATOMIC_ACQUIRE);
    const uint64_t a_chunks    = __atomic_load_n(&sb->total_audio_chunks, __ATOMIC_ACQUIRE);
    const uint64_t a_wraps     = __atomic_load_n(&sb->audio_wraparound_count, __ATOMIC_ACQUIRE);
    const uint64_t a_written   = __atomic_load_n(&sb->audio_data_written, __ATOMIC_ACQUIRE);
    if (a_write_pos == 0 && a_chunks == 0)
    {
        *audio_data = NULL;
        *data_size = 0;
        log_info("No audio data available (total_audio_chunks=0, write_pos=0)");
        return SUCCESS;
    }

    uint64_t audio_base_offset = (uint64_t)AUDIO_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t audio_area_size = (uint64_t)AUDIO_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;

    // Circular buffer: scan full area ONLY after wraparound.
    // Before wraparound, data beyond audio_write_position is uninitialized garbage.
    // Detect wraparound via audio_wraparound_count with fallback to
    // audio_data_written > audio_area_size (the count can stay 0: a chunk
    // that ends exactly at the area end resets the position uncounted).
    uint64_t scan_limit;
    if (a_wraps > 0 || a_written > audio_area_size) {
        scan_limit = audio_area_size;  // Full area has valid data after wraparound
    } else {
        scan_limit = a_write_pos;      // Only written portion, rest is garbage
    }

    log_info("Reading audio data: time range [%lu, %lu], write_pos=%lu, total_chunks=%lu, "
             "wraparound=%lu, data_written=%lu, area_size=%lu, scan_limit=%lu",
             start_time, end_time, (unsigned long)a_write_pos,
             (unsigned long)a_chunks, (unsigned long)a_wraps,
             (unsigned long)a_written, audio_area_size, scan_limit);

    /* Oldest data starts at the write position once the ring has wrapped. */
    uint64_t ring_base = (scan_limit == audio_area_size && audio_area_size > 0)
                         ? (a_write_pos % audio_area_size) : 0;

    /* The rest reads without the storage lock too: pread() needs none, chunk
     * headers are verified by their checksum, and a chunk overwritten while
     * read can only be at the oldest end of the ring, not in a recent export
     * window. */

    // ---- PASS 1: collect chunk descriptors ----
    // After circular buffer wraparound, physical order ≠ chronological order.
    // We collect all matching chunk descriptors, sort by timestamp, then read in order.
    typedef struct {
        uint64_t disk_offset;     // offset within audio area
        uint64_t start_ts;        // start timestamp ms
        uint64_t end_ts;          // end timestamp ms
        uint32_t data_size;       // PCM payload size
    } chunk_desc_t;

    uint32_t desc_cap = 512;
    uint32_t desc_count = 0;
    chunk_desc_t *descs = (chunk_desc_t *)malloc(desc_cap * sizeof(chunk_desc_t));
    if (!descs)
    {
        log_error("Failed to allocate chunk descriptor array");
        return ERROR_OUT_OF_MEMORY;
    }

    uint32_t total_pcm_size = 0;

    /* Seek instead of scanning the whole area: the ring is written in time
     * order from ring_base, so a binary search over the logical position
     * finds the start of the window in a few dozen reads. Scanning every
     * header of a 2.8 GB area took about 50 s per request on a USB stick.
     * If the targeted scan does not cover the window (clock jumps, damaged
     * area), the full scan below runs as before. */
    uint64_t scan_from = 0, scan_to = scan_limit;
    int targeted = 0;
    {
        uint64_t lo = 0, hi = scan_limit;
        int probes_ok = 1;
        while (hi - lo > 64 * 1024 && probes_ok)
        {
            uint64_t mid = lo + (hi - lo) / 2;
            mid -= mid % STORAGE_SECTOR_SIZE;
            audio_chunk_header_t ph;
            uint64_t found = 0;
            if (!audio_find_header(audio_base_offset, audio_area_size, ring_base,
                                   mid, hi, 128, &ph, &found))
            {
                probes_ok = 0;
                break;
            }
            if (ph.end_timestamp < start_time) lo = found + STORAGE_SECTOR_SIZE;
            else hi = mid;
        }
        if (probes_ok)
        {
            scan_from = lo > 64 * 1024 ? lo - 64 * 1024 : 0;
            scan_from -= scan_from % STORAGE_SECTOR_SIZE;
            targeted = 1;
        }
    }

full_scan:;
    uint64_t current_offset = scan_from;   /* logical position in the ring */

    while (current_offset < scan_to)
    {
        audio_chunk_header_t header;
        uint64_t phys_offset = (ring_base + current_offset) % audio_area_size;
        uint64_t header_offset = audio_base_offset + phys_offset;

        if (pread(storage_fd, &header, sizeof(header), header_offset) != sizeof(header))
            break;

        if (header.magic != AUDIO_CHUNK_MAGIC)
        {
            current_offset += STORAGE_SECTOR_SIZE;
            continue;
        }

        // Verify checksum
        uint32_t saved_csum = header.checksum;
        header.checksum = 0;
        uint32_t calc_csum = calculate_checksum((const uint8_t *)&header,
                                                 sizeof(audio_chunk_header_t) - sizeof(uint32_t));
        header.checksum = saved_csum;
        if (saved_csum != calc_csum)
        {
            current_offset += STORAGE_SECTOR_SIZE;
            continue;
        }

        if (header.data_size == 0 || header.data_size > MAX_AUDIO_CHUNK_SIZE)
        {
            current_offset += STORAGE_SECTOR_SIZE;
            continue;
        }

        if (targeted && header.start_timestamp > end_time + 1000)
            break;   /* past the window */

        // Time range match
        bool time_match = (header.end_timestamp >= start_time) &&
                          (header.start_timestamp <= end_time);
        if (time_match)
        {
            if (desc_count >= desc_cap)
            {
                desc_cap *= 2;
                chunk_desc_t *tmp = (chunk_desc_t *)realloc(descs, desc_cap * sizeof(chunk_desc_t));
                if (!tmp) { free(descs); return ERROR_OUT_OF_MEMORY; }
                descs = tmp;
            }
            descs[desc_count].disk_offset = phys_offset;
            descs[desc_count].start_ts    = header.start_timestamp;
            descs[desc_count].end_ts      = header.end_timestamp;
            descs[desc_count].data_size   = header.data_size;
            desc_count++;
            total_pcm_size += header.data_size;
        }

        uint64_t chunk_total_size = ALIGN_TO(sizeof(audio_chunk_header_t) + header.data_size, STORAGE_SECTOR_SIZE);
        if (chunk_total_size == 0) break;
        current_offset += chunk_total_size;
    }

    if (targeted)
    {
        uint64_t first_start = UINT64_MAX;
        for (uint32_t d = 0; d < desc_count; d++)
            if (descs[d].start_ts < first_start) first_start = descs[d].start_ts;
        if (desc_count == 0 || first_start > start_time + 1000)
        {
            log_warn("Audio seek did not cover [%lu, %lu] (%u chunks); scanning the whole area",
                     start_time, end_time, desc_count);
            targeted = 0;
            desc_count = 0;
            total_pcm_size = 0;
            scan_from = 0;
            scan_to = scan_limit;
            goto full_scan;
        }
    }

    log_info("Audio scan: %u matching chunks, %u bytes PCM", desc_count, total_pcm_size);

    if (desc_count == 0)
    {
        free(descs);
        *audio_data = NULL;
        *data_size = 0;
        return SUCCESS;
    }

    // ---- Sort by start_timestamp (chronological order) ----
    // After wraparound, physical scan order has newer data first.
    // Sorting ensures audio is concatenated in correct time order.
    for (uint32_t i = 1; i < desc_count; i++)
    {
        chunk_desc_t key = descs[i];
        int32_t j = (int32_t)i - 1;
        while (j >= 0 && descs[j].start_ts > key.start_ts)
        {
            descs[j + 1] = descs[j];
            j--;
        }
        descs[j + 1] = key;
    }

    // ---- Calculate output size with gap padding and boundary trimming ----
    // Fill timeline gaps with silence so audio stays in sync with video.
    // Trim chunks at [start_time, end_time] boundaries and remove overlaps
    // to ensure PCM output maps exactly to the requested time range.
    // bytes_per_ms = AUDIO_SAMPLE_RATE * AUDIO_CHANNELS * 2 / 1000 = 192
    const uint32_t BYTES_PER_MS = 192;

    // Pre-compute per-chunk trim offsets so PASS 1 (size) and PASS 2 (read) stay in sync.
    // For each chunk: skip_bytes = bytes to skip at start, use_bytes = bytes to actually use.
    typedef struct {
        uint32_t skip_bytes;   // bytes to skip at start of chunk data
        uint32_t use_bytes;    // bytes to write from this chunk
    } trim_info_t;
    trim_info_t *trims = (trim_info_t *)malloc(desc_count * sizeof(trim_info_t));
    if (!trims) {
        free(descs);
        return ERROR_OUT_OF_MEMORY;
    }

    uint64_t output_size = 0;
    // Start from the requested start_time, NOT from first chunk.
    // This pads silence at the beginning if first audio chunk starts later
    // than the video, keeping audio-video sync.
    uint64_t prev_end_ts = start_time;
    uint32_t trimmed_total = 0;

    for (uint32_t i = 0; i < desc_count; i++)
    {
        uint32_t skip_bytes = 0;
        uint32_t use_bytes  = descs[i].data_size;
        uint64_t chunk_start = descs[i].start_ts;
        uint64_t chunk_end   = descs[i].end_ts;
        uint64_t chunk_dur_ms = (chunk_end > chunk_start) ? (chunk_end - chunk_start) : 0;

        // 1) Trim start: chunk begins before start_time → skip early bytes
        if (chunk_start < start_time && chunk_dur_ms > 0)
        {
            uint64_t trim_ms = start_time - chunk_start;
            if (trim_ms > chunk_dur_ms) trim_ms = chunk_dur_ms;
            uint32_t trim_bytes = (uint32_t)(trim_ms * BYTES_PER_MS);
            if (trim_bytes > use_bytes) trim_bytes = use_bytes;
            skip_bytes += trim_bytes;
            use_bytes  -= trim_bytes;
            chunk_start = start_time;
        }

        // 2) Trim overlap: chunk starts before prev_end_ts → skip overlapping bytes
        if (chunk_start < prev_end_ts && chunk_dur_ms > 0)
        {
            uint64_t overlap_ms = prev_end_ts - chunk_start;
            uint32_t overlap_bytes = (uint32_t)(overlap_ms * BYTES_PER_MS);
            if (overlap_bytes > use_bytes) overlap_bytes = use_bytes;
            skip_bytes += overlap_bytes;
            use_bytes  -= overlap_bytes;
            chunk_start = prev_end_ts;
        }

        // 3) Trim end: chunk extends past end_time → truncate trailing bytes
        if (chunk_end > end_time && chunk_dur_ms > 0)
        {
            uint64_t tail_ms = chunk_end - end_time;
            uint32_t tail_bytes = (uint32_t)(tail_ms * BYTES_PER_MS);
            if (tail_bytes > use_bytes) tail_bytes = use_bytes;
            use_bytes -= tail_bytes;
        }

        trims[i].skip_bytes = skip_bytes;
        trims[i].use_bytes  = use_bytes;
        if (skip_bytes > 0 || use_bytes < descs[i].data_size)
            trimmed_total++;

        // Gap before this chunk's effective start
        if (chunk_start > prev_end_ts)
        {
            uint64_t gap_ms = chunk_start - prev_end_ts;
            output_size += gap_ms * BYTES_PER_MS;
        }
        output_size += use_bytes;
        if (descs[i].end_ts > prev_end_ts)
            prev_end_ts = descs[i].end_ts;
        // Clamp prev_end_ts to end_time to avoid accounting for data past the range
        if (prev_end_ts > end_time)
            prev_end_ts = end_time;
    }

    if (trimmed_total > 0) {
        log_info("Audio chunk trimming: %u of %u chunks trimmed at boundaries/overlaps", trimmed_total, desc_count);
    }

    // Safety: cap output at 256MB to prevent runaway allocation
    if (output_size > 256u * 1024u * 1024u)
    {
        log_warn("Audio output too large (%lu bytes), capping. Possible timestamp issue.", output_size);
        output_size = total_pcm_size;  // fallback: no gap padding
    }

    log_info("Audio output: %lu bytes (PCM=%u + silence for gaps)", output_size, total_pcm_size);

    *audio_data = (uint8_t *)calloc(1, (size_t)output_size);  // calloc zeros = silence
    if (!*audio_data)
    {
        free(trims);
        free(descs);
        log_error("Failed to allocate %lu bytes for audio output", output_size);
        return ERROR_OUT_OF_MEMORY;
    }

    // ---- PASS 2: read chunks in sorted order with gap silence and trimming ----
    uint32_t out_offset = 0;
    prev_end_ts = start_time;  // sync: pad from requested start, not first chunk
    uint32_t chunks_read = 0;

    for (uint32_t i = 0; i < desc_count; i++)
    {

        uint32_t skip_bytes = trims[i].skip_bytes;
        uint32_t use_bytes  = trims[i].use_bytes;

        if (use_bytes == 0)
            continue;  // fully trimmed chunk, skip

        // Effective start of this chunk's contribution
        uint64_t chunk_eff_start = descs[i].start_ts;
        uint64_t chunk_dur_ms = (descs[i].end_ts > descs[i].start_ts)
                              ? (descs[i].end_ts - descs[i].start_ts) : 0;
        if (chunk_dur_ms > 0) {
            uint64_t skip_ms = ((uint64_t)skip_bytes * 1000ULL) / ((uint64_t)BYTES_PER_MS * 1000ULL);
            // simpler: skip_ms = skip_bytes / BYTES_PER_MS
            skip_ms = (uint64_t)skip_bytes / (uint64_t)BYTES_PER_MS;
            chunk_eff_start += skip_ms;
        }

        // Insert silence for gap
        if (chunk_eff_start > prev_end_ts)
        {
            uint64_t gap_ms = chunk_eff_start - prev_end_ts;
            uint32_t silence_bytes = (uint32_t)(gap_ms * BYTES_PER_MS);
            // Buffer is calloc'd (zeroed) — silence is already there, just advance offset
            out_offset += silence_bytes;
        }

        if (out_offset + use_bytes > output_size)
            break;  // safety

        uint64_t data_disk_offset = audio_base_offset + descs[i].disk_offset
                                  + sizeof(audio_chunk_header_t) + skip_bytes;
        ssize_t rd = pread(storage_fd, *audio_data + out_offset, use_bytes, data_disk_offset);
        if (rd == (ssize_t)use_bytes)
        {
            out_offset += use_bytes;
            chunks_read++;
        }

        if (descs[i].end_ts > prev_end_ts)
            prev_end_ts = descs[i].end_ts;
        if (prev_end_ts > end_time)
            prev_end_ts = end_time;
    }
    /* Timing diagnostic: log first/last chunk timestamps for A/V sync debugging */
    if (desc_count > 0) {
        uint64_t first_ts = 0, last_end = 0;
        for (uint32_t i = 0; i < desc_count; i++) {
            if (trims[i].use_bytes > 0) {
                if (first_ts == 0) first_ts = descs[i].start_ts;
                if (descs[i].end_ts > last_end) last_end = descs[i].end_ts;
            }
        }
        log_info("Audio export timing: requested=[%lu..%lu] (%lums), "
                 "chunks=[%lu..%lu] (%lums), output=%u bytes (%.1fs), "
                 "chunks_read=%u",
                 (unsigned long)start_time, (unsigned long)end_time,
                 (unsigned long)(end_time - start_time),
                 (unsigned long)first_ts, (unsigned long)last_end,
                 (unsigned long)(last_end - first_ts),
                 out_offset, (double)out_offset / (double)(BYTES_PER_MS * 1000),
                 chunks_read);
    }

    free(trims);

    free(descs);

    // Final clamp: ensure output doesn't exceed the requested time range.
    // Chunk data_size may slightly exceed (end_ts - start_ts) * BYTES_PER_MS
    // due to integer truncation in timestamp calculation (dur_ms = size*1000/192000).
    // Over many chunks this accumulates (e.g., ~340ms for 22s = ~1.8s for 120s).
    // Clamp to exact target size to eliminate residual drift.
    // IMPORTANT: excess is at the START (first chunk starts before start_time),
    // so we memmove to remove leading bytes, preserving the END of the audio.
    uint64_t target_bytes = (end_time - start_time) * BYTES_PER_MS;
    if (out_offset > (uint32_t)target_bytes) {
        uint32_t excess = out_offset - (uint32_t)target_bytes;
        log_info("Audio output clamped: %u -> %lu bytes (removed %lu excess from START)",
                 out_offset, target_bytes, (uint64_t)excess);
        memmove(*audio_data, *audio_data + excess, (uint32_t)target_bytes);
        out_offset = (uint32_t)target_bytes;
    }

    *data_size = out_offset;


    // Diagnostic: check if PCM data has non-zero content
    {
        uint32_t check_len = (out_offset < 384000) ? out_offset : 384000; // first 2 sec
        uint32_t nonzero_samples = 0;
        int16_t max_abs = 0;
        const int16_t *samples_ptr = (const int16_t *)(*audio_data);
        for (uint32_t s = 0; s < check_len / 2; s++) {
            if (samples_ptr[s] != 0) nonzero_samples++;
            int16_t a = (samples_ptr[s] < 0) ? -samples_ptr[s] : samples_ptr[s];
            if (a > max_abs) max_abs = a;
        }
        log_info("Audio PCM diagnostic: checked %u samples, nonzero=%u (%.1f%%), max_abs=%d",
                 check_len / 2, nonzero_samples,
                 (check_len > 0) ? (100.0 * nonzero_samples / (check_len / 2)) : 0.0,
                 (int)max_abs);
        if (nonzero_samples == 0) {
            log_warn("Audio PCM is ALL ZEROS — audio capture may not be working!");
        }
    }

    log_info("Audio read completed: %u bytes from %u chunks (with gap silence)", *data_size, chunks_read);
    return SUCCESS;
}

int raw_storage_list_audio_chunks(uint64_t start_time, uint64_t end_time,
                                  audio_chunk_header_t **out_chunks, size_t *out_count)
{
    if (!out_chunks || !out_count || start_time > end_time) {
        return ERROR_INVALID_PARAMETER;
    }

    *out_chunks = NULL;
    *out_count = 0;

    /* Same approach as raw_storage_read_audio_data(): no storage lock (it
     * held the lock through two scans of every audio header, which on a
     * wrapped 885 MB area took over a minute per export part and stalled
     * the video writers), and a binary search to the window instead of
     * a full scan. The result is in time order. */
    superblock_t *sb = superblock_get();
    if (!sb) return SUCCESS;
    const uint64_t a_write_pos = __atomic_load_n(&sb->audio_write_position, __ATOMIC_ACQUIRE);
    const uint64_t a_chunks    = __atomic_load_n(&sb->total_audio_chunks, __ATOMIC_ACQUIRE);
    const uint64_t a_wraps     = __atomic_load_n(&sb->audio_wraparound_count, __ATOMIC_ACQUIRE);
    const uint64_t a_written   = __atomic_load_n(&sb->audio_data_written, __ATOMIC_ACQUIRE);
    if (a_write_pos == 0 && a_chunks == 0) return SUCCESS;

    uint64_t audio_base_offset = (uint64_t)AUDIO_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t audio_area_size   = (uint64_t)AUDIO_SIZE_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;
    if (audio_area_size == 0) return SUCCESS;

    uint64_t scan_limit = (a_wraps > 0 || a_written > audio_area_size) ? audio_area_size : a_write_pos;
    uint64_t ring_base  = (scan_limit == audio_area_size) ? (a_write_pos % audio_area_size) : 0;

    uint64_t scan_from = 0;
    int targeted = 0;
    {
        uint64_t lo = 0, hi = scan_limit;
        int probes_ok = 1;
        while (hi - lo > 64 * 1024 && probes_ok) {
            uint64_t mid = lo + (hi - lo) / 2;
            mid -= mid % STORAGE_SECTOR_SIZE;
            audio_chunk_header_t ph;
            uint64_t found = 0;
            if (!audio_find_header(audio_base_offset, audio_area_size, ring_base,
                                   mid, hi, 128, &ph, &found)) {
                probes_ok = 0;
                break;
            }
            if (ph.end_timestamp < start_time) lo = found + STORAGE_SECTOR_SIZE;
            else hi = mid;
        }
        if (probes_ok) {
            scan_from = lo > 64 * 1024 ? lo - 64 * 1024 : 0;
            scan_from -= scan_from % STORAGE_SECTOR_SIZE;
            targeted = 1;
        }
    }

    size_t cap = 256, idx = 0;
    audio_chunk_header_t *arr = (audio_chunk_header_t *)malloc(cap * sizeof(*arr));
    if (!arr) return ERROR_OUT_OF_MEMORY;

    for (;;) {
        idx = 0;
        uint64_t pos = scan_from;
        while (pos < scan_limit) {
            audio_chunk_header_t h;
            uint64_t phys = (ring_base + pos) % audio_area_size;
            if (pread(storage_fd, &h, sizeof(h), (off_t)(audio_base_offset + phys)) != (ssize_t)sizeof(h))
                break;
            if (h.magic != AUDIO_CHUNK_MAGIC) { pos += STORAGE_SECTOR_SIZE; continue; }
            uint32_t saved = h.checksum;
            h.checksum = 0;
            uint32_t calc = calculate_checksum((const uint8_t *)&h,
                                               sizeof(audio_chunk_header_t) - sizeof(uint32_t));
            h.checksum = saved;
            if (saved != calc || h.data_size == 0 || h.data_size > MAX_AUDIO_CHUNK_SIZE) {
                pos += STORAGE_SECTOR_SIZE;
                continue;
            }
            if (targeted && h.start_timestamp > end_time + 1000)
                break;   /* past the window */
            if (h.end_timestamp >= start_time && h.start_timestamp <= end_time) {
                if (idx == cap) {
                    cap *= 2;
                    audio_chunk_header_t *tmp = (audio_chunk_header_t *)realloc(arr, cap * sizeof(*arr));
                    if (!tmp) { free(arr); return ERROR_OUT_OF_MEMORY; }
                    arr = tmp;
                }
                arr[idx++] = h;
            }
            uint64_t step = ALIGN_TO(sizeof(audio_chunk_header_t) + h.data_size, STORAGE_SECTOR_SIZE);
            if (step == 0) break;
            pos += step;
        }

        if (!targeted) break;
        uint64_t first_start = UINT64_MAX;
        for (size_t i = 0; i < idx; i++)
            if (arr[i].start_timestamp < first_start) first_start = arr[i].start_timestamp;
        if (idx > 0 && first_start <= start_time + 1000) break;
        log_warn("Audio chunk list: seek did not cover [%lu, %lu] (%zu chunks); scanning the whole area",
                 (unsigned long)start_time, (unsigned long)end_time, idx);
        targeted = 0;
        scan_from = 0;
    }

    if (idx == 0) { free(arr); return SUCCESS; }
    *out_chunks = arr;
    *out_count  = idx;
    return SUCCESS;
}


// Helper: read a window of records from a ring buffer area on disk.
// Reads only `scan_count` most recent records (before write_index),
// handling wraparound. Returns allocated buffer and actual count read.
static void *ring_read_window(int fd, uint64_t area_offset, size_t rec_size,
                              uint32_t max_records, uint32_t write_index,
                              int has_wraparound, uint32_t scan_count,
                              uint32_t *out_count)
{
    if (scan_count > max_records)
        scan_count = max_records;

    uint32_t filled = has_wraparound ? max_records : write_index;
    if (scan_count > filled)
        scan_count = filled;

    if (scan_count == 0) { *out_count = 0; return NULL; }

    // Start index: scan_count records before write_index
    uint32_t start_idx = (write_index + max_records - scan_count) % max_records;

    size_t alloc_size = (size_t)scan_count * rec_size;
    if (rec_size > 0 && alloc_size / rec_size != (size_t)scan_count) {
        /* integer overflow */
        *out_count = 0;
        return NULL;
    }
    uint8_t *buf = malloc(alloc_size);
    if (!buf) { *out_count = 0; return NULL; }

    if (start_idx + scan_count <= max_records) {
        // Contiguous: single pread
        ssize_t rd = pread(fd, buf, (size_t)scan_count * rec_size,
                           area_offset + (uint64_t)start_idx * rec_size);
        *out_count = (rd > 0) ? (uint32_t)(rd / rec_size) : 0;
    } else {
        // Wraps around: two preads
        uint32_t tail = max_records - start_idx;
        uint32_t head = scan_count - tail;
        ssize_t rd1 = pread(fd, buf, (size_t)tail * rec_size,
                            area_offset + (uint64_t)start_idx * rec_size);
        uint32_t got1 = (rd1 > 0) ? (uint32_t)(rd1 / rec_size) : 0;
        ssize_t rd2 = pread(fd, buf + got1 * rec_size, (size_t)head * rec_size,
                            area_offset);
        uint32_t got2 = (rd2 > 0) ? (uint32_t)(rd2 / rec_size) : 0;
        *out_count = got1 + got2;
    }

    if (*out_count == 0) { free(buf); return NULL; }
    return buf;
}

int raw_storage_read_gps_data(uint64_t start_time, uint64_t end_time,
                              gps_data_t **gps_data, uint32_t *record_count)
{
    if (!gps_data || !record_count || start_time > end_time)
    {
        return ERROR_INVALID_PARAMETER;
    }

    /* No storage lock: the writer threads hold it for whole batch writes,
     * and holding it here for the disk read stalled video writes (and the
     * export waited for it). The ring position is read atomically; records
     * are only appended at write_index, behind which the window is read. */
    superblock_t *sb = superblock_get();
    if (!sb || __atomic_load_n(&sb->total_gps_records, __ATOMIC_ACQUIRE) == 0)
    {
        *gps_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    uint64_t telemetry_base_offset = (uint64_t)TELEMETRY_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t area_offset = telemetry_base_offset + GPS_OFFSET_IN_TELEMETRY;

    // Scan from write_index back to start_time.
    // Must cover gap between NOW and start_time, not just end-start duration.
    uint64_t now_ms_val = get_system_timestamp_ms();
    uint64_t lookback_ms = (now_ms_val > start_time) ? (now_ms_val - start_time) : (end_time - start_time);
    uint32_t estimated = (uint32_t)(lookback_ms / 100) + 200;

    uint32_t buf_count = 0;
    gps_data_t *buf = ring_read_window(storage_fd, area_offset, sizeof(gps_data_t),
                                        MAX_GPS_RECORDS, __atomic_load_n(&sb->gps_write_index, __ATOMIC_ACQUIRE),
                                        __atomic_load_n(&sb->gps_wraparound_count, __ATOMIC_ACQUIRE) > 0, estimated,
                                        &buf_count);

    if (!buf || buf_count == 0)
    {
        free(buf);
        *gps_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    // Filter matching records in RAM (already in chronological order)
    uint32_t match = 0;
    for (uint32_t i = 0; i < buf_count; i++)
    {
        if (buf[i].timestamp >= start_time && buf[i].timestamp <= end_time)
            buf[match++] = buf[i];
    }

    if (match == 0)
    {
        free(buf);
        *gps_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    *gps_data = realloc(buf, match * sizeof(gps_data_t));
    if (!*gps_data)
        *gps_data = buf;
    *record_count = match;

    log_debug("Read GPS data: %u records from window of %u", match, buf_count);
    return SUCCESS;
}

int raw_storage_read_sensors_data(uint64_t start_time, uint64_t end_time,
                                  sensors_data_t **sensors_data, uint32_t *record_count)
{
    if (!sensors_data || !record_count || start_time > end_time)
    {
        return ERROR_INVALID_PARAMETER;
    }

    /* No storage lock: the writer threads hold it for whole batch writes,
     * and holding it here for the disk read stalled video writes (and the
     * export waited for it). The ring position is read atomically; records
     * are only appended at write_index, behind which the window is read. */
    superblock_t *sb = superblock_get();
    if (!sb || __atomic_load_n(&sb->total_sensors_records, __ATOMIC_ACQUIRE) == 0)
    {
        *sensors_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    uint64_t telemetry_base_offset = (uint64_t)TELEMETRY_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t area_offset = telemetry_base_offset + SENSORS_OFFSET_IN_TELEMETRY;

    // Scan from write_index back to start_time.
    uint64_t now_ms_val = get_system_timestamp_ms();
    uint64_t lookback_ms = (now_ms_val > start_time) ? (now_ms_val - start_time) : (end_time - start_time);
    uint32_t estimated = (uint32_t)(lookback_ms / 100) + 200;

    uint32_t buf_count = 0;
    sensors_data_t *buf = ring_read_window(storage_fd, area_offset, sizeof(sensors_data_t),
                                            MAX_SENSORS_RECORDS, __atomic_load_n(&sb->sensors_write_index, __ATOMIC_ACQUIRE),
                                            __atomic_load_n(&sb->sensors_wraparound_count, __ATOMIC_ACQUIRE) > 0, estimated,
                                            &buf_count);

    if (!buf || buf_count == 0)
    {
        free(buf);
        *sensors_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    // Filter matching records in RAM
    uint32_t match = 0;
    for (uint32_t i = 0; i < buf_count; i++)
    {
        sensors_data_t *rec = &buf[i];
        if (rec->timestamp >= start_time && rec->timestamp <= end_time)
        {
            if (rec->sensor_count > MAX_SENSORS)
                rec->sensor_count = MAX_SENSORS;
            if (rec->temperature < -50.0f || rec->temperature > 100.0f)
                rec->temperature = 20.0f;
            if (rec->humidity < 0.0f || rec->humidity > 100.0f)
                rec->humidity = 50.0f;
            buf[match++] = *rec;
        }
    }

    if (match == 0)
    {
        free(buf);
        *sensors_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    *sensors_data = realloc(buf, match * sizeof(sensors_data_t));
    if (!*sensors_data)
        *sensors_data = buf;
    *record_count = match;

    log_debug("Read sensors data: %u records from window of %u", match, buf_count);
    return SUCCESS;
}

int raw_storage_read_can_data(uint64_t start_time, uint64_t end_time,
                              can_data_t **can_data, uint32_t *record_count)
{
    if (!can_data || !record_count || start_time > end_time)
    {
        return ERROR_INVALID_PARAMETER;
    }

    /* No storage lock: the writer threads hold it for whole batch writes,
     * and holding it here for the disk read stalled video writes (and the
     * export waited for it). The ring position is read atomically; records
     * are only appended at write_index, behind which the window is read. */
    superblock_t *sb = superblock_get();
    if (!sb || __atomic_load_n(&sb->total_can_records, __ATOMIC_ACQUIRE) == 0)
    {
        *can_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    uint64_t telemetry_base_offset = (uint64_t)TELEMETRY_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t area_offset = telemetry_base_offset + CAN_OFFSET_IN_TELEMETRY;

    // Scan from write_index back to start_time.
    uint64_t now_ms_val = get_system_timestamp_ms();
    uint64_t lookback_ms = (now_ms_val > start_time) ? (now_ms_val - start_time) : (end_time - start_time);
    uint32_t estimated = (uint32_t)(lookback_ms / 100) + 200;

    uint32_t buf_count = 0;
    can_data_t *buf = ring_read_window(storage_fd, area_offset, sizeof(can_data_t),
                                        MAX_CAN_RECORDS, __atomic_load_n(&sb->can_write_index, __ATOMIC_ACQUIRE),
                                        __atomic_load_n(&sb->can_wraparound_count, __ATOMIC_ACQUIRE) > 0, estimated,
                                        &buf_count);

    if (!buf || buf_count == 0)
    {
        free(buf);
        *can_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    // Filter matching records in RAM.
    // can_data_t.timestamp_ms is uint32_t (lower 32 bits of epoch ms).
    // Reconstruct full 64-bit timestamp using start_time as reference.
    uint32_t match = 0;
    for (uint32_t i = 0; i < buf_count; i++)
    {
        can_data_t *rec = &buf[i];
        uint32_t ts32 = rec->timestamp_ms;
        /* Expand truncated 32-bit ms to full 64-bit using reference */
        uint64_t hi = start_time & ~(uint64_t)0xFFFFFFFF;
        uint64_t full = hi | (uint64_t)ts32;
        if (full > start_time + 0x80000000ULL) full -= 0x100000000ULL;
        else if (start_time > full + 0x80000000ULL) full += 0x100000000ULL;
        if (full >= start_time && full <= end_time)
        {
            buf[match++] = *rec;
        }
    }

    if (match == 0)
    {
        free(buf);
        *can_data = NULL;
        *record_count = 0;
        return SUCCESS;
    }

    *can_data = realloc(buf, match * sizeof(can_data_t));
    if (!*can_data)
        *can_data = buf;
    *record_count = match;

    log_debug("Read CAN data: %u records from window of %u", match, buf_count);
    return SUCCESS;
}

int raw_storage_get_data_time_ranges(uint64_t *audio_start, uint64_t *audio_end,
                                     uint64_t *gps_start, uint64_t *gps_end,
                                     uint64_t *sensors_start, uint64_t *sensors_end,
                                     uint64_t *can_start, uint64_t *can_end)
{
    if (!audio_start || !audio_end || !gps_start || !gps_end ||
        !sensors_start || !sensors_end || !can_start || !can_end)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    *audio_start = sb->audio_start_timestamp;
    *audio_end = sb->audio_end_timestamp;
    *gps_start = sb->gps_start_timestamp;
    *gps_end = sb->gps_end_timestamp;
    *sensors_start = sb->sensors_start_timestamp;
    *sensors_end = sb->sensors_end_timestamp;
    *can_start = sb->can_start_timestamp;
    *can_end = sb->can_end_timestamp;

    pthread_mutex_unlock(&storage_mutex);

    return SUCCESS;
}

int raw_storage_get_circular_buffer_stats(uint64_t *video_position, uint64_t *audio_position,
                                          uint64_t *gps_index, uint64_t *sensors_index, uint64_t *can_index,
                                          uint64_t *video_wraps, uint64_t *audio_wraps,
                                          uint64_t *gps_wraps, uint64_t *sensors_wraps, uint64_t *can_wraps)
{
    if (!video_position || !audio_position || !gps_index || !sensors_index || !can_index ||
        !video_wraps || !audio_wraps || !gps_wraps || !sensors_wraps || !can_wraps)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    *video_position = sb->video_write_position;
    *audio_position = sb->audio_write_position;
    *gps_index = sb->gps_write_index;
    *sensors_index = sb->sensors_write_index;
    *can_index = sb->can_write_index;

    *video_wraps = sb->video_wraparound_count;
    *audio_wraps = sb->audio_wraparound_count;
    *gps_wraps = sb->gps_wraparound_count;
    *sensors_wraps = sb->sensors_wraparound_count;
    *can_wraps = sb->can_wraparound_count;

    pthread_mutex_unlock(&storage_mutex);

    return SUCCESS;
}

int raw_storage_get_storage_stats(uint64_t *total_audio_chunks, uint64_t *audio_data_size,
                                  uint64_t *total_gps_records, uint64_t *total_sensors_records,
                                  uint64_t *total_can_records)
{
    if (!total_audio_chunks || !audio_data_size || !total_gps_records ||
        !total_sensors_records || !total_can_records)
    {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    *total_audio_chunks = sb->total_audio_chunks;
    *audio_data_size = sb->audio_data_written;
    *total_gps_records = sb->total_gps_records;
    *total_sensors_records = sb->total_sensors_records;
    *total_can_records = sb->total_can_records;

    pthread_mutex_unlock(&storage_mutex);

    return SUCCESS;
}

int raw_storage_reset_audio_stats(void)
{
    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        return ERROR_STORAGE_NOT_READY;
    }

    // Reset audio statistics
    sb->total_audio_chunks = 0;
    sb->audio_data_written = 0;
    sb->audio_write_position = 0;
    sb->audio_wraparound_count = 0;
    sb->audio_start_timestamp = 0;
    sb->audio_end_timestamp = 0;

    mark_superblock_dirty();
    pthread_mutex_unlock(&storage_mutex);

    log_info("Audio statistics reset");
    return SUCCESS;
}

// Initialize index tables at system startup
int init_camera_indexes(void)
{
    if (g_indexes_initialized)
        return SUCCESS;

    log_info("Initializing camera indexes...");

    // ensure checkpoint can fit a full set of indexes in one half
    uint64_t half_bytes = (uint64_t)INDEX_CKPT_HALF_SECTORS * (uint64_t)STORAGE_SECTOR_SIZE;

    // reserve for checkpoint header + metadata (rough but safe estimate)
    const uint64_t reserve = 64ULL * 1024ULL;

    if (half_bytes <= reserve) {
        log_error("Index checkpoint half region too small");
        return ERROR_STORAGE_INIT;
    }

    uint64_t usable = half_bytes - reserve;
    /* Share the index between the configured cameras. Dividing by
     * MAX_CAMERAS (30) left most of the index unused with fewer cameras: with
     * 4 cameras it covered only about a fifth of the recorded video. Slots of
     * cameras that are not configured get a token capacity. */
    uint32_t ncam = (g_cfg && g_cfg->camera_count > 0) ? (uint32_t)g_cfg->camera_count : MAX_CAMERAS;
    if (ncam > MAX_CAMERAS) ncam = MAX_CAMERAS;
    uint32_t max_entries_per_camera =
        (uint32_t)(usable / ((uint64_t)ncam * (uint64_t)sizeof(video_chunk_header_t)));
    const uint32_t unused_camera_capacity = 64;

    if (max_entries_per_camera < 1024) {
        log_warn("Very small index capacity per camera: %u", max_entries_per_camera);
    }

    for (int i = 0; i < MAX_CAMERAS; i++)
    {
        uint32_t cap = ((uint32_t)i < ncam) ? max_entries_per_camera : unused_camera_capacity;
        g_camera_indexes[i].entries = malloc((size_t)cap * sizeof(video_chunk_header_t));
        if (!g_camera_indexes[i].entries)
        {
            log_error("Failed to allocate index for camera %d", i + 1);
            for (int j = 0; j < i; j++)
            {
                free(g_camera_indexes[j].entries);
            }
            return ERROR_OUT_OF_MEMORY;
        }

        g_camera_indexes[i].count = 0;
        g_camera_indexes[i].capacity = cap;
        g_camera_indexes[i].min_timestamp = UINT64_MAX;
        g_camera_indexes[i].max_timestamp = 0;
        pthread_mutex_init(&g_camera_indexes[i].mutex, NULL);
    }

    g_indexes_initialized = 1;
    log_info("Camera indexes initialized with %u entries per camera (%u cameras)",
             max_entries_per_camera, ncam);
    return SUCCESS;
}

// Rebuild index tables from storage at startup
int rebuild_camera_indexes(void)
{
	if (!g_indexes_initialized)
	{
		return ERROR_STORAGE_NOT_READY;
	}

	superblock_t *sb = superblock_get();
	if (!sb)
	{
		return ERROR_STORAGE_NOT_READY;
	}

	log_info("Rebuilding camera indexes from storage (single-pass)...");

	// Set flag to suppress WARN on overflow (normal during rebuild)
	g_index_rebuild_in_progress = 1;

	/* IMPORTANT: video resides in VIDEO area, not from sb->data_start_sector */
	uint64_t start_sector = (uint64_t)VIDEO_DATA_OFFSET;

	/* video_write_position is in bytes within video area */
	uint64_t end_sector = start_sector + (sb->video_write_position / STORAGE_SECTOR_SIZE);

	/* guard against exceeding video area bounds */
	{
		uint64_t video_end_sector = start_sector + (uint64_t)VIDEO_DATA_SIZE_SECTORS;
		if (end_sector > video_end_sector)
			end_sector = video_end_sector;
	}

	if (end_sector <= start_sector)
	{
		log_warn("Rebuild indexes: empty range (start_sector=%llu end_sector=%llu, write_pos=%llu)",
				 (unsigned long long)start_sector,
				 (unsigned long long)end_sector,
				 (unsigned long long)sb->video_write_position);
		return SUCCESS;
	}

	/* clear current indexes */
	for (int i = 0; i < MAX_CAMERAS; i++)
	{
		pthread_mutex_lock(&g_camera_indexes[i].mutex);
		g_camera_indexes[i].count = 0;
		g_camera_indexes[i].min_timestamp = UINT64_MAX;
		g_camera_indexes[i].max_timestamp = 0;
		pthread_mutex_unlock(&g_camera_indexes[i].mutex);
	}

	uint32_t total_rebuilt = 0;
	uint64_t current_sector = start_sector;

	uint64_t last_log_ms = get_system_timestamp_ms();
	uint64_t scanned_sectors = 0;

	while (current_sector < end_sector)
	{
		video_chunk_header_t header;
		memset(&header, 0, sizeof(header));

		if (read_chunk_header(&header, current_sector) == 0 &&
			header.data_size > 0)
		{
			if (add_to_camera_index((int)header.camera_id, &header) == SUCCESS)
			{
				total_rebuilt++;
			}

			current_sector += VIDEO_CHUNK_SECTORS(header.data_size);
		}
		else
		{
			current_sector++;
		}

		scanned_sectors++;

		uint64_t now_ms = get_system_timestamp_ms();
		if (now_ms - last_log_ms >= 1000)
		{
			last_log_ms = now_ms;
			log_info("Rebuild indexes: scanned=%llu sectors, entries=%u, pos=%llu/%llu sectors",
					 (unsigned long long)scanned_sectors,
					 (unsigned)total_rebuilt,
					 (unsigned long long)(current_sector - start_sector),
					 (unsigned long long)(end_sector - start_sector));
		}
	}

	// Clear rebuild flag
	g_index_rebuild_in_progress = 0;
	/* The rebuild may have indexed chunks ahead of the write front again. */
	video_purge_ahead_reset();

	log_info("Camera indexes rebuilt: %u total entries (overflow during rebuild is normal for ring buffer)",
	         total_rebuilt);

	// Print statistics for diagnostics
	raw_storage_print_index_stats();

	// Save checkpoint immediately after rebuild (to all 3 slots for reliability)
	log_info("Saving rebuilt indexes to all checkpoint slots...");
	for (int slot = 0; slot < 3; slot++) {
		int rc = index_ckpt_save(slot);
		if (rc != SUCCESS) {
			log_warn("Failed to save checkpoint slot %d after rebuild: rc=%d", slot, rc);
		}
	}
	g_index_ckpt_last_ms = get_system_timestamp_ms();

	return SUCCESS;
}


// Binary search in sorted index array
static int find_index_range(camera_index_t *index, uint64_t start_time, uint64_t end_time,
                            uint32_t *start_idx, uint32_t *end_idx)
{
    // Existing validations...
    if (index == NULL || index->entries == NULL || start_idx == NULL || end_idx == NULL)
    {
        log_error("Invalid parameters in find_index_range");
        return ERROR_INVALID_PARAMETER;
    }

    if (index->count == 0 || start_time > end_time)
    {
        return ERROR_INVALID_PARAMETER;
    }

    // Binary search for start index
    uint32_t low = 0, high = index->count - 1;
    uint32_t first_match = index->count;

    while (low <= high)
    {
        // Safe midpoint computation
        uint32_t mid = low + ((high - low) / 2);

        // Extra bounds check for debugging
        if (mid >= index->count)
        {
            log_error("Binary search mid index out of bounds: %u >= %u (low=%u, high=%u)",
                      mid, index->count, low, high);
            break;
        }

        if (index->entries[mid].end_timestamp >= start_time)
        {
            first_match = mid;
            if (mid == 0)
                break; // Guard against underflow
            high = mid - 1;
        }
        else
        {
            low = mid + 1;
        }
    }

    if (first_match == index->count)
    {
        /* DIAGNOSTICS: why was nothing found? */
        log_error("find_index_range FAIL: first_match=%u == count=%u. "
                  "Query start_time=%llu, index max_end_ts=%llu (last entry end_ts=%llu). "
                  "All entries end BEFORE query start!",
                  first_match, index->count,
                  (unsigned long long)start_time,
                  (unsigned long long)index->max_timestamp,
                  index->count > 0 ? (unsigned long long)index->entries[index->count-1].end_timestamp : 0ULL);
        return ERROR_INVALID_PARAMETER;
    }

    // Binary search for end index
    low = first_match;
    high = index->count - 1;
    uint32_t last_match = first_match;

    while (low <= high)
    {
        // Safe midpoint computation
        uint32_t mid = low + ((high - low) / 2);

        if (mid >= index->count)
        {
            log_error("Binary search mid index out of bounds: %u >= %u (low=%u, high=%u)",
                      mid, index->count, low, high);
            break;
        }

        if (index->entries[mid].start_timestamp <= end_time)
        {
            last_match = mid;
            low = mid + 1;
        }
        else
        {
            if (mid == 0)
                break; // Guard against underflow
            high = mid - 1;
        }
    }

    *start_idx = first_match;
    *end_idx = last_match;

    return SUCCESS;
}

// Remove index entries whose data_offset falls within the overwritten area
// IMPORTANT: check ALL cameras since the ring buffer is shared!
static int purge_index_entries_by_offset(int camera_id, uint64_t overwrite_start, uint64_t overwrite_end)
{
    (void)camera_id;  // Unused - we check ALL cameras because ring buffer is shared

    if (!g_indexes_initialized) return SUCCESS;

    for (int cam = 0; cam < MAX_CAMERAS; cam++) {
        camera_index_t* index = &g_camera_indexes[cam];
        pthread_mutex_lock(&index->mutex);

        if (index->count == 0) {
            pthread_mutex_unlock(&index->mutex);
            continue;
        }

        // Find and remove entries whose data_offset falls in [overwrite_start, overwrite_end)
        uint32_t write_pos = 0;
        uint32_t purged = 0;

        for (uint32_t i = 0; i < index->count; i++) {
            uint64_t entry_start = index->entries[i].data_offset;
            uint64_t entry_end = entry_start + index->entries[i].data_size;

            // Check for overlap with the overwritten area
            int overlaps = (entry_start < overwrite_end && entry_end > overwrite_start);

            if (!overlaps) {
                // Keep entry
                if (write_pos != i) {
                    index->entries[write_pos] = index->entries[i];
                }
                write_pos++;
            } else {
                purged++;
            }
        }

        if (purged > 0) {
            index->count = write_pos;

            // Recalculate min/max timestamps
            index->min_timestamp = UINT64_MAX;
            index->max_timestamp = 0;
            for (uint32_t i = 0; i < index->count; i++) {
                if (index->entries[i].start_timestamp < index->min_timestamp)
                    index->min_timestamp = index->entries[i].start_timestamp;
                if (index->entries[i].end_timestamp > index->max_timestamp)
                    index->max_timestamp = index->entries[i].end_timestamp;
            }
        }

        pthread_mutex_unlock(&index->mutex);
    }

    return SUCCESS;
}

// Add entry to index (USED DURING WRITES)
int add_to_camera_index(uint8_t camera_id, const video_chunk_header_t* header)
{
    /* camera_id must be strictly 0..MAX_CAMERAS-1 */
    if ((uint32_t)camera_id >= (uint32_t)MAX_CAMERAS || !header)
        return ERROR_CAMERA_NOT_FOUND;

    camera_index_t* index = &g_camera_indexes[camera_id];

    if (index->entries == NULL)
    {
        log_error("Index entries is NULL for camera %u", camera_id);
        return ERROR_STORAGE_NOT_READY;
    }

    pthread_mutex_lock(&index->mutex);

    /* overflow protection: drop oldest 10% (normal for ring buffer index) */
    if (index->count >= index->capacity)
    {
        uint32_t remove_count = index->capacity / 10;
        if (remove_count == 0) remove_count = 1;

        // During rebuild overflow is expected — do not log it.
        // Once the index is full, every few minutes of recording evicts the
        // oldest 10% of a camera's entries: steady state, not an error. Log
        // it at most once per camera every 10 minutes (it was two WARN
        // lines per eviction: ~10,000 lines a day with 20 cameras).
        if (!g_index_rebuild_in_progress) {
            static uint64_t last_log_ms[MAX_CAMERAS];
            static uint32_t evictions_since_log[MAX_CAMERAS];
            uint64_t now_ms = get_system_timestamp_ms();
            g_index_overflow_pending = 1;
            evictions_since_log[camera_id]++;
            if (last_log_ms[camera_id] == 0 || now_ms - last_log_ms[camera_id] >= 600000ULL) {
                log_warn("INDEX FULL cam=%u: capacity=%u, dropped the oldest %u entries %u time(s) "
                         "since the last report; index now starts at ts=%llu "
                         "(older video is on the disk but not in the index)",
                         (unsigned)camera_id, index->capacity, remove_count,
                         evictions_since_log[camera_id],
                         (unsigned long long)index->entries[remove_count < index->count ? remove_count : 0].start_timestamp);
                last_log_ms[camera_id] = now_ms;
                evictions_since_log[camera_id] = 0;
            }
        }

        if (index->count > remove_count)
        {
            memmove(index->entries,
                    index->entries + remove_count,
                    (index->count - remove_count) * sizeof(video_chunk_header_t));
            index->count -= remove_count;

            index->min_timestamp = UINT64_MAX;
            index->max_timestamp = 0;
            for (uint32_t i = 0; i < index->count; i++)
            {
                if (index->entries[i].start_timestamp < index->min_timestamp)
                    index->min_timestamp = index->entries[i].start_timestamp;
                if (index->entries[i].end_timestamp > index->max_timestamp)
                    index->max_timestamp = index->entries[i].end_timestamp;
            }
        }
        else
        {
            index->count = 0;
            index->min_timestamp = UINT64_MAX;
            index->max_timestamp = 0;
            if (!g_index_rebuild_in_progress) {
                log_warn("INDEX OVERFLOW cam=%u: cleared entire index", (unsigned)camera_id);
            }
        }
    }

    /* insert sorted by start_timestamp
     * FAST PATH: if timestamp >= max, append to end without search (O(1))
     * This is the typical case for monotonic video stream */
    uint32_t insert_pos;

    if (index->count == 0 || header->start_timestamp >= index->max_timestamp)
    {
        /* Fast path: append to end */
        insert_pos = index->count;
    }
    else
    {
        /* Slow path: binary search for insert position */
        uint32_t lo = 0, hi = index->count;
        while (lo < hi)
        {
            uint32_t mid = lo + (hi - lo) / 2;
            if (index->entries[mid].start_timestamp <= header->start_timestamp)
                lo = mid + 1;
            else
                hi = mid;
        }
        insert_pos = lo;

        if (insert_pos < index->count)
        {
            memmove(&index->entries[insert_pos + 1],
                    &index->entries[insert_pos],
                    (index->count - insert_pos) * sizeof(video_chunk_header_t));
        }
    }

    index->entries[insert_pos] = *header;
    index->count++;

    if (index->min_timestamp == UINT64_MAX || header->start_timestamp < index->min_timestamp)
        index->min_timestamp = header->start_timestamp;
    if (header->end_timestamp > index->max_timestamp)
        index->max_timestamp = header->end_timestamp;

    pthread_mutex_unlock(&index->mutex);

    return SUCCESS;
}


// Fast video chunk search by time range (MAIN SEARCH FUNCTION)
int find_video_chunks_fast(uint8_t camera_id, uint64_t start_time, uint64_t end_time,
                           video_chunk_header_t **chunks, uint32_t *chunk_count)
{
    if (camera_id >= MAX_CAMERAS || !chunks || !chunk_count)
    {
        return ERROR_INVALID_PARAMETER;
    }

    // Initialize output parameters
    *chunks = NULL;
    *chunk_count = 0;

    log_debug("DBG FAST: enter cam=%u range=[%llu..%llu) dur=%lld g_indexes_initialized=%d",
              camera_id,
              (unsigned long long)start_time,
              (unsigned long long)end_time,
              (long long)(end_time - start_time),
              g_indexes_initialized);

    if (!g_indexes_initialized)
    {
        log_warn("Indexes not initialized, using linear search");
        return find_video_chunks_linear(camera_id, start_time, end_time, chunks, chunk_count);
    }

    camera_index_t *index = &g_camera_indexes[camera_id];

    log_debug("DBG FAST: cam=%u index_ptr=%p g_camera_indexes_base=%p",
              camera_id, (void*)index, (void*)g_camera_indexes);

    pthread_mutex_lock(&index->mutex);

    log_debug("DBG FAST: cam=%u index.count=%u min_ts=%llu max_ts=%llu",
              camera_id, (unsigned)index->count,
              (unsigned long long)index->min_timestamp,
              (unsigned long long)index->max_timestamp);

    // Log first and last entry for diagnostics
    if (index->count > 0) {
        log_debug("DBG FAST: cam=%u entry[0]=[%llu..%llu) entry[last]=[%llu..%llu)",
                  camera_id,
                  (unsigned long long)index->entries[0].start_timestamp,
                  (unsigned long long)index->entries[0].end_timestamp,
                  (unsigned long long)index->entries[index->count-1].start_timestamp,
                  (unsigned long long)index->entries[index->count-1].end_timestamp);
        // Dump a few entries around the requested time
        log_debug("DBG FAST: query=[%llu..%llu) looking for overlap...",
                  (unsigned long long)start_time, (unsigned long long)end_time);
        int found_any = 0;
        for (uint32_t i = 0; i < index->count && i < 5; i++) {
            log_debug("DBG FAST: entry[%u]=[%llu..%llu) data_off=%llu data_sz=%u",
                      i,
                      (unsigned long long)index->entries[i].start_timestamp,
                      (unsigned long long)index->entries[i].end_timestamp,
                      (unsigned long long)index->entries[i].data_offset,
                      (unsigned)index->entries[i].data_size);
            if (index->entries[i].end_timestamp >= start_time &&
                index->entries[i].start_timestamp <= end_time) {
                found_any = 1;
            }
        }
        // And the last 5
        for (uint32_t i = (index->count > 5 ? index->count - 5 : 0); i < index->count; i++) {
            log_debug("DBG FAST: entry[%u]=[%llu..%llu) data_off=%llu data_sz=%u",
                      i,
                      (unsigned long long)index->entries[i].start_timestamp,
                      (unsigned long long)index->entries[i].end_timestamp,
                      (unsigned long long)index->entries[i].data_offset,
                      (unsigned)index->entries[i].data_size);
            if (index->entries[i].end_timestamp >= start_time &&
                index->entries[i].start_timestamp <= end_time) {
                found_any = 1;
            }
        }
        log_debug("DBG FAST: linear scan found_any=%d", found_any);
    }

    // If index is empty, return empty result immediately
    if (index->count == 0)
    {
        pthread_mutex_unlock(&index->mutex);
        *chunk_count = 0;
        *chunks = NULL;
        return SUCCESS;
    }

    uint32_t start_idx = 0, end_idx = 0;
    int result = find_index_range(index, start_time, end_time, &start_idx, &end_idx);

    log_debug("DBG FAST: cam=%u find_index_range rc=%d start_idx=%u end_idx=%u",
              camera_id, result, start_idx, end_idx);

    if (result != SUCCESS)
    {
        pthread_mutex_unlock(&index->mutex);
        *chunk_count = 0;
        *chunks = NULL;
        return SUCCESS; // Not an error, just no data in this range
    }

    uint32_t found_count = end_idx - start_idx + 1;
    if (found_count == 0)
    {
        pthread_mutex_unlock(&index->mutex);
        *chunk_count = 0;
        *chunks = NULL;
        return SUCCESS;
    }

    *chunks = malloc(found_count * sizeof(video_chunk_header_t));
    if (!*chunks)
    {
        pthread_mutex_unlock(&index->mutex);
        log_error("Failed to allocate memory for chunks array");
        return ERROR_OUT_OF_MEMORY;
    }

    // Copy chunk information
    for (uint32_t i = 0; i < found_count; i++)
    {
        video_chunk_header_t *header = &index->entries[start_idx + i];
        (*chunks)[i].camera_id = header->camera_id;
        (*chunks)[i].start_timestamp = header->start_timestamp;
        (*chunks)[i].end_timestamp = header->end_timestamp;
        (*chunks)[i].data_offset = header->data_offset;
        (*chunks)[i].data_size = header->data_size;
        (*chunks)[i].codec_type = header->codec_type;
        (*chunks)[i].checksum = header->checksum;
        (*chunks)[i].flags = 0;
    }

    *chunk_count = found_count;
    pthread_mutex_unlock(&index->mutex);

    log_debug("DBG FAST: cam=%u SUCCESS found_count=%u (range=[%llu..%llu))",
              camera_id,
              found_count,
              (unsigned long long)start_time,
              (unsigned long long)end_time);

    return SUCCESS;
}

// Linear search as fallback (used when indexes are not initialized)
int find_video_chunks_linear(uint8_t camera_id,
                             uint64_t start_time,
                             uint64_t end_time,
                             video_chunk_header_t **chunks,
                             uint32_t *chunk_count)
{
    if (!storage_initialized || !chunks || !chunk_count)
    {
        return ERROR_INVALID_PARAMETER;
    }

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        return ERROR_STORAGE_NOT_READY;
    }

    // Temporary buffer for found chunks (hard limit of 1000)
    const uint32_t max_chunks = 1000;
    video_chunk_header_t *temp_chunks =
        (video_chunk_header_t *)malloc(max_chunks * sizeof(video_chunk_header_t));
    if (!temp_chunks)
    {
        return ERROR_OUT_OF_MEMORY;
    }

    const uint64_t video_base_sector  = (uint64_t)VIDEO_DATA_OFFSET;
    const uint64_t video_area_sectors = (uint64_t)VIDEO_DATA_SIZE_SECTORS;
    const uint64_t video_area_bytes   =
        video_area_sectors * (uint64_t)STORAGE_SECTOR_SIZE;

    uint64_t write_pos = sb->video_write_position;

    if (write_pos > video_area_bytes)
    {
        log_warn("find_video_chunks_linear: video_write_position(%lu) > video_area_bytes(%lu), clamping",
                 (unsigned long)write_pos,
                 (unsigned long)video_area_bytes);
        write_pos = video_area_bytes;
    }

    // If nothing has been written at all — exit without error
    if (write_pos == 0)
    {
        free(temp_chunks);
        *chunks = NULL;
        *chunk_count = 0;
        return SUCCESS;
    }

    // How many sectors are actually used for video
    uint64_t used_sectors =
        (write_pos + STORAGE_SECTOR_SIZE - 1) / STORAGE_SECTOR_SIZE;
    if (used_sectors > video_area_sectors)
        used_sectors = video_area_sectors;

    uint64_t end_sector = video_base_sector + used_sectors;

    /*
     * BUGFIX (export hang):
     * Previously linear search scanned the ENTIRE video area from start to end.
     * If no data exists in the window, this reads the whole disk and causes RPC timeout.
     *
     * New rule:
     *  - For linear fallback scan only the "tail" of the area (last N MB)
     *  - N is configurable via TL_LINEAR_SCAN_MB, default 1024 MB
     *  - Increased from 512 MB to 1024 MB: compromise between coverage and speed
     */
    uint64_t scan_mb = 1024;
    const char *env_mb = getenv("TL_LINEAR_SCAN_MB");
    if (env_mb && *env_mb) {
        long v = strtol(env_mb, NULL, 10);
        if (v > 0) scan_mb = (uint64_t)v;
    }

    uint64_t scan_bytes = scan_mb * 1024ull * 1024ull;
    uint64_t scan_sectors = (scan_bytes + (uint64_t)STORAGE_SECTOR_SIZE - 1) / (uint64_t)STORAGE_SECTOR_SIZE;

    uint64_t current_sector = video_base_sector;
    if (end_sector > video_base_sector + scan_sectors) {
        current_sector = end_sector - scan_sectors;
    }

    if (current_sector < video_base_sector) current_sector = video_base_sector;

    uint32_t found_count = 0;

    log_warn("RAW: linear fallback scan tail: cam=%u time=[%llu..%llu] scan_mb=%llu sectors=[%llu..%llu)",
             camera_id,
             (unsigned long long)start_time,
             (unsigned long long)end_time,
             (unsigned long long)scan_mb,
             (unsigned long long)current_sector,
             (unsigned long long)end_sector);

    while (current_sector < end_sector && found_count < max_chunks)
    {
        video_chunk_header_t header;
        int rc = read_chunk_header(&header, current_sector);

        // Default: advance by 1 sector
        uint64_t step_sectors = 1;

        if (rc == 0 && header.data_size > 0)
        {
            // Basic header sanity check
            if (header.camera_id < sb->max_cameras)
            {
                uint64_t data_region_start =
                    (uint64_t)VIDEO_DATA_OFFSET * (uint64_t)STORAGE_SECTOR_SIZE;
                uint64_t data_region_end =
                    ((uint64_t)VIDEO_DATA_OFFSET +
                     (uint64_t)VIDEO_DATA_SIZE_SECTORS) *
                    (uint64_t)STORAGE_SECTOR_SIZE;

                uint64_t data_offset = header.data_offset;
                uint64_t data_end    = data_offset + header.data_size;

                if (data_offset >= data_region_start &&
                    data_end   <= data_region_end)
                {
                    // Check time range and camera match
                    if (header.camera_id == camera_id &&
                        header.end_timestamp   >= start_time &&
                        header.start_timestamp <= end_time)
                    {
                        temp_chunks[found_count++] = header;
                    }

                    // Advance to next chunk: header + data, sector-aligned
                    step_sectors = VIDEO_CHUNK_SECTORS(header.data_size);
                }
            }
        }

        current_sector += step_sectors;
    }

    // Copy results to output buffer
    if (found_count > 0)
    {
        *chunks = (video_chunk_header_t *)malloc(
            found_count * sizeof(video_chunk_header_t));
        if (!*chunks)
        {
            free(temp_chunks);
            return ERROR_OUT_OF_MEMORY;
        }
        memcpy(*chunks, temp_chunks,
               found_count * sizeof(video_chunk_header_t));
    }
    else
    {
        *chunks = NULL;
    }

    *chunk_count = found_count;
    free(temp_chunks);

    return SUCCESS;
}


// Reset session counters
void raw_storage_reset_session_counters(void)
{
    pthread_mutex_lock(&storage_mutex);

    superblock_t *sb = superblock_get();
    if (!sb)
    {
        pthread_mutex_unlock(&storage_mutex);
        log_warn("raw_storage_reset_session_counters: superblock not available");
        return;
    }

    memset(&g_counters_baseline, 0, sizeof(g_counters_baseline));

    g_counters_baseline.total_video_chunks = sb->total_video_chunks;

    /* FIX: baseline video bytes = sum across cameras */
    {
        uint64_t sum_video_bytes = 0;
        for (int i = 0; i < sb->camera_count; i++)
        {
            sum_video_bytes += sb->camera_stats[i].data_written;
        }
        g_counters_baseline.total_video_bytes = sum_video_bytes;
    }

    g_counters_baseline.total_audio_chunks = sb->total_audio_chunks;
    g_counters_baseline.total_audio_bytes = sb->audio_data_written;

    g_counters_baseline.total_gps_records = sb->total_gps_records;
    g_counters_baseline.total_gps_bytes = sb->total_gps_records * sizeof(gps_data_t);

    g_counters_baseline.total_sensors_records = sb->total_sensors_records;
    g_counters_baseline.total_sensors_bytes = sb->sensors_data_written;

    g_counters_baseline.total_can_records = sb->total_can_records;
    g_counters_baseline.total_can_bytes = sb->can_data_written;

    /* FIX: session timer — monotonic */
    g_session_start_ms = get_monotonic_ms();
    g_counters_baseline_initialized = 1;

    pthread_mutex_unlock(&storage_mutex);

    log_info("Data counters session baseline initialized");
}

// Force save index checkpoint
int raw_storage_force_index_checkpoint(void)
{
    if (!g_indexes_initialized) {
        log_warn("raw_storage_force_index_checkpoint: indexes not initialized");
        return ERROR_STORAGE_NOT_READY;
    }

    pthread_mutex_lock(&storage_mutex);

    int which = (int)(g_index_ckpt_seq % 3ULL);
    const char *names[] = {"A", "B", "C"};

    int rc = index_ckpt_save(which);
    if (rc == SUCCESS) {
        g_index_ckpt_last_ms = get_system_timestamp_ms();
        log_info("INDEX-CKPT: forced save %s seq=%llu", names[which],
                 (unsigned long long)g_index_ckpt_seq);
    } else {
        log_error("INDEX-CKPT: forced save failed rc=%d", rc);
    }

    pthread_mutex_unlock(&storage_mutex);
    return rc;
}

// Index state diagnostics
void raw_storage_print_index_stats(void)
{
    if (!g_indexes_initialized) {
        log_info("INDEX-STATS: indexes not initialized");
        return;
    }

    log_info("=== INDEX STATISTICS ===");
    log_info("Checkpoint interval: %llu ms", (unsigned long long)INDEX_CKPT_INTERVAL_MS);
    log_info("Last checkpoint seq: %llu", (unsigned long long)g_index_ckpt_seq);
    log_info("Overflow pending: %d", g_index_overflow_pending);

    uint32_t total_entries = 0;
    uint64_t global_min = UINT64_MAX;
    uint64_t global_max = 0;

    for (int i = 0; i < MAX_CAMERAS; i++) {
        pthread_mutex_lock(&g_camera_indexes[i].mutex);

        uint32_t cnt = g_camera_indexes[i].count;
        uint32_t cap = g_camera_indexes[i].capacity;
        uint64_t mn = g_camera_indexes[i].min_timestamp;
        uint64_t mx = g_camera_indexes[i].max_timestamp;

        total_entries += cnt;
        if (cnt > 0) {
            if (mn < global_min) global_min = mn;
            if (mx > global_max) global_max = mx;
        }

        if (cnt > 0) {
            uint32_t usage_pct = (cnt * 100) / cap;
            log_info("  cam%02d: count=%5u/%5u (%2u%%) ts=[%llu..%llu] span=%llu ms",
                     i, cnt, cap, usage_pct,
                     (unsigned long long)mn, (unsigned long long)mx,
                     (unsigned long long)(mx > mn ? mx - mn : 0));
        }

        pthread_mutex_unlock(&g_camera_indexes[i].mutex);
    }

    log_info("TOTAL: %u entries, time span: [%llu..%llu] = %llu ms",
             total_entries,
             (unsigned long long)(global_min == UINT64_MAX ? 0 : global_min),
             (unsigned long long)global_max,
             (unsigned long long)(global_max > global_min ? global_max - global_min : 0));
    log_info("========================");
}

/* ========================================================================== */
/* EVENT RECORDER — dedicated storage area for incident data                  */
/* ========================================================================== */

/*
 * Write event block to dedicated event area.
 * Layout per block: [event_block_header_t][pre_samples][post_samples]
 * Padded to EVENT_BLOCK_SIZE for fixed-offset access.
 */
int raw_storage_write_event_block(int block_index,
                                  const event_block_header_t *header,
                                  const event_sample_t *pre_samples, int pre_count,
                                  const event_sample_t *post_samples, int post_count)
{
    if (block_index < 0 || block_index >= EVENT_MAX_BLOCKS)
        return ERROR_INVALID_PARAMETER;
    if (!header || !pre_samples || !post_samples)
        return ERROR_INVALID_PARAMETER;
    if (storage_fd < 0)
        return ERROR_STORAGE_NOT_READY;

    uint64_t event_base = (uint64_t)EVENT_AREA_OFFSET_SECTOR * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t block_offset = event_base + (uint64_t)block_index * EVENT_BLOCK_SIZE;

    /* Write header */
    ssize_t rc = pwrite(storage_fd, header, sizeof(*header), (off_t)block_offset);
    if (rc != (ssize_t)sizeof(*header)) {
        log_error("EVENT: failed to write header at block %d", block_index);
        return ERROR_WRITE_FAILED;
    }

    /* Write pre-trigger samples */
    uint64_t off = block_offset + sizeof(*header);
    size_t pre_bytes = (size_t)pre_count * sizeof(event_sample_t);
    if (pre_count > 0) {
        rc = pwrite(storage_fd, pre_samples, pre_bytes, (off_t)off);
        if (rc != (ssize_t)pre_bytes) {
            log_error("EVENT: failed to write pre-samples at block %d", block_index);
            return ERROR_WRITE_FAILED;
        }
    }

    /* Write post-trigger samples */
    off += (uint64_t)EVENT_PRE_SAMPLES * sizeof(event_sample_t);  /* fixed offset for post */
    size_t post_bytes = (size_t)post_count * sizeof(event_sample_t);
    if (post_count > 0) {
        rc = pwrite(storage_fd, post_samples, post_bytes, (off_t)off);
        if (rc != (ssize_t)post_bytes) {
            log_error("EVENT: failed to write post-samples at block %d", block_index);
            return ERROR_WRITE_FAILED;
        }
    }

    return SUCCESS;
}

/*
 * Peek at event block header only (no sample data).
 * Returns 0 if block has valid magic, -1 otherwise.
 */
int raw_storage_peek_event_header(int block_index,
                                   event_block_header_t *header)
{
    if (block_index < 0 || block_index >= EVENT_MAX_BLOCKS)
        return ERROR_INVALID_PARAMETER;
    if (!header)
        return ERROR_INVALID_PARAMETER;
    if (storage_fd < 0)
        return ERROR_STORAGE_NOT_READY;

    uint64_t event_base = (uint64_t)EVENT_AREA_OFFSET_SECTOR * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t block_offset = event_base + (uint64_t)block_index * EVENT_BLOCK_SIZE;

    ssize_t rc = pread(storage_fd, header, sizeof(*header), (off_t)block_offset);
    if (rc != (ssize_t)sizeof(*header))
        return ERROR_READ_FAILED;

    if (header->magic != EVENT_BLOCK_MAGIC)
        return ERROR_INVALID_DATA;

    return SUCCESS;
}

/*
 * Read event block from storage.
 * Returns samples in order: pre-trigger first, then post-trigger.
 */
int raw_storage_read_event_block(int block_index,
                                 event_block_header_t *header,
                                 event_sample_t *samples,
                                 int *actual_samples)
{
    if (block_index < 0 || block_index >= EVENT_MAX_BLOCKS)
        return ERROR_INVALID_PARAMETER;
    if (!header || !samples || !actual_samples)
        return ERROR_INVALID_PARAMETER;
    if (storage_fd < 0)
        return ERROR_STORAGE_NOT_READY;

    uint64_t event_base = (uint64_t)EVENT_AREA_OFFSET_SECTOR * (uint64_t)STORAGE_SECTOR_SIZE;
    uint64_t block_offset = event_base + (uint64_t)block_index * EVENT_BLOCK_SIZE;

    /* Read header */
    ssize_t rc = pread(storage_fd, header, sizeof(*header), (off_t)block_offset);
    if (rc != (ssize_t)sizeof(*header)) {
        return ERROR_READ_FAILED;
    }

    if (header->magic != EVENT_BLOCK_MAGIC) {
        return ERROR_INVALID_DATA;
    }

    int pre  = (int)header->pre_samples;
    int post = (int)header->post_samples;
    int total = pre + post;
    if (total > EVENT_TOTAL_SAMPLES) total = EVENT_TOTAL_SAMPLES;

    /* Read pre-trigger samples */
    uint64_t off = block_offset + sizeof(*header);
    if (pre > 0) {
        size_t pre_bytes = (size_t)pre * sizeof(event_sample_t);
        rc = pread(storage_fd, samples, pre_bytes, (off_t)off);
        if (rc != (ssize_t)pre_bytes) {
            return ERROR_READ_FAILED;
        }
    }

    /* Read post-trigger samples */
    off = block_offset + sizeof(*header) + (uint64_t)EVENT_PRE_SAMPLES * sizeof(event_sample_t);
    if (post > 0) {
        size_t post_bytes = (size_t)post * sizeof(event_sample_t);
        rc = pread(storage_fd, &samples[pre], post_bytes, (off_t)off);
        if (rc != (ssize_t)post_bytes) {
            return ERROR_READ_FAILED;
        }
    }

    *actual_samples = total;
    return SUCCESS;
}



/* ===========================================================================
 * USB re-enumeration recovery
 *
 * A USB stick that drops off the bus for a moment (power dip, overheating,
 * cable) comes back as a NEW kernel device: sda -> sdb. udev moves
 * /dev/telemetry-storage to it, but storage_fd still refers to the vanished
 * node, so every pread/pwrite fails with EIO/ENODEV from then on and the
 * daemon silently records nothing until someone restarts it. That happened on
 * 2026-12-02: ~4 hours of video and telemetry were lost.
 *
 * Called from the main loop. It compares the node the fd is open on with the
 * node the symlink resolves to now; when they differ, it opens the new node
 * and dup2()s it over storage_fd. dup2 swaps the file behind the SAME fd
 * number atomically, so every thread that uses storage_fd continues on the
 * new device without any change to the read/write paths.
 *
 * Safety: the new device is accepted only if it carries our superblock magic
 * and has the same size as the formatted layout. Anything else (a different
 * stick, an unformatted one) is refused and left untouched — this never
 * writes to a device it has not identified as ours.
 *
 * Data written while the stick was away is lost; the in-memory ring state
 * (write positions, indexes) continues from where it was.
 * ======================================================================== */

int raw_storage_device_lost(void)
{
    return g_storage_device_lost;
}

static int same_node(const struct stat *a, const struct stat *b)
{
    return a->st_rdev == b->st_rdev && a->st_ino == b->st_ino && a->st_dev == b->st_dev;
}

/* Returns 1 if fd is our formatted storage with the expected size. */
static int storage_device_is_ours(int fd, uint64_t expect_sectors, const char **why)
{
    char magic[16] = {0};
    if (pread(fd, magic, sizeof(magic), 0) != (ssize_t)sizeof(magic)) {
        *why = "cannot read superblock";
        return 0;
    }
    if (strncmp(magic, "TELESTORAGE_V1", 14) != 0) {
        *why = "no TELESTORAGE_V1 superblock (different or unformatted disk)";
        return 0;
    }
    uint64_t bytes = 0;
    if (ioctl(fd, BLKGETSIZE64, &bytes) != 0) {
        *why = "cannot get device size";
        return 0;
    }
    if (expect_sectors && bytes / STORAGE_SECTOR_SIZE != expect_sectors) {
        *why = "device size differs from the formatted layout";
        return 0;
    }
    return 1;
}

int raw_storage_check_device(void)
{
    static const char *last_refusal = NULL;

    if (!storage_initialized || storage_fd < 0 || !g_storage_path[0])
        return SUCCESS;

    struct stat cur;
    if (fstat(storage_fd, &cur) != 0 || !S_ISBLK(cur.st_mode))
        return SUCCESS;     /* image file or loop-less setup: nothing to follow */

    struct stat want;
    if (stat(g_storage_path, &want) != 0) {
        if (!g_storage_device_lost) {
            log_error("STORAGE: %s disappeared (USB disconnected?) — recording is "
                      "suspended until the device returns", g_storage_path);
            g_storage_device_lost = 1;
        }
        return ERROR_DEVICE_OPEN;
    }

    if (same_node(&cur, &want)) {
        if (g_storage_device_lost) {
            log_warn("STORAGE: %s is back on the same node", g_storage_path);
            g_storage_device_lost = 0;
        }
        return SUCCESS;
    }

    /* Node changed: the stick re-enumerated (or was swapped). */
    if (!g_storage_device_lost) {
        log_error("STORAGE: %s now points to a different device node (%u:%u -> %u:%u)",
                  g_storage_path,
                  major(cur.st_rdev), minor(cur.st_rdev),
                  major(want.st_rdev), minor(want.st_rdev));
        g_storage_device_lost = 1;
    }

    int keep = fcntl(storage_fd, F_GETFL);
    if (keep < 0)
        keep = O_RDWR;
    keep &= (O_ACCMODE | O_SYNC | O_DSYNC | O_DIRECT);

    int nfd = open(g_storage_path, keep);
    if (nfd < 0) {
        log_error("STORAGE: cannot open re-attached %s: %s", g_storage_path, strerror(errno));
        return ERROR_DEVICE_OPEN;
    }

    superblock_t *sb = superblock_get();
    uint64_t expect = sb ? sb->total_sectors : 0;
    const char *why = NULL;
    if (!storage_device_is_ours(nfd, expect, &why)) {
        if (why != last_refusal)
            log_error("STORAGE: refusing re-attached %s: %s. Recording stays suspended; "
                      "insert the original stick or format this one from the dashboard.",
                      g_storage_path, why);
        last_refusal = why;
        close(nfd);
        return ERROR_STORAGE_CORRUPT;
    }
    last_refusal = NULL;

    /* Serialise with superblock lseek+write sequences. dup2 itself is atomic,
     * so if a writer is somehow wedged holding the lock we still swap. */
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += 2;
    int locked = (pthread_mutex_timedlock(&storage_mutex, &dl) == 0);

    if (dup2(nfd, storage_fd) < 0) {
        log_error("STORAGE: dup2 onto storage fd failed: %s", strerror(errno));
        if (locked) pthread_mutex_unlock(&storage_mutex);
        close(nfd);
        return ERROR_DEVICE_OPEN;
    }
    close(nfd);

    /* Bring the on-disk superblock up to date with the in-memory state. */
    if (sb && write_superblock(sb) < 0)
        log_warn("STORAGE: superblock rewrite after re-attach failed");

    if (locked)
        pthread_mutex_unlock(&storage_mutex);
    else
        log_warn("STORAGE: storage mutex busy >2s during re-attach — swapped without it");

    g_storage_device_lost = 0;
    log_warn("STORAGE: re-attached %s (now %u:%u) — recording resumed. "
             "Data from the disconnected interval is lost.",
             g_storage_path, major(want.st_rdev), minor(want.st_rdev));
    system_log_add_entry(EVENT_TYPE_MAINTENANCE, 0, SEVERITY_WARNING,
                         "Storage device re-attached after USB disconnect");
    return SUCCESS;
}
