#pragma once

#include <stdint.h>

namespace konki {

// --- Stage 5 tuning knobs (MVP defaults) ---
// NOTE: These values are in "practical units" (g, deg/s, ms), tuned empirically.
// You can change them later without touching the overall architecture.
static constexpr float V_FORWARD_EST_MAX = 0.60f; // max abs value of v_forward_est_, used for normalization/clamping

// IMU stale handling (ms).
static constexpr uint32_t kImuStaleTimeoutMs = 700;

// Display smoothing for v_forward_disp_ (ms).
static constexpr float kVForwardDispTauMs = 150.0f;

// Gravity estimate low-pass tau (ms).
static constexpr float kGravityTauMs = 400.0f;

// Activity smoothing tau (ms).
static constexpr float kActivityTauMs = 200.0f;

// Activity normalization constants.
static constexpr float kActivityDynNormG = 0.35f;   // ~0.35g -> 1.0
static constexpr float kActivityGyroNormDps = 200.0f; // ~200 dps -> 1.0

// Stationary detection tuning.
static constexpr float kStationaryExitMult = 1.0f;
static constexpr uint32_t kStationaryExitHoldMs = 80;
static constexpr uint32_t kStationaryEnterHoldMs = 500;

static constexpr float kStationaryDynLowG = 0.03f;
static constexpr float kStationaryGyroLowDps = 5.0f;
static constexpr float kStationaryDynHighG = 0.06f;   // multiplied by exit_mult in code
static constexpr float kStationaryGyroHighDps = 15.0f; // multiplied by exit_mult in code

// Forward quasi-velocity integrator tuning.
static constexpr float kVDeadzoneG = 0.02f;

} // namespace konki

