#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include "superblock.h"
#include "errors.h"
#include "camera_state.h"
#include "common_utils.h"
#include "common.h"
#include "logger.h"

static uint64_t g_current_write_sector = 0;
static superblock_t g_superblock_instance;
static int g_superblock_initialized = 0;
extern int storage_fd;

/* ------------------------------------------------------------------
 * Superblock redundancy & CRC layout
 *
 * We keep two on-disk copies ("slots") of superblock_t in the reserved
 * superblock area. Each copy contains:
 *   - payload fields of superblock_t
 *   - CRC32 over the whole struct with the CRC field zeroed
 *   - monotonically increasing generation counter
 *
 * Both CRC and generation are stored inside sb->reserved[] so that we
 * do not have to change the public superblock_t layout.
 *
 * reserved[0..3]   - stored CRC32 (little endian)
 * reserved[4..7]   - generation counter (uint32_t)
 * reserved[8..15]  - reserved for future meta
 * reserved[16..23] - last_maintenance_ms timestamp
 * other bytes      - free for future use
 * ------------------------------------------------------------------ */

#define SB_RESERVED_CRC_OFFSET        0
#define SB_RESERVED_GEN_OFFSET        4
#define SB_RESERVED_MAINT_OFFSET      16

/* Extended layout offsets stored in reserved[] for boot-time validation.
 * Old superblocks (before this feature) have zeros here → skip those checks. */
#define SB_RESERVED_VIDEO_OFF         24   /* uint64_t: video area sector offset   */
#define SB_RESERVED_TELEM_OFF         32   /* uint64_t: telemetry area sector offset */
#define SB_RESERVED_AUDIO_OFF         40   /* uint64_t: audio area sector offset   */
#define SB_RESERVED_SYSLOG_OFF        48   /* uint64_t: syslog area sector offset  */

#define SUPERBLOCK_SLOT_COUNT         2

static uint32_t sb_get_stored_crc(const superblock_t *sb)
{
    uint32_t crc = 0;
    memcpy(&crc, sb->reserved + SB_RESERVED_CRC_OFFSET, sizeof(uint32_t));
    return crc;
}

static void sb_set_stored_crc(superblock_t *sb, uint32_t crc)
{
    memcpy(sb->reserved + SB_RESERVED_CRC_OFFSET, &crc, sizeof(uint32_t));
}

static uint32_t sb_get_generation(const superblock_t *sb)
{
    uint32_t gen = 0;
    memcpy(&gen, sb->reserved + SB_RESERVED_GEN_OFFSET, sizeof(uint32_t));
    return gen;
}

static void sb_set_generation(superblock_t *sb, uint32_t gen)
{
    memcpy(sb->reserved + SB_RESERVED_GEN_OFFSET, &gen, sizeof(uint32_t));
}

/* Read/write extended layout offsets from reserved[] */
static uint64_t sb_get_reserved_u64(const superblock_t *sb, int offset)
{
    uint64_t val = 0;
    memcpy(&val, sb->reserved + offset, sizeof(uint64_t));
    return val;
}

static void sb_set_reserved_u64(superblock_t *sb, int offset, uint64_t val)
{
    memcpy(sb->reserved + offset, &val, sizeof(uint64_t));
}

/* ------------------------------------------------------------------
 * Layout consistency validation.
 *
 * After loading an existing superblock, compare its stored layout
 * with the freshly computed g_cfg values.  If they diverge it means
 * the disk was replaced or system.yaml was changed — continuing would
 * silently corrupt data because runtime I/O uses g_cfg offsets while
 * the data on disk was written with the old layout.
 * ------------------------------------------------------------------ */
static int validate_layout_consistency(const superblock_t *sb)
{
    int mismatches = 0;

    /* --- Fields stored in the main superblock struct --- */

    if (sb->total_sectors != STORAGE_TOTAL_SECTORS) {
        log_error("LAYOUT MISMATCH: total_sectors: on-disk=%lu, computed=%lu "
                  "(disk replaced or resized?)",
                  (unsigned long)sb->total_sectors,
                  (unsigned long)STORAGE_TOTAL_SECTORS);
        mismatches++;
    }

    if (sb->superblock_sectors != STORAGE_SUPERBLOCK_SECTORS) {
        log_error("LAYOUT MISMATCH: superblock_sectors: on-disk=%lu, computed=%lu",
                  (unsigned long)sb->superblock_sectors,
                  (unsigned long)STORAGE_SUPERBLOCK_SECTORS);
        mismatches++;
    }

    if (sb->index_table_sectors != STORAGE_INDEX_TABLE_SECTORS) {
        log_error("LAYOUT MISMATCH: index_table_sectors: on-disk=%lu, computed=%lu "
                  "(camera bitrate/count changed?)",
                  (unsigned long)sb->index_table_sectors,
                  (unsigned long)STORAGE_INDEX_TABLE_SECTORS);
        mismatches++;
    }

    if (sb->data_start_sector != STORAGE_DATA_START_SECTOR) {
        log_error("LAYOUT MISMATCH: data_start_sector: on-disk=%lu, computed=%lu",
                  (unsigned long)sb->data_start_sector,
                  (unsigned long)STORAGE_DATA_START_SECTOR);
        mismatches++;
    }

    /* --- Extended offsets stored in reserved[] (since layout v2).
     *     Old superblocks have zeros → skip those checks gracefully. --- */

    uint64_t stored_video  = sb_get_reserved_u64(sb, SB_RESERVED_VIDEO_OFF);
    uint64_t stored_telem  = sb_get_reserved_u64(sb, SB_RESERVED_TELEM_OFF);
    uint64_t stored_audio  = sb_get_reserved_u64(sb, SB_RESERVED_AUDIO_OFF);
    uint64_t stored_syslog = sb_get_reserved_u64(sb, SB_RESERVED_SYSLOG_OFF);

    int has_extended = (stored_video != 0 || stored_telem != 0 ||
                        stored_audio != 0 || stored_syslog != 0);

    if (has_extended) {
        if (stored_video != (uint64_t)VIDEO_DATA_OFFSET) {
            log_error("LAYOUT MISMATCH: video_offset: on-disk=%lu, computed=%lu",
                      (unsigned long)stored_video,
                      (unsigned long)VIDEO_DATA_OFFSET);
            mismatches++;
        }
        if (stored_telem != (uint64_t)TELEMETRY_OFFSET) {
            log_error("LAYOUT MISMATCH: telemetry_offset: on-disk=%lu, computed=%lu",
                      (unsigned long)stored_telem,
                      (unsigned long)TELEMETRY_OFFSET);
            mismatches++;
        }
        if (stored_audio != (uint64_t)AUDIO_OFFSET) {
            log_error("LAYOUT MISMATCH: audio_offset: on-disk=%lu, computed=%lu",
                      (unsigned long)stored_audio,
                      (unsigned long)AUDIO_OFFSET);
            mismatches++;
        }
        if (stored_syslog != (uint64_t)SYSTEM_LOG_OFFSET) {
            log_error("LAYOUT MISMATCH: syslog_offset: on-disk=%lu, computed=%lu",
                      (unsigned long)stored_syslog,
                      (unsigned long)SYSTEM_LOG_OFFSET);
            mismatches++;
        }
    } else {
        log_warn("Superblock has no extended layout offsets (old format). "
                 "Basic fields match — will store extended offsets on next save.");
    }

    if (mismatches > 0) {
        log_error("=== STORAGE LAYOUT CHANGED (%d field(s) differ) ===", mismatches);
        log_error("system.yaml or disk changed since last format.");
        log_error("Continuing would CORRUPT data written with the old layout.");
        log_error("Options:");
        log_error("  1. Restore system.yaml to match the original configuration");
        log_error("     (cameras.streams count/bitrates, audio, telemetry rates, storage.device)");
        log_error("  2. Reformat storage — ALL RECORDED DATA WILL BE LOST:");
        log_error("     TELEMETRY_FORMAT_STORAGE=1 ./telemetry_poc");
        return ERROR;
    }

    log_info("Storage layout validation: OK (all offsets match)");
    return SUCCESS;
}

/* Simple CRC32 implementation (polynomial 0xEDB88320, initial 0xFFFFFFFF) */

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    crc = ~crc;
    for (size_t i = 0; i < len; ++i) {
        uint32_t byte = data[i];
        crc ^= byte;
        for (int b = 0; b < 8; ++b) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static uint32_t crc32_compute(const void *data, size_t len)
{
    return crc32_update(0xFFFFFFFFu, (const uint8_t *)data, len);
}

/* Public helper: calculate checksum of a superblock with CRC field zeroed */
uint32_t superblock_calculate_checksum(const superblock_t *sb)
{
    if (!sb) {
        return 0;
    }

    superblock_t tmp;
    memcpy(&tmp, sb, sizeof(superblock_t));

    /* CRC is stored in reserved[0..3], must be zero during calculation */
    memset(tmp.reserved + SB_RESERVED_CRC_OFFSET, 0, sizeof(uint32_t));

    return crc32_compute(&tmp, sizeof(superblock_t));
}

/* Basic structural validation without disk IO. Also checks CRC. */
static int validate_superblock_internal(const superblock_t *sb)
{
    if (sb == NULL) {
        return ERROR;
    }

    /* magic */
    if (memcmp(sb->magic, SUPERBLOCK_MAGIC, SUPERBLOCK_MAGIC_LENGTH) != 0) {
        log_error("Superblock magic mismatch: expected '%s', got '%.16s'",
                  SUPERBLOCK_MAGIC, sb->magic);
        return ERROR;
    }

    /* version */
    if (sb->version != STORAGE_VERSION) {
        log_error("Superblock version mismatch: expected %u, got %u",
                  STORAGE_VERSION, sb->version);
        return ERROR;
    }

    /* sector size */
    if (sb->sector_size != STORAGE_SECTOR_SIZE) {
        log_error("Superblock sector size mismatch: expected %u, got %u",
                  STORAGE_SECTOR_SIZE, sb->sector_size);
        return ERROR;
    }

    /* total sectors sanity */
    if (sb->total_sectors == 0 || sb->data_sectors == 0) {
        log_error("Superblock has zero-sized storage: total=%lu, data=%lu",
                  (unsigned long)sb->total_sectors,
                  (unsigned long)sb->data_sectors);
        return ERROR;
    }

    /* CRC check */
    uint32_t stored_crc = sb_get_stored_crc(sb);
    if (stored_crc == 0) {
        log_error("Superblock stored CRC is zero – treating as invalid");
        return ERROR;
    }

    uint32_t calc_crc = superblock_calculate_checksum(sb);
    if (stored_crc != calc_crc) {
        log_error("Superblock CRC mismatch: stored=0x%08X, calculated=0x%08X",
                  stored_crc, calc_crc);
        return ERROR;
    }

    return SUCCESS;
}

/* Utility: read given slot (0..SUPERBLOCK_SLOT_COUNT-1) from disk */
static int read_superblock_slot(int slot, superblock_t *sb_out)
{
    if (storage_fd < 0) {
        log_error("Storage not initialized, cannot read superblock slot");
        return ERROR;
    }

    size_t needed_bytes = sizeof(superblock_t) * SUPERBLOCK_SLOT_COUNT;
    size_t available_bytes = (size_t)STORAGE_SUPERBLOCK_SECTORS * (size_t)STORAGE_SECTOR_SIZE;
    if (needed_bytes > available_bytes) {
        log_error("Superblock layout error: need %zu bytes for %u slots, only %zu available",
                  needed_bytes, SUPERBLOCK_SLOT_COUNT, available_bytes);
        return ERROR;
    }

    off_t offset = (off_t)slot * (off_t)sizeof(superblock_t);
    if (lseek(storage_fd, offset, SEEK_SET) < 0) {
        log_error("Failed to seek to superblock slot %d: %s", slot, strerror(errno));
        return ERROR;
    }

    ssize_t bytes_read = read(storage_fd, sb_out, sizeof(superblock_t));
    if (bytes_read != (ssize_t)sizeof(superblock_t)) {
        log_error("Failed to read superblock slot %d: read %zd, expected %zu",
                  slot, bytes_read, sizeof(superblock_t));
        return ERROR;
    }

    return SUCCESS;
}

/* Utility: write given slot to disk (already prepared with CRC/generation) */
static int write_superblock_slot(int slot, const superblock_t *sb)
{
    if (storage_fd < 0) {
        log_error("Storage not initialized, cannot write superblock slot");
        return ERROR;
    }

    size_t needed_bytes = sizeof(superblock_t) * SUPERBLOCK_SLOT_COUNT;
    size_t available_bytes = (size_t)STORAGE_SUPERBLOCK_SECTORS * (size_t)STORAGE_SECTOR_SIZE;
    if (needed_bytes > available_bytes) {
        log_error("Superblock layout error: need %zu bytes for %u slots, only %zu available",
                  needed_bytes, SUPERBLOCK_SLOT_COUNT, available_bytes);
        return ERROR;
    }

    off_t offset = (off_t)slot * (off_t)sizeof(superblock_t);
    if (lseek(storage_fd, offset, SEEK_SET) < 0) {
        log_error("Failed to seek to superblock slot %d for write: %s", slot, strerror(errno));
        return ERROR;
    }

    ssize_t bytes_written = write(storage_fd, sb, sizeof(superblock_t));
    if (bytes_written != (ssize_t)sizeof(superblock_t)) {
        log_error("Failed to write superblock slot %d: wrote %zd, expected %zu",
                  slot, bytes_written, sizeof(superblock_t));
        return ERROR;
    }

    if (fsync(storage_fd) < 0) {
        log_error("Failed to fsync superblock slot %d: %s", slot, strerror(errno));
        return ERROR;
    }

    return SUCCESS;
}

superblock_t* superblock_get(void) {
    if (!g_superblock_initialized) {
        memset(&g_superblock_instance, 0, sizeof(g_superblock_instance));
        g_superblock_initialized = 1;
    }
    
    return &g_superblock_instance;
}

superblock_t* get_superblock(void) {
    return superblock_get();
}

static int read_storage_config(uint64_t *total_sectors, uint32_t *sector_size,
                               char *device_path, size_t device_path_len)
{
    // use constants from common.h
    if (!total_sectors || !sector_size || !device_path || device_path_len == 0) {
        return ERROR_INVALID_PARAMETER;
    }

    *total_sectors = STORAGE_TOTAL_SECTORS;   // uint64_t
    *sector_size   = STORAGE_SECTOR_SIZE;     // uint32_t

    // safe path copy
    strncpy(device_path, STORAGE_DEVICE_PATH, device_path_len - 1);
    device_path[device_path_len - 1] = '\0';

    return SUCCESS;
}


static int detect_storage_parameters(uint64_t *total_sectors, uint32_t *sector_size)
{
    if (!total_sectors || !sector_size) {
        return ERROR_INVALID_PARAMETER;
    }

    char device_path[256];

    // read config: total_sectors (from config / constants), sector_size, device_path
    if (read_storage_config(total_sectors, sector_size,
                            device_path, sizeof(device_path)) != SUCCESS)
    {
        log_error("detect_storage_parameters: failed to read storage config");
        return ERROR_CONFIG_READ;
    }

    int fd = open(device_path, O_RDONLY);
    if (fd == -1) {
        log_error("detect_storage_parameters: failed to open storage device '%s': %s",
                  device_path, strerror(errno));
        return ERROR_DEVICE_OPEN;
    }

    off_t size = lseek(fd, 0, SEEK_END);
    if (size == (off_t)-1) {
        log_error("detect_storage_parameters: failed to determine device size: %s",
                  strerror(errno));
        close(fd);
        return ERROR_DEVICE_SIZE;
    }

    close(fd); 

    if (*sector_size == 0) {
        log_error("detect_storage_parameters: sector_size is 0");
        return ERROR_DEVICE_SIZE;
    }

    // recalculate size into sector count
    *total_sectors = (uint64_t)size / (uint64_t)(*sector_size);

    log_info("detect_storage_parameters: device=%s, size=%jd bytes, sector_size=%u, total_sectors=%lu",
             device_path, (intmax_t)size, *sector_size, (unsigned long)*total_sectors);

    return SUCCESS;
}



int superblock_load_or_init(int force_format)
{
    superblock_t *sb = superblock_get();
    if (sb == NULL) {
        log_error("superblock_load_or_init: superblock_get() failed");
        return ERROR_STORAGE_NOT_READY;
    }

    /* Allow non-interactive "format" via env var (useful for recovery / incompatible SB layouts) */
    const char *fmt_env = getenv("TELEMETRY_FORMAT_STORAGE");
    if (fmt_env && fmt_env[0] && fmt_env[0] != '0') {
        force_format = 1;
    }

    /* If formatting requested -> do it first (do NOT try to load a possibly incompatible SB) */
    if (force_format) {
        log_warn("Formatting storage requested (TELEMETRY_FORMAT_STORAGE=1 or force_format=1). DATA WILL BE LOST.");
        int rc = superblock_format_storage();
        if (rc != SUCCESS) {
            log_error("superblock_load_or_init: format failed rc=%d", rc);
            return rc;
        }
        return SUCCESS;
    }

    int rc = superblock_load();
    if (rc != SUCCESS) {
        log_error("superblock_load_or_init: failed to load superblock, rc=%d", rc);
        log_error("If storage was re-partitioned / SB layout changed or both SB copies are damaged, reinitialize with: TELEMETRY_FORMAT_STORAGE=1");
        return rc;
    }

    /* Validate that on-disk layout matches currently computed offsets.
     * Prevents silent data corruption if config or disk changed. */
    rc = validate_layout_consistency(sb);
    if (rc != SUCCESS) {
        log_error("superblock_load_or_init: layout consistency check FAILED");
        return rc;
    }

    /* If old superblock lacks extended offsets — backfill them now so
     * future boots can validate the full layout. */
    uint64_t stored_video = sb_get_reserved_u64(sb, SB_RESERVED_VIDEO_OFF);
    if (stored_video == 0 && (uint64_t)VIDEO_DATA_OFFSET != 0) {
        sb_set_reserved_u64(sb, SB_RESERVED_VIDEO_OFF,  (uint64_t)VIDEO_DATA_OFFSET);
        sb_set_reserved_u64(sb, SB_RESERVED_TELEM_OFF,  (uint64_t)TELEMETRY_OFFSET);
        sb_set_reserved_u64(sb, SB_RESERVED_AUDIO_OFF,  (uint64_t)AUDIO_OFFSET);
        sb_set_reserved_u64(sb, SB_RESERVED_SYSLOG_OFF, (uint64_t)SYSTEM_LOG_OFFSET);
        write_superblock(sb);
        log_info("Superblock upgraded: extended layout offsets stored for future validation");
    }

    return SUCCESS;
}



int superblock_format_storage(void) {
    superblock_t* sb = superblock_get();
    
    if (!sb) {
        log_error("Cannot get superblock instance");
        return ERROR_STORAGE_NOT_READY;
    }
    
    if (storage_fd < 0) {
        log_error("Storage is not open for formatting");
        return ERROR_STORAGE_NOT_READY;
    }
    
    uint64_t total_sectors = 0;
    uint32_t sector_size   = 0;

    int rc = detect_storage_parameters(&total_sectors, &sector_size);
    if (rc != SUCCESS) {
        log_error("Failed to detect storage parameters");
        return rc;
    }
    
    rc = init_superblock(sb, total_sectors);
    if (rc != SUCCESS) {
        log_error("Failed to initialize superblock structure");
        return rc;
    }
    
    rc = write_superblock(sb);
    if (rc != SUCCESS) {
        log_error("Failed to write superblock to device");
        return rc;
    }
    
    superblock_t verify_sb;
    rc = read_superblock(&verify_sb);
    if (rc != SUCCESS) {
        log_error("Failed to verify superblock after writing");
        return rc;
    }
    
    if (memcmp(sb->magic, verify_sb.magic, SUPERBLOCK_MAGIC_LENGTH) != 0 ||
        sb->version != verify_sb.version ||
        sb->sector_size != verify_sb.sector_size ||
        sb->total_sectors != verify_sb.total_sectors) {
        log_error("Superblock verification mismatch after format");
        return ERROR_STORAGE_CORRUPT;
    }
    
    log_info("Storage formatted successfully, superblock initialized");
    return SUCCESS;
}


int superblock_load(void) {
    superblock_t* sb = superblock_get();
    
    if (!sb) {
        log_error("Cannot get superblock instance");
        return ERROR_STORAGE_NOT_READY;
    }
    
    // First try to read the existing superblock
    if (read_superblock(sb) == SUCCESS) {
        // Check magic number
        if (memcmp(sb->magic, SUPERBLOCK_MAGIC, SUPERBLOCK_MAGIC_LENGTH) == 0) {
            // Check version — must match exactly (struct layouts may differ)
            if (sb->version != STORAGE_VERSION) {
                log_warn("Superblock version mismatch: expected %u, got %u — auto-reformatting",
                         STORAGE_VERSION, sb->version);
                int fmt_rc = superblock_format_storage();
                if (fmt_rc != SUCCESS) {
                    log_error("Auto-reformat on version mismatch failed: %d", fmt_rc);
                    return fmt_rc;
                }
                return SUCCESS;
            }

            log_info("Superblock loaded successfully: version %u, sector_size %u, total_sectors %lu",
                     sb->version, sb->sector_size, (unsigned long)sb->total_sectors);

            g_current_write_sector = sb->data_start_sector;

            return SUCCESS;
            } else {
                log_warn("Failed to read superblock from device");
            }

            log_warn("Superblock is invalid or missing; refusing to auto-format on load");
            return ERROR_STORAGE_NOT_READY;
    }
    return ERROR_STORAGE_NOT_READY;
}
 

int superblock_save(void) {
    superblock_t* sb = superblock_get();  // FIXED
    sb->last_modified = (uint64_t)time(NULL) * 1000ULL;  /* ms, as everywhere else */
    
    // Write superblock to disk
    if (write_superblock(sb) != 0) {
        log_error("Failed to save superblock");
        return ERROR_WRITE_FAILED;
    }
    
    return SUCCESS;
}

uint64_t superblock_get_data_start_sector(void) {
    superblock_t* sb = superblock_get();  // FIXED
    return sb->data_start_sector;
}

uint64_t superblock_get_data_sectors(void) {
    superblock_t* sb = superblock_get();  // FIXED
    return sb->data_sectors;
}

uint32_t superblock_get_sector_size(void) {
    superblock_t* sb = superblock_get();  // FIXED
    return sb->sector_size;
}

uint64_t superblock_get_current_write_sector(void) {
    if (g_current_write_sector == 0) {
        superblock_t* sb = superblock_get();  // FIXED
        g_current_write_sector = sb->data_start_sector;
    }
    return g_current_write_sector;
}


int superblock_register_camera(uint8_t camera_id) {
    superblock_t* sb = superblock_get();  // FIXED
    if (sb->camera_count >= MAX_CAMERAS) {
        return ERROR_MAX_CAMERAS;
    }
    
    // Check if camera is already registered
    for (int i = 0; i < sb->camera_count; i++) {
        if (sb->camera_ids[i] == camera_id) {
            return ERROR_CAMERA_INVALID_STATE;
        }
    }
    
    // Register new camera
    sb->camera_ids[sb->camera_count] = camera_id;
    sb->camera_count++;
    
    // Initialize statistics for the camera
    memset(&sb->camera_stats[sb->camera_count - 1], 0, sizeof(camera_stats_t));
    
    log_info("Camera %u registered successfully", camera_id);
    return SUCCESS;
}


int superblock_add_read_operation(uint8_t camera_id, uint32_t data_size) {
    superblock_t* sb = superblock_get();  // FIXED
    sb->total_data_read += data_size;
    
    // Update statistics for the specific camera
    for (int i = 0; i < sb->camera_count; i++) {
        if (sb->camera_ids[i] == camera_id) {
            sb->camera_stats[i].data_read += data_size;
            break;
        }
    }
    
    return SUCCESS;
}

void superblock_print_stats(void) {
    superblock_t* sb = superblock_get();  // FIXED
    printf("Total sectors: %lu\n", (unsigned long)sb->total_sectors);
    printf("Data sectors: %lu\n", (unsigned long)sb->data_sectors);
    printf("Sector size: %u\n", sb->sector_size);
    printf("Total video chunks: %lu\n", (unsigned long)sb->total_video_chunks);
    printf("Total data written: %lu bytes\n", (unsigned long)sb->total_data_written);
    printf("Total data read: %lu bytes\n", (unsigned long)sb->total_data_read);
    printf("Registered cameras: %u\n", sb->camera_count);
    
    for (int i = 0; i < sb->camera_count; i++) {
        printf("Camera %d: %lu chunks, %lu bytes written, %lu bytes read\n",
               sb->camera_ids[i],
               sb->camera_stats[i].chunks_written,
               sb->camera_stats[i].data_written,
               sb->camera_stats[i].data_read);
    }
}



int read_superblock(superblock_t *sb_out)
{
    if (sb_out == NULL) {
        return ERROR;
    }

    /* Try to read both redundant copies and pick the best one */
    superblock_t candidates[SUPERBLOCK_SLOT_COUNT];
    int valid[SUPERBLOCK_SLOT_COUNT] = {0};
    uint32_t gen[SUPERBLOCK_SLOT_COUNT] = {0};

    for (int slot = 0; slot < SUPERBLOCK_SLOT_COUNT; ++slot)
    {
        if (read_superblock_slot(slot, &candidates[slot]) != SUCCESS) {
            continue;
        }

        if (validate_superblock_internal(&candidates[slot]) == SUCCESS) {
            valid[slot] = 1;
            gen[slot] = sb_get_generation(&candidates[slot]);
        }
    }

    if (!valid[0] && !valid[1]) {
        log_error("read_superblock: no valid superblock copies found");
        return ERROR;
    }

    int best = valid[0] ? 0 : 1;
    if (valid[0] && valid[1]) {
        if (gen[1] > gen[0]) {
            best = 1;
        }
    }

    memcpy(sb_out, &candidates[best], sizeof(superblock_t));

    /* FIX/MIGRATION: if camera_count=0 (old format/corrupted value) -- register cameras */
    if (sb_out->camera_count == 0 || sb_out->camera_count > MAX_CAMERAS)
    {
        log_warn("Superblock migration: camera_count=%u -> %u (register 0..%u)",
                 (unsigned)sb_out->camera_count,
                 (unsigned)MAX_CAMERAS,
                 (unsigned)(MAX_CAMERAS - 1));

        sb_out->max_cameras  = MAX_CAMERAS;
        sb_out->camera_count = MAX_CAMERAS;

        for (int i = 0; i < MAX_CAMERAS; i++)
        {
            sb_out->camera_ids[i] = (uint8_t)i;
            /* do NOT touch camera_stats: keep as-is */
        }
    }

    log_info("Superblock loaded from slot %d, generation=%u",
             best, gen[best]);

    return SUCCESS;
}

int write_superblock(const superblock_t *sb_in)
{
    if (sb_in == NULL) {
        return ERROR;
    }

    /* Work on a local copy so we can safely modify reserved[] */
    superblock_t tmp;
    memcpy(&tmp, sb_in, sizeof(superblock_t));

    /* Bump generation */
    uint32_t current_gen = sb_get_generation(&tmp);
    uint32_t new_gen = (current_gen == 0u) ? 1u : (current_gen + 1u);
    sb_set_generation(&tmp, new_gen);

    /* Recompute CRC with updated generation */
    uint32_t crc = superblock_calculate_checksum(&tmp);
    sb_set_stored_crc(&tmp, crc);

    int slot = (int)(new_gen % SUPERBLOCK_SLOT_COUNT);

    int rc = write_superblock_slot(slot, &tmp);
    if (rc != SUCCESS) {
        log_error("Failed to write superblock copy to slot %d", slot);
        return rc;
    }

    log_info("Superblock written to slot %d, generation=%u, crc=0x%08X",
             slot, new_gen, crc);

    /* Update only the generation and CRC in memory. Copying the whole
     * snapshot back would roll back write positions and counters that
     * writers changed while this copy was being written and synced
     * (raw_storage_periodic_sync calls this without the storage lock). */
    superblock_t *mem_sb = superblock_get();
    if (mem_sb != NULL && mem_sb != &tmp) {
        sb_set_generation(mem_sb, new_gen);
        sb_set_stored_crc(mem_sb, crc);
        mem_sb->last_modified = tmp.last_modified;
    }

    return SUCCESS;
}

int init_superblock(superblock_t *sb, uint64_t total_sectors)
{
    if (sb == NULL) {
        return ERROR_INVALID_PARAMETER;
    }

    // Zero out the entire structure
    memset(sb, 0, sizeof(superblock_t));

    // Magic and version
    memcpy(sb->magic, SUPERBLOCK_MAGIC, sizeof(SUPERBLOCK_MAGIC) - 1);
    sb->magic[sizeof(SUPERBLOCK_MAGIC) - 1] = '\0';

    sb->version       = STORAGE_VERSION;
    sb->sector_size   = STORAGE_SECTOR_SIZE;
    sb->total_sectors = total_sectors;

    // Layout taken from common.h
    sb->superblock_sectors  = STORAGE_SUPERBLOCK_SECTORS;
    sb->index_table_sectors = STORAGE_INDEX_TABLE_SECTORS;
    sb->data_start_sector   = STORAGE_DATA_START_SECTOR;
    sb->data_sectors        = total_sectors - sb->data_start_sector;

    // sanity-check for out-of-bounds
    if (sb->data_start_sector >= sb->total_sectors) {
        log_error("init_superblock: data_start_sector (%lu) >= total_sectors (%lu)",
                  (unsigned long)sb->data_start_sector,
                  (unsigned long)sb->total_sectors);
        return ERROR_INVALID_PARAMETER;
    }

    // Cameras
    sb->max_cameras = MAX_CAMERAS;

    memset(sb->camera_ids,    0, sizeof(sb->camera_ids));
    memset(sb->camera_stats,  0, sizeof(sb->camera_stats));
    memset(sb->camera_codecs, CODEC_UNKNOWN, sizeof(sb->camera_codecs));

    /* FIX: register all cameras at once, contract cam0=0..MAX_CAMERAS-1 */
    sb->camera_count = MAX_CAMERAS;
    for (int i = 0; i < MAX_CAMERAS; i++)
    {
        sb->camera_ids[i] = (uint8_t)i;
        /* camera_stats already zeroed, codecs already CODEC_UNKNOWN */
    }

    // Basic counters
    sb->created_time       = (uint64_t)time(NULL) * 1000ULL;
    sb->last_modified      = sb->created_time;
    sb->total_video_chunks = 0;
    sb->total_data_written = 0;
    sb->total_data_read    = 0;

    // Storage operation modes
    sb->circular_buffer   = 1;  // circular buffer enabled by default
    sb->auto_recovery     = 1;  // auto-recovery enabled
    sb->min_free_space_gb = 1;  // minimum 1 GB free space

    // Remaining statistics fields (audio/gps/sensors/can, wraparound, etc.)
    // are already zeroed via memset()

    /* Store extended layout offsets in reserved[] for boot-time validation */
    sb_set_reserved_u64(sb, SB_RESERVED_VIDEO_OFF,  (uint64_t)VIDEO_DATA_OFFSET);
    sb_set_reserved_u64(sb, SB_RESERVED_TELEM_OFF,  (uint64_t)TELEMETRY_OFFSET);
    sb_set_reserved_u64(sb, SB_RESERVED_AUDIO_OFF,  (uint64_t)AUDIO_OFFSET);
    sb_set_reserved_u64(sb, SB_RESERVED_SYSLOG_OFF, (uint64_t)SYSTEM_LOG_OFFSET);

    log_info("init_superblock: layout stored — video=%lu telem=%lu audio=%lu syslog=%lu",
             (unsigned long)VIDEO_DATA_OFFSET,  (unsigned long)TELEMETRY_OFFSET,
             (unsigned long)AUDIO_OFFSET,       (unsigned long)SYSTEM_LOG_OFFSET);

    // Do NOT write to disk here -- that is handled by write_superblock()
    return SUCCESS;
}

int validate_superblock(const superblock_t *sb)
{
    return validate_superblock_internal(sb);
}

int superblock_add_gps_record(uint64_t timestamp) {
    superblock_t* sb = superblock_get();
    if (sb == NULL) return ERROR;

    sb->total_gps_records++;

    // Update time ranges
    if (sb->gps_start_timestamp == 0 || timestamp < sb->gps_start_timestamp) {
        sb->gps_start_timestamp = timestamp;
    }
    if (timestamp > sb->gps_end_timestamp) {
        sb->gps_end_timestamp = timestamp;
    }

    return SUCCESS;
}

int superblock_add_sensors_record(uint64_t timestamp) {
    superblock_t* sb = superblock_get();
    if (sb == NULL) return ERROR;

    sb->total_sensors_records++;

    // Update time ranges
    if (sb->sensors_start_timestamp == 0 || timestamp < sb->sensors_start_timestamp) {
        sb->sensors_start_timestamp = timestamp;
    }
    if (timestamp > sb->sensors_end_timestamp) {
        sb->sensors_end_timestamp = timestamp;
    }

    return SUCCESS;
}

int superblock_add_can_record(uint64_t timestamp) {
    superblock_t* sb = superblock_get();
    if (sb == NULL) return ERROR;

    sb->total_can_records++;

    // Update time ranges
    if (sb->can_start_timestamp == 0 || timestamp < sb->can_start_timestamp) {
        sb->can_start_timestamp = timestamp;
    }
    if (timestamp > sb->can_end_timestamp) {
        sb->can_end_timestamp = timestamp;
    }

    return SUCCESS;
}

int superblock_get_data_time_ranges(uint64_t* audio_start, uint64_t* audio_end,
                                   uint64_t* gps_start, uint64_t* gps_end,
                                   uint64_t* sensors_start, uint64_t* sensors_end,
                                   uint64_t* can_start, uint64_t* can_end) {
    superblock_t* sb = superblock_get();
    if (sb == NULL) return ERROR;

    if (audio_start) *audio_start = sb->audio_start_timestamp;
    if (audio_end) *audio_end = sb->audio_end_timestamp;
    if (gps_start) *gps_start = sb->gps_start_timestamp;
    if (gps_end) *gps_end = sb->gps_end_timestamp;
    if (sensors_start) *sensors_start = sb->sensors_start_timestamp;
    if (sensors_end) *sensors_end = sb->sensors_end_timestamp;
    if (can_start) *can_start = sb->can_start_timestamp;
    if (can_end) *can_end = sb->can_end_timestamp;

    return SUCCESS;
}

/* =========================================================================
 *  Last daily maintenance timestamp handling.
 *  The superblock_t layout is NOT changed; the first 8 bytes of reserved[] are used.
 * ========================================================================= */

uint64_t superblock_get_last_maintenance_ms(void)
{
    superblock_t *sb = superblock_get();
    if (sb == NULL) {
        return 0;
    }

    uint64_t ts_ms = 0;

    memcpy(&ts_ms, sb->reserved + SB_RESERVED_MAINT_OFFSET, sizeof(uint64_t));

    return ts_ms;
}

int superblock_set_last_maintenance_ms(uint64_t ts_ms)
{
    superblock_t *sb = superblock_get();
    if (sb == NULL) {
        return ERROR_STORAGE_NOT_READY;
    }

    /* store timestamp in the dedicated reserved[] area */
    memcpy(sb->reserved + SB_RESERVED_MAINT_OFFSET, &ts_ms, sizeof(uint64_t));

    /* update superblock modification timestamp */
    sb->last_modified = (uint64_t)time(NULL) * 1000ULL;

    /* save superblock to device */
    int rc = write_superblock(sb);
    if (rc != SUCCESS) {
        log_error("superblock_set_last_maintenance_ms: write_superblock failed: %d", rc);
        return rc;
    }

    log_info("Superblock: last daily maintenance set to %lu ms",
             (unsigned long)ts_ms);

    return SUCCESS;
}

int superblock_validate_integrity(void)
{
    superblock_t tmp;
    int rc = read_superblock(&tmp);
    if (rc != SUCCESS) {
        log_error("superblock_validate_integrity: read_superblock failed: %d", rc);
        return rc;
    }

    return validate_superblock_internal(&tmp);
}