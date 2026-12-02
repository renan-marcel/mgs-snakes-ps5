// r2vk: descriptor pool bookkeeping (no Vulkan: tests/test_binding.cpp). binding.cpp makes a VkDescriptorPool
// when take() says `fresh` and resets one when it says `reset`.
//
// Bind groups live as long as the program keeps them (Aurora caches them across frames), so a pool is reset only
// once every set taken from it was released; a released set is released after the submissions that used it
// (deferDestroy), so a free pool is never in use by the GPU.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace r2vk {

enum class DescriptorKind : uint8_t {
    Uniform,
    UniformDynamic,
    Storage,
    StorageDynamic,
    SampledImage,
    Sampler,
    StorageImage,
    Count
};
constexpr size_t kDescriptorKinds = size_t(DescriptorKind::Count);

struct SetCounts {
    std::array<uint32_t, kDescriptorKinds> counts{};
};

class PoolSet {
public:
    // Each pool holds `setsPerPool` sets and, of each kind, kPerSet times that many descriptors
    static constexpr uint32_t kPerSet = 4;
    explicit PoolSet(uint32_t setsPerPool) : setsPerPool_(setsPerPool) {}
    struct Take {
        size_t pool;
        bool fresh;  // a new pool: make it
        bool reset;  // a free pool used again: reset it
    };
    // A set of these counts: the pool it comes from
    Take take(const SetCounts& counts);
    // A set from `pool` was freed
    void release(size_t pool);
    // Pools whose sets were all released become free (reset when next taken)
    void retire();
    size_t poolCount() const { return pools_.size(); }
    size_t freePools() const;
    uint32_t setsPerPool() const { return setsPerPool_; }
    uint32_t descriptorsPerPool() const { return setsPerPool_ * kPerSet; }

private:
    struct Pool {
        uint32_t sets = 0, live = 0;
        std::array<uint32_t, kDescriptorKinds> used{};
        bool free = false;
    };
    bool fits(const Pool& p, const SetCounts& k) const;
    uint32_t setsPerPool_;
    std::vector<Pool> pools_;
    size_t current_ = SIZE_MAX;
};

}  // namespace r2vk
