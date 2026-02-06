#pragma once

#include <stdint.h>

namespace konki {

static inline uint8_t clamp_u8(uint32_t v, uint32_t lo, uint32_t hi)
{
    if (v < lo) return (uint8_t)lo;
    if (v > hi) return (uint8_t)hi;
    return (uint8_t)v;
}

static inline uint32_t u32_min(uint32_t a, uint32_t b)
{
    return (a < b) ? a : b;
}

static inline float clamp_f(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float smoothstep(float t)
{
    t = clamp_f(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace konki

