#pragma once
// foreground.hpp — foreground detection by depth threshold + morphology

#include <cstdint>
#include <vector>

struct ForegroundConfig {
    uint16_t max_depth_mm = 2100;  // above this = floor/background
    uint16_t min_depth_mm = 200;   // below this = noise
    int      erode_radius = 1;     // remove noise dots
    int      dilate_radius = 2;    // fill holes in heads (D457 dropout)
};

class ForegroundDetector {
public:
    void init(const ForegroundConfig& cfg);

    // depth[w*h] → mask[w*h] (255=foreground, 0=background)
    void detect(const uint16_t* depth, uint8_t* mask, int w, int h);

private:
    ForegroundConfig cfg_;
    std::vector<uint8_t> tmp_;
    std::vector<uint8_t> scratch_;  // extra buffer for separable passes

    // Separable morphology: O(W*H) instead of O(W*H*R²)
    void erode(const uint8_t* src, uint8_t* dst, int w, int h, int radius);
    void dilate(const uint8_t* src, uint8_t* dst, int w, int h, int radius);
};
