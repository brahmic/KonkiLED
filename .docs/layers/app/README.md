# Layer: app (composition root)

## Назначение
Слой сборки приложения: создаёт задачи/таймеры, связывает `core` и `platform`, прокидывает события (кнопка → переключение режима).

## Границы
- Здесь **нет** логики эффектов и фильтров движения.
- Здесь **нет** прямых вызовов ESP‑IDF драйверов (кроме старта/инициализации `platform`).

## Публичные входы/выходы
- `app_main` (entry point) запускает `platform_init`, инициализирует `core`, запускает циклы.
  - В MVP `app_main` задаёт `BoardConfig` (technical) и стартовые `UserSettings`.
  - `app` является **single-writer** для `UserSettings` и применяет изменения через единый Settings API (`.docs/contracts/settings_api.md`).

## Тайминги (ориентир)
- loop эффекта: 30–60 FPS
- loop IMU: 100–200 Hz

