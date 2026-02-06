/*
 * KonkiLED core implementation (split from monolith).
 *
 * This file contains IMU processing and motion metrics.
 */

#include "konki_core.hpp"

#include <math.h>

#include "motion/motion_tuning.hpp"
#include "util/math.hpp"

namespace konki {

void Core::on_imu_sample(const konki_imu_sample_t& s)
{
    // IMU sample dt for filters (ms). Clamp to sane bounds.
    uint32_t dt_ms = 10;
    if (last_imu_ms_ != 0) {
        dt_ms = s.timestamp_ms - last_imu_ms_;
        if (dt_ms == 0) dt_ms = 1;
        if (dt_ms > 100) dt_ms = 100;
    }
    last_imu_ms_ = s.timestamp_ms;

    // Low-pass gravity estimate (EMA). tau ~= 0.4s is a good practical default.
    const float gravity_tau_ms = kGravityTauMs;
    const float alpha_g = (float)dt_ms / (gravity_tau_ms + (float)dt_ms);
    g_est_x_ = g_est_x_ + alpha_g * (s.ax_g - g_est_x_);
    g_est_y_ = g_est_y_ + alpha_g * (s.ay_g - g_est_y_);
    g_est_z_ = g_est_z_ + alpha_g * (s.az_g - g_est_z_);

    const float dax = s.ax_g - g_est_x_;
    const float day = s.ay_g - g_est_y_;
    const float daz = s.az_g - g_est_z_;

    const float dyn_mag = sqrtf(dax * dax + day * day + daz * daz); // g
    const float gyro_mag = sqrtf(s.gx_dps * s.gx_dps + s.gy_dps * s.gy_dps + s.gz_dps * s.gz_dps); // deg/s

    // Forward acceleration (gravity removed, approx) along configured axis/sign.
    float a_axis = 0.0f;
    switch (settings_.forward_axis) {
        case ForwardAxis::X: a_axis = dax; break;
        case ForwardAxis::Y: a_axis = day; break;
        case ForwardAxis::Z: a_axis = daz; break;
        default: a_axis = day; break;
    }
    a_forward_g_ = a_axis * (float)settings_.forward_sign;

    // Activity (0..1): combine accel dynamics + gyro magnitude, then smooth.
    const float dyn_norm = dyn_mag / kActivityDynNormG;   // ~0.35g -> 1.0
    const float gyro_norm = gyro_mag / kActivityGyroNormDps; // ~200 dps -> 1.0
    float target = fmaxf(dyn_norm, gyro_norm);
    if (target < 0.0f) target = 0.0f;
    if (target > 1.0f) target = 1.0f;

    const float activity_tau_ms = kActivityTauMs;
    const float alpha_a = (float)dt_ms / (activity_tau_ms + (float)dt_ms);
    activity_ = activity_ + alpha_a * (target - activity_);

    // Stationary detection with hysteresis + hold time.
    //
    // Tuning knobs (Stage 4):
    // - If `is_stationary` occasionally flips to 0 when you stand still, increase:
    //     - `stationary_exit_mult` (raises "exit stationary" thresholds)
    //     - and/or `stationary_exit_hold_ms` (requires sustained "high" motion)
    // - If `is_stationary` is too slow to return to 1 after you stop moving, reduce:
    //     - `stationary_enter_hold_ms`
    const float stationary_exit_mult = kStationaryExitMult;         // 1.0 = base; 1.2..1.6 = less sensitive to spikes
    const uint32_t stationary_exit_hold_ms = kStationaryExitHoldMs;     // ms: "high-hold" before leaving stationary
    const uint32_t stationary_enter_hold_ms = kStationaryEnterHoldMs;   // ms: "low-hold" before returning to stationary

    const float stationary_dyn_low_g = kStationaryDynLowG;        // g
    const float stationary_gyro_low_dps = kStationaryGyroLowDps;      // deg/s
    const float stationary_dyn_high_g = kStationaryDynHighG * stationary_exit_mult;
    const float stationary_gyro_high_dps = kStationaryGyroHighDps * stationary_exit_mult;

    const bool low = (dyn_mag < stationary_dyn_low_g) && (gyro_mag < stationary_gyro_low_dps);
    const bool high = (dyn_mag > stationary_dyn_high_g) || (gyro_mag > stationary_gyro_high_dps);

    if (is_stationary_) {
        if (high) {
            moving_hold_ms_ += dt_ms;
            if (moving_hold_ms_ >= stationary_exit_hold_ms) {
                is_stationary_ = false;
                moving_hold_ms_ = 0;
                stationary_hold_ms_ = 0;
            }
        } else {
            moving_hold_ms_ = 0;
        }
    } else {
        if (low) {
            stationary_hold_ms_ += dt_ms;
            if (stationary_hold_ms_ >= stationary_enter_hold_ms) {
                is_stationary_ = true;
                stationary_hold_ms_ = 0;
                moving_hold_ms_ = 0;
            }
        } else {
            stationary_hold_ms_ = 0;
        }
    }

    // Forward quasi-velocity estimate (very simple integrator with dead-zone + ZUPT).
    // Used by Stage 5 dynamic modes:
    // - direction ~= sign(v_forward_est_)
    // - "speed" ~= |v_forward_est_|
    //
    // Tuning knobs:
    // - Increase `v_deadzone_g` if direction/speed slowly drifts when gliding.
    // - Increase `V_FORWARD_EST_MAX` (file-scope) if it saturates too early.
    const float v_deadzone_g = kVDeadzoneG; // ignore tiny accel noise/bias before integration (g)
    const float dt_s = (float)dt_ms * 0.001f;
    if (is_stationary_) {
        v_forward_est_ = 0.0f; // ZUPT: when stationary, kill drift aggressively
    } else {
        float a_int = a_forward_g_;
        if (fabsf(a_int) < v_deadzone_g) {
            a_int = 0.0f;
        }
        v_forward_est_ += a_int * dt_s;
        v_forward_est_ = clamp_f(v_forward_est_, -V_FORWARD_EST_MAX, V_FORWARD_EST_MAX);
    }
}

motion_metrics_t Core::motion_snapshot() const
{
    const motion_metrics_t m = {
        .activity = activity_,
        .is_stationary = is_stationary_,
        .a_forward_g = a_forward_g_,
    };
    return m;
}

} // namespace konki

