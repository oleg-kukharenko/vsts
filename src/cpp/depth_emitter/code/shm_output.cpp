#include "shm_output.hpp"

#include <cstdio>
#include <cerrno>
#include <cstring>
#include <chrono>

#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

ShmOutput::~ShmOutput() {
    destroy();
}

bool ShmOutput::create(const char* shm_name) {
    std::strncpy(name_, shm_name, sizeof(name_) - 1);
    size_ = DEPTH_SHM_SIZE;

    // Remove stale segment
    shm_unlink(name_);

    fd_ = shm_open(name_, O_CREAT | O_RDWR, 0666);
    if (fd_ < 0) {
        std::fprintf(stderr, "[SHM] shm_open(%s) failed: %s\n", name_, strerror(errno));
        return false;
    }

    if (ftruncate(fd_, (off_t)size_) < 0) {
        std::fprintf(stderr, "[SHM] ftruncate failed: %s\n", strerror(errno));
        close(fd_);
        fd_ = -1;
        shm_unlink(name_);
        return false;
    }

    ptr_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (ptr_ == MAP_FAILED) {
        std::fprintf(stderr, "[SHM] mmap failed: %s\n", strerror(errno));
        ptr_ = nullptr;
        close(fd_);
        fd_ = -1;
        shm_unlink(name_);
        return false;
    }

    // Initialize header
    std::memset(ptr_, 0, size_);
    auto* hdr = static_cast<DepthFrameHeader*>(ptr_);
    hdr->magic     = DEPTH_FRAME_MAGIC;
    hdr->version   = DEPTH_FRAME_VERSION;
    hdr->width     = DEPTH_WIDTH;
    hdr->height    = DEPTH_HEIGHT;
    hdr->data_size = DEPTH_FRAME_BYTES;

    std::printf("[SHM] Created %s (%zu bytes, double-buffered)\n", name_, size_);
    return true;
}

void ShmOutput::write_frame(const uint16_t* depth_data, uint32_t frame_number, uint64_t timestamp_us) {
    if (!ptr_) return;

    auto* hdr = static_cast<DepthFrameHeader*>(ptr_);
    auto* base = static_cast<uint8_t*>(ptr_);

    // Double buffer: write to slot (write_seq % 2)
    uint32_t slot = hdr->write_seq % 2;
    uint8_t* dst = base + sizeof(DepthFrameHeader) + slot * DEPTH_FRAME_BYTES;

    std::memcpy(dst, depth_data, DEPTH_FRAME_BYTES);

    // Update header (order matters for lock-free consumer)
    hdr->frame_number = frame_number;
    hdr->timestamp_us = timestamp_us;
    __atomic_add_fetch(&hdr->write_seq, 1, __ATOMIC_RELEASE);
}

void ShmOutput::destroy() {
    if (ptr_) {
        munmap(ptr_, size_);
        ptr_ = nullptr;
    }
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    if (name_[0]) {
        shm_unlink(name_);
        std::printf("[SHM] Destroyed %s\n", name_);
        name_[0] = '\0';
    }
}
