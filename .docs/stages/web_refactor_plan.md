## План: рефакторинг `components/konki_web/konki_web.cpp`

### Контекст

`konki_web` — это **app/UI адаптер** (ESP‑IDF разрешён), который даёт:

- Wi‑Fi (AP/STA/AP+STA) + reconnect;
- LittleFS mount и раздачу SPA (статика + history fallback);
- HTTP API (`/api/schema`, `/api/state`, `/api/mode`, `/api/settings`, `/api/action`);
- SSE (`/api/telemetry/stream`);
- NVS persist:
  - `system` (manual commit),
  - `user` (debounced).

Критично: web‑слой **не должен** менять `core` напрямую из HTTP‑контекста.
Все изменения — через `request_t` в очередь, а применение команд делает `app` (single‑writer).

### Цели

- Разбить монолит `konki_web.cpp` на модули по ответственности, сохранив поведение и API.
- Упростить поддержку: Wi‑Fi/NVS/HTTP/API/SSE должны быть читаемыми и изолированными.
- Убрать “рассинхрон” между:
  - schema (описание режима),
  - именами режимов (`wave` и alias `rainbow`),
  - парсингом входящих JSON,
  - формированием `/api/state`.
- Минимизировать риск регрессий: **инкрементально, move‑only**, сборка зелёная на каждом шаге.

### Не‑цели (пока)

- Переписывание протокола/JSON‑форматов.
- Изменение публичного API `include/konki_web.hpp`.
- Переезд на другой HTTP сервер/JSON библиотеку.
- Изменение модели single‑writer.

---

## Критически важные замечания (чтобы не сломать логику)

- **Не удалять `components/konki_web/konki_web.cpp`**, пока рефакторинг не проверен на устройстве.
  Он может стать тонким “компоновочным” TU, но удаление — только после полной валидации и явного разрешения.
- **Не менять контракт web↔app**:
  - POST‑хендлеры создают `request_t`, кладут в `request_queue`, `app` завершает запрос через `reply_ok/reply_error`.
  - GET‑хендлеры отвечают из кэш‑снапшота, не трогая `core`.
- **Не ломать NVS ключи/версии**:
  - `system`: `sys_wifi_mode`, `sys_ap_ssid`, `sys_ap_pass`, `sys_sta_ssid`, `sys_sta_pass`;
  - `user`: `user_ver`, `user_blob` (и строгая проверка `sizeof(user_settings_t)`).
- **Wi‑Fi init/event loop должны быть идемпотентны**:
  - `esp_netif_init`/`esp_event_loop_create_default` можно дергать повторно (с `ESP_ERR_INVALID_STATE`);
  - `esp_wifi_init` может вернуть `ESP_ERR_WIFI_INIT_STATE`;
  - netif AP/STA нельзя создавать бесконечно (держать указатели и создавать один раз).
- **Асинхронный HTTP**:
  - `httpd_req_async_handler_begin/complete` должны всегда завершаться парно;
  - `request_t` должен освобождаться в одном месте (без double free и утечек).
- **SSE**:
  - ресурс ограничен (у нас 1 активный stream), обязательно очищать флаг при разрыве.

---

## Карта текущего файла (швы для разрезания)

Секции уже отмечены в `konki_web.cpp` и их можно переносить 1:1:

- NVS helpers
- Wi‑Fi (AP/STA/AP+STA + reconnect + apply_system_settings)
- LittleFS
- HTTP JSON helpers (read body, ok/error envelope)
- API: GET `/api/state`
- API: GET `/api/schema`
- API: POST helpers + enqueue (`/api/mode`, `/api/settings`, `/api/action`)
- Static files + SPA fallback
- SSE `/api/telemetry/stream`
- Handlers registration
- Public: `start()`
- Public: `reply_ok/reply_error`

---

## Целевая структура `components/konki_web/src/*`

Рекомендуемая (минимально‑достаточная, без оверинжиниринга):

```
components/konki_web/
  include/konki_web.hpp                 // публичный API (не меняем)
  konki_web.cpp                         // остаётся (тонкий TU), не удалять до валидации
  src/
    internal/
      web_ctx.hpp                       // WebContext + внутренние shared типы/утилиты
      web_state.cpp                     // single instance контекста (mutex/locks/cfg/server/snapshot)
      mode_registry.hpp                 // canonical mode names + aliases + meta (wave/rainbow)
    persist/
      nvs_store.cpp                     // nvs_init/load/save (system+user) + validate defaults
    wifi/
      wifi_manager.cpp                  // wifi_common_init + ap/sta/apsta + event handlers + reconnect
    fs/
      littlefs_mount.cpp                // mount + info
    http/
      http_json.cpp                     // body read, send_ok/send_error, meta envelope
      static_spa.cpp                    // static files + SPA fallback
      sse_stream.cpp                    // SSE handler (1 active stream)
    api/
      api_state.cpp
      api_schema.cpp
      api_mode_post.cpp
      api_settings_post.cpp
      api_action_post.cpp
      api_enqueue.cpp                   // async begin + enqueue request_t
```

Принцип: **один модуль = одна ответственность**. Межмодульные связи — через `WebContext` и маленькие внутренние
интерфейсы (`mode_registry`, `http_json`).

### WebContext (внутренний контракт)

Нужен, чтобы не плодить глобальные `static` по разным TU и не ловить ODR/порядок инициализации.

В `src/internal/web_ctx.hpp` держим:

- `config_t cfg;`
- `httpd_handle_t server;`
- snapshot mutex + snapshot value;
- runtime system settings (`system_settings_t system_runtime`);
- Wi‑Fi state: netif pointers, timers, backoff, locks, одноразовые события (`sta_connected_event`).
- SSE state: lock + флаг активного стрима.

---

## План работ (инкрементально, чтобы не сломать)

### Шаг 0 — зафиксировать инварианты и чек‑лист

- `/api/schema` и `/api/state` отвечают как раньше (структура JSON, обязательные поля).
- POST‑логика:
  - `POST /api/mode` принимает canonical + alias имена режимов;
  - `POST /api/settings` принимает `target` и формирует правильные `SettingsCommand`.
- Single‑writer сохраняется: из HTTP нет прямого доступа к `core`.
- Persist:
  - `system` сохраняется только по `settings_commit (scope=system)`;
  - `user` сохраняется debounced.
- Wi‑Fi:
  - `ap`, `sta`, `ap+sta` стартуют корректно;
  - reconnect STA работает и не создаёт дублей handler’ов/таймеров.
- SSE:
  - один активный stream, корректный сброс при disconnect.

### Шаг 1 — подготовить папки/сборку (без переноса логики)

- Создать `components/konki_web/src/*` каталоги и внутренние заголовки.
- Обновить `components/konki_web/CMakeLists.txt`:
  - перечислить новые `SRCS` **явно**;
  - добавить `PRIV_INCLUDE_DIRS "src"`.
- Собрать `.\idf.bat build`.

### Шаг 2 — move‑only перенос секций (1:1)

Переносить секции по очереди, каждый шаг — сборка:

1) `persist/nvs_store.cpp`:
   - `nvs_init_once`, `nvs_load_system_settings`, `nvs_save_system_settings`,
     `nvs_load_user_settings`, `nvs_save_user_settings`,
     `system_settings_validate_/defaults_`.
2) `wifi/wifi_manager.cpp`:
   - всё Wi‑Fi (common init, AP/STA/APSTA, event handlers, reconnect, `apply_system_settings`,
     `take_sta_connected_event`).
3) `fs/littlefs_mount.cpp`
4) `http/http_json.cpp`
5) `http/static_spa.cpp`
6) `http/sse_stream.cpp`
7) `api/api_schema.cpp`, `api/api_state.cpp`
8) `api/api_*_post.cpp` + `api/api_enqueue.cpp`

На этом шаге допускается временно использовать “внутренние extern” через `web_ctx.hpp`,
но без изменения поведения.

### Шаг 3 — ввести `WebContext` и убрать разрозненные глобальные `static`

- Создать `WebContext` + `get_ctx()` (или singleton‑объект) в `internal/web_state.cpp`.
- Все модули получают контекст через `WebContext& ctx`.
- Удалить/минимизировать глобальные `static` по модулям.

Цель: один владелец состояния и один центр инициализации.

### Шаг 4 — централизовать “реестр режимов”

Сейчас режим “wave/rainbow alias” легко рассинхронизировать между:
- schema (`add_mode(...)`),
- `mode_to_name/name_to_mode`,
- `/api/state` ключи settings,
- `POST /api/settings` ветка `strcmp(m, ...)`.

Сделать `internal/mode_registry.hpp`:

- canonical name (например `wave`) + список alias (`rainbow`);
- функции:
  - `const char* mode_canonical_name(ModeId)`
  - `bool mode_parse_name(const char*, ModeId*)`
  - `bool mode_is_alias(const char*)` (если нужно)
- таблица параметров режима для schema/state/parse (минимум: единый список поддерживаемых mode names).

Это снизит риск `INVALID_PARAM` после будущих переименований.

### Шаг 5 — подсушить дубли JSON/POST парсинга (опционально)

После стабилизации структуры:

- унифицировать `add_u8/add_u32/add_color` и проверку лимитов `kMaxCommandsPerRequest`;
- сделать единый helper “прочитать target/values и вернуть ошибку”.

---

## Проверки после каждого шага

### Сборка

- `.\idf.bat build` (без warning’ов про ODR/дубликаты символов).

### Smoke на устройстве

- Открыть UI, проверить:
  - `/api/schema` грузится,
  - `/api/state` обновляется,
  - смена режима работает,
  - изменение настроек работает,
  - system commit применяет Wi‑Fi и переживает reboot,
  - SSE подключается и отдаёт события.

### Wi‑Fi сценарии

- `wifi_mode=ap`: всегда поднимается AP.
- `wifi_mode=sta`: после reboot делает `esp_wifi_connect()` и (при наличии сети) получает IP.
- `wifi_mode=ap+sta`: AP доступен всегда, STA подключается в фоне, reconnect работает.
- Неверный пароль/нет сети: reconnect backoff, AP остаётся (в ap+sta) или fallback AP включается при старте.

### NVS

- system настройки:
  - меняются → `settings_commit(system)` → reboot → значения сохраняются.
- user настройки:
  - меняются → debounce save → reboot → поднимаются без миграции.

---

## Риски и контроль

- **Сломать асинхронный HTTP**:
  - правило: любой ранний `return` после `begin_async_` должен корректно завершать request (или вообще не начинать).
- **Сломать Wi‑Fi init**:
  - запрет: не создавать netif каждый раз; держать pointers и проверять `nullptr`;
  - handler’ы регистрировать один раз.
- **Сломать NVS**:
  - не менять ключи и версионность без отдельного решения/миграции.
- **Сломать SPA fallback**:
  - порядок регистрации handlers: API → static (последним),
    и static handler не должен перехватывать `/api/*`.

---

## Финальные ожидания

- `konki_web.cpp` остаётся в репозитории до полной валидации; после рефакторинга он тонкий.
- Поведение и API идентичны (кроме явно согласованных изменений).
- Добавление/переименование режима больше не требует правок в 4–5 местах: всё централизовано в `mode_registry`.
- Wi‑Fi/NVS/HTTP/SSE код читается и сопровождается модульно, без “гигантского файла”.

