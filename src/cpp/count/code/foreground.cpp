#include "foreground.hpp"
#include <cstring>
#include <algorithm>

void ForegroundDetector::init(const ForegroundConfig& cfg) {
    cfg_ = cfg;
}

void ForegroundDetector::detect(const uint16_t* depth, uint8_t* mask, int w, int h) {
    int n = w * h;

    // Threshold: foreground = min_depth < depth < max_depth
    for (int i = 0; i < n; i++) {
        uint16_t d = depth[i];
        mask[i] = (d > cfg_.min_depth_mm && d < cfg_.max_depth_mm) ? 255 : 0;
    }

    // Morphology: erode then dilate to remove noise, fill holes
    tmp_.resize(n);
    scratch_.resize(n);

    if (cfg_.erode_radius > 0) {
        erode(mask, tmp_.data(), w, h, cfg_.erode_radius);
        std::memcpy(mask, tmp_.data(), n);
    }

    if (cfg_.dilate_radius > 0) {
        dilate(mask, tmp_.data(), w, h, cfg_.dilate_radius);
        std::memcpy(mask, tmp_.data(), n);
    }
}

// Separable box erosion: O(W*H) via running counters.
// Erosion by box = horizontal 1D erosion → vertical 1D erosion.
void ForegroundDetector::erode(const uint8_t* src, uint8_t* dst, int w, int h, int radius) {
    uint8_t* horiz = scratch_.data();
    int win = 2 * radius + 1;

    // ── Horizontal erosion: src → horiz ──
    for (int y = 0; y < h; y++) {
        const uint8_t* row = src + y * w;
        uint8_t* out = horiz + y * w;

        // Border pixels (incomplete window) → 0
        for (int x = 0; x < radius && x < w; x++) out[x] = 0;
        for (int x = std::max(0, w - radius); x < w; x++) out[x] = 0;

        if (w < win) continue; // image narrower than window

        // Initialize count for first full window centered at x=radius
        int count = 0;
        for (int x = 0; x < win; x++) count += (row[x] != 0);
        out[radius] = (count == win) ? 255 : 0;

        // Slide window: center moves from radius+1 to w-1-radius
        for (int x = radius + 1; x < w - radius; x++) {
            count += (row[x + radius] != 0);
            count -= (row[x - radius - 1] != 0);
            out[x] = (count == win) ? 255 : 0;
        }
    }

    // ── Vertical erosion: horiz → dst ──
    for (int x = 0; x < w; x++) {
        // Border rows → 0
        for (int y = 0; y < radius && y < h; y++) dst[y * w + x] = 0;
        for (int y = std::max(0, h - radius); y < h; y++) dst[y * w + x] = 0;

        if (h < win) continue;

        int count = 0;
        for (int y = 0; y < win; y++) count += (horiz[y * w + x] != 0);
        dst[radius * w + x] = (count == win) ? 255 : 0;

        for (int y = radius + 1; y < h - radius; y++) {
            count += (horiz[(y + radius) * w + x] != 0);
            count -= (horiz[(y - radius - 1) * w + x] != 0);
            dst[y * w + x] = (count == win) ? 255 : 0;
        }
    }
}

// Separable box dilation: O(W*H) via running counters.
void ForegroundDetector::dilate(const uint8_t* src, uint8_t* dst, int w, int h, int radius) {
    uint8_t* horiz = scratch_.data();
    int win = 2 * radius + 1;

    // ── Horizontal dilation: src → horiz ──
    for (int y = 0; y < h; y++) {
        const uint8_t* row = src + y * w;
        uint8_t* out = horiz + y * w;

        // For dilation, border pixels CAN be set (any neighbor in window set → output set)
        // Initialize for x=0: window is [max(0,-R)..min(w-1,R)] = [0..min(w-1,R)]
        int count = 0;
        int right_init = std::min(radius, w - 1);
        for (int x = 0; x <= right_init; x++) count += (row[x] != 0);
        out[0] = (count > 0) ? 255 : 0;

        for (int x = 1; x < w; x++) {
            // Add new right edge
            int new_right = x + radius;
            if (new_right < w) count += (row[new_right] != 0);
            // Remove old left edge
            int old_left = x - radius - 1;
            if (old_left >= 0) count -= (row[old_left] != 0);
            out[x] = (count > 0) ? 255 : 0;
        }
    }

    // ── Vertical dilation: horiz → dst ──
    for (int x = 0; x < w; x++) {
        int count = 0;
        int bottom_init = std::min(radius, h - 1);
        for (int y = 0; y <= bottom_init; y++) count += (horiz[y * w + x] != 0);
        dst[x] = (count > 0) ? 255 : 0;

        for (int y = 1; y < h; y++) {
            int new_bottom = y + radius;
            if (new_bottom < h) count += (horiz[new_bottom * w + x] != 0);
            int old_top = y - radius - 1;
            if (old_top >= 0) count -= (horiz[old_top * w + x] != 0);
            dst[y * w + x] = (count > 0) ? 255 : 0;
        }
    }
}
