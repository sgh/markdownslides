#pragma once

#include <cstdint>

namespace mds {

// Small deterministic integer hash used for reproducible "random" effects.
constexpr std::uint32_t hash32(std::uint32_t a, std::uint32_t b = 0, std::uint32_t c = 0) noexcept {
    std::uint32_t h = a * 0x9E3779B1u;
    h ^= (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

// Uniform value in [0, 1).
constexpr double hash01(std::uint32_t a, std::uint32_t b = 0, std::uint32_t c = 0) noexcept {
    return static_cast<double>(hash32(a, b, c)) / 4294967296.0;
}

}  // namespace mds
