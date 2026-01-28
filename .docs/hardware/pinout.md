# Pinout / ограничения (ESP32‑C3 SuperMini)

Источник по распиновке платы: [ESP32‑C3 Super Mini pinout (StudioPieters)](https://www.studiopieters.nl/esp32-c3-super-mini-pinout/).  
По strap‑пинам/режимам загрузки: [esptool: Boot Mode Selection (ESP32‑C3)](https://docs.espressif.com/projects/esptool/en/latest/esp32c3/advanced-topics/boot-mode-selection.html).

## Критично (strap‑пины)
На ESP32‑C3 SuperMini strap‑пины: **GPIO2**, **GPIO8**, **GPIO9**.
- **GPIO9**: BOOT‑кнопка (если удерживать LOW при reset → ROM bootloader).
- **GPIO8**: встроенный LED (обычно active‑low) + strap‑пин.

Практический вывод:
- избегаем использования **GPIO8/GPIO9/GPIO2** для “критичных” шин/сигналов в MVP (особенно если хотим пользоваться BOOT).

## USB / UART
- **GPIO18/19**: USB D-/D+ (заняты, если используешь USB‑C порт платы для прошивки/CDC/JTAG).
- **GPIO20/21**: UART0 RX/TX (часто используется как консоль).

## Рекомендуемый расклад для KonkiLED (MVP)
Цель — избежать strap‑пинов и конфликтов с BOOT/встроенным LED.

- **WS2812B (DATA)**: `GPIO10`
- **MPU6050 (I²C)**:
  - `SDA = GPIO6`
  - `SCL = GPIO7`
  - (альтернатива, тоже безопасно): `SDA = GPIO5`, `SCL = GPIO6`

## Кнопка для переключения режимов (MVP)
Варианты:
- **BOOT (GPIO9)**: можно использовать как кнопку в приложении, но помнить:
  - если держать её нажатой во время reset — уйдёшь в загрузчик;
  - нельзя одновременно использовать GPIO9 как SCL/LED data.
- **Внешняя кнопка (рекомендуемо)**: любой свободный GPIO (например GPIO4) + GND + внутренний pull‑up.

