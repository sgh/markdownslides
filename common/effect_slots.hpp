#pragma once

// The layout of the effect properties on the wire: all values of a slide travel as one array of
// kParamSlots floats, which the viewer's shaders read by slot (u_p[]). The properties' names,
// defaults and ranges are the server's (server/effect_params.hpp).
//
//   slots 0..3                  the slide's background: speed, scale, intensity, and one of its own
//   slots 4 + 4 * (n - 1) + k   content effect n (content_effect_index(), 1-based), property k
//   slot 56                     the background's second own property (most have none)
//   slot 57                     crawl.speed: how fast a ::: crawl rises, times its speed=

#include <array>

namespace mds {

inline constexpr int kParamsPerEffect = 4;
inline constexpr int kBackdropCount = 8;
inline constexpr int kContentEffectCount = 13;
inline constexpr int kBackdropParamCount = kParamsPerEffect + 1;  // backgrounds have one more
inline constexpr int kContentSlotsEnd = kParamsPerEffect * (1 + kContentEffectCount);
inline constexpr int kCrawlSlot = kContentSlotsEnd + 1;
inline constexpr int kParamSlots = kContentSlotsEnd + 2;

using EffectParams = std::array<float, kParamSlots>;

// The slot of property `k` of a background, or of content effect `effect`.
constexpr int backdrop_slot(int k) {
    return k < kParamsPerEffect ? k : kContentSlotsEnd + (k - kParamsPerEffect);
}
constexpr int content_effect_slot(int effect, int k) {
    return kParamsPerEffect * effect + k;
}

}  // namespace mds
