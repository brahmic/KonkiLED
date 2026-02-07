#pragma once

#include <math.h>
#include <stdint.h>

#include "util/math.hpp"

namespace konki {

// Маппинг ползунка "чувствительность" (0..100) в понятный коэффициент усиления входа.
//
// Идея для UX:
// - sensitivity выше → эффект достигает максимума при меньшем движении (удобно детям/медленной езде)
// - sensitivity ниже → нужно больше движения (удобно взрослым/быстрой езде)
//
// Это системная интерпретация ползунка и должна быть одинаковой во всех "динамических" режимах,
// чтобы пользователь получал ожидаемую реакцию устройства.
typedef struct {
    float gain_lo; // коэффициент усиления при sensitivity = 0%
    float gain_hi; // коэффициент усиления при sensitivity = 100%
    float pct_exp; // нелинейность шкалы (0.5 = больше разрешения внизу, 1.0 = линейно)
} sensitivity_gain_profile_t;

static inline float sensitivity_gain(uint8_t sensitivity_pct, const sensitivity_gain_profile_t& p)
{
    const float s = (float)clamp_u8(sensitivity_pct, 0, 100) / 100.0f;
    const float sb = powf(s, (p.pct_exp > 0.001f) ? p.pct_exp : 1.0f);
    return p.gain_lo + (p.gain_hi - p.gain_lo) * sb;
}

static inline float apply_sensitivity01(float x01, uint8_t sensitivity_pct, const sensitivity_gain_profile_t& p)
{
    x01 = clamp_f(x01, 0.0f, 1.0f);
    return clamp_f(x01 * sensitivity_gain(sensitivity_pct, p), 0.0f, 1.0f);
}

static inline float apply_sensitivity_signed(float v_signed, uint8_t sensitivity_pct, const sensitivity_gain_profile_t& p)
{
    v_signed = clamp_f(v_signed, -1.0f, 1.0f);
    return clamp_f(v_signed * sensitivity_gain(sensitivity_pct, p), -1.0f, 1.0f);
}

// Профиль по умолчанию для "скоростных" динамических режимов (направление/скорость).
// Подбирается эмпирически и может быть скорректирован без изменения UX‑контрактов.
static const sensitivity_gain_profile_t kSensitivityGainForward = {
    .gain_lo = 0.60f, // 0%: нужно больше движения, чтобы увидеть полный эффект
    .gain_hi = 2.40f, // 100%: полный эффект достигается заметно раньше
    .pct_exp = 0.50f, // sqrt‑кривая: больше точности в "низких" значениях
};

// Профиль для "скорости" (DynamicSpeed).
// Более агрессивный коэффициент, чтобы оттенок заметно менялся даже при небольших скоростях/движениях.
static const sensitivity_gain_profile_t kSensitivityGainSpeed = {
    .gain_lo = 0.80f, // 0%: всё ещё нужно заметное движение
    .gain_hi = 4.00f, // 100%: оттенок уходит от зелёного значительно раньше
    .pct_exp = 0.50f,
};

} // namespace konki

