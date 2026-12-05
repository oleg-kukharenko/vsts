#include "export_manager.h"
#include "raw_storage.h"
#include "camera_state.h"
#include "system_log.h"
#include "logger.h"
#include "storage_manager.h"
#include "rtp_receiver.h"
#include "common_utils.h"
#include "errors.h"
#include "common.h"
#include "time_management.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <errno.h>
#include <libgen.h>

static int is_start_code3(const uint8_t* p);
static int is_start_code4(const uint8_t* p);
static void set_export_owner(const char* path, int is_dir);

// Helper functions =======================================================
// Find keyframe offset for correct first-frame formation during export
static long find_first_keyframe_offset(FILE* f_tmp, int is_h265)
{
    if (!f_tmp) return -1;
    rewind(f_tmp);

    const size_t BUF_SZ = 256 * 1024;
    uint8_t* buf = (uint8_t*)malloc(BUF_SZ);
    if (!buf) return -1;

    long file_off = 0;
    size_t n = fread(buf, 1, BUF_SZ, f_tmp);
    if (n < 8) { free(buf); rewind(f_tmp); return -1; }

    // simple start code scan in the first block; usually sufficient for our chunks
    for (size_t i = 0; i + 6 < n; i++) {
        size_t sc = 0;
        if (i + 3 < n && is_start_code3(&buf[i])) sc = 3;
        else if (i + 4 < n && is_start_code4(&buf[i])) sc = 4;
        else continue;

        size_t nal_start = i + sc;
        if (nal_start >= n) break;

        if (!is_h265) {
            // H264 keyframe: IDR slice nal_type=5
            uint8_t nal_type = buf[nal_start] & 0x1F;
            if (nal_type == 5) {
                free(buf);
                rewind(f_tmp);
                return (long)i; // offset to start code
            }
        } else {
            // H265 keyframe: CRA(21), IDR_W_RADL(19), IDR_N_LP(20)
            uint8_t nal_type = (buf[nal_start] >> 1) & 0x3F;
            if (nal_type == 19 || nal_type == 20) {  // IDR only (CRA=21 is not suitable for clean random access)
                free(buf);
                rewind(f_tmp);
                return (long)i;
            }
        }
    }

    free(buf);
    rewind(f_tmp);
    return -1;
}

/* ---------------------------------------------------------------------------
 * AnnexB helpers: detect "real video" vs. AUD-only garbage
 * HEVC:
 *   nal_type = (byte0 >> 1) & 0x3F
 *   AUD = 35, VPS=32 SPS=33 PPS=34
 *   VCL (real picture slices) are typically <= 31 (e.g. IDR=19/20)
 * --------------------------------------------------------------------------- */
static int annexb_hevc_first_nal_type(const uint8_t* p, size_t n, uint8_t* out_type)
{
	if (!p || n < 6 || !out_type) return 0;

	/* find start code 00 00 00 01 or 00 00 01 */
	size_t i = 0;
	while (i + 4 <= n)
	{
		if (p[i] == 0x00 && p[i+1] == 0x00 && p[i+2] == 0x00 && p[i+3] == 0x01)
		{
			i += 4;
			break;
		}
		if (i + 3 <= n && p[i] == 0x00 && p[i+1] == 0x00 && p[i+2] == 0x01)
		{
			i += 3;
			break;
		}
		++i;
	}
	if (i + 2 > n) return 0;

	/* HEVC NAL header is at least 2 bytes */
	uint8_t b0 = p[i];
	uint8_t nal_type = (uint8_t)((b0 >> 1) & 0x3F);
	*out_type = nal_type;
	return 1;
}

static int annexb_hevc_has_vcl_or_paramsets_file(const char* path, int* out_has_vcl, int* out_has_ps)
{
	if (out_has_vcl) *out_has_vcl = 0;
	if (out_has_ps)  *out_has_ps  = 0;
	if (!path) return 0;

	FILE* f = fopen(path, "rb");
	if (!f) return 0;

	/* read a small prefix: enough to detect AUD-only content */
	uint8_t buf[4096];
	size_t rd = fread(buf, 1, sizeof(buf), f);
	fclose(f);

	if (rd < 6) return 1;

	/* rough scan: iterate start codes and collect NAL types */
	size_t i = 0;
	while (i + 6 <= rd)
	{
		size_t sc = 0;

		if (buf[i] == 0x00 && buf[i+1] == 0x00 && buf[i+2] == 0x00 && buf[i+3] == 0x01) sc = 4;
		else if (buf[i] == 0x00 && buf[i+1] == 0x00 && buf[i+2] == 0x01) sc = 3;

		if (sc)
		{
			size_t h = i + sc;
			if (h + 2 <= rd)
			{
				uint8_t nal_type = (uint8_t)((buf[h] >> 1) & 0x3F);

				/* param sets */
				if (nal_type == 32 || nal_type == 33 || nal_type == 34)
				{
					if (out_has_ps) *out_has_ps = 1;
				}
				/* VCL */
				if (nal_type <= 31)
				{
					if (out_has_vcl) *out_has_vcl = 1;
				}
			}
			i = h + 2;
			continue;
		}
		++i;
	}
	return 1;
}

// -------------------------------------------------------------
// Video timecodes: CSV from chunks via storage index table
// Format: ts_ms,start_ms,end_ms,offset,size,codec,flags
// -------------------------------------------------------------
static int generate_timecode_csv_for_camera(uint32_t camera_id,
                                            const export_request_t* request,
                                            const char* export_dir,
                                            uint64_t paramsets_prefix_size)
{
    if (!request || !export_dir) {
        return ERROR_INVALID_PARAMETER;
    }

    char filename[1024];
    int written = snprintf(filename, sizeof(filename),
                           "%s/camera_%u.timecodes.csv",
                           export_dir,
                           camera_id);
    if (written < 0 || written >= (int)sizeof(filename)) {
        log_error("Timecode CSV filename too long for camera %u", camera_id);
        return ERROR_INVALID_PARAMETER;
    }

    uint64_t start_ms = (uint64_t)request->start_time;
    uint64_t end_ms   = (uint64_t)request->end_time;

    video_chunk_header_t* chunks = NULL;
    size_t chunk_count = 0;
    int rc = raw_storage_find_video_chunks((uint8_t)camera_id,
                                           start_ms,
                                           end_ms,
                                           &chunks,
                                           &chunk_count);
    if (rc != SUCCESS) {
        log_error("Failed to collect video chunks for timecode CSV "
                  "(camera=%u, rc=%d)", camera_id, rc);
        return rc;
    }

    if (chunk_count == 0 || !chunks) {
        free(chunks);
        log_info("No video chunks for camera %u in [%llu..%llu] — "
                 "timecode CSV will not be created",
                 camera_id,
                 (unsigned long long)start_ms,
                 (unsigned long long)end_ms);
        return SUCCESS;
    }

    FILE* f = fopen(filename, "w");
    if (!f) {
        log_error("Failed to open timecode CSV file %s for camera %u: %s",
                  filename, camera_id, strerror(errno));
        free(chunks);
        return ERROR_WRITE_FAILED;
    }

    // header
    // IMPORTANT: offset is the position in the EXPORTED file (camera_X.h26x),
    // NOT in raw storage. Computed cumulatively starting from param-sets prefix size.
    // Param-sets (VPS/SPS/PPS) are prepended to the file; their size = paramsets_prefix_size.
    fprintf(f, "ts_ms,start_ms,end_ms,offset,size,codec,flags\n");

    // Start offset from param-sets size (prepended at the beginning of the file)
    uint64_t cumulative_offset = paramsets_prefix_size;

    for (size_t i = 0; i < chunk_count; ++i) {
        const video_chunk_header_t* h = &chunks[i];
        if (h->data_size == 0) {
            continue;
        }

        fprintf(f, "%llu,%llu,%llu,%llu,%u,%u,%u\n",
                (unsigned long long)h->start_timestamp,
                (unsigned long long)h->start_timestamp,
                (unsigned long long)h->end_timestamp,
                (unsigned long long)cumulative_offset,
                (unsigned)h->data_size,
                (unsigned)h->codec_type,
                (unsigned)h->flags);

        cumulative_offset += (uint64_t)h->data_size;
    }

    log_info("Timecode CSV: camera %u, %zu chunks, total_size=%llu bytes",
             camera_id, chunk_count, (unsigned long long)cumulative_offset);

    fclose(f);
    free(chunks);

    // Make file readable by the real user if daemon runs under sudo
    set_export_owner(filename, 0 /* file */);

    log_info("Timecode CSV generated for camera %u: %s", camera_id, filename);
    return SUCCESS;
}

// --- FAST-EXPORT FIX: prepend SPS/PPS(/VPS) for Annex-B raw streams ---

#define EXPORT_PARAMSET_PREROLL_MS 5000u  // how many ms to look back to find SPS/PPS/VPS

static int is_start_code3(const uint8_t* p) { return p[0]==0 && p[1]==0 && p[2]==1; }
static int is_start_code4(const uint8_t* p) { return p[0]==0 && p[1]==0 && p[2]==0 && p[3]==1; }

static int scan_paramsets_h264(FILE* f, uint8_t** out_sps, size_t* out_sps_sz,
                               uint8_t** out_pps, size_t* out_pps_sz)
{
    *out_sps = NULL; *out_pps = NULL;
    *out_sps_sz = 0; *out_pps_sz = 0;

    if (!f) return ERROR_INVALID_PARAMETER;

    // read first ~2MB of preroll (sufficient)
    const size_t MAX_SCAN = 2 * 1024 * 1024;
    uint8_t* buf = (uint8_t*)malloc(MAX_SCAN);
    if (!buf) return ERROR_OUT_OF_MEMORY;

    size_t n = fread(buf, 1, MAX_SCAN, f);
    if (n < 8) { free(buf); return ERROR_FILE_NOT_FOUND; }

    size_t i = 0;
    while (i + 5 < n) {
        size_t sc = 0;
        if (i + 3 < n && is_start_code3(&buf[i])) sc = 3;
        else if (i + 4 < n && is_start_code4(&buf[i])) sc = 4;
        else { i++; continue; }

        size_t nal_start = i + sc;
        if (nal_start >= n) break;

        uint8_t nal_type = buf[nal_start] & 0x1F; // H264
        // find NAL end (next start code)
        size_t j = nal_start + 1;
        while (j + 4 < n) {
            if (is_start_code3(&buf[j]) || is_start_code4(&buf[j])) break;
            j++;
        }
        size_t nal_end = j;
        size_t nal_size = nal_end - i; // including start code

        if (nal_type == 7 && !*out_sps) { // SPS
            *out_sps = (uint8_t*)malloc(nal_size);
            if (!*out_sps) { free(buf); return ERROR_OUT_OF_MEMORY; }
            memcpy(*out_sps, &buf[i], nal_size);
            *out_sps_sz = nal_size;
        } else if (nal_type == 8 && !*out_pps) { // PPS
            *out_pps = (uint8_t*)malloc(nal_size);
            if (!*out_pps) { free(buf); return ERROR_OUT_OF_MEMORY; }
            memcpy(*out_pps, &buf[i], nal_size);
            *out_pps_sz = nal_size;
        }

        if (*out_sps && *out_pps) break;
        i = nal_end;
    }

    free(buf);
    return (*out_sps || *out_pps) ? SUCCESS : ERROR_FILE_NOT_FOUND;
}

static int scan_paramsets_h265(FILE* f, uint8_t** out_vps, size_t* out_vps_sz,
                               uint8_t** out_sps, size_t* out_sps_sz,
                               uint8_t** out_pps, size_t* out_pps_sz)
{
    *out_vps = NULL; *out_sps = NULL; *out_pps = NULL;
    *out_vps_sz = 0; *out_sps_sz = 0; *out_pps_sz = 0;

    if (!f) return ERROR_INVALID_PARAMETER;

    const size_t MAX_SCAN = 2 * 1024 * 1024;
    uint8_t* buf = (uint8_t*)malloc(MAX_SCAN);
    if (!buf) return ERROR_OUT_OF_MEMORY;

    size_t n = fread(buf, 1, MAX_SCAN, f);
    if (n < 8) { free(buf); return ERROR_FILE_NOT_FOUND; }

    size_t i = 0;
    while (i + 6 < n) {
        size_t sc = 0;
        if (i + 3 < n && is_start_code3(&buf[i])) sc = 3;
        else if (i + 4 < n && is_start_code4(&buf[i])) sc = 4;
        else { i++; continue; }

        size_t nal_start = i + sc;
        if (nal_start + 1 >= n) break;

        uint8_t nal_type = (buf[nal_start] >> 1) & 0x3F; // H265
        size_t j = nal_start + 2;
        while (j + 4 < n) {
            if (is_start_code3(&buf[j]) || is_start_code4(&buf[j])) break;
            j++;
        }
        size_t nal_end = j;
        size_t nal_size = nal_end - i;

        if (nal_type == 32 && !*out_vps) { // VPS
            *out_vps = (uint8_t*)malloc(nal_size);
            if (!*out_vps) { free(buf); return ERROR_OUT_OF_MEMORY; }
            memcpy(*out_vps, &buf[i], nal_size);
            *out_vps_sz = nal_size;
        } else if (nal_type == 33 && !*out_sps) { // SPS
            *out_sps = (uint8_t*)malloc(nal_size);
            if (!*out_sps) { free(buf); return ERROR_OUT_OF_MEMORY; }
            memcpy(*out_sps, &buf[i], nal_size);
            *out_sps_sz = nal_size;
        } else if (nal_type == 34 && !*out_pps) { // PPS
            *out_pps = (uint8_t*)malloc(nal_size);
            if (!*out_pps) { free(buf); return ERROR_OUT_OF_MEMORY; }
            memcpy(*out_pps, &buf[i], nal_size);
            *out_pps_sz = nal_size;
        }

        if (*out_vps && *out_sps && *out_pps) break;
        i = nal_end;
    }

    free(buf);
    return (*out_vps || *out_sps || *out_pps) ? SUCCESS : ERROR_FILE_NOT_FOUND;
}

static void free_paramsets(uint8_t** a, uint8_t** b, uint8_t** c)
{
    if (a && *a) { free(*a); *a = NULL; }
    if (b && *b) { free(*b); *b = NULL; }
    if (c && *c) { free(*c); *c = NULL; }
}

static int find_start_code(const uint8_t* b, size_t n, size_t* sc_len)
{
    if (n >= 4 && b[0]==0 && b[1]==0 && b[2]==0 && b[3]==1) { *sc_len = 4; return 1; }
    if (n >= 3 && b[0]==0 && b[1]==0 && b[2]==1)            { *sc_len = 3; return 1; }
    return 0;
}

static void chown_join(uid_t uid, gid_t gid, const char* dir, const char* leaf)
{
    char p[1024];
    int n = snprintf(p, sizeof(p), "%s/%s", dir, leaf);
    if (n <= 0 || n >= (int)sizeof(p)) {
        return;
    }

    errno = 0;
    int rc = chown(p, uid, gid);
    if (rc != 0) {
        /* Not critical for export, but should be visible in logs */
        log_warn("chown failed: path=%s uid=%u gid=%u errno=%d (%s)",
                 p, (unsigned)uid, (unsigned)gid, errno, strerror(errno));
    }
}


static void prepend_h265_param_sets(FILE* f_tmp, FILE* f_out)
{
    // Scan stream for VPS/SPS/PPS and write them at the beginning of final.
    // HEVC nal_unit_type = (nal_header_byte >> 1) & 0x3F; types of interest: 32/33/34.
    uint8_t buf[256*1024];
    size_t total = fread(buf, 1, sizeof(buf), f_tmp);
    if (total < 8) { fseek(f_tmp, 0, SEEK_SET); return; }

    int have_vps=0, have_sps=0, have_pps=0;

    for (size_t i = 0; i + 6 < total; i++) {
        size_t sc_len = 0;
        if (!find_start_code(&buf[i], total - i, &sc_len)) continue;

        size_t nal = i + sc_len;
        if (nal >= total) continue;

        uint8_t h = buf[nal];
        int nal_type = (h >> 1) & 0x3F;

        if (nal_type != 32 && nal_type != 33 && nal_type != 34) continue;

        // Find NAL end (next start code or end of buffer)
        size_t j = nal + 1;
        for (; j + 3 < total; j++) {
            size_t sc2 = 0;
            if (find_start_code(&buf[j], total - j, &sc2)) break;
        }
        size_t nal_start = i;
        size_t nal_end = j;

        fwrite(&buf[nal_start], 1, nal_end - nal_start, f_out);

        if (nal_type == 32) have_vps = 1;
        if (nal_type == 33) have_sps = 1;
        if (nal_type == 34) have_pps = 1;

        if (have_vps && have_sps && have_pps) break;
    }

    fseek(f_tmp, 0, SEEK_SET);
}

static void prepend_h264_param_sets(FILE* f_tmp, FILE* f_out)
{
    // H264 nal_type = nal_header & 0x1F; types of interest: SPS(7)/PPS(8)
    uint8_t buf[256*1024];
    size_t total = fread(buf, 1, sizeof(buf), f_tmp);
    if (total < 8) { fseek(f_tmp, 0, SEEK_SET); return; }

    int have_sps=0, have_pps=0;

    for (size_t i = 0; i + 6 < total; i++) {
        size_t sc_len = 0;
        if (!find_start_code(&buf[i], total - i, &sc_len)) continue;

        size_t nal = i + sc_len;
        if (nal >= total) continue;

        int nal_type = buf[nal] & 0x1F;
        if (nal_type != 7 && nal_type != 8) continue;

        size_t j = nal + 1;
        for (; j + 3 < total; j++) {
            size_t sc2 = 0;
            if (find_start_code(&buf[j], total - j, &sc2)) break;
        }

        fwrite(&buf[i], 1, j - i, f_out);

        if (nal_type == 7) have_sps = 1;
        if (nal_type == 8) have_pps = 1;

        if (have_sps && have_pps) break;
    }

    fseek(f_tmp, 0, SEEK_SET);
}

// Determine target owner
static int get_owner_from_path(const char* path, uid_t* out_uid, gid_t* out_gid)
{
    if (!path || !out_uid || !out_gid) return -1;

    struct stat st;
    if (stat(path, &st) != 0) return -1;

    *out_uid = st.st_uid;
    *out_gid = st.st_gid;
    return 0;
}

// ---------------- Utility: set owner/permissions for export paths ----------------
//
// If the daemon is run via sudo, SUDO_UID/SUDO_GID point to the real user.
// These are used so export files/directories are owned by the original user, not root.
//
static void set_export_owner(const char* path, int is_dir)
{
    if (!path) return;

    uid_t uid = (uid_t)-1;
    gid_t gid = (gid_t)-1;
    int have_target = 0;

    // 1) If launched via sudo, use SUDO_UID/SUDO_GID
    const char* sudo_uid_str = getenv("SUDO_UID");
    const char* sudo_gid_str = getenv("SUDO_GID");
    if (sudo_uid_str && sudo_gid_str) {
        char* endptr = NULL;
        errno = 0;
        long uid_long = strtol(sudo_uid_str, &endptr, 10);
        if (errno == 0 && endptr != sudo_uid_str && uid_long >= 0) {
            errno = 0;
            long gid_long = strtol(sudo_gid_str, &endptr, 10);
            if (errno == 0 && endptr != sudo_gid_str && gid_long >= 0) {
                uid = (uid_t)uid_long;
                gid = (gid_t)gid_long;
                have_target = 1;
            }
        }
    }

    // 2) If no sudo env vars (pkexec/polkit), use parent directory owner
    if (!have_target) {
        char tmp[1024];
        if (strlen(path) < sizeof(tmp)) {
            snprintf(tmp, sizeof(tmp), "%s", path);
            char* d = dirname(tmp);
            uid_t pu = 0;
            gid_t pg = 0;
            if (d && get_owner_from_path(d, &pu, &pg) == 0) {
                uid = pu;
                gid = pg;
                have_target = 1;
            }
        }
    }

    if (!have_target) {
        // could not determine owner — just return
        return;
    }

    if (chown(path, uid, gid) != 0) {
        log_warn("set_export_owner: chown(%s) failed: %s", path, strerror(errno));
    }

    mode_t mode = is_dir ? 0775 : 0664;
    if (chmod(path, mode) != 0) {
        log_warn("set_export_owner: chmod(%s, 0%o) failed: %s",
                 path, (unsigned)mode, strerror(errno));
    }
}



// Global variables for export management
static export_progress_t g_current_progress;
static pthread_mutex_t g_export_mutex = PTHREAD_MUTEX_INITIALIZER;
static int g_export_active = 0;

// Internal structures
typedef struct {
    FILE* audio_file;
    FILE* metadata_file;
    char export_dir[1024];  // Enlarged buffer size
    uint32_t camera_mask;
} export_session_t;


// -------------------------------------------------------------
// Timecode sidecar for video: JSON from raw data chunks
// -------------------------------------------------------------
static int generate_timecode_sidecar_for_camera(uint32_t camera_id,
                                                const export_request_t* request,
                                                const char* export_dir)
{
    if (!request || !export_dir) {
        return ERROR_INVALID_PARAMETER;
    }

    char filename[1024];
    int written = snprintf(filename, sizeof(filename),
                           "%s/camera_%u_timecodes.json",
                           export_dir,
                           camera_id);
    if (written < 0 || written >= (int)sizeof(filename)) {
        log_error("Timecode sidecar filename too long for camera %u", camera_id);
        return ERROR_INVALID_PARAMETER;
    }

    // export_request_t times are in milliseconds, same as raw_storage_export_to_file_ex
    uint64_t start_ms = (uint64_t)request->start_time;
    uint64_t end_ms   = (uint64_t)request->end_time;

    video_chunk_header_t* chunks = NULL;
    size_t chunk_count = 0;
    int rc = raw_storage_find_video_chunks((uint8_t)camera_id,
                                           start_ms,
                                           end_ms,
                                           &chunks,
                                           &chunk_count);
    if (rc != SUCCESS) {
        log_error("Failed to collect video chunks for timecode sidecar "
                  "(camera=%u, rc=%d)", camera_id, rc);
        return rc;
    }

    if (chunk_count == 0 || !chunks) {
        // No chunks in the specified range — sidecar not needed
        free(chunks);
        log_info("No video chunks for camera %u in [%llu..%llu] — "
                 "timecode sidecar will not be created",
                 camera_id,
                 (unsigned long long)start_ms,
                 (unsigned long long)end_ms);
        return SUCCESS;
    }

    FILE* f = fopen(filename, "w");
    if (!f) {
        log_error("Failed to open timecode sidecar file %s for camera %u",
                  filename, camera_id);
        free(chunks);
        return ERROR_WRITE_FAILED;
    }

    fprintf(f, "{\n");
    fprintf(f, "  \"camera_id\": %u,\n", camera_id);
    fprintf(f, "  \"time_range\": {\n");
    fprintf(f, "    \"start_ms\": %llu,\n", (unsigned long long)start_ms);
    fprintf(f, "    \"end_ms\": %llu\n",   (unsigned long long)end_ms);
    fprintf(f, "  },\n");
    fprintf(f, "  \"segments\": [\n");

    int first = 1;
    for (size_t i = 0; i < chunk_count; ++i) {
        const video_chunk_header_t* h = &chunks[i];
        if (h->data_size == 0) {
            continue;
        }

        if (!first) {
            fprintf(f, ",\n");
        }
        fprintf(f,
                "    {\"start_ms\": %llu, \"end_ms\": %llu, \"data_size\": %u}",
                (unsigned long long)h->start_timestamp,
                (unsigned long long)h->end_timestamp,
                (unsigned)h->data_size);
        first = 0;
    }
    fprintf(f, "\n  ]\n");
    fprintf(f, "}\n");

    fclose(f);
    free(chunks);

    // Make file readable by the real user if daemon runs under sudo
    set_export_owner(filename, 0 /* file */);

    log_info("Timecode sidecar generated for camera %u: %s",
             camera_id, filename);
    return SUCCESS;
}

// -------------------------------------------------------------
// Audio: chunk list + gaps.json
// -------------------------------------------------------------
extern int raw_storage_list_audio_chunks(uint64_t start_time, uint64_t end_time,
                                         audio_chunk_header_t **out_chunks, size_t *out_count);

static int generate_audio_gaps_sidecar(const export_request_t* request, const char* export_dir)
{
    if (!request || !export_dir) {
        return ERROR_INVALID_PARAMETER;
    }

    char filename[1024];
    int written = snprintf(filename, sizeof(filename), "%s/audio_gaps.json", export_dir);
    if (written < 0 || written >= (int)sizeof(filename)) {
        log_error("Audio gaps filename too long");
        return ERROR_INVALID_PARAMETER;
    }

    uint64_t start_ms = (uint64_t)request->start_time;
    uint64_t end_ms   = (uint64_t)request->end_time;

    audio_chunk_header_t* chunks = NULL;
    size_t chunk_count = 0;

    int rc = raw_storage_list_audio_chunks(start_ms, end_ms, &chunks, &chunk_count);
    if (rc != SUCCESS) {
        log_warn("raw_storage_list_audio_chunks failed rc=%d", rc);
        return rc;
    }

    FILE* f = fopen(filename, "w");
    if (!f) {
        log_error("Failed to create %s: %s", filename, strerror(errno));
        free(chunks);
        return ERROR_DEVICE_IO;
    }

    fprintf(f, "{\n");
    fprintf(f, "  \"time_range\": {\"start_ms\": %llu, \"end_ms\": %llu},\n",
            (unsigned long long)start_ms, (unsigned long long)end_ms);

    fprintf(f, "  \"chunks\": [\n");
    for (size_t i = 0; i < chunk_count; ++i) {
        const audio_chunk_header_t* h = &chunks[i];
        fprintf(f,
                "    {\"start_ms\": %llu, \"end_ms\": %llu, \"data_size\": %u, \"sample_rate\": %u, \"channels\": %u}%s\n",
                (unsigned long long)h->start_timestamp,
                (unsigned long long)h->end_timestamp,
                (unsigned)h->data_size,
                (unsigned)h->sample_rate,
                (unsigned)h->channels,
                (i + 1 < chunk_count) ? "," : "");
    }
    fprintf(f, "  ],\n");

    fprintf(f, "  \"gaps\": [\n");
    uint64_t cursor = start_ms;
    int first_gap = 1;

    for (size_t i = 0; i < chunk_count; ++i) {
        const audio_chunk_header_t* h = &chunks[i];

        if (h->start_timestamp > cursor) {
            if (!first_gap) fprintf(f, ",\n");
            fprintf(f, "    {\"start_ms\": %llu, \"end_ms\": %llu}",
                    (unsigned long long)cursor,
                    (unsigned long long)h->start_timestamp);
            first_gap = 0;
        }

        if (h->end_timestamp > cursor) {
            cursor = h->end_timestamp;
        }
    }

    if (cursor < end_ms) {
        if (!first_gap) fprintf(f, ",\n");
        fprintf(f, "    {\"start_ms\": %llu, \"end_ms\": %llu}",
                (unsigned long long)cursor,
                (unsigned long long)end_ms);
        first_gap = 0;
    }

    if (!first_gap) fprintf(f, "\n");
    fprintf(f, "  ]\n");
    fprintf(f, "}\n");

    fclose(f);
    free(chunks);

    set_export_owner(filename, 0);
    log_info("Audio gaps sidecar generated: %s", filename);
    return SUCCESS;
}


// Private functions
static int create_export_directory(const char* base_path, char* output_dir, size_t dir_size);
static int open_export_files(export_session_t* session, const export_request_t* request);
static void close_export_files(export_session_t* session);
static int generate_metadata(export_session_t* session, const export_request_t* request);
static void update_progress(uint32_t percent, const char* operation);

int export_manager_init(void) {
    pthread_mutex_init(&g_export_mutex, NULL);
    memset(&g_current_progress, 0, sizeof(g_current_progress));
    g_export_active = 0;

    log_info("Export manager initialized");
    system_log_add_entry(EVENT_TYPE_SYSTEM, 0, SEVERITY_INFO, "Export manager initialized");
    return SUCCESS;
}

int export_manager_cleanup(void) {
    pthread_mutex_destroy(&g_export_mutex);
    log_info("Export manager cleanup completed");
    return SUCCESS;
}

/**
 * New video+audio export variant:
 *  - video is read NOT from RAM via data_synchronizer, but directly from storage
 *    via indexed functions storage_manager_export_video_data()
 *    (internally uses raw_storage_export_to_file_ex with fast index lookup);
 *  - audio is read from storage via raw_storage_read_audio_data()
 *    for the same time range and written to audio.pcm;
 *  - metadata (camera mask, intervals, stream interruptions) is generated as before.
 */
int export_manager_create_video_with_audio(const export_request_t* request) {
    if (!request) {
        return ERROR_INVALID_PARAMETER;
    }

    log_info("Creating synchronized video export with audio (disk-based)");
    update_progress(0, "Starting synchronized export");

    // Initialize export session
    export_session_t session;
    memset(&session, 0, sizeof(session));
    session.camera_mask = request->camera_mask;

    // Create export directory

    const char* last = strrchr(request->output_path, '/');
    last = last ? (last + 1) : request->output_path;
    int rc = 0;

    // Production mode:
    // - video_export raw/ts expects --out <dir>
    // - tl-mjpeg (probe) currently passes a file path (...annexb.tmp)
    //   => for compatibility, treat base_dir = dirname(file_path)
    const char* base_path = request->output_path;
    char base_local[1024];
    base_local[0] = '\0';

    // 1) If export_XXXX_YYYY was passed as a ready directory, use it as-is
    if (strncmp(last, "export_", 7) == 0) {
        if (strlen(request->output_path) + 1 > sizeof(session.export_dir)) {
            log_error("Export directory path too long");
            return ERROR_INVALID_PARAMETER;
        }
        snprintf(session.export_dir, sizeof(session.export_dir), "%s", request->output_path);
        rc = SUCCESS;
    } else {
        // 2) If output_path is a directory, use as-is.
        //    If it is a file/nonexistent path with extension -> use dirname().
        struct stat st;
        int st_rc = stat(request->output_path, &st);

        if (st_rc == 0 && S_ISDIR(st.st_mode)) {
            base_path = request->output_path;
        } else {
            // Try to detect a file path by the last component:
            // - if it contains a dot (extension) OR explicitly .tmp/.mjpeg/.annexb/.h264/.h265
            // - or stat() failed (ENOENT) but looks like a file
            int looks_like_file = 0;
            if (last && strchr(last, '.') != NULL) {
                looks_like_file = 1;
            }

            if (looks_like_file) {
                // dirname() modifies the string => work on a copy
                strncpy(base_local, request->output_path, sizeof(base_local) - 1);
                base_local[sizeof(base_local) - 1] = '\0';

                char* d = dirname(base_local);
                if (d && d[0] != '\0') {
                    base_path = d;
                    log_warn("EXPORT: output_path looks like a file, using base_dir='%s' (from '%s')",
                             base_path, request->output_path);
                } else {
                    // fallback: current directory
                    base_path = ".";
                    log_warn("EXPORT: dirname() failed for '%s', using base_dir='.'", request->output_path);
                }
            } else {
                // Looks like a directory (or intended as one) — use as-is.
                base_path = request->output_path;
            }
        }

        rc = create_export_directory(base_path,
                                     session.export_dir,
                                     sizeof(session.export_dir));
    }

    if (rc != SUCCESS) {
        log_error("Failed to create export directory");
        return rc;
    }

    update_progress(5, "Export directory created");

    // Open auxiliary files (audio + metadata)
    rc = open_export_files(&session, request);
    if (rc != SUCCESS) {
        log_error("Failed to open export files");
        return rc;
    }

    update_progress(10, "Export files opened");

    // ---------------- PER-CAMERA VIDEO EXPORT (FROM STORAGE) ----------------
    // No index checkpoint here: the in-memory index is updated on every
    // chunk write (add_to_camera_index), and searches use it directly. The
    // checkpoint only serves the next start and is saved on a clean stop.
    // Saving it here wrote the whole index (hundreds of MB with a large
    // device) once per export request, and an export makes one request per
    // chunk; on a USB stick that stalled the export for minutes.

    log_info("Exporting video from raw storage using indices");

    int exported_any = 0;

    for (uint32_t cam0 = 0; cam0 < MAX_CAMERAS; ++cam0)
    {
        /* IMPORTANT: declarations at block start (C89/gnu89 compatible) */
        const uint32_t cam1 = cam0 + 1;

        const char* codec_str = NULL;
        int is_h265 = 0;
        const char* extension = NULL;

        char final_video_filename[1024];
        char tmp_video_filename[1024];
        int written = 0;

        /* camera_mask bits = cam0 (0..19) */
        if (!(request->camera_mask & (1u << cam0)))
            continue;

        /* codec is determined by cam0 (index), NOT by cam1 */
        codec_str = get_camera_codec_string((uint8_t)cam0);
        is_h265 = (codec_str && strcmp(codec_str, "h265") == 0);
        extension = is_h265 ? ".h265" : ".h264";

        written = snprintf(final_video_filename,
                           sizeof(final_video_filename),
                           "%s/camera_%d%s",
                           session.export_dir,
                           (int)cam0,
                           extension);
        if (written < 0 || written >= (int)sizeof(final_video_filename)) {
            log_error("Final video filename too long for camera %u", (unsigned)cam1);
            close_export_files(&session);
            return ERROR_INVALID_PARAMETER;
        }

        /* Temporary file written directly by storage_manager */
        written = snprintf(tmp_video_filename,
                           sizeof(tmp_video_filename),
                           "%s/camera_%d%s.tmp",
                           session.export_dir,
                           (int)cam0,
                           extension);
        if (written < 0 || written >= (int)sizeof(tmp_video_filename)) {
            log_error("Tmp video filename too long for camera %u", (unsigned)cam1);
            close_export_files(&session);
            return ERROR_INVALID_PARAMETER;
        }

        log_info("Exporting camera %u to temporary file %s (time range %lu-%lu)",
                 (unsigned)cam1,
                 tmp_video_filename,
                 (unsigned long)request->start_time,
                 (unsigned long)request->end_time);

        /* 1) Export data from storage to tmp file */
        log_debug("EXPORT_MGR CAM: cam0=%u cam1=%u bit0=%u codec='%s' is_h265=%d tmp='%s' range=[%llu..%llu)",
                (unsigned)cam0,
                (unsigned)cam1,
                (unsigned)cam0,
                codec_str ? codec_str : "(null)",
                is_h265,
                tmp_video_filename,
                (unsigned long long)request->start_time,
                (unsigned long long)request->end_time);

        int inline_vcl = 0, inline_paramsets = 0;
        rc = storage_manager_export_video_data_ex((uint32_t)cam0,
                                              request->start_time,
                                              request->end_time,
                                              tmp_video_filename,
                                              &inline_vcl,
                                              &inline_paramsets);

        log_debug("EXPORT_MGR CAM: cam=%u storage_manager_export_video_data rc=%d vcl=%d ps=%d errno=%d(%s)",
                 (unsigned)cam1, rc, inline_vcl, inline_paramsets, errno, strerror(errno));

        if (rc == ERROR_FILE_NOT_FOUND) {
            log_info("No video data for camera %u in requested interval, skipping", (unsigned)cam1);
            unlink(tmp_video_filename);
            continue;
        }

        if (rc != SUCCESS) {
            log_error("Failed to export video for camera %u rc=%d", (unsigned)cam1, rc);
            /* continue vs abort policy applies here */
            unlink(tmp_video_filename);
            continue;
        }

        exported_any = 1;

        // Guard against "SUCCESS but tmp not created/empty"
        struct stat st_tmp;
        errno = 0;

        if (stat(tmp_video_filename, &st_tmp) != 0 || st_tmp.st_size == 0) {
            log_debug("EXPORT_MGR CAM: cam=%d tmp_stat_fail errno=%d(%s) size=%lld path='%s'",
                      cam1,
                      errno, strerror(errno),
                      (long long)st_tmp.st_size,
                      tmp_video_filename);
            log_warn("Tmp video file missing/empty after export for camera %d: %s",
                    cam1, tmp_video_filename);
            unlink(tmp_video_filename);
            continue;
        }

        /* -----------------------------------------------------------------------
        * BUGFIX: sometimes storage_manager_export_video_data returns SUCCESS,
        * but actually writes only a HEVC AUD (7 bytes: 00 00 00 01 46 01 50).
        * This is NOT real video, and the downstream pipeline gets a dummy.
        * Discard such cases as "no data".
        * ----------------------------------------------------------------------- */
        /* VCL check: use inline result from NAL scan (avoids re-reading entire file) */
        {
            int has_vcl = inline_vcl;
            if (!has_vcl)
            {
                log_warn("Camera %u: tmp contains no VCL (real frames). size=%lld -> treat as NO DATA",
                         cam1, (long long)st_tmp.st_size);
                unlink(tmp_video_filename);
                continue;
            }
        }

        // 2) Assemble final file: VPS/SPS/PPS + tmp contents

        // --- FAST-EXPORT FIX: extract param-sets from preroll before start_time ---
        uint8_t *ps_a = NULL, *ps_b = NULL, *ps_c = NULL;
        size_t ps_a_sz = 0, ps_b_sz = 0, ps_c_sz = 0;

        /* Skip preroll when NAL fix already found & prepended param sets */
        if (!inline_paramsets) {
            char ps_tmp_filename[1024];
            written = snprintf(ps_tmp_filename, sizeof(ps_tmp_filename),
                               "%s/camera_%d%s.ps.tmp",
                               session.export_dir, (int)cam0, extension);
            if (written > 0 && written < (int)sizeof(ps_tmp_filename)) {
                uint64_t ps_start = request->start_time;
                if (ps_start > EXPORT_PARAMSET_PREROLL_MS) ps_start -= EXPORT_PARAMSET_PREROLL_MS;
                else ps_start = 0;

                int ps_rc = storage_manager_export_video_data((uint32_t)cam0,
                                                             ps_start,
                                                             request->start_time,
                                                             ps_tmp_filename);
                if (ps_rc == SUCCESS) {
                    FILE* f_ps = fopen(ps_tmp_filename, "rb");
                    if (f_ps) {
                        if (is_h265) {
                            (void)scan_paramsets_h265(f_ps, &ps_a, &ps_a_sz, &ps_b, &ps_b_sz, &ps_c, &ps_c_sz);
                        } else {
                            (void)scan_paramsets_h264(f_ps, &ps_a, &ps_a_sz, &ps_b, &ps_b_sz);
                        }
                        fclose(f_ps);
                    }
                }
                unlink(ps_tmp_filename);
            }
        } else {
            log_info("Camera %d: param sets found inline by NAL fix, skipping preroll export", cam1);
        }
                
        /* --- Assemble final file ---
         * When NAL fix already embedded param sets inline, skip the entire
         * scan-and-copy cycle: just rename tmp → final (O(1)).
         * Otherwise, prepend param sets from preroll and copy. */
        uint64_t paramsets_total_size = 0;

        if (inline_paramsets && !ps_a && !ps_b && !ps_c) {
            /* Fast path: NAL fix already has param sets in the stream.
             * No need to prepend anything — just rename tmp to final. */
            if (rename(tmp_video_filename, final_video_filename) != 0) {
                log_error("Camera %d: rename(%s -> %s) failed: %s",
                          cam1, tmp_video_filename, final_video_filename, strerror(errno));
                close_export_files(&session);
                return ERROR_DEVICE_IO;
            }
            log_info("Camera %d: renamed tmp→final (param sets inline, zero-copy)", cam1);
        } else {
            /* Slow path: need to prepend param sets before video data */
            FILE *f_tmp = fopen(tmp_video_filename, "rb");
            if (!f_tmp) {
                log_error("Failed to open tmp video file %s for camera %d: %s",
                          tmp_video_filename, cam1, strerror(errno));
                close_export_files(&session);
                return ERROR_DEVICE_IO;
            }

            if (is_h265) {
                if (!ps_a && !ps_b && !ps_c) {
                    rewind(f_tmp);
                    (void)scan_paramsets_h265(f_tmp, &ps_a, &ps_a_sz, &ps_b, &ps_b_sz, &ps_c, &ps_c_sz);
                    log_info("Camera %d: paramsets scan fallback from TMP (H265): VPS=%zu SPS=%zu PPS=%zu",
                             cam1, ps_a_sz, ps_b_sz, ps_c_sz);
                }
            } else {
                if (!ps_a && !ps_b) {
                    rewind(f_tmp);
                    (void)scan_paramsets_h264(f_tmp, &ps_a, &ps_a_sz, &ps_b, &ps_b_sz);
                    log_info("Camera %d: paramsets scan fallback from TMP (H264): SPS=%zu PPS=%zu",
                        cam1, ps_a_sz, ps_b_sz);
                }
            }
            rewind(f_tmp);

            FILE *f_out = fopen(final_video_filename, "wb");
            if (!f_out) {
                log_error("Failed to open final video file %s for camera %d: %s",
                          final_video_filename, cam1, strerror(errno));
                fclose(f_tmp);
                close_export_files(&session);
                return ERROR_DEVICE_IO;
            }

            if (is_h265) {
                if (ps_a && ps_a_sz) fwrite(ps_a, 1, ps_a_sz, f_out);
                if (ps_b && ps_b_sz) fwrite(ps_b, 1, ps_b_sz, f_out);
                if (ps_c && ps_c_sz) fwrite(ps_c, 1, ps_c_sz, f_out);
                paramsets_total_size = ps_a_sz + ps_b_sz + ps_c_sz;
                log_info("Camera %d: param-sets prepended (H265): VPS=%zu SPS=%zu PPS=%zu",
                         cam1, ps_a_sz, ps_b_sz, ps_c_sz);
                free_paramsets(&ps_a, &ps_b, &ps_c);
            } else {
                if (ps_a && ps_a_sz) fwrite(ps_a, 1, ps_a_sz, f_out);
                if (ps_b && ps_b_sz) fwrite(ps_b, 1, ps_b_sz, f_out);
                paramsets_total_size = ps_a_sz + ps_b_sz;
                log_info("Camera %d: param-sets prepended (H264): SPS=%zu PPS=%zu",
                         cam1, ps_a_sz, ps_b_sz);
                free_paramsets(&ps_a, &ps_b, NULL);
            }

            uint8_t copy_buf[256 * 1024];
            size_t bytes_read;
            while ((bytes_read = fread(copy_buf, 1, sizeof(copy_buf), f_tmp)) > 0) {
                size_t bytes_written = fwrite(copy_buf, 1, bytes_read, f_out);
                if (bytes_written != bytes_read) {
                    log_error("Failed to copy tmp video to final file for camera %d", cam1);
                    fclose(f_tmp);
                    fclose(f_out);
                    unlink(tmp_video_filename);
                    close_export_files(&session);
                    return ERROR_WRITE_FAILED;
                }
            }

            fclose(f_tmp);
            fclose(f_out);
            unlink(tmp_video_filename);
        }

        // Make final video file accessible to the real user (if daemon runs under sudo)
        set_export_owner(final_video_filename, 0 /* file */);

        log_info("Final video file for camera %d created: %s",
                 cam1, final_video_filename);
        
        /* Sidecar generation: skip for fast path (only slow path uses timecodes) */
        if (!request->skip_sidecars) {
            int tc_rc = generate_timecode_sidecar_for_camera((uint32_t)cam0,
                                                             request,
                                                             session.export_dir);
            if (tc_rc != SUCCESS) {
                log_warn("Failed to generate timecode sidecar for camera %d, rc=%d",
                         cam1, tc_rc);
            }
            int tc_csv_rc = generate_timecode_csv_for_camera((uint32_t)cam0,
                                                             request,
                                                             session.export_dir,
                                                             paramsets_total_size);
            if (tc_csv_rc != SUCCESS) {
                log_warn("Failed to generate timecode CSV for camera %d, rc=%d",
                        cam1, tc_csv_rc);
            }
        } else {
            log_info("Camera %d: skipping sidecar generation (fast path)", cam1);
        }

    }
    
    if (!exported_any) {
        log_error("No cameras exported in requested interval");
        close_export_files(&session);
        return ERROR_FILE_NOT_FOUND;
    }


    update_progress(60, "Video export completed");

    
    // ---------------- AUDIO EXPORT (FROM STORAGE) ----------------
    if (request->include_audio) {
        log_info("Exporting audio from raw storage");

        uint8_t* audio_data = NULL;
        uint32_t audio_size = 0;

        rc = raw_storage_read_audio_data(request->start_time,
                                         request->end_time,
                                         &audio_data,
                                         &audio_size);
        if (rc == ERROR_FILE_NOT_FOUND) {
            log_info("No audio data for requested time range");
            audio_data = NULL;
            audio_size = 0;
            rc = SUCCESS;
        } else if (rc != SUCCESS) {
            log_error("raw_storage_read_audio_data() failed: %d", rc);
            close_export_files(&session);
            return rc;
        }


        if (audio_size > 0 && audio_data != NULL && session.audio_file != NULL) {
            size_t written = fwrite(audio_data, 1, audio_size, session.audio_file);
            if (written != audio_size) {
                log_error("Failed to write audio data to file (written=%zu, expected=%u)",
                          written,
                          audio_size);
                free(audio_data);
                close_export_files(&session);
                return ERROR_WRITE_FAILED;
            }

            log_info("Audio export completed: %u bytes written", audio_size);
        } else {
            log_info("No audio data for requested time range");
        }

        free(audio_data);

        /* audio gaps sidecar — skip for fast path (unused, costs full audio area scan) */
        if (!request->skip_sidecars) {
            int ag_rc = generate_audio_gaps_sidecar(request, session.export_dir);
            if (ag_rc != SUCCESS) {
                log_warn("Failed to generate audio_gaps.json rc=%d", ag_rc);
            }
        }
    }
    update_progress(80, "Audio export completed");


    // ---------------- METADATA GENERATION ----------------
    update_progress(85, "Generating metadata");
    rc = generate_metadata(&session, request);
    if (rc != SUCCESS) {
        log_error("Failed to generate metadata, rc=%d", rc);
        close_export_files(&session);
        return rc;
    }
    // With pkexec there is no SUDO_UID — derive file ownership from export_dir owner
    uid_t duid = 0; gid_t dgid = 0;
    if (get_owner_from_path(session.export_dir, &duid, &dgid) == 0) {
        char p[1024];
        chown_join(duid, dgid, session.export_dir, "telemetry.csv");
        chown_join(duid, dgid, session.export_dir, "telemetry.json");
        chown_join(duid, dgid, session.export_dir, "metadata.json");
        chown_join(duid, dgid, session.export_dir, "audio.pcm");
    }

    // Close files and finalize
    close_export_files(&session);

    update_progress(100, "Export completed");

    log_info("Synchronized video export completed: %s", session.export_dir);
    system_log_add_entry(EVENT_TYPE_EXPORT, 0, SEVERITY_INFO,
                         "Synchronized video export completed");

    return SUCCESS;
}

// Create split telemetry JSON file
static int export_manager_write_split_telemetry_json(const export_request_t* request, const char* export_dir)
{
    if (!request || !export_dir) return ERROR_INVALID_PARAMETER;

    /* GPS */
    if (request->include_gps) {
        gps_data_t* rec = NULL;
        uint32_t cnt = 0;
        int rc = storage_manager_read_gps_data(request->start_time, request->end_time, &rec, &cnt);
        if (rc == SUCCESS && cnt > 0 && rec) {
            char fn[1024];
            int n = snprintf(fn, sizeof(fn), "%s/telemetry_gps.json", export_dir);
            if (n <= 0 || n >= (int)sizeof(fn)) {
                log_error("EXPORT: path too long (gps): export_dir=%s", export_dir);
                free(rec);
                return ERROR;
            }

            FILE* f = fopen(fn, "w");
            if (!f) {
                log_error("EXPORT: fopen failed (gps): fn=%s errno=%d (%s)", fn, errno, strerror(errno));
                free(rec);
                return ERROR;
            }

            fprintf(f, "{\n  \"gps\": [\n");
            for (uint32_t i = 0; i < cnt; i++) {
                fprintf(f,
                        "    {\"timestamp\": %llu, \"latitude\": %.6f, \"longitude\": %.6f, \"altitude\": %.2f, \"speed\": %.2f, \"course\": %.2f, \"satellites\": %u, \"fix_type\": %u}%s\n",
                        (unsigned long long)rec[i].timestamp,
                        rec[i].latitude, rec[i].longitude,
                        rec[i].altitude, rec[i].speed, rec[i].course,
                        (unsigned)rec[i].satellites, (unsigned)rec[i].fix_type,
                        (i + 1 < cnt) ? "," : "");
            }
            fprintf(f, "  ]\n}\n");

            if (fclose(f) != 0) {
                log_warn("EXPORT: fclose failed (gps): fn=%s errno=%d (%s)", fn, errno, strerror(errno));
                /* do not fail the export due to fclose */
            }

            set_export_owner(fn, 0);
            free(rec);
        } else if (rec) {
            free(rec);
        }
    }

    /* SENSORS */
    if (request->include_sensors) {
        sensors_data_t* rec = NULL;
        uint32_t cnt = 0;
        int rc = storage_manager_read_sensors_data(request->start_time, request->end_time, &rec, &cnt);
        if (rc == SUCCESS && cnt > 0 && rec) {
            char fn[1024];
            int n = snprintf(fn, sizeof(fn), "%s/telemetry_sensors.json", export_dir);
            if (n <= 0 || n >= (int)sizeof(fn)) {
                log_error("EXPORT: path too long (sensors): export_dir=%s", export_dir);
                free(rec);
                return ERROR;
            }

            FILE* f = fopen(fn, "w");
            if (!f) {
                log_error("EXPORT: fopen failed (sensors): fn=%s errno=%d (%s)", fn, errno, strerror(errno));
                free(rec);
                return ERROR;
            }

            fprintf(f, "{\n  \"sensors\": [\n");
            for (uint32_t i = 0; i < cnt; i++) {
                fprintf(f,
                        "    {\"timestamp\": %llu, \"acceleration_x\": %.3f, \"acceleration_y\": %.3f, \"acceleration_z\": %.3f, \"temperature\": %.2f, \"humidity\": %.2f}%s\n",
                        (unsigned long long)rec[i].timestamp,
                        rec[i].acceleration_x, rec[i].acceleration_y, rec[i].acceleration_z,
                        rec[i].temperature, rec[i].humidity,
                        (i + 1 < cnt) ? "," : "");
            }
            fprintf(f, "  ]\n}\n");

            if (fclose(f) != 0) {
                log_warn("EXPORT: fclose failed (sensors): fn=%s errno=%d (%s)", fn, errno, strerror(errno));
            }

            set_export_owner(fn, 0);
            free(rec);
        } else if (rec) {
            free(rec);
        }
    }

    /* CAN */
    if (request->include_can) {
        can_data_t* rec = NULL;
        uint32_t cnt = 0;
        int rc = storage_manager_read_can_data(request->start_time, request->end_time, &rec, &cnt);
        if (rc == SUCCESS && cnt > 0 && rec) {
            char fn[1024];
            int n = snprintf(fn, sizeof(fn), "%s/telemetry_can.json", export_dir);
            if (n <= 0 || n >= (int)sizeof(fn)) {
                log_error("EXPORT: path too long (can): export_dir=%s", export_dir);
                free(rec);
                return ERROR;
            }

            FILE* f = fopen(fn, "w");
            if (!f) {
                log_error("EXPORT: fopen failed (can): fn=%s errno=%d (%s)", fn, errno, strerror(errno));
                free(rec);
                return ERROR;
            }

            fprintf(f, "{\n  \"can\": [\n");
            for (uint32_t i = 0; i < cnt; i++) {
                fprintf(f, "    {\"timestamp_ms\": %u, \"valid_mask\": %u, "
                        "\"speed_kmh\": %.2f, \"rpm\": %.1f, \"throttle_pct\": %.1f, "
                        "\"brake_pct\": %.1f, \"fuel_pct\": %.1f, "
                        "\"coolant_temp_c\": %.1f, \"oil_temp_c\": %.1f, "
                        "\"steering_angle_deg\": %.2f, "
                        "\"turn_signals\": %u, \"door_status\": %u}%s\n",
                        rec[i].timestamp_ms, (unsigned)rec[i].valid_mask,
                        rec[i].speed_kmh, rec[i].rpm, rec[i].throttle_pct,
                        rec[i].brake_pct, rec[i].fuel_pct,
                        rec[i].coolant_temp_c, rec[i].oil_temp_c,
                        rec[i].steering_angle_deg,
                        (unsigned)rec[i].turn_signals, (unsigned)rec[i].door_status,
                        (i + 1 < cnt) ? "," : "");
            }
            fprintf(f, "  ]\n}\n");

            if (fclose(f) != 0) {
                log_warn("EXPORT: fclose failed (can): fn=%s errno=%d (%s)", fn, errno, strerror(errno));
            }

            set_export_owner(fn, 0);
            free(rec);
        } else if (rec) {
            free(rec);
        }
    }

    return SUCCESS;
}


int export_manager_create_data_export(const export_request_t* request, const char* format) {
    if (!request || !format) {
        return ERROR_INVALID_PARAMETER;
    }

    log_info("Creating data export in %s format", format);
    update_progress(0, "Starting data export");

    // Determine export directory.
    // If output_path is already export_*, use it directly (combined already created the folder).
    char export_dir[1024];
    const char* last = strrchr(request->output_path, '/');
    last = last ? (last + 1) : request->output_path;

    if (strncmp(last, "export_", 7) == 0) {
        if (strlen(request->output_path) + 1 > sizeof(export_dir)) {
            return ERROR_INVALID_PARAMETER;
        }
        snprintf(export_dir, sizeof(export_dir), "%s", request->output_path);
    } else {
        if (create_export_directory(request->output_path, export_dir, sizeof(export_dir)) != SUCCESS) {
            return ERROR_INVALID_PARAMETER;
        }
    }


    update_progress(20, "Export directory created");

    char output_file[1024];  // Enlarged buffer size
    int written = snprintf(output_file, sizeof(output_file), "%s/telemetry.%s", export_dir, format);
    if (written >= (int)sizeof(output_file)) {
        log_error("Output file path too long: %s/telemetry.%s", export_dir, format);
        return ERROR_INVALID_PARAMETER;
    }

    FILE* fp = fopen(output_file, "w");
    if (!fp) {
        log_error("Failed to create telemetry file: %s", output_file);
        return ERROR_INVALID_PARAMETER;
    }

    update_progress(40, "Writing telemetry data");

    // Export GPS data
    if (request->include_gps) {
        gps_data_t* gps_records = NULL;
        uint32_t gps_count = 0;

        int result = storage_manager_read_gps_data(request->start_time, request->end_time,
                                                   &gps_records, &gps_count);
        if (result == SUCCESS && gps_count > 0) {
            if (strcmp(format, "json") == 0) {
                fprintf(fp, "{\n  \"gps_data\": [\n");
                for (uint32_t i = 0; i < gps_count; i++) {
                    fprintf(fp, "    {\n");
                    fprintf(fp, "      \"timestamp\": %lu,\n", gps_records[i].timestamp);
                    fprintf(fp, "      \"latitude\": %.6f,\n", gps_records[i].latitude);
                    fprintf(fp, "      \"longitude\": %.6f,\n", gps_records[i].longitude);
                    fprintf(fp, "      \"altitude\": %.2f,\n", gps_records[i].altitude);
                    fprintf(fp, "      \"speed\": %.2f,\n", gps_records[i].speed);
                    fprintf(fp, "      \"course\": %.2f,\n", gps_records[i].course);
                    fprintf(fp, "      \"satellites\": %d,\n", gps_records[i].satellites);
                    fprintf(fp, "      \"fix_type\": %d\n", gps_records[i].fix_type);
                    fprintf(fp, "    }%s\n", (i < gps_count - 1) ? "," : "");
                }
                fprintf(fp, "  ]\n");
            } else if (strcmp(format, "csv") == 0) {
                fprintf(fp, "timestamp,latitude,longitude,altitude,speed,course,satellites,fix_type\n");
                for (uint32_t i = 0; i < gps_count; i++) {
                    fprintf(fp, "%lu,%.6f,%.6f,%.2f,%.2f,%.2f,%d,%d\n",
                            gps_records[i].timestamp, gps_records[i].latitude,
                            gps_records[i].longitude, gps_records[i].altitude,
                            gps_records[i].speed, gps_records[i].course,
                            gps_records[i].satellites, gps_records[i].fix_type);
                }
            }
            free(gps_records);
            log_info("Exported %u GPS records in %s format", gps_count, format);
        }
    }

    update_progress(60, "Writing sensors data");

    // Export sensors data
    if (request->include_sensors) {
        sensors_data_t* sensors_records = NULL;
        uint32_t sensors_count = 0;

        int result = storage_manager_read_sensors_data(request->start_time, request->end_time,
                                                       &sensors_records, &sensors_count);
        if (result == SUCCESS && sensors_count > 0) {
            if (strcmp(format, "json") == 0) {
                if (request->include_gps) fprintf(fp, ",\n");
                fprintf(fp, "  \"sensors_data\": [\n");
                for (uint32_t i = 0; i < sensors_count; i++) {
                    fprintf(fp, "    {\n");
                    fprintf(fp, "      \"timestamp\": %lu,\n", sensors_records[i].timestamp);
                    fprintf(fp, "      \"acceleration_x\": %.3f,\n", sensors_records[i].acceleration_x);
                    fprintf(fp, "      \"acceleration_y\": %.3f,\n", sensors_records[i].acceleration_y);
                    fprintf(fp, "      \"acceleration_z\": %.3f,\n", sensors_records[i].acceleration_z);
                    fprintf(fp, "      \"temperature\": %.1f,\n", sensors_records[i].temperature);
                    fprintf(fp, "      \"humidity\": %.1f,\n", sensors_records[i].humidity);
                    fprintf(fp, "      \"sensor_count\": %d\n", sensors_records[i].sensor_count);
                    fprintf(fp, "    }%s\n", (i < sensors_count - 1) ? "," : "");
                }
                fprintf(fp, "  ]\n");
            } else if (strcmp(format, "csv") == 0) {
                fprintf(fp, "\ntimestamp,acceleration_x,acceleration_y,acceleration_z,temperature,humidity,sensor_count\n");
                for (uint32_t i = 0; i < sensors_count; i++) {
                    fprintf(fp, "%lu,%.3f,%.3f,%.3f,%.1f,%.1f,%d\n",
                            sensors_records[i].timestamp, sensors_records[i].acceleration_x,
                            sensors_records[i].acceleration_y, sensors_records[i].acceleration_z,
                            sensors_records[i].temperature, sensors_records[i].humidity,
                            sensors_records[i].sensor_count);
                }
            }
            free(sensors_records);
            log_info("Exported %u sensors records in %s format", sensors_count, format);
        }
    }

    update_progress(80, "Writing CAN data");

    // Export CAN data
    if (request->include_can) {
        can_data_t* can_records = NULL;
        uint32_t can_count = 0;

        int result = storage_manager_read_can_data(request->start_time, request->end_time,
                                                   &can_records, &can_count);
        if (result == SUCCESS && can_count > 0) {
            if (strcmp(format, "json") == 0) {
                if (request->include_gps || request->include_sensors) fprintf(fp, ",\n");
                fprintf(fp, "  \"can_data\": [\n");
                for (uint32_t i = 0; i < can_count; i++) {
                    fprintf(fp, "    {\"timestamp_ms\": %u, \"valid_mask\": %u, "
                            "\"speed_kmh\": %.2f, \"rpm\": %.1f, \"throttle_pct\": %.1f, "
                            "\"brake_pct\": %.1f, \"fuel_pct\": %.1f, "
                            "\"coolant_temp_c\": %.1f, \"oil_temp_c\": %.1f, "
                            "\"steering_angle_deg\": %.2f, "
                            "\"turn_signals\": %u, \"door_status\": %u}%s\n",
                            can_records[i].timestamp_ms, (unsigned)can_records[i].valid_mask,
                            can_records[i].speed_kmh, can_records[i].rpm, can_records[i].throttle_pct,
                            can_records[i].brake_pct, can_records[i].fuel_pct,
                            can_records[i].coolant_temp_c, can_records[i].oil_temp_c,
                            can_records[i].steering_angle_deg,
                            (unsigned)can_records[i].turn_signals,
                            (unsigned)can_records[i].door_status,
                            (i < can_count - 1) ? "," : "");
                }
                fprintf(fp, "  ]\n");
            } else if (strcmp(format, "csv") == 0) {
                fprintf(fp, "\ntimestamp_ms,valid_mask,speed_kmh,rpm,throttle_pct,brake_pct,fuel_pct,coolant_temp_c,oil_temp_c,steering_angle_deg,turn_signals,door_status\n");
                for (uint32_t i = 0; i < can_count; i++) {
                    fprintf(fp, "%u,%u,%.2f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.2f,%u,%u\n",
                            can_records[i].timestamp_ms, (unsigned)can_records[i].valid_mask,
                            can_records[i].speed_kmh, can_records[i].rpm,
                            can_records[i].throttle_pct, can_records[i].brake_pct,
                            can_records[i].fuel_pct, can_records[i].coolant_temp_c,
                            can_records[i].oil_temp_c, can_records[i].steering_angle_deg,
                            (unsigned)can_records[i].turn_signals,
                            (unsigned)can_records[i].door_status);
                }
            }
            free(can_records);
            log_info("Exported %u CAN records in %s format", can_count, format);
        }
    }

    if (strcmp(format, "json") == 0) {
        fprintf(fp, "}\n");
    }

    fclose(fp);
    // make file accessible to the regular user (if daemon runs under sudo)
    set_export_owner(output_file, 0 /* file */);


    update_progress(100, "Data export completed");

    log_info("Data export completed: %s", output_file);
    system_log_add_entry(EVENT_TYPE_EXPORT, 0, SEVERITY_INFO,
                         "Data export completed");

    return SUCCESS;
}

int export_manager_get_export_progress(uint32_t* progress_percent, char* status_message, size_t status_size) {
    if (!progress_percent || !status_message) {
        return ERROR_INVALID_PARAMETER;
    }

    pthread_mutex_lock(&g_export_mutex);

    *progress_percent = g_current_progress.percent;
    strncpy(status_message, g_current_progress.status_message, status_size - 1);
    status_message[status_size - 1] = '\0';

    pthread_mutex_unlock(&g_export_mutex);

    return SUCCESS;
}

int export_manager_create_combined_export(const export_request_t* request) {
    if (!request) {
        return ERROR_INVALID_PARAMETER;
    }

    log_info("Creating combined synchronized export");

    // Create main export directory
    char export_dir[1024];  // Enlarged buffer size
    if (create_export_directory(request->output_path, export_dir, sizeof(export_dir)) != SUCCESS) {
        return ERROR_INVALID_PARAMETER;
    }

    // Modify request to use the new directory
    export_request_t modified_request = *request;
    modified_request.output_path = export_dir;

    // Create synchronized video-audio export
    int result = export_manager_create_video_with_audio(&modified_request);
    if (result != SUCCESS) {
        log_error("Failed to create video with audio export");
        return result;
    }

    // Create detailed telemetry export in JSON
    result = export_manager_create_data_export(&modified_request, "json");
    if (result != SUCCESS) {
        log_warn("Failed to create detailed telemetry export, continuing...");
    }

    // Create CSV export for compatibility
    result = export_manager_create_data_export(&modified_request, "csv");
    if (result != SUCCESS) {
        log_warn("Failed to create CSV telemetry export, continuing...");
    }

    // Additionally: split JSON per source (gps/can/sensors)
    int split_rc = export_manager_write_split_telemetry_json(&modified_request, export_dir);
    if (split_rc != SUCCESS) {
        log_warn("Failed to write split telemetry JSON rc=%d", split_rc);
    }
    
    log_info("Combined export completed successfully: %s", export_dir);
    system_log_add_entry(EVENT_TYPE_EXPORT, 0, SEVERITY_INFO,
                         "Combined synchronized export completed");

    return SUCCESS;
}

// ==================== PRIVATE FUNCTIONS ====================

static int create_export_directory(const char* base_path, char* output_dir, size_t dir_size) {
    if (!base_path || !output_dir) {
        return ERROR_INVALID_PARAMETER;
    }

    // If base_path is already export_*, use it directly.
    // BUT: if the directory does not exist yet (GUI may not have created it) — create it.
    const char* last = strrchr(base_path, '/');
    last = last ? (last + 1) : base_path;
    if (strncmp(last, "export_", 7) == 0) {
        if (strlen(base_path) + 1 > dir_size) {
            log_error("Export directory path too long");
            return ERROR_INVALID_PARAMETER;
        }
        snprintf(output_dir, dir_size, "%s", base_path);

        // Create directory if it does not exist yet
        if (mkdir(output_dir, 0755) != 0) {
            if (errno != EEXIST) {
                log_error("Failed to create export directory: %s, error: %s",
                      output_dir, strerror(errno));
                return ERROR_INVALID_PARAMETER;
            }
        } else {
            log_info("Export directory created (predefined): %s", output_dir);
        }

        // Apply owner (sudo/pkexec)
        set_export_owner(output_dir, 1);
        return SUCCESS;
    }


    // Create unique directory based on millisecond timestamp
    uint64_t ms = get_system_timestamp_ms();

    int attempt = 0;
    while (1) {
        int written;
        if (attempt == 0) {
            written = snprintf(output_dir, dir_size, "%s/export_%llu",
                               base_path, (unsigned long long)ms);
        } else {
            written = snprintf(output_dir, dir_size, "%s/export_%llu_%02d",
                               base_path, (unsigned long long)ms, attempt);
        }

        if (written < 0 || written >= (int)dir_size) {
            log_error("Export directory path too long");
            return ERROR_INVALID_PARAMETER;
        }

        if (mkdir(output_dir, 0755) == 0) {
            log_info("Export directory created: %s", output_dir);
            break;
        }

        if (errno == EEXIST && attempt < 99) {
            attempt++;
            continue;
        }

        log_error("Failed to create export directory: %s, error: %s",
                  output_dir, strerror(errno));
        return ERROR_INVALID_PARAMETER;
    }

    set_export_owner(output_dir, 1);
    return SUCCESS;
}



static int open_export_files(export_session_t* session, const export_request_t* request) {
    (void)request;

    if (!session) {
        return ERROR_INVALID_PARAMETER;
    }

    // Open audio file if required
    if (request->include_audio) {
        char audio_filename[1024];  // Enlarged buffer size
        int written = snprintf(audio_filename,
                               sizeof(audio_filename),
                               "%s/audio.pcm",
                               session->export_dir);

        if (written < 0 || written >= (int)sizeof(audio_filename)) {
            log_error("Audio filename too long");
            return ERROR_INVALID_PARAMETER;
        }

        session->audio_file = fopen(audio_filename, "wb");
        if (!session->audio_file) {
            log_error("Failed to open audio file: %s", audio_filename);
            return ERROR_INVALID_PARAMETER;
        }
        log_info("Opened audio file: %s", audio_filename);

        // Normalize owner/permissions for audio.pcm
        set_export_owner(audio_filename, 0 /* file */);
    }

    // Open metadata file
    char meta_filename[1024];  // Enlarged buffer size
    int written = snprintf(meta_filename,
                           sizeof(meta_filename),
                           "%s/metadata.json",
                           session->export_dir);

    if (written < 0 || written >= (int)sizeof(meta_filename)) {
        log_error("Metadata filename too long");
        return ERROR_INVALID_PARAMETER;
    }

    session->metadata_file = fopen(meta_filename, "w");
    if (!session->metadata_file) {
        log_error("Failed to open metadata file: %s", meta_filename);
        return ERROR_INVALID_PARAMETER;
    }

    // Normalize owner/permissions for metadata.json
    set_export_owner(meta_filename, 0 /* file */);

    return SUCCESS;
}


static void close_export_files(export_session_t* session) {
    if (!session) {
        return;
    }

    // Close audio file
    if (session->audio_file) {
        fclose(session->audio_file);
        session->audio_file = NULL;
    }

    // Close metadata file
    if (session->metadata_file) {
        fclose(session->metadata_file);
        session->metadata_file = NULL;
    }
}

static int generate_metadata(export_session_t* session, const export_request_t* request) {
    if (!session || !session->metadata_file) {
        return ERROR_INVALID_PARAMETER;
    }

    /* ---------------- Basic time parameters ---------------- */

    // export_request_t times are already in Unix epoch milliseconds
    uint64_t requested_start_ms = request->start_time;
    uint64_t requested_end_ms   = request->end_time;

    // Actual data range across all involved cameras
    uint64_t actual_start_ms = UINT64_MAX;
    uint64_t actual_end_ms   = 0;
    int      found_any_data  = 0;

    // Iterate over all cameras in the mask and collect actual data range
    for (int camera_id = 0; camera_id < MAX_CAMERAS; camera_id++) {
        if (!(request->camera_mask & (1u << (camera_id)))) {
            continue;
        }

        video_chunk_header_t* chunks = NULL;
        size_t chunk_count = 0;

        int rc = raw_storage_find_video_chunks((uint8_t)camera_id,
                                               requested_start_ms,
                                               requested_end_ms,
                                               &chunks,
                                               &chunk_count);
        if (rc != SUCCESS || !chunks || chunk_count == 0) {
            if (chunks) {
                free(chunks);
            }
            continue;
        }

        /* Apply the same early-chunk filter as raw_storage_export_to_file_ex().
         * Without this, actual_start_ms reflects untrimmed chunks (possibly
         * starting minutes before the request), while the annexb file has
         * trimmed data. This mismatch causes the fast path to compute wrong
         * -ss/-itsoffset values → A/V desync. */
        const uint64_t early_tolerance_ms = 5000;  /* must match export_to_file_ex */
        uint64_t cutoff_ts = (requested_start_ms > early_tolerance_ms)
                           ? (requested_start_ms - early_tolerance_ms) : 0;

        for (size_t i = 0; i < chunk_count; ++i) {
            const video_chunk_header_t* h = &chunks[i];
            if (!h || h->data_size == 0) {
                continue;
            }

            /* Skip chunks starting too early (same filter as export) */
            if (h->start_timestamp < cutoff_ts) {
                continue;
            }

            if (h->start_timestamp < actual_start_ms) {
                actual_start_ms = h->start_timestamp;
            }
            if (h->end_timestamp > actual_end_ms) {
                actual_end_ms = h->end_timestamp;
            }

            found_any_data = 1;
        }

        free(chunks);
    }

    if (!found_any_data) {
        actual_start_ms = 0;
        actual_end_ms   = 0;
    }

    uint64_t actual_span_ms = 0;
    if (found_any_data && actual_end_ms >= actual_start_ms) {
        actual_span_ms = actual_end_ms - actual_start_ms;
    }

    uint64_t requested_span_ms = (requested_end_ms > requested_start_ms)
        ? (requested_end_ms - requested_start_ms) : 0;
    double actual_coverage_pct = (requested_span_ms > 0)
        ? (100.0 * (double)actual_span_ms / (double)requested_span_ms) : 0.0;

    log_info("EXPORT: metadata time_range requested_ms=[%llu..%llu], "
             "actual_ms=[%llu..%llu], span_ms=%llu, coverage=%.1f%%",
             (unsigned long long)requested_start_ms,
             (unsigned long long)requested_end_ms,
             (unsigned long long)actual_start_ms,
             (unsigned long long)actual_end_ms,
             (unsigned long long)actual_span_ms,
             actual_coverage_pct);

    /* ---------------- Stream interruptions (as before) ---------------- */

    // Flag: whether at least one interruption exists in the given range
    int any_interruptions = 0;

    fprintf(session->metadata_file, "{\n");
    fprintf(session->metadata_file, "  \"export_metadata\": {\n");
    fprintf(session->metadata_file, "    \"export_time\": %lu,\n", (uint64_t)time(NULL));

    // time_range: keep legacy start/end fields for backward compatibility
    fprintf(session->metadata_file, "    \"time_range\": {\n");
    fprintf(session->metadata_file, "      \"start\": %lu,\n", requested_start_ms);
    fprintf(session->metadata_file, "      \"end\": %lu,\n", requested_end_ms);
    fprintf(session->metadata_file, "      \"requested_start_ms\": %lu,\n", requested_start_ms);
    fprintf(session->metadata_file, "      \"requested_end_ms\": %lu,\n", requested_end_ms);
    fprintf(session->metadata_file, "      \"actual_start_ms\": %lu,\n", actual_start_ms);
    fprintf(session->metadata_file, "      \"actual_end_ms\": %lu,\n", actual_end_ms);
    fprintf(session->metadata_file, "      \"actual_span_ms\": %lu,\n", actual_span_ms);
    fprintf(session->metadata_file, "      \"actual_coverage_pct\": %.1f\n", actual_coverage_pct);
    fprintf(session->metadata_file, "    },\n");

    fprintf(session->metadata_file, "    \"camera_mask\": \"0x%X\",\n", request->camera_mask);
    fprintf(session->metadata_file, "    \"include_audio\": %s,\n",
            request->include_audio ? "true" : "false");
    fprintf(session->metadata_file, "    \"include_gps\": %s,\n",
            request->include_gps ? "true" : "false");
    fprintf(session->metadata_file, "    \"include_sensors\": %s,\n",
            request->include_sensors ? "true" : "false");
    fprintf(session->metadata_file, "    \"include_can\": %s,\n",
            request->include_can ? "true" : "false");

    // Camera codec information
    fprintf(session->metadata_file, "    \"camera_codecs\": [\n");
    int first_camera = 1;
    for (int camera_id = 0; camera_id < MAX_CAMERAS; camera_id++) {
        if (request->camera_mask & (1u << (camera_id))) {
            if (!first_camera) {
                fprintf(session->metadata_file, ",\n");
            }
            const char* codec_str = get_camera_codec_string(camera_id);
            fprintf(session->metadata_file,
                    "      {\"camera_id\": %d, \"codec\": \"%s\"}",
                    camera_id,
                    codec_str ? codec_str : "unknown");
            first_camera = 0;
        }
    }
    fprintf(session->metadata_file, "\n    ],\n");

    // Stream interruptions
    fprintf(session->metadata_file, "    \"stream_interruptions\": [\n");
    int first_interruption = 1;
    for (int camera_id = 0; camera_id < MAX_CAMERAS; camera_id++) {
        if (request->camera_mask & (1u << (camera_id))) {
            stream_interruption_t interruptions[100];
            uint32_t interruption_count = 0;

            int result = camera_state_get_interruptions_for_export(
                camera_id,
                request->start_time,  // already ms
                request->end_time,    // already ms
                interruptions,
                100,
                &interruption_count);

            if (result == SUCCESS && interruption_count > 0) {
                any_interruptions = 1;  // Recorded at least one interruption

                for (uint32_t i = 0; i < interruption_count; i++) {
                    if (!first_interruption) {
                        fprintf(session->metadata_file, ",\n");
                    }
                    fprintf(session->metadata_file, "      {\n");
                    fprintf(session->metadata_file, "        \"camera_id\": %d,\n", camera_id);
                    fprintf(session->metadata_file,
                            "        \"interruption_start\": %lu,\n",
                            interruptions[i].interruption_start);
                    fprintf(session->metadata_file,
                            "        \"interruption_end\": %lu,\n",
                            interruptions[i].interruption_end);
                    fprintf(session->metadata_file,
                            "        \"duration_ms\": %lu\n",
                            interruptions[i].duration_ms);
                    fprintf(session->metadata_file, "      }");
                    first_interruption = 0;
                }
            }
        }
    }
    fprintf(session->metadata_file, "\n    ],\n");

    // Final interval coverage mode
    fprintf(session->metadata_file,
            "    \"coverage_mode\": \"%s\"\n",
            any_interruptions ? "partial" : "full");

    fprintf(session->metadata_file, "  }\n");
    fprintf(session->metadata_file, "}\n");

    fflush(session->metadata_file);

    log_info("EXPORT: metadata generated (has_interruptions=%d)", any_interruptions);
    return SUCCESS;
}


static void update_progress(uint32_t percent, const char* operation) {
    pthread_mutex_lock(&g_export_mutex);

    g_current_progress.percent = percent;
    strncpy(g_current_progress.status_message,
            operation,
            sizeof(g_current_progress.status_message) - 1);
    g_current_progress.status_message[sizeof(g_current_progress.status_message) - 1] = '\0';
    g_current_progress.last_update = time(NULL);

    pthread_mutex_unlock(&g_export_mutex);

    log_debug("Export progress: %u%% - %s", percent, operation);
}
