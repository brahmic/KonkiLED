# Контракт `core ↔ platform`

## Назначение
Единственный публичный контракт между C++ `core` и C `platform`.  
`core` не включает заголовки ESP‑IDF и не оперирует `esp_err_t`. Все ошибки/особенности ESP‑IDF скрыты внутри `platform`.

## Аппаратные заметки (ESP32‑C3)
- На ESP32‑C3 есть strap‑пины, влияющие на загрузку (в т.ч. **GPIO9** и **GPIO8**; также встречается **GPIO2** как strap).  
  Практический вывод: **не вешать “жёсткие” нагрузки/подтяжки на BOOT‑пин**, и внимательно выбирать пины под I²C/кнопку/LED.
- **GPIO9**: удержание в 0 на reset переводит чип в ROM‑загрузчик (прошивка). Многие платы имеют кнопку BOOT на GPIO9.  
- Если BOOT‑кнопка используется как input для режима, её пин **нельзя** одновременно использовать как SCL/данные LED без конфликтов.

Рекомендуемая распиновка под плату **ESP32‑C3 SuperMini** зафиксирована в `../hardware/pinout.md`.

## Принципы
- API максимально маленький и стабильный.
- `platform` предоставляет **возможности** (capabilities) и операции ввода/вывода.
- Любые параметры от `core` должны быть валидированы/ограничены `platform` (например, `led_count <= led_count_physical`).

## Конфигурация (technical): `BoardConfig`
`BoardConfig` задаётся при `platform_init()` и описывает “как подключено железо”. Минимум для MVP:
- **LED**
  - `led_data_gpio`
  - `led_count_physical`
  - `led_color_order` (например GRB для WS2812B)
- **I²C / MPU6050**
  - `i2c_port` (обычно 0)
  - `i2c_sda_gpio`, `i2c_scl_gpio`
  - `i2c_freq_hz` (например 100k/400k)
  - `mpu_i2c_addr` (0x68/0x69 по AD0)
  - `mpu_acce_fs` (например ±4g/±8g)
  - `mpu_gyro_fs` (например ±500/±1000 dps)
  - (опционально) `mpu_int_gpio` (если подключим INT)
- **Input (кнопка, для MVP‑переключения режимов)**
  - `button_source`: none / boot / external
  - если external: `button_gpio` + `active_level`

### Рекомендуемые значения BoardConfig для ESP32‑C3 SuperMini (MVP)
См. `../hardware/pinout.md`. Рекомендуемая база:
- `led_data_gpio = GPIO10`
- `i2c_sda_gpio = GPIO6`, `i2c_scl_gpio = GPIO7`
- `i2c_freq_hz = 400000`
- `mpu_i2c_addr = 0x68` (если AD0 на GND)
- `mpu_acce_fs = ACCE_FS_4G` или `ACCE_FS_8G`
- `mpu_gyro_fs = GYRO_FS_500DPS` или `GYRO_FS_1000DPS`
- `button_source = none` (если режимы выбираем настройками) или `boot`/`external` (для тестов)

## Types (термины данных)
### Время
- **timestamp_ms**: монотонное время в миллисекундах.
- **dt_ms**: шаг времени между кадрами/тик‑вызовами.

### LED
- **RGB8**: 3 канала 0..255, порядок **в памяти всегда RGB** (R,G,B).
- **Frame**: contiguous массив `RGB8` длиной `led_count`.

Примечание по порядку каналов:
- `core` всегда оперирует RGB в памяти.
- `platform` отвечает за вывод на ленту с учётом физического порядка (например WS2812B обычно GRB).

### IMU
- **ImuSample**: измерения + timestamp. Для MVP фиксируем единицы:
  - accel: **g** (float) — `ax_g/ay_g/az_g`
  - gyro: **deg/s** (float) — `gx_dps/gy_dps/gz_dps`
  - temp: **°C** (float) — `temp_c`

### Input
- **ButtonEvent**: событие кнопки (press/release/long‑press) + timestamp.

## API (минимум для MVP)
### Lifecycle
- `platform_init(BoardConfig)` → bool/enum status
- `platform_get_caps()` → capabilities (led_count_physical, наличие imu, наличие кнопки и т.п.)

### Time
- `platform_now_ms()` → timestamp_ms

### LED output
- `platform_led_write_frame(const Frame&, led_count)`  
  Гарантии:
  - допускается кратковременная блокировка на время вывода кадра (порядка миллисекунд)
  - `platform` сам применяет физические ограничения (`led_count <= led_count_physical`)

### IMU input
- `platform_imu_read_sample(ImuSample* out)` → bool (есть/нет новых данных)  
  Примечания:
  - внутри `platform` используются `espressif/mpu6050`
  - ошибки I²C не “рушат” core; `platform` возвращает “нет данных” или деградацию
  - `platform` обязан выдавать значения в единицах, зафиксированных выше (g, deg/s, °C)

### Input (кнопка)
- `platform_input_poll(ButtonEvent* out)` → bool  
  Примечания:
  - используется для MVP‑переключения режимов (если нужно)

## Ошибки и деградация (MVP)
- Ошибки I²C: `platform` логирует и возвращает “нет данных”; `core` переходит в безопасный режим/поведение.
- LED output: при ошибке вывода `platform` может “пропустить кадр”, но не должен крашить систему.

## Тайминги (ориентиры)
- LED: 30–60 FPS (frame_ms 16–33).
- IMU: 100–200 Hz.
- Core tick: 30–60 Hz (считает эффекты), IMU отдельно.

