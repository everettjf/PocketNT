#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace pnt_desktop {

// The desktop framebuffer prefix. The pixel offset comes with the descriptor.
inline constexpr uint32_t kFrameMagic = 0x46544E50;  // PNTF
inline constexpr unsigned kHistoryFrames = 32;

struct FrameHeader {
    uint32_t magic, width, height, stride;
    uint64_t sequence;
};
static_assert(sizeof(FrameHeader) == 24);

struct DamageRect {
    int32_t left, top, right, bottom;
    bool operator==(const DamageRect&) const = default;

    bool fits(int32_t width, int32_t height) const {
        return left >= 0 && top >= 0 && right > left && bottom > top && right <= width && bottom <= height;
    }
};

struct DamageUpdate {
    uint64_t sequence;
    DamageRect bounds;
};

template<unsigned Limit>
struct RectSet {
    std::array<DamageRect, Limit> rects{};
    unsigned count = 0;

    // Merge overlapping updates. If the set is full, the consumer copies the whole frame.
    bool add(DamageRect area) {
        for (unsigned j = 0; j < count;) {
            const auto& rect = rects[j];
            if (area.left >= rect.right || area.right <= rect.left ||
                area.top >= rect.bottom || area.bottom <= rect.top) {
                ++j;
                continue;
            }
            area.left = std::min(area.left, rect.left);
            area.top = std::min(area.top, rect.top);
            area.right = std::max(area.right, rect.right);
            area.bottom = std::max(area.bottom, rect.bottom);
            rects[j] = rects[--count];
            j = 0;
        }
        if (count == Limit) return false;
        rects[count++] = area;
        return true;
    }
};

using DamageRegions = RectSet<kHistoryFrames>;
using DamageHistory = std::array<DamageUpdate, kHistoryFrames>;

// Each native buffer or texture tracks its own version through the
// compositor's d messages. An empty result requires a full copy.
inline DamageRegions updates_since(const DamageHistory& history, uint64_t from, uint64_t to,
                                   int32_t width, int32_t height) {
    if (!from || from >= to || to - from > kHistoryFrames) return {};
    DamageRegions regions{};
    for (uint64_t i = 1; i <= to - from; ++i) {
        const uint64_t seq = from + i;
        const auto& update = history[seq % kHistoryFrames];
        if (update.sequence != seq || !update.bounds.fits(width, height) || !regions.add(update.bounds))
            return {};
    }
    return regions;
}

}  // namespace pnt_desktop
