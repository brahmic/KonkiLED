# Единый API управления настройками

## Цель
Сделать **одну точку управления** пользовательскими настройками (`UserSettings`), чтобы:
- переключение режимов (кнопка/скрипт/веб‑UI) работало одинаково;
- в коде не было “размазанного” изменения настроек по разным местам;
- `core` не зависел от конкретного UI (кнопка, Web UI, BLE и т.п.).

Связанный документ (схема настроек): `settings.md`.

## Принцип (single-writer)
Чтобы не тащить мьютексы в предметную логику, фиксируем правило:
- **единственный writer** настроек — `app` (composition root), в рамках одного “главного” потока/задачи.
- любые внешние источники (кнопка, будущий web‑сервер) отправляют **команды** в `app`, а не меняют настройки напрямую.

Это заранее делает web‑интерфейс безопасным: HTTP‑обработчики могут работать в своих задачах, но изменения будут сериализованы через `app`.

## Модель обновлений
### Snapshot
`app` хранит текущий **снапшот** `UserSettings` + `settings_revision` (монотонный счётчик).

### Команды
Настройки меняются через `SettingsCommand` (варианты для MVP):
- set `mode`
- set `max_brightness_pct`
- set `led_count`
- set параметры режимов (по одному параметру на команду, чтобы UI был прямолинейным)
- set `forward_axis/forward_sign` (ориентация на коньке)

Покрытие режимов в MVP:
- **Static**: `color`, `brightness_pct`
- **ColorCycle**: `interval_ms`, `brightness_pct`, `colors[]`
- **Rainbow**: `speed_pct`, `brightness_pct`
- **DynamicDirection**: `color_forward`, `color_backward`, `color_idle`, `brightness_pct`, `sensitivity_pct`, `adaptive_brightness`, `min_brightness_pct`, `max_brightness_pct`
- **DynamicSpeed**: `brightness_pct`, `sensitivity_pct`
- **DynamicBrightnessUp/Down**: `color`, `min_brightness_pct`, `max_brightness_pct`, `sensitivity_pct`

Команда должна быть:
- валидирована “без фанатизма” (см. `settings.md`);
- применена атомарно (в одном месте);
- приводить к новому `settings_revision` при успешном изменении.

## API (логический, без привязки к транспорту)
Единый интерфейс, которым пользуются любые UI:
- `settings_get_snapshot()` → `UserSettings + revision`
- `settings_apply(SettingsCommand)` → `ok/err` (+ новая revision при ok)

## Будущий web‑интерфейс (Wi‑Fi)
Web‑UI нормально ложится в архитектуру:
- web‑слой живёт в `app` как **адаптер UI**;
- HTTP‑эндпойнты парсят запросы → формируют `SettingsCommand` → кладут в очередь/канал `app`;
- `app` применяет команду через единый Settings API и возвращает актуальный snapshot.

Важно: web‑адаптер **не должен** напрямую дергать `core` из HTTP‑контекста; он должен быть “тонким” и работать через команды.

## Persist (NVS) и debounce (позже)
При сохранении настроек в NVS важно не писать во флеш на каждый шаг слайдера.
Практический подход:
- изменения применяются в рантайме сразу;
- запись в NVS делается с **debounce** (например, через 2–5 секунд после последнего изменения).

Формат сохранённых данных должен иметь версию (`settings_version`), чтобы после обновлений прошивки
можно было безопасно мигрировать или сбрасывать на дефолты.

## System Wi‑Fi (MVP)
Системные параметры (persist=manual):
- `wifi_mode`: `ap` | `sta` | `ap+sta`
- `ap_ssid`, `ap_password`
- `sta_ssid`, `sta_password`

Применение:
- значения применяются после `POST /api/action { name: "settings_commit", scope: "system" }`.
- при неудачном подключении к STA включается fallback AP.

