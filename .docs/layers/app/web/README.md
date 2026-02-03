# app/web — Web UI (HTTP + SPA + API)

## Назначение
Сделать на устройстве:
- раздачу SPA (статика из файловой системы);
- HTTP API для управления настройками/режимами;
- SSE‑стрим телеметрии для “живого” UI.

Это **адаптер UI** (как кнопка), поэтому относится к слою `app`, но использует ESP‑IDF.

Источники истины:
- контракт API: `web/docs/web_api_spec.md`
- внутренняя модель настроек: `.docs/contracts/settings.md`, `.docs/contracts/settings_api.md`

## Архитектурные правила (важно)
### Single-writer
`core` не должен получать изменения настроек из разных потоков. Поэтому:
- HTTP‑обработчики **не меняют** `core` напрямую;
- HTTP‑обработчики формируют команды и кладут их в очередь/канал в `app`;
- `app` (главная петля/задача) — **единственный writer**, который вызывает `core.apply_command(...)`.

### Отдельный канал событий
SSE — это “server → client” поток. Он **не заменяет** `POST`‑запросы:
- пока SSE‑стрим открыт, UI всё равно меняет настройки через `POST /api/mode` и `POST /api/settings`.

## Файловая система (LittleFS) и раздача `web/dist`
### Partition
Добавляем в таблицу разделов (`partitions.csv`) раздел под FS:
- label: `storage`
- type: `data`
- subtype: можно `spiffs` (для `joltwallet/littlefs` subtype не важен, важен label)

Рекомендуемый формат для 2MB flash (пример):
```
# Name, Type, SubType, Offset, Size, Flags
nvs,      data, nvs,     0x9000, 0x6000,
phy_init, data, phy,     0xF000, 0x1000,
factory,  app,  factory, 0x10000, 1M,
storage,  data, spiffs,          0xF0000,
```

### Генерация образа из `web/dist`
Используем компонент `joltwallet/littlefs` и CMake‑функцию:
`littlefs_create_partition_image(storage web/dist FLASH_IN_PROJECT)`

Это даёт:
- генерацию `build/storage.bin` при сборке;
- прошивку FS вместе с прошивкой при `idf.py flash`;
- отдельную цель `idf.py storage-flash` для обновления только UI.

## HTTP‑сервер и SPA fallback
### Статика
HTTP‑сервер читает файлы из LittleFS и отдаёт:
- `/` → `index.html`
- `/assets/...` → соответствующий файл

### SPA fallback (history fallback)
Если запрошенный путь **не является файлом** и **не начинается с `/api/`**:
- сервер возвращает `index.html`
Это нужно, чтобы SPA‑роуты работали при F5 и прямых ссылках.

## HTTP API и SSE
### API
Реализация должна соответствовать `web/docs/web_api_spec.md`:
- `/api/schema`
- `/api/state`
- `/api/mode`
- `/api/settings`
- `/api/action`
- `/api/telemetry/stream` (SSE)

### Единый формат события (для SSE и будущего WebSocket)
Сообщение события имеет общий JSON‑конверт:
```
{
  "type": "...",
  "meta": { "uptime_ms": 0, "unix_ts": null, "unix_ts_valid": false, "seq": 0 },
  "data": {}
}
```

SSE использует `id: <seq>` и кладёт тот же JSON в строку `data: ...`.

## Persist настроек (NVS): debounce + commit
### `settings_version`
В NVS храним версию формата данных (`settings_version`) + полезную нагрузку настроек.
Если версия не совпала — миграция (если есть) или сброс на дефолты.

### User vs System
- `user`: apply сразу, persist в NVS с debounce (чтобы не писать во флеш на каждый шаг слайдера).
- `system`: apply/validate, persist только по `POST /api/action { name: "settings_commit", scope: "system" }`.

UI получает статус через `persist_state` в `/api/state` (dirty/saving).

### Wi‑Fi (system)
Поля (persist=manual):
- `wifi_mode`: `ap` | `sta` | `ap+sta`
- `ap_ssid`, `ap_password`
- `sta_ssid`, `sta_password`

Поведение:
- При `sta` или `ap+sta` пытаемся подключиться к STA.
- Если STA не подключился — включаем AP (fallback).
- Применение: `settings_commit` → перезапуск Wi‑Fi.

