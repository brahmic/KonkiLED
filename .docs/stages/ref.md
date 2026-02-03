## План рефакторинга `components/konki_core/konki_core.cpp`

Цель: **уменьшить размер и связанность** `konki_core.cpp`, убрать дублирование, централизовать тюнинг/настройки,
получить модульную структуру `core/settings`, `core/motion`, `core/effects`, **не меняя внешнее поведение** и не ломая
контракт `core↔platform` и интеграцию с `app`/`web`.

Важно: этот план рассчитан на выполнение **маленькими безопасными шагами**, каждый шаг можно собрать/прошить/проверить.

### Критически важное замечание (обязательно)

- **Исходный файл `components/konki_core/konki_core.cpp` удалять нельзя, пока я (пользователь) не разрешу.**
- После рефакторинга сначала **убеждаемся, что всё работает по новой схеме** (сборка, работа режимов, web API, NVS),
  и только потом обсуждаем возможное удаление/очистку legacy-частей.

---

## 0) Принципы рефакторинга (как делаем безопасно)

- **Сначала — только перемещения (move-only)**:
  - на ранних шагах не меняем формулы/пороговые значения/округления/порядок вычислений;
  - любые «улучшения поведения» — отдельным шагом/PR после стабилизации структуры.
- **Публичный API `konki_core.hpp` не трогаем**:
  - сигнатуры и типы остаются совместимыми с `main/app_main.cpp` и `components/konki_web`.
- **Никаких изменений layout `user_settings_t`**:
  - иначе NVS blob (`konki_web`) перестанет грузиться без bump `kSettingsVersion` и миграции.
- **Embedded‑ограничения соблюдаем**:
  - без исключений/RTTI/`iostream`, без лишних аллокаций на каждом кадре, без скрытых больших копирований.
- **CMake / сборка — без сюрпризов**:
  - на ESP‑IDF компоненте надёжнее **явно перечислить новые `SRCS`**, чем полагаться на `file(GLOB ...)` и т. п.
    (glob может не подхватить новые файлы без пересборки/перегенерации).
  - добавить `src/` в `PRIV_INCLUDE_DIRS`, публичный API оставлять только в `include/`.
- **Безопасная гранулярность**:
  - каждый шаг должен собираться (`idf.py build`) и проходить smoke‑проверку на железе;
  - если шаг «слишком большой» — дробим.
- **`konki_core.cpp` остаётся файлом-носителем**:
  - его можно уменьшить и превратить в фасад/точку сборки модулей, но **не удалять**.
- **Самый безопасный старт разнесения**:
  - на шаге «механическое разбиение» переносить код как **те же определения методов `Core::...`** в новые `.cpp`,
    не превращая сразу всё в свободные функции/классы. Так мы:
    - не ломаем доступ к `private` полям,
    - минимизируем количество новых внутренних заголовков,
    - уменьшаем риск побочных изменений поведения.
- **ODR и helper‑функции**:
  - если helper уезжает в заголовок — он должен быть `static inline`/`inline`, иначе легко получить множественные
    определения при нескольких `.cpp`;
  - по умолчанию предпочитать `static` функции в `.cpp` (внутренние, без экспорта).
- **Производительность/память**:
  - нельзя допустить, чтобы `tick()`/эффекты начали аллоцировать память или копировать большие структуры/кадры;
  - frame‑буфер остаётся один, выделяется один раз в `init()` (как сейчас).

## 1) Инвентаризация текущей логики (что есть сейчас)

В `konki_core.cpp` сейчас смешаны несколько подсистем:

- **Settings**:
  - дефолты в `Core::init()`;
  - валидация/кламп в `Core::clamp_settings_()`;
  - применение изменений: `Core::apply_command()` и `Core::set_settings_snapshot()`;
  - детект «changed» + `settings_revision_`.
- **Effects**: `render_static_`, `render_color_cycle_`, `render_rainbow_`,
  `render_dynamic_direction_`, `render_dynamic_speed_`, `render_dynamic_brightness_`.
- **Motion**: `Core::on_imu_sample()` + деградация при stale IMU в `Core::tick()` + сглаживание `v_forward_disp_`.
- **Domain/Utils**: clamp/smoothstep/HSV→RGB/lerp/shape‑функции чувствительности, операции яркости.
- **Orchestration**: `Core::tick()` (dispatch по режиму, сброс state при входе, лимитер яркости, вывод кадра).

### Главные источники дублирования

- **Дублирование commit‑логики настроек**:
  - `apply_command()` и `set_settings_snapshot()` почти одинаково делают: `prev` → `settings_` → `clamp_settings_()` →
    `changed` → `settings_revision_++`.
  - дважды повторяется проверка изменения `color_cycle_colors[]`.
- **Дублирование tuning для sensitivity shaping**:
  - одинаковые `sensitivity_shaper_t` константы объявлены в нескольких эффектах.
- **Дублирование расчёта яркости от активности**:
  - есть `adaptive_brightness_pct(...)`, но `render_dynamic_brightness_()` делает то же вручную.
- **Системные «тюнинг‑числа» размазаны по файлу**:
  - tau, пороги stationary, deadzone, stale timeout, нормировки activity, `V_FORWARD_EST_MAX`, т. п.

---

## 2) Жёсткие инварианты (что нельзя сломать)

Эти правила нужно сохранять на каждом шаге:

- **Границы слоёв**:
  - `core` не включает ESP‑IDF заголовки и не использует `ESP_LOG*`.
  - вывод на ленту и чтение IMU только через `konki_platform.h`.
- **Поведение яркости**:
  - итоговая яркость кадра — это cap: `effective = min(mode_brightness_pct, max_brightness_pct)`.
  - масштабирование каналов с текущим округлением: `((ch * br + 50) / 100)`.
- **Stale IMU деградация**:
  - при отсутствии IMU > ~700 мс метрики падают в безопасные значения (activity=0, stationary=true, v=0, и т. д.),
    чтобы динамические режимы не «залипали».
- **Смена режима**:
  - сброс state (rainbow/color_cycle) должен происходить строго как сейчас, иначе будут «скачки» картинки.
- **Семантика `settings_revision_`**:
  - увеличивается только при реальном изменении после клампа;
  - `ApplyStatus::NoChange` должен возвращаться стабильно.
- **NVS совместимость (`konki_web`)**:
  - `konki_web` сохраняет `user_settings_t` как blob и проверяет:
    - `kSettingsVersion`,
    - `sizeof(user_settings_t)`.
  - Поэтому **нельзя менять layout/размер/поля `user_settings_t`** в ходе рефакторинга без осознанного bump версии и
    миграции/сброса.

---

## 3) Целевая модульная архитектура (внутренняя), без изменения публичного API

Публичный API остаётся в `components/konki_core/include/konki_core.hpp` (класс `konki::Core` и публичные типы).

Внутри компонента делаем разбиение на 4 подсистемы:

- **`core/settings`**: дефолты, кламп, apply‑command, equals/diff, единый commit (revision).
- **`core/motion`**: состояние motion‑сервиса + обработка IMU + stale‑логика + выдача метрик.
- **`core/effects`**: реализация режимов как отдельных модулей, общий контекст (settings/motion/time).
- **`core/domain` / `core/util`**: цвет/математика/операции над кадром (scale, fill, hsv/lerp, clamp).

### Внутренние контракты модулей (приватные, для упрощения поддержки)

Чтобы эффекты/движение/настройки не зависели друг от друга «по случайным include», полезно завести минимум внутренних
контрактов (в `src/`, не в `include/`):

- **Effect context**: единый набор входов для режима (время, `dt`, `led_count`, настройки, метрики движения).
- **Effect output**:
  - запись в `frame_` (как и сейчас, без аллокаций);
  - выдача `mode_brightness_pct` (0..100) для применения глобального cap.

Пример (как ориентир, не обязательно 1:1):

```cpp
struct EffectContext {
    uint32_t now_ms;
    uint32_t dt_ms;
    uint32_t led_count;
    const user_settings_t& settings;
    const motion_metrics_t& motion;
    float v_forward_disp; // [-1..1]
    float activity01;     // [0..1]
};

struct EffectResult {
    uint8_t mode_brightness_pct; // 0..100
};
```

Так проще добавлять новые режимы и тестировать их отдельно.

### Предлагаемая структура файлов (вариант «минимум боли»)

```
components/konki_core/
  include/
    konki_core.hpp
  src/
    application/
      core_init.cpp
      core_tick.cpp
    settings/
      user_settings_defaults.cpp
      user_settings_clamp.cpp
      user_settings_apply.cpp
      user_settings_diff.cpp
    motion/
      motion_service.hpp
      motion_service.cpp
      motion_tuning.hpp
    effects/
      effect_context.hpp
      effect_static.cpp
      effect_color_cycle.cpp
      effect_rainbow.cpp
      effect_dynamic_direction.cpp
      effect_dynamic_speed.cpp
      effect_dynamic_brightness.cpp
      dynamic_sensitivity.hpp
      effect_registry.cpp (опционально)
    domain/
      color.hpp
      color.cpp
      frame_ops.hpp
      frame_ops.cpp
    util/
      math.hpp
  konki_core.cpp   // остаётся, но становится тонким (см. раздел 5)
  CMakeLists.txt
```

Примечания:

- `konki_core.cpp` **не удаляем**. Его роль после разбиения:
  - либо «тонкая» реализация методов `Core`, которая просто подключает/делегирует в модули;
  - либо остаётся как translation unit с частью реализации, а новые модули добавляются в сборку параллельно.
- В `CMakeLists.txt` добавим `src/**.cpp` в `SRCS`, а `src/` — в `PRIV_INCLUDE_DIRS`.

### Маппинг текущих функций/блоков в целевые модули (чтобы не потеряться)

Это «карта переноса», которую удобно сверять при разнесении:

- **Утилиты математики**:
  - `clamp_u8`, `u32_min`, `clamp_f`, `smoothstep` → `src/util/math.hpp`.
- **Цвет/интерполяции**:
  - `hsv_to_rgb`, `rgb_lerp`, `rgb_equal` → `src/domain/color.*`.
- **Shape/чувствительность**:
  - `sensitivity_shaper_t`, `sensitivity_shape01`, `sensitivity_shape_signed` → `src/effects/dynamic_sensitivity.hpp`.
- **Яркость от активности**:
  - `adaptive_brightness_pct` → `src/effects/` (helper) и переиспользовать в dynamic brightness.
- **Лимитер яркости / операции с кадром**:
  - `apply_max_brightness_` (+ возможный `fill_frame`) → `src/domain/frame_ops.*`.
- **Settings**:
  - дефолты из `Core::init()` → `src/settings/user_settings_defaults.cpp`.
  - `clamp_settings_` → `src/settings/user_settings_clamp.cpp`.
  - `apply_command` → `src/settings/user_settings_apply.cpp` + `Core::commit_settings_`.
  - детект изменения → `src/settings/user_settings_diff.cpp`.
- **Effects**:
  - `render_*` → `src/effects/effect_*.cpp` (один режим = один файл).
  - reset state при входе в режим → `effects` (через registry) или в `core_tick.cpp`.
- **Motion**:
  - `on_imu_sample` → `src/motion/motion_service.cpp`.
  - stale‑деградация метрик (сейчас в `tick`) → по возможности в `motion_service`, без изменения поведения.
- **Orchestration**:
  - `Core::tick()` → `src/application/core_tick.cpp`.
  - `Core::init()` и деструктор (frame allocation/free) → `src/application/core_init.cpp`.

---

## 4) Централизация настроек и тюнинга (как именно)

### 4.1 UserSettings (пользовательские настройки)

Вынести в `src/settings/`:

- `user_settings_set_defaults(user_settings_t*, const konki_platform_caps_t&)`
  - переносит дефолты из `Core::init()`.
- `user_settings_clamp(user_settings_t*, const konki_platform_caps_t&)`
  - переносит логику `clamp_settings_()` (с теми же правилами).
- `bool user_settings_equal(const user_settings_t&, const user_settings_t&)`
  - единая функция сравнения (включая массив `color_cycle_colors`).
- `ApplyStatus user_settings_apply_command(user_settings_t* next, const settings_command_t& cmd)`
  - применяет команду к `next` (валидация индексов, диапазоны).

В `Core` оставить только “commit‑точку”:

- `ApplyStatus Core::commit_settings_(const user_settings_t& next_in)`
  - делает: `next = next_in` → `user_settings_clamp(&next)` → `if equal(prev,next) return NoChange` →
    `settings_=next` → `settings_revision_++` → `Applied`.

Это убирает дублирование между `apply_command()` и `set_settings_snapshot()`.

### 4.2 System tuning (не пользовательское, но должно быть централизовано)

Вынести все «числа» в приватные заголовки:

- `src/motion/motion_tuning.hpp`:
  - stale timeout (700 ms), tau gravity/activity, stationary thresholds/holds, v_deadzone, `V_FORWARD_EST_MAX`, нормировки.
- `src/effects/dynamic_sensitivity.hpp`:
  - `sensitivity_shaper_t` и 2 профиля:
    - forward‑based (для direction/speed),
    - activity‑based (для brightness/adaptive brightness).
  - `sensitivity_shape01/signed` как единственный источник истины.

В эффектах больше не хранить разрозненные `static sensitivity_shaper_t sh = {...}`.

---

## 5) Пошаговый план рефакторинга (минимальные риски)

### Шаг 0. Подготовка и «страховка»

- Зафиксировать инварианты (раздел 2) как чек‑лист проверок после каждого шага.
- Убедиться, что текущая ветка собирается (`idf.py build`) и работает на железе.
- Ввести правило: **каждый шаг — компилируется и не меняет поведение**.

### Шаг 1. Механическое разбиение файла без изменения логики

- Создать `components/konki_core/src/...` и разнести код по файлам (перемещением).
- Сохранить:
  - те же функции,
  - те же константы,
  - тот же порядок вычислений,
  - те же типы и доступы к полям `Core`.
- Практический совет (для минимального риска): начать с переноса крупных методов в отдельные TU:
  - `Core::init`, `Core::~Core` → `src/application/core_init.cpp`
  - `Core::tick` → `src/application/core_tick.cpp`
  - `Core::on_imu_sample` → `src/motion/motion_service.cpp` (как метод `Core::on_imu_sample`, пока без новой абстракции)
  - `render_*` → `src/effects/effect_*.cpp` (как методы `Core::render_*`, пока без реестра эффектов)
- Обновить `CMakeLists.txt` компонента:
  - добавить новые `.cpp` в `SRCS` **явным списком**;
  - добавить `src` в `PRIV_INCLUDE_DIRS`.
- Собрать/проверить.

Критично:

- Не поменять `static`‑время жизни (особенно в эффектах).
- Не поменять арифметику (порядок операций/округления).

### Шаг 2. Убрать дублирование commit‑логики настроек

- Вынести `user_settings_equal()` и `commit_settings_()`.
- Переписать:
  - `apply_command()` → строит `next` → `commit_settings_(next)`.
  - `set_settings_snapshot()` → `commit_settings_(snapshot)`.
- Сборка/проверка:
  - web‑API ответы (`settings_revision`) меняются только когда должны,
  - NVS загрузка/сохранение без регрессий.

### Шаг 3. Централизовать sensitivity shaping

- Создать `dynamic_sensitivity.hpp` с профилями и helper‑функциями.
- Заменить локальные объявления `sensitivity_shaper_t` в эффектах на общие профили.
- Проверка:
  - динамические режимы реагируют так же (важно: на «малых» движениях и около нуля).

### Шаг 4. Убрать дублирование “brightness from activity”

- Перевести `render_dynamic_brightness_()` на общий helper (включая `invert`).
- Проверка:
  - диапазон min/max, инверсия, чувствительность работают как раньше.

### Шаг 5. Централизовать motion tuning и stale‑логику

- Вынести магические числа в `motion_tuning.hpp`.
- По возможности перенести stale‑деградацию ближе к motion‑сервису (но без изменения поведения).
- Проверка:
  - при отключении/срывах IMU эффекты не «залипают» и не дёргаются.

### Шаг 6. (Опционально) Реестр эффектов / единый dispatch

Цель: упростить добавление новых режимов.

- В `effects` добавить registry:
  - таблица `ModeId -> { reset_state, render }`.
- `Core::tick()` становится тоньше и проще читать.

Проверка:

- режимы переключаются как раньше,
- reset‑поведение совпадает (особенно rainbow/color_cycle).

---

## 6) План проверок после каждого шага (минимум)

### Сборка/линк

- `idf.py build` без предупреждений, которые указывают на ODR/дубликаты символов.

### Smoke на устройстве

- Базовые режимы:
  - Static, ColorCycle, Rainbow.
- Динамические режимы:
  - направление, “скорость/активность”, яркость up/down.
- Проверить:
  - отсутствие мерцаний/скачков,
  - корректный cap яркости (`max_brightness_pct`) во всех режимах.

### Web API / NVS

- `GET /api/state` и `GET /api/schema` (версия схемы/настроек не меняется).
- Изменения настроек через UI:
  - корректный рост `settings_revision`;
  - persist user‑настроек (debounce) работает;
  - после перезагрузки `nvs_load_user_settings` подхватывает то же поведение режимов.

### Regression checks (быстро и практично)

- IMU stale:
  - отключить IMU / создать ситуацию «нет данных» и убедиться, что динамика деградирует безопасно.
- Stationary:
  - стоять на месте → activity уходит к ~0, `is_stationary` становится true и не дрожит.

---

## 7) Риски и как их контролировать

- **Сломать NVS совместимость**:
  - не менять `user_settings_t` и `kSettingsVersion` в ходе рефакторинга.
- **Сломать арифметику/округления**:
  - не “улучшать” формулы при механическом разбиении;
  - отдельно вести PR на изменение поведения (если вообще нужно).
- **ODR/дубли символов** при разнесении `static`/helper‑функций:
  - всё внутреннее — в `*.cpp` или `static inline` в приватных заголовках с аккуратными include.
- **Лишние зависимости**:
  - `core` не должен потянуть ESP‑IDF через include (контролировать include‑дерево).

---

## Финальные ожидания

- `components/konki_core/konki_core.cpp` остаётся в репозитории (не удаляется) до явного разрешения пользователя.
- После рефакторинга:
  - проект собирается и работает на железе,
  - все режимы ведут себя так же, как до рефакторинга,
  - `max_brightness_pct` и лимитер работают идентично,
  - `settings_revision` и ответы web‑API корректны,
  - NVS загрузка/сохранение user‑настроек совместимы и не требуют сброса,
  - структура `konki_core` соответствует слоям документации (`core/settings`, `core/motion`, `core/effects`) и
    добавление нового режима не требует редактировать “гигантский файл”.
