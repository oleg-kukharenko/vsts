#include "blob_detector.hpp"
#include <cstring>
#include <algorithm>
#include <unordered_map>

void BlobDetector::init(const BlobConfig& cfg) {
    cfg_ = cfg;
}

int BlobDetector::find(int x) {
    while (parent_[x] != x) {
        parent_[x] = parent_[parent_[x]]; // path compression
        x = parent_[x];
    }
    return x;
}

void BlobDetector::unite(int a, int b) {
    a = find(a);
    b = find(b);
    if (a == b) return;
    if (rank_[a] < rank_[b]) std::swap(a, b);
    parent_[b] = a;
    if (rank_[a] == rank_[b]) rank_[a]++;
}

int BlobDetector::detect(const uint8_t* mask, const uint16_t* depth,
                          int w, int h,
                          std::vector<Blob>& blobs,
                          std::vector<int>& label_map) {
    int n = w * h;
    blobs.clear();
    label_map.assign(n, 0);

    // Union-Find: each pixel is its own set initially
    parent_.resize(n);
    rank_.assign(n, 0);
    for (int i = 0; i < n; i++) parent_[i] = i;

    // Pass 1: connect neighboring foreground pixels (8-connectivity)
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int idx = y * w + x;
            if (mask[idx] == 0) continue;

            // Check left neighbor
            if (x > 0 && mask[idx - 1] != 0) {
                unite(idx, idx - 1);
            }
            // Check top neighbor
            if (y > 0 && mask[idx - w] != 0) {
                unite(idx, idx - w);
            }
            // Check top-left diagonal
            if (x > 0 && y > 0 && mask[idx - w - 1] != 0) {
                unite(idx, idx - w - 1);
            }
            // Check top-right diagonal
            if (x < w - 1 && y > 0 && mask[idx - w + 1] != 0) {
                unite(idx, idx - w + 1);
            }
        }
    }

    // Pass 2: collect component properties
    // Depth-weighted centroid: weight = 1/depth — closer pixels (head top)
    // contribute more, making centroid stable during partial blob merges.
    struct BlobAccum {
        double  wsum_u = 0, wsum_v = 0;  // depth-weighted position sums
        double  wsum = 0;                 // total weight
        int64_t sum_depth = 0;
        int     count = 0;
        int     min_x = 999999, min_y = 999999;
        int     max_x = 0, max_y = 0;
    };
    std::unordered_map<int, BlobAccum> accum;

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int idx = y * w + x;
            if (mask[idx] == 0) continue;

            int root = find(idx);
            auto& a = accum[root];
            uint16_t d = depth[idx];
            double w_px = (d > 0) ? (1000000.0 / (double)(d * d)) : 1.0;  // 1/d²
            a.wsum_u += x * w_px;
            a.wsum_v += y * w_px;
            a.wsum += w_px;
            a.sum_depth += d;
            a.count++;
            a.min_x = std::min(a.min_x, x);
            a.min_y = std::min(a.min_y, y);
            a.max_x = std::max(a.max_x, x);
            a.max_y = std::max(a.max_y, y);
        }
    }

    // Filter by size and build blob list
    std::unordered_map<int, int> root_to_label;
    int label_idx = 1;

    for (auto& [root, a] : accum) {
        if (a.count < cfg_.min_pixels || a.count > cfg_.max_pixels)
            continue;

        Blob b;
        b.label = label_idx;
        b.pixel_count = a.count;
        b.centroid_u = (a.wsum > 0) ? (float)(a.wsum_u / a.wsum) : 0;
        b.centroid_v = (a.wsum > 0) ? (float)(a.wsum_v / a.wsum) : 0;
        b.mean_depth_mm = (float)a.sum_depth / a.count;
        b.bbox_x = a.min_x;
        b.bbox_y = a.min_y;
        b.bbox_w = a.max_x - a.min_x + 1;
        b.bbox_h = a.max_y - a.min_y + 1;
        blobs.push_back(b);

        root_to_label[root] = label_idx;
        label_idx++;
    }

    // Fill label map
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int idx = y * w + x;
            if (mask[idx] == 0) continue;
            int root = find(idx);
            auto it = root_to_label.find(root);
            if (it != root_to_label.end()) {
                label_map[idx] = it->second;
            }
        }
    }

    return (int)blobs.size();
}
