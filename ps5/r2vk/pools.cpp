// r2vk: descriptor pool bookkeeping (pools.h).
#include "pools.h"

namespace r2vk {

bool PoolSet::fits(const Pool& p, const SetCounts& k) const {
    if (p.sets >= setsPerPool_) return false;
    for (size_t i = 0; i < kDescriptorKinds; i++) {
        if (p.used[i] + k.counts[i] > descriptorsPerPool()) return false;
    }
    return true;
}

PoolSet::Take PoolSet::take(const SetCounts& k) {
    Take t{0, false, false};
    if (current_ == SIZE_MAX || !fits(pools_[current_], k)) {
        current_ = SIZE_MAX;
        for (size_t i = 0; i < pools_.size(); i++) {
            if (pools_[i].free) {
                pools_[i] = Pool{};
                current_ = i;
                t.reset = true;
                break;
            }
        }
        if (current_ == SIZE_MAX) {
            pools_.emplace_back();
            current_ = pools_.size() - 1;
            t.fresh = true;
        }
    }
    Pool& p = pools_[current_];
    p.sets++;
    p.live++;
    for (size_t i = 0; i < kDescriptorKinds; i++) p.used[i] += k.counts[i];
    t.pool = current_;
    return t;
}

void PoolSet::release(size_t pool) {
    if (pool < pools_.size() && pools_[pool].live > 0) pools_[pool].live--;
}

void PoolSet::retire() {
    for (size_t i = 0; i < pools_.size(); i++) {
        Pool& p = pools_[i];
        if (p.live == 0 && p.sets > 0) {
            p.free = true;
            if (i == current_) current_ = SIZE_MAX;  // (reset before it is filled again)
        }
    }
}

size_t PoolSet::freePools() const {
    size_t n = 0;
    for (const Pool& p : pools_) n += p.free;
    return n;
}

}  // namespace r2vk
