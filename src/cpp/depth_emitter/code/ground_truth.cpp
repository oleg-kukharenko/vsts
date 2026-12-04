#include "ground_truth.hpp"

#include <cstdio>
#include <cerrno>
#include <cstring>

#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

GroundTruthOutput::~GroundTruthOutput() {
    destroy();
}

bool GroundTruthOutput::create(const char* shm_name) {
    std::strncpy(name_, shm_name, sizeof(name_) - 1);

    shm_unlink(name_);

    fd_ = shm_open(name_, O_CREAT | O_RDWR, 0666);
    if (fd_ < 0) {
        std::fprintf(stderr, "[GT] shm_open(%s) failed: %s\n", name_, strerror(errno));
        return false;
    }

    if (ftruncate(fd_, (off_t)GT_SHM_SIZE) < 0) {
        std::fprintf(stderr, "[GT] ftruncate failed: %s\n", strerror(errno));
        close(fd_);
        fd_ = -1;
        shm_unlink(name_);
        return false;
    }

    ptr_ = mmap(nullptr, GT_SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (ptr_ == MAP_FAILED) {
        std::fprintf(stderr, "[GT] mmap failed: %s\n", strerror(errno));
        ptr_ = nullptr;
        close(fd_);
        fd_ = -1;
        shm_unlink(name_);
        return false;
    }

    std::memset(ptr_, 0, GT_SHM_SIZE);
    std::printf("[GT] Created %s (%zu bytes)\n", name_, GT_SHM_SIZE);
    return true;
}

void GroundTruthOutput::write_frame(const GroundTruthFrame& gt) {
    if (!ptr_) return;

    // Double buffer: slot = seq % 2
    uint32_t slot = seq_ % 2;
    auto* dst = reinterpret_cast<GroundTruthFrame*>(
        static_cast<uint8_t*>(ptr_) + slot * sizeof(GroundTruthFrame));

    std::memcpy(dst, &gt, sizeof(GroundTruthFrame));
    seq_++;
}

void GroundTruthOutput::destroy() {
    if (ptr_) {
        munmap(ptr_, GT_SHM_SIZE);
        ptr_ = nullptr;
    }
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    if (name_[0]) {
        shm_unlink(name_);
        std::printf("[GT] Destroyed %s\n", name_);
        name_[0] = '\0';
    }
}
