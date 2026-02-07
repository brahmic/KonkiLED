/*
 * KonkiLED core implementation (split from monolith).
 *
 * MotionDisplay: готовит motion-сигналы "для глаз" (display-grade).
 *
 * Важно:
 * - IMU не измеряет истинную скорость, только ускорение/вращение.
 * - Поэтому здесь мы формируем псевдо-направление/псевдо-скорость так,
 *   чтобы UI/пользователь ощущали ожидаемую реакцию (без дрожания и мигания).
 * - Все параметры тюнинга вынесены в `motion_tuning.hpp`.
 */

#include "konki_core.hpp"

#include <math.h>

#include "motion/motion_tuning.hpp"
#include "util/math.hpp"

namespace konki {

static float move_towards_(float current, float target, float max_step)
{
    if (max_step <= 0.0f) {
        return target;
    }
    const float diff = target - current;
    if (diff > max_step) {
        return current + max_step;
    }
    if (diff < -max_step) {
        return current - max_step;
    }
    return target;
}

void Core::update_motion_display_(uint32_t dt_ms)
{
    if (dt_ms == 0) {
        dt_ms = 1;
    }

    // --- 1) Базовое направление (нормализованный v_forward_est_) ---
    // Это направление используется как "сырое" (но уже сглаженное) входное значение для эффектов.
    const float dir_target = clamp_f(v_forward_est_ / V_FORWARD_EST_MAX, -1.0f, 1.0f);
    const float a_dir = (float)dt_ms / (kVForwardDispTauMs + (float)dt_ms);
    v_forward_disp_ = v_forward_disp_ + a_dir * (dir_target - v_forward_disp_);
    if (fabsf(v_forward_disp_) < kVForwardDispZeroEps) {
        v_forward_disp_ = 0.0f;
    }

    // --- 2) speed_disp_ = envelope(|dir|) с attack/release ---
    //
    // Зачем:
    // - яркость по движению должна быть "человеческой": растёт быстро, падает медленно,
    //   чтобы не было мигания в ритме толчков и при кратковременных провалах сигнала.
    float speed_target = clamp_f(fabsf(v_forward_disp_), 0.0f, 1.0f);
    const float speed_tau_ms = (speed_target > speed_disp_) ? kSpeedAttackTauMs : kSpeedReleaseTauMs;
    const float a_speed = (float)dt_ms / (speed_tau_ms + (float)dt_ms);
    speed_disp_ = speed_disp_ + a_speed * (speed_target - speed_disp_);
    speed_disp_ = clamp_f(speed_disp_, 0.0f, 1.0f);

    // --- 3) activity_disp_ (опционально) ---
    // Может понадобиться для эффектов вида "энергия/пульс", где важна именно активность, а не скорость.
    const float act_target = clamp_f(activity_, 0.0f, 1.0f);
    const float act_tau_ms =
        (act_target > activity_disp_) ? kActivityDisplayAttackTauMs : kActivityDisplayReleaseTauMs;
    const float a_act = (float)dt_ms / (act_tau_ms + (float)dt_ms);
    activity_disp_ = activity_disp_ + a_act * (act_target - activity_disp_);
    activity_disp_ = clamp_f(activity_disp_, 0.0f, 1.0f);

    // --- 4) v_forward_color_disp_ = направление для цвета (hold в deadband + slew) ---
    //
    // Hold‑в‑deadband:
    // - около 0 направление становится "неопределённым" (шум IMU, ZUPT/stationary);
    // - если просто брать сырое значение, цвет будет дрожать около середины;
    // - поэтому в зоне |dir| < deadband держим прошлое устойчивое направление,
    //   а смену направления делаем плавно (slew‑rate), без скачков.
    float color_target = v_forward_disp_;

    // --- Idle‑гистерезис (вход/выход из покоя) ---
    //
    // Нужен, чтобы избежать дребезга цвета на столе и при микрошуме IMU.
    // Для устойчивости используем и "сырую" activity_, и сглаженную activity_disp_.
    // Если обе низкие — это реальный покой, а не случайный провал фильтра.
    const float activity_min = (activity_ < activity_disp_) ? activity_ : activity_disp_;
    const bool idle_enter = is_stationary_ ||
        (speed_disp_ < kIdleSpeedEnter && activity_min < kIdleActivityEnter);
    const bool idle_exit = (speed_disp_ > kIdleSpeedExit || activity_min > kIdleActivityExit);

    if (motion_idle_) {
        if (idle_exit) {
            idle_exit_hold_ms_ += dt_ms;
            if (idle_exit_hold_ms_ >= kIdleExitHoldMs) {
                motion_idle_ = false;
                idle_exit_hold_ms_ = 0;
                idle_enter_hold_ms_ = 0;
            }
        } else {
            idle_exit_hold_ms_ = 0;
        }
    } else {
        if (idle_enter) {
            idle_enter_hold_ms_ += dt_ms;
            if (idle_enter_hold_ms_ >= kIdleEnterHoldMs) {
                motion_idle_ = true;
                idle_enter_hold_ms_ = 0;
                idle_exit_hold_ms_ = 0;
            }
        } else {
            idle_enter_hold_ms_ = 0;
        }
    }

    if (motion_idle_) {
        // В покое направление "неопределено".
        // Здесь мы не вмешиваемся в цвет (он будет выбран отдельно как idle‑цвет),
        // поэтому просто удерживаем последнее устойчивое направление.
        color_target = v_forward_color_disp_;
        speed_disp_ = 0.0f; // в покое считаем скорость нулевой (убирает остаточный шум)
    } else if (!is_stationary_ && fabsf(color_target) < kDirAccelAssistMaxAbsDir) {
        // Accel‑assist: если интегральная оценка направления ещё мала (например, короткий рывок),
        // используем a_forward_g_ как "подсказку" направления, чтобы режим реагировал сразу.
        // Это не ломает плавность: дальше всё равно применяется slew‑лимитер.
        float a = a_forward_g_;
        if (fabsf(a) < kDirAccelDeadzoneG) {
            a = 0.0f;
        }
        if (a != 0.0f) {
            color_target = clamp_f(a / kDirAccelNormG, -1.0f, 1.0f);
        }
    }

    if (!motion_idle_ && fabsf(color_target) < kDirHoldDeadband) {
        // Hold‑в‑deadband: убираем дрожание около нуля и держим прошлое устойчивое направление.
        color_target = v_forward_color_disp_;
    }
    const float dt_s = (float)dt_ms * 0.001f;
    const float max_step = kDirColorSlewPerSec * dt_s;
    v_forward_color_disp_ = move_towards_(v_forward_color_disp_, color_target, max_step);
    v_forward_color_disp_ = clamp_f(v_forward_color_disp_, -1.0f, 1.0f);
}

} // namespace konki

