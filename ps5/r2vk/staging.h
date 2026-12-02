// r2vk: the upload ring: offsets inside one host-visible buffer (Queue::WriteBuffer / WriteTexture copy their
// data there, then a copy command takes it to the destination). Pure bookkeeping, no Vulkan: tests/test_staging.cpp.
//
// Each allocation belongs to a submission serial; retire(completed) frees every allocation of the serials done.
// Allocations are made in order, so the live ones are one run (that may wrap once) from the oldest to the newest.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace r2vk {

class Ring {
public:
    explicit Ring(size_t bytes) : size_(bytes) {}
    // An offset for `size` bytes aligned to `align` (a power of two), used until `serial` completes; none when the
    // ring has no room (until retire) or `size` is more than the ring
    std::optional<size_t> alloc(size_t size, size_t align, uint64_t serial);
    // Frees the allocations of every serial up to `completedSerial`
    void retire(uint64_t completedSerial);
    size_t size() const { return size_; }

private:
    struct Live {
        size_t begin, end;
        uint64_t serial;
    };
    size_t size_;
    std::deque<Live> live_;
};

}  // namespace r2vk
