// tl_selftest.c
// Standalone TL OFFLINE selftest (vacuum): creates a small TL region file,
// writes synthetic DATA/GAP states, reads back, validates.
// This is LEVEL 1 in combined test script.
//
// Build target: tl_selftest (standalone executable).

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static int g_failures = 0;

static void print_check(const char* name, int ok, const char* detail)
{
    printf("CHECK %s .... %s", name, ok ? "PASS" : "FAIL");
    if (detail && detail[0]) printf(" (%s)", detail);
    printf("\n");
    if (!ok) g_failures++;
}

static void die(const char* msg)
{
    fprintf(stderr, "FATAL: %s (errno=%d: %s)\n", msg, errno, strerror(errno));
    exit(2);
}

static uint64_t u64(const char* s)
{
    char* end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (!s[0] || (end && *end)) die("bad integer argument");
    return (uint64_t)v;
}

static int streq(const char* a, const char* b) { return strcmp(a, b) == 0; }

/* Minimal copy of timeline_header_t contract (packed layout) */
#pragma pack(push, 1)
typedef struct timeline_header_s
{
    uint64_t magic;
    uint32_t version;

    uint16_t slot_ms;
    uint16_t streams_total;
    uint16_t cameras_total;
    uint16_t flags;

    uint64_t total_slots;
    uint64_t base_time_ms;
    uint64_t write_slot;
    uint64_t epoch;

    uint64_t state_offset_bytes;
    uint64_t state_size_bytes;
    uint64_t idr_offset_bytes;
    uint64_t idr_size_bytes;

    uint64_t header_checksum;
} timeline_header_t;
#pragma pack(pop)

#define TIMELINE_MAGIC   0x54494D454C494E45ULL /* "TIMELINE" */
#define TIMELINE_VERSION 1

#define TL_STATE_EMPTY 0u
#define TL_STATE_DATA  1u
#define TL_STATE_GAP   2u

static inline uint64_t align_down_u64(uint64_t v, uint64_t a) { return (a ? (v / a) * a : v); }

/* 2-bit setters/getters:
   entry index k maps to bitpos = k*2.
*/
static inline void set2(uint8_t* buf, uint64_t k, uint8_t v)
{
    uint64_t bit = k * 2ULL;
    uint64_t byte = bit / 8ULL;
    uint32_t shift = (uint32_t)(bit % 8ULL);

    /* 2-bit aligns to shifts {0,2,4,6} */
    uint8_t mask = (uint8_t)(0x3u << shift);
    buf[byte] = (uint8_t)((buf[byte] & ~mask) | ((v & 0x3u) << shift));
}

static inline uint8_t get2(const uint8_t* buf, uint64_t k)
{
    uint64_t bit = k * 2ULL;
    uint64_t byte = bit / 8ULL;
    uint32_t shift = (uint32_t)(bit % 8ULL);
    return (uint8_t)((buf[byte] >> shift) & 0x3u);
}

/* Layout calculator similar to raw_storage TL region sizing, but standalone */
static void calc_layout(timeline_header_t* h, uint64_t region_bytes,
                        uint16_t slot_ms, uint16_t streams_total, uint16_t cameras_total)
{
    memset(h, 0, sizeof(*h));
    h->magic = TIMELINE_MAGIC;
    h->version = TIMELINE_VERSION;
    h->slot_ms = slot_ms;
    h->streams_total = streams_total;
    h->cameras_total = cameras_total;

    uint64_t hdr_bytes = (uint64_t)sizeof(timeline_header_t);

    if (region_bytes <= hdr_bytes + 4096) {
        h->total_slots = 0;
        return;
    }

    uint64_t avail = region_bytes - hdr_bytes;
    uint64_t bits_per_slot = (uint64_t)streams_total * 2ULL + (uint64_t)cameras_total * 1ULL;

    uint64_t max_slots = (avail * 8ULL) / bits_per_slot;
    max_slots = (max_slots / 64ULL) * 64ULL;
    if (max_slots < 64) {
        h->total_slots = 0;
        return;
    }

    h->total_slots = max_slots;

    uint64_t state_bits = h->total_slots * (uint64_t)streams_total * 2ULL;
    uint64_t idr_bits   = h->total_slots * (uint64_t)cameras_total * 1ULL;

    h->state_offset_bytes = hdr_bytes;
    h->state_size_bytes   = (state_bits + 7ULL) / 8ULL;
    h->idr_offset_bytes   = h->state_offset_bytes + h->state_size_bytes;
    h->idr_size_bytes     = (idr_bits + 7ULL) / 8ULL;
}

static inline uint64_t state_index(uint64_t slot, uint16_t stream_id, const timeline_header_t* h)
{
    return slot * (uint64_t)h->streams_total + (uint64_t)stream_id;
}

static const char* state_to_str(uint8_t s)
{
    switch (s) {
        case TL_STATE_EMPTY: return "EMPTY";
        case TL_STATE_DATA:  return "DATA";
        case TL_STATE_GAP:   return "GAP";
        default:             return "???";
    }
}

static void usage(const char* argv0)
{
    fprintf(stderr,
        "TL offline selftest (LEVEL 1)\n"
        "\n"
        "Usage:\n"
        "  %s offline --file tl.bin --region-bytes 1048576 --slot-ms 10 --streams 24 --cameras 20 \\\n"
        "             --base-ms 0 --t0-ms 0 --t1-ms 5000 --stream-id 0 \\\n"
        "             --gap-every-ms 1000 --gap-ms 200\n"
        "\n"
        "Alias:\n"
        "  %s write_read ... (same as offline)\n"
        "\n", argv0, argv0);
    exit(1);
}

int main(int argc, char** argv)
{
    const char* mode = NULL;
    const char* file = NULL;

    uint64_t region_bytes = 0;
    uint16_t slot_ms = 10;
    uint16_t streams_total = 24;
    uint16_t cameras_total = 20;

    uint64_t base_ms = 0;
    uint64_t t0_ms = 0, t1_ms = 0;
    uint16_t stream_id = 0;

    uint64_t gap_every_ms = 0;
    uint64_t gap_ms = 0;

    if (argc < 2) usage(argv[0]);

    mode = argv[1];
    if (!(streq(mode, "offline") || streq(mode, "write_read"))) usage(argv[0]);

    for (int i = 2; i < argc; ++i) {
        if (streq(argv[i], "--file") && i+1 < argc) file = argv[++i];
        else if (streq(argv[i], "--region-bytes") && i+1 < argc) region_bytes = u64(argv[++i]);
        else if (streq(argv[i], "--slot-ms") && i+1 < argc) slot_ms = (uint16_t)u64(argv[++i]);
        else if (streq(argv[i], "--streams") && i+1 < argc) streams_total = (uint16_t)u64(argv[++i]);
        else if (streq(argv[i], "--cameras") && i+1 < argc) cameras_total = (uint16_t)u64(argv[++i]);
        else if (streq(argv[i], "--base-ms") && i+1 < argc) base_ms = u64(argv[++i]);
        else if (streq(argv[i], "--t0-ms") && i+1 < argc) t0_ms = u64(argv[++i]);
        else if (streq(argv[i], "--t1-ms") && i+1 < argc) t1_ms = u64(argv[++i]);
        else if (streq(argv[i], "--stream-id") && i+1 < argc) stream_id = (uint16_t)u64(argv[++i]);
        else if (streq(argv[i], "--gap-every-ms") && i+1 < argc) gap_every_ms = u64(argv[++i]);
        else if (streq(argv[i], "--gap-ms") && i+1 < argc) gap_ms = u64(argv[++i]);
        else usage(argv[0]);
    }

    if (!file || region_bytes == 0 || t1_ms <= t0_ms) usage(argv[0]);
    if (slot_ms == 0 || streams_total == 0) die("slot_ms/streams invalid");
    if (stream_id >= streams_total) die("stream_id out of range");

    printf("LEVEL 1: TL_OFFLINE_FORMAT_SELFTEST\n");
    {
        char cfg[512];
        snprintf(cfg, sizeof(cfg),
                 "file=%s region_bytes=%llu slot_ms=%u streams=%u cameras=%u base_ms=%llu range=[%llu..%llu) stream_id=%u gap=(%llums/%llums)",
                 file,
                 (unsigned long long)region_bytes,
                 (unsigned)slot_ms,
                 (unsigned)streams_total,
                 (unsigned)cameras_total,
                 (unsigned long long)base_ms,
                 (unsigned long long)t0_ms,
                 (unsigned long long)t1_ms,
                 (unsigned)stream_id,
                 (unsigned long long)gap_ms,
                 (unsigned long long)gap_every_ms);
        printf("CONFIG: %s\n", cfg);
    }

    /* Align times to slots */
    uint64_t t0a = align_down_u64(t0_ms, slot_ms);
    uint64_t t1a = align_down_u64(t1_ms, slot_ms);
    print_check("1.1 range_aligned_to_slot_ms",
                (t1a > t0a),
                (t1a > t0a) ? "" : "range too small after alignment");

    timeline_header_t h;
    calc_layout(&h, region_bytes, slot_ms, streams_total, cameras_total);

    {
        char d[256];
        snprintf(d, sizeof(d), "total_slots=%llu state_bytes=%llu idr_bytes=%llu",
                 (unsigned long long)h.total_slots,
                 (unsigned long long)h.state_size_bytes,
                 (unsigned long long)h.idr_size_bytes);

        print_check("1.2 layout_total_slots_nonzero", (h.total_slots != 0), d);
        if (h.total_slots == 0) {
            printf("RESULT: FAIL\n");
            return 2;
        }
    }

    h.base_time_ms = base_ms;
    h.write_slot = (h.total_slots ? (h.total_slots - 1ULL) : 0);
    h.epoch = 0;

    uint8_t* state = (uint8_t*)calloc(1, (size_t)h.state_size_bytes);
    uint8_t* idr   = (uint8_t*)calloc(1, (size_t)h.idr_size_bytes);
    if (!state || !idr) die("OOM");

    uint64_t dur_ms = (t1a - t0a);
    uint64_t slots = dur_ms / (uint64_t)slot_ms;

    /* Sanity checks before writing */
    int ok_base = 1;
    if (t0a < h.base_time_ms) ok_base = 0;

    print_check("1.3 base_time_ms_leq_t0",
                ok_base,
                ok_base ? "" : "t0 < base_time_ms (choose smaller base-ms or larger t0)");

    if (!ok_base) {
        printf("RESULT: FAIL\n");
        free(state); free(idr);
        return 2;
    }

    /* Write pattern */
    int ok_range = 1;
    uint64_t max_logical = 0;

    for (uint64_t i = 0; i < slots; ++i) {
        uint64_t ts = t0a + i * (uint64_t)slot_ms;
        uint8_t v = TL_STATE_DATA;

        if (gap_every_ms && gap_ms) {
            uint64_t rel = (ts - t0a);
            uint64_t m = rel % gap_every_ms;
            if (m < gap_ms) v = TL_STATE_GAP;
        }

        uint64_t logical = (ts - h.base_time_ms) / (uint64_t)slot_ms;
        if (logical >= h.total_slots) {
            ok_range = 0;
            break;
        }
        if (logical > max_logical) max_logical = logical;

        uint64_t idx = state_index(logical, stream_id, &h);
        set2(state, idx, v);
    }

    {
        char d[256];
        snprintf(d, sizeof(d), "slots=%llu max_logical=%llu total_slots=%llu",
                 (unsigned long long)slots,
                 (unsigned long long)max_logical,
                 (unsigned long long)h.total_slots);

        print_check("1.4 logical_slot_fits_total_slots", ok_range, d);
    }

    if (!ok_range) {
        printf("RESULT: FAIL\n");
        free(state); free(idr);
        return 2;
    }

    /* Write file */
    FILE* fp = fopen(file, "wb");
    if (!fp) die("open file");
    if (fwrite(&h, 1, sizeof(h), fp) != sizeof(h)) die("write header");
    if (fwrite(state, 1, (size_t)h.state_size_bytes, fp) != (size_t)h.state_size_bytes) die("write state");
    if (fwrite(idr,   1, (size_t)h.idr_size_bytes,   fp) != (size_t)h.idr_size_bytes) die("write idr");
    fclose(fp);

    print_check("1.5 write_file_ok", 1, "");

    /* Read back */
    fp = fopen(file, "rb");
    if (!fp) die("reopen file");
    timeline_header_t r;
    if (fread(&r, 1, sizeof(r), fp) != sizeof(r)) die("read header");
    int ok_hdr = (r.magic == TIMELINE_MAGIC && r.version == TIMELINE_VERSION &&
                  r.slot_ms == slot_ms && r.streams_total == streams_total);
    print_check("1.6 read_header_ok", ok_hdr, ok_hdr ? "" : "magic/version/fields mismatch");

    uint8_t* rstate = (uint8_t*)calloc(1, (size_t)r.state_size_bytes);
    if (!rstate) die("OOM rstate");
    if (fread(rstate, 1, (size_t)r.state_size_bytes, fp) != (size_t)r.state_size_bytes) die("read state");
    fclose(fp);

    /* Validate */
    uint64_t mismatches = 0;
    uint64_t first_i = 0;
    uint64_t first_ts = 0;
    uint8_t  first_exp = 0, first_got = 0;

    for (uint64_t i = 0; i < slots; ++i) {
        uint64_t ts = t0a + i * (uint64_t)slot_ms;
        uint8_t exp = TL_STATE_DATA;

        if (gap_every_ms && gap_ms) {
            uint64_t rel = (ts - t0a);
            uint64_t m = rel % gap_every_ms;
            if (m < gap_ms) exp = TL_STATE_GAP;
        }

        uint64_t logical = (ts - r.base_time_ms) / (uint64_t)slot_ms;
        uint64_t idx = state_index(logical, stream_id, &r);
        uint8_t got = get2(rstate, idx);

        if (got != exp) {
            if (mismatches == 0) {
                first_i = i;
                first_ts = ts;
                first_exp = exp;
                first_got = got;
            }
            if (mismatches < 10) {
                fprintf(stderr,
                        "Mismatch at slot=%llu ts=%llu: expected=%s(%u) got=%s(%u)\n",
                        (unsigned long long)i,
                        (unsigned long long)ts,
                        state_to_str(exp), (unsigned)exp,
                        state_to_str(got), (unsigned)got);
            }
            mismatches++;
        }
    }

    {
        char d[256];
        snprintf(d, sizeof(d), "mismatches=%llu", (unsigned long long)mismatches);
        print_check("1.7 pattern_match_DATA_GAP", (mismatches == 0), d);
    }

    if (mismatches != 0) {
        fprintf(stderr,
                "FAIL_AT: slot=%llu ts=%llu stream=%u expected=%s got=%s\n",
                (unsigned long long)first_i,
                (unsigned long long)first_ts,
                (unsigned)stream_id,
                state_to_str(first_exp),
                state_to_str(first_got));
    }

    free(state); free(idr); free(rstate);

    if (g_failures == 0) {
        printf("RESULT: OK\n");
        return 0;
    }
    printf("RESULT: FAIL\n");
    return 2;
}
