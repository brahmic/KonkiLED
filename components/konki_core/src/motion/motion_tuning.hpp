#pragma once

#include <stdint.h>

namespace konki {

// --- Тюнинг motion (MVP defaults) ---
//
// Важно:
// - это НЕ пользовательские настройки (UI про них не знает);
// - цель — управлять “ощущением” отклика (плавность/тормоз/дребезг) без переписывания формул.
//
// Практическое правило:
// - больше tau/hold/release → плавнее, но “тормознее”;
// - меньше tau/hold/release → отзывчивее, но больше шанс дрожания на шуме IMU.
static constexpr float V_FORWARD_EST_MAX = 0.60f; // max |v_forward_est_| (нормализация к [-1..1])

// --- Защита от "stale IMU" (ms)
static constexpr uint32_t kImuStaleTimeoutMs = 700;

// --- Базовое “направление/скорость” для эффектов (display-grade)
//
// EMA сглаживание нормализованного v_forward_est_ -> v_forward_disp_ (ms).
// Влияет на запаздывание смены цвета в динамических режимах.
static constexpr float kVForwardDispTauMs = 150.0f;

// Мелкий "шумовой порог" для обнуления v_forward_disp_ около 0.
// Нужен, чтобы не было микродребезга цвета при очень малых значениях.
static constexpr float kVForwardDispZeroEps = 0.0005f;

// Deadband для hold‑логики направления (|dir| < deadband → держим прошлое "устойчивое" направление).
// Убирает дрожание около нуля (особенно при ZUPT/stationary), сохраняя плавность переходов.
static constexpr float kDirHoldDeadband = 0.08f; // в единицах нормализованного направления [-1..1]

// Порог и гистерезис "покоя" (idle). Нужны, чтобы цвет не "дребезжал" на столе.
//
// Логика:
// - Входим в idle, если скорость/активность ниже ENTER‑порогов некоторое время.
// - Выходим из idle, если скорость/активность выше EXIT‑порогов некоторое время.
static constexpr float kIdleSpeedEnter = 0.05f;    // [0..1]
static constexpr float kIdleSpeedExit = 0.12f;     // [0..1]
static constexpr float kIdleActivityEnter = 0.15f; // [0..1]
static constexpr float kIdleActivityExit = 0.30f;  // [0..1]
static constexpr uint32_t kIdleEnterHoldMs = 400;  // ms, чтобы убрать дребезг idle
static constexpr uint32_t kIdleExitHoldMs = 60;    // ms, быстрая реакция на движение

// Accel‑assist для направления:
// Если оценка направления ещё маленькая (старт движения, короткий рывок),
// используем a_forward_g_ как подсказку направления, чтобы эффект реагировал "сразу".
//
// Это особенно важно на столе/в руках: интегратор скорости может не успеть накопить значение,
// а пользователь ожидает, что резкое движение даст заметную реакцию.
static constexpr float kDirAccelAssistMaxAbsDir = 0.15f; // если |dir| меньше — разрешаем assist
static constexpr float kDirAccelDeadzoneG = 0.05f;       // игнорируем шум/дрейф (g)
static constexpr float kDirAccelNormG = 0.20f;           // |a_forward_g_| ~= 0.20g -> |dir| ~= 1.0

// Ограничение скорости изменения “направления для цвета” (slew‑rate).
// Слишком маленькое значение даст заметный лаг при смене направления.
// Слишком большое — больше пропустит резкие скачки/шум.
static constexpr float kDirColorSlewPerSec = 16.0f; // единиц [-1..1] в секунду

// “Скорость” для адаптивной яркости: envelope |dir| с attack/release.
// Attack — как быстро яркость растёт при разгоне/толчке.
// Release — как медленно яркость падает между толчками, чтобы не было мигания.
static constexpr float kSpeedAttackTauMs = 80.0f;
static constexpr float kSpeedReleaseTauMs = 1200.0f;

// Сглаженная активность (на всякий случай для будущих эффектов “энергия/пульс”).
// В отличие от speed‑envelope, здесь обычно допускается более быстрый спад.
static constexpr float kActivityDisplayAttackTauMs = 120.0f;
static constexpr float kActivityDisplayReleaseTauMs = 600.0f;

// --- Фильтры IMU / сырые метрики
//
// Gravity estimate low-pass tau (ms).
static constexpr float kGravityTauMs = 400.0f;

// Activity smoothing tau (ms). (сырое activity_ уже используется как метрика/диагностика)
static constexpr float kActivityTauMs = 200.0f;

// Нормировки для activity_ (чем меньше — тем "чувствительнее" к движению, но больше ложных всплесков).
static constexpr float kActivityDynNormG = 0.35f;   // ~0.35g -> 1.0
static constexpr float kActivityGyroNormDps = 200.0f; // ~200 dps -> 1.0

// --- Stationary detection (гистерезис + hold)
//
// Если stationary часто "дребезжит" при стоянии — увеличивать exit_mult/exit_hold.
// Если stationary слишком поздно возвращается в 1 после остановки — уменьшать enter_hold.
static constexpr float kStationaryExitMult = 1.0f;
static constexpr uint32_t kStationaryExitHoldMs = 80;
static constexpr uint32_t kStationaryEnterHoldMs = 500;

static constexpr float kStationaryDynLowG = 0.03f;
static constexpr float kStationaryGyroLowDps = 5.0f;
static constexpr float kStationaryDynHighG = 0.06f;   // multiplied by exit_mult in code
static constexpr float kStationaryGyroHighDps = 15.0f; // multiplied by exit_mult in code

// --- Интегратор "псевдо‑скорости"
//
// Deadzone подавляет дрейф интегратора на шуме/смещении IMU, но делает оценку менее чувствительной
// к очень мягкому разгону/торможению.
static constexpr float kVDeadzoneG = 0.02f;

} // namespace konki

