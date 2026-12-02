// r2vk: the upload ring (staging.h).
#include "staging.h"

namespace r2vk {

namespace {
size_t alignUp(size_t value, size_t align) { return (value + align - 1) & ~(align - 1); }
}  // namespace

std::optional<size_t> Ring::alloc(size_t size, size_t align, uint64_t serial) {
    if (align == 0) align = 1;
    if (size == 0) size = 1;
    if (size > size_) return std::nullopt;
    size_t at;
    if (live_.empty()) {
        at = 0;
    } else {
        const size_t tail = live_.front().begin;  // the oldest live byte
        const size_t head = live_.back().end;     // after the newest
        const bool wrapped = live_.back().begin < tail;
        if (!wrapped) {
            at = alignUp(head, align);
            if (at + size > size_) {  // no room before the end: from the start, before the oldest
                at = 0;
                if (size > tail) return std::nullopt;
            }
        } else {
            at = alignUp(head, align);
            if (at + size > tail) return std::nullopt;
        }
    }
    live_.push_back({at, at + size, serial});
    return at;
}

void Ring::retire(uint64_t completedSerial) {
    while (!live_.empty() && live_.front().serial <= completedSerial) live_.pop_front();
}

}  // namespace r2vk
