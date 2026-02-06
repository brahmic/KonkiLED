#pragma once

#include <stdint.h>

#include "konki_platform.h"

#include "util/math.hpp"

namespace konki {

static inline konki_rgb8_t hsv_to_rgb(uint16_t hue_deg, uint8_t sat, uint8_t val)
{
    hue_deg = (uint16_t)(hue_deg % 360);
    const uint32_t region = hue_deg / 60; // 0..5
    const uint32_t rem = hue_deg % 60;    // 0..59

    const uint32_t p = ((uint32_t)val * (255 - sat)) / 255;
    const uint32_t q = ((uint32_t)val * (255 - ((uint32_t)sat * rem) / 60)) / 255;
    const uint32_t t = ((uint32_t)val * (255 - ((uint32_t)sat * (60 - rem)) / 60)) / 255;

    uint32_t r = 0;
    uint32_t g = 0;
    uint32_t b = 0;
    switch (region) {
        case 0: r = val; g = t;   b = p;   break;
        case 1: r = q;   g = val; b = p;   break;
        case 2: r = p;   g = val; b = t;   break;
        case 3: r = p;   g = q;   b = val; break;
        case 4: r = t;   g = p;   b = val; break;
        case 5: r = val; g = p;   b = q;   break;
        default: r = val; g = p; b = q; break;
    }

    konki_rgb8_t out = {};
    out.r = (uint8_t)r;
    out.g = (uint8_t)g;
    out.b = (uint8_t)b;
    return out;
}

static inline konki_rgb8_t rgb_lerp(const konki_rgb8_t& a, const konki_rgb8_t& b, float t)
{
    t = clamp_f(t, 0.0f, 1.0f);
    const float it = 1.0f - t;

    konki_rgb8_t out = {};
    out.r = (uint8_t)(it * (float)a.r + t * (float)b.r + 0.5f);
    out.g = (uint8_t)(it * (float)a.g + t * (float)b.g + 0.5f);
    out.b = (uint8_t)(it * (float)a.b + t * (float)b.b + 0.5f);
    return out;
}

static inline bool rgb_equal(const konki_rgb8_t& a, const konki_rgb8_t& b)
{
    return (a.r == b.r) && (a.g == b.g) && (a.b == b.b);
}

} // namespace konki

