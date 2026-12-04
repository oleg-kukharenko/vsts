#pragma once
// blob_detector.hpp — connected component labeling + blob properties

#include <cstdint>
#include <vector>

struct Blob {
    int   label;
    int   pixel_count;
    float centroid_u, centroid_v;  // pixel coords (weighted by depth)
    float mean_depth_mm;
    int   bbox_x, bbox_y, bbox_w, bbox_h;
};

struct BlobConfig {
    int min_pixels = 80;      // reject noise blobs
    int max_pixels = 20000;   // reject overly large (merged) blobs
};

class BlobDetector {
public:
    void init(const BlobConfig& cfg);

    // mask (binary 0/255) + depth → blobs list + label_map
    // Returns number of valid blobs.
    int detect(const uint8_t* mask, const uint16_t* depth,
               int w, int h,
               std::vector<Blob>& blobs,
               std::vector<int>& label_map);

private:
    BlobConfig cfg_;
    std::vector<int> parent_;
    std::vector<int> rank_;

    int find(int x);
    void unite(int a, int b);
};
