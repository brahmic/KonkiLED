# platform/imu

## Назначение
Чтение данных MPU6050 через компонент `espressif/mpu6050`.

## Границы
- На выход: `ImuSample` (accel/gyro/temp + timestamp).
- Внутри: I²C, настройка диапазонов/частоты, обработка ошибок.

## Конфиг (technical)
- SDA/SCL, I²C порт, частота
- адрес MPU6050 (AD0)
- диапазоны accel/gyro (если фиксируем на MVP)

## Для ESP32‑C3 SuperMini (рекомендация)
Не используем GPIO8/GPIO9 под I²C (strap/BOOT). Рекомендуем:
- SDA=GPIO6
- SCL=GPIO7

## Ошибки I²C
- не падать; логировать; возвращать “нет данных”.

