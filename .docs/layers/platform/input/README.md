# platform/input

## Назначение
Получение событий кнопок для тестов (переключение режимов в MVP).

## Границы
- На выход: `ButtonEvent` (press/release/long‑press) + timestamp.

## Важно
- На ESP32‑C3 SuperMini BOOT обычно на **GPIO9** (strap‑пин).
  - Если держать BOOT нажатой при reset → устройство уйдёт в ROM‑загрузчик.
  - Поэтому BOOT нельзя совмещать с I²C SCL/LED data.
- Для стабильности лучше иметь отдельную кнопку на свободном GPIO (GPIO + GND + pull‑up).

