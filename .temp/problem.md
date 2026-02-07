Диагноз
В режиме DynamicDirection при включённой адаптивной яркости задействованы два параллельных, но плохо согласованных конвейера:
Что	Входной сигнал	Шейпер	Tau сглаживания
Цвет ленты	v_forward_disp_	k_forward_shaper	150 ms (в core_tick)
Яркость ленты	activity_	k_activity_shaper	200 ms (в on_imu_sample)
Оба используют один и тот же dyn_dir_sensitivity_pct для gamma-кривой, но применяют его к совершенно разным сигналам. Вот что из-за этого происходит.
Проблема 1 — Дребезг яркости
Корень — сигнал activity_. Он вычисляется как max(dyn_norm, gyro_norm) и сглаживается EMA с tau = 200 ms:
motion_service.cpp
Lines 58-60
    const float activity_tau_ms = kActivityTauMs;    const float alpha_a = (float)dt_ms / (activity_tau_ms + (float)dt_ms);    activity_ = activity_ + alpha_a * (target - activity_);
200 ms — это всего ~2-3 полупериода цикла "толчок–глайд" при активном катании (~1-2 Гц). Фильтр не успевает вырезать эту пульсацию. activity_ болтается, скажем, между 0.15 (глайд) и 0.8 (толчок) на каждом шаге.
Далее adaptive_brightness_pct применяет гамма-кривую (k_activity_shaper) с тем же dyn_dir_sensitivity_pct:
core_tick.cpp
Lines 82-88
                mode_brightness_pct = adaptive_brightness_pct(                    activity_,                    settings_.dyn_dir_sensitivity_pct,                    settings_.dyn_dir_min_brightness_pct,                    settings_.dyn_dir_max_brightness_pct,                    k_activity_shaper);
При средней/низкой чувствительности (gamma > 1) кривая подавляет средние значения и усиливает контраст. Например, при sensitivity_pct = 40 (gamma ≈ 1.8):
activity_	pow(x, 1.8)	br (min=10, max=100)
0.15	0.032	13%
0.50	0.287	36%
0.80	0.660	69%
Яркость прыгает 13% → 69% в ритме толчков — это видимый дребезг.
При высокой чувствительности (gamma < 1) ситуация обратная — кривая растягивает нижний диапазон, и колебания 0.15 → 0.80 дают разброс ~55% → ~93% — всё ещё заметную пульсацию, хоть и менее резкую.
Проблема 2 — "Мигание" (пропадание/появление) при высокой яркости
Это следствие того же процесса, но в крайнем варианте. Когда max_brightness_pct = 100:
Толчок → activity_ высокая → mode_brightness_pct ≈ 95-100 → apply_max_brightness_ либо вообще не скейлит (br >= 100 → return), либо скейлит на 95-99% — лента горит ярко.
Глайд/пауза → activity_ проседает → mode_brightness_pct падает до min_brightness_pct (по дефолту 10%).
core_tick.cpp
Lines 130-148
void Core::apply_max_brightness_(uint32_t n, uint8_t mode_brightness_pct){    // ...    const uint8_t br = (mode_br < global_max) ? mode_br : global_max;    if (br >= 100) {        return;    }    for (uint32_t i = 0; i < n; i++) {        // ... c.r = c.r * br / 100 ...    }}
Переход 100% → 10% → 100% за ~0.5 секунды воспринимается глазом как мигание/вспышки. Особенно заметно, если цвет в момент "ямы" ещё и проходит через среднее значение (оба компонента RGB по ~128), что снижает воспринимаемую яркость дополнительно.
Как исправить
1. Отдельное сглаживание activity_ для яркости (главное решение)
Ввести дополнительный сглаженный сигнал activity_brightness_ с асимметричным фильтром (attack/release):
// В on_imu_sample или в tick, после обновления activity_:const float attack_tau_ms = 100.0f;   // быстро нарастаетconst float release_tau_ms = 1500.0f; // медленно спадаетfloat tau = (activity_ > activity_brightness_) ? attack_tau_ms : release_tau_ms;float alpha = (float)dt_ms / (tau + (float)dt_ms);activity_brightness_ = activity_brightness_ + alpha * (activity_ - activity_brightness_);
Затем в core_tick.cpp для адаптивной яркости использовать activity_brightness_ вместо activity_. Это даёт:
Быстрый отклик при начале движения (attack ~100ms)
Медленный спад при паузах/глайде (release ~1.5с) — убирает пульсацию между толчками
2. Разделить sensitivity для цвета и яркости
Сейчас один dyn_dir_sensitivity_pct управляет и гамма-кривой цвета, и гамма-кривой яркости. Это плохо, потому что цвету нужна чувствительность к направлению (v_forward_disp_), а яркости — к общей активности (activity_). Это разные сигналы с разной динамикой.
Минимальное исправление: использовать для адаптивной яркости фиксированную мягкую кривую (gamma ≈ 0.6-0.8), не привязанную к sensitivity слайдеру. Или ввести отдельный параметр dyn_dir_brightness_sensitivity_pct.
3. Добавить slew-limiter на выход яркости (дополнительно)
Ограничить скорость падения яркости:
// В tick, после расчёта mode_brightness_pct:const int8_t max_drop_per_frame = 2; // не более 2% за кадр (~30 fps → ~60%/с макс)if (mode_brightness_pct < prev_mode_br_pct_ - max_drop_per_frame) {    mode_brightness_pct = prev_mode_br_pct_ - max_drop_per_frame;}prev_mode_br_pct_ = mode_brightness_pct;
Это — "страховочная сетка", которая физически не даст яркости упасть быстрее определённой скорости, даже если входной сигнал скачет.
Приоритет
Исправление #1 (attack/release фильтр для activity_brightness_) решает обе проблемы и является минимально инвазивным: одно новое поле, пара строк фильтра, замена activity_ на activity_brightness_ в одном месте вызова. Исправления #2 и #3 — дополнительные, для полировки.
Хочешь, чтобы я реализовал исправления?