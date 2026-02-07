# Web API: schema-driven UI

Цель: фронт получает описание режимов и их параметров, строит UI
автоматически. Бекенд отдаёт также активный режим и телеметрию.

## Принятые решения (пояснения для фронтендера)

### `/api/schema` всегда запрашивается при открытии UI
SPA при старте делает `GET /api/schema` и по нему строит форму.
Так как фронт и бек прошиваются в одно устройство и обновляются вместе,
совместимость “старый фронт ↔ новый бек” **не является целью MVP**.

`schema_version` остаётся “на всякий случай” (диагностика/кэширование в будущем),
но сейчас может не иметь функционального значения.

### `settings_version` — версия формата сохранённых настроек (NVS + API)
`settings_version` — это версия **данных настроек**, которые:
- применяются в рантайме;
- сохраняются в память устройства (NVS) и загружаются при старте.

Если после обновления прошивки в NVS лежит старый формат — бекенд должен:
- попытаться мигрировать (если есть миграция),
- иначе сбросить на дефолты (безопасное поведение).

### `settings_revision` — счётчик изменений настроек
`settings_revision` — монотонный счётчик, который увеличивается при любом успешном
изменении настроек. Он нужен фронту, чтобы понимать, что изменения применились,
и синхронизировать состояние (store).

### Единые форматы значений (минимум боли интеграции)
- Все “ползунки” делаем как **проценты**: `*_pct` = `int` 0..100.
- Интервалы: `*_ms` = `int` (миллисекунды).
- Цвет: `"#RRGGBB"` (строка, без alpha).

### Persist и защита флеша (debounce)
- Пользовательские настройки применяются сразу, но пишутся в NVS **с debounce** (чтобы не писать на каждый шаг слайдера).
- Системные настройки сохраняются **по кнопке “Сохранить”** (explicit commit).
- Статус сохранения и наличие несохранённых изменений бекенд отражает в `GET /api/state` (`persist_state`), чтобы UI мог:
  - показать “есть несохранённые изменения” для системных настроек;
  - показать “идёт сохранение…” для пользовательских (debounced).

## Общие требования
- Ответы JSON, кодировка UTF-8.
- Корневой объект всегда содержит `data` с полезной нагрузкой.
- Технические поля верхнего уровня определены протоколом и одинаковы для всех
  эндпоинтов.
- Идентификаторы, используемые фронтом: `name` (техническое имя).
- UI-схема может иметь версию: `schema_version` (опционально для клиента).
- Все числовые значения в единицах, указанных в `unit`.

### Базовая оболочка ответа

```json
{
  "status": "ok",
  "error": null,
  "meta": {
    "uptime_ms": 1234567,
    "unix_ts": null,
    "unix_ts_valid": false,
    "settings_revision": 12
  },
  "data": {}
}
```

## Эндпоинты

### 1) GET /api/schema
Возвращает полную схему режимов, параметров и телеметрии.

```json
{
  "status": "ok",
  "error": null,
  "meta": { "uptime_ms": 1234567, "unix_ts": null, "unix_ts_valid": false, "settings_revision": 12 },
  "data": {
    "schema_version": 1,
    "settings_version": 3,
    "device": {
      "model": "KonkiLED",
      "fw_version": "1.2.3",
      "build": "2026-01-31",
      "caps": {
        "led_count_physical": 60,
        "has_imu": true,
        "has_button": true
      }
    },
    "global_settings": {
      "user": [
        {
          "name": "max_brightness_pct",
          "title": "Максимальная яркость (лимитер)",
          "type": "int",
          "min": 0,
          "max": 100,
          "step": 1,
          "default": 30,
          "unit": "pct",
          "persist": "debounced"
        },
        {
          "name": "led_count",
          "title": "Кол-во диодов (логическое)",
          "type": "int",
          "min": 1,
          "max": 60,
          "step": 1,
          "default": 60,
          "unit": "count",
          "persist": "debounced"
        },
        {
          "name": "forward_axis",
          "title": "Ось “вперёд”",
          "type": "enum",
          "default": "Y",
          "persist": "debounced",
          "options": [
            { "value": "X", "title": "X" },
            { "value": "Y", "title": "Y" },
            { "value": "Z", "title": "Z" }
          ]
        },
        {
          "name": "forward_sign",
          "title": "Направление оси",
          "type": "enum",
          "default": 1,
          "persist": "debounced",
          "options": [
            { "value": 1, "title": "+1" },
            { "value": -1, "title": "-1" }
          ]
        }
      ],
      "system": [
        {
          "name": "wifi_mode",
          "title": "Режим Wi‑Fi",
          "type": "enum",
          "default": "ap",
          "options": [
            { "value": "ap", "title": "Точка доступа (AP)" },
            { "value": "sta", "title": "Клиент (STA)" },
            { "value": "ap+sta", "title": "AP + STA" }
          ],
          "persist": "manual"
        },
        {
          "name": "ap_ssid",
          "title": "AP SSID",
          "type": "string",
          "default": "KonkiLED",
          "persist": "manual"
        },
        {
          "name": "ap_password",
          "title": "AP пароль",
          "type": "string",
          "default": "",
          "persist": "manual"
        },
        {
          "name": "sta_ssid",
          "title": "STA SSID",
          "type": "string",
          "default": "",
          "persist": "manual"
        },
        {
          "name": "sta_password",
          "title": "STA пароль",
          "type": "string",
          "default": "",
          "persist": "manual"
        }
      ]
    },
    "modes": [
      {
        "name": "static",
        "title": "Статичный",
        "description": "Заливка выбранным цветом",
        "ui_group": "effects",
        "params": [
          {
            "name": "color",
            "title": "Цвет",
            "type": "color",
            "default": "#FFFFFF",
            "persist": "debounced",
            "advanced": false
          },
          {
            "name": "brightness_pct",
            "title": "Яркость",
            "type": "int",
            "min": 0,
            "max": 100,
            "step": 1,
            "default": 100,
            "unit": "pct",
            "persist": "debounced",
            "advanced": false
          }
        ]
      },
      {
        "name": "color_cycle",
        "title": "Смена цветов",
        "description": "Плавная смена цветов по списку",
        "ui_group": "effects",
        "params": [
          {
            "name": "colors",
            "title": "Цвета",
            "type": "array",
            "min_items": 2,
            "max_items": 8,
            "items": { "type": "color" },
            "default": ["#FF0000", "#00FF00", "#0000FF"],
            "persist": "debounced"
          },
          {
            "name": "interval_ms",
            "title": "Интервал",
            "type": "int",
            "min": 50,
            "max": 10000,
            "step": 10,
            "default": 1200,
            "unit": "ms",
            "persist": "debounced"
          },
          {
            "name": "brightness_pct",
            "title": "Яркость",
            "type": "int",
            "min": 0,
            "max": 100,
            "step": 1,
            "default": 100,
            "unit": "pct",
            "persist": "debounced"
          }
        ]
      },
      {
        "name": "wave",
        "title": "Волна",
        "description": "Цветовая волна",
        "ui_group": "effects",
        "params": [
          {
            "name": "speed_pct",
            "title": "Скорость",
            "type": "int",
            "min": 0,
            "max": 100,
            "step": 1,
            "default": 30,
            "unit": "pct",
            "persist": "debounced",
            "advanced": false
          },
          {
            "name": "brightness_pct",
            "title": "Яркость",
            "type": "int",
            "min": 0,
            "max": 100,
            "step": 1,
            "default": 100,
            "unit": "pct",
            "persist": "debounced",
            "advanced": false
          }
        ]
      },
      {
        "name": "dynamic_direction",
        "title": "Динамика: направление",
        "description": "Цвет по направлению движения",
        "ui_group": "dynamic",
        "params": [
          { "name": "color_forward", "title": "Цвет вперёд", "type": "color", "default": "#0060FF", "persist": "debounced" },
          { "name": "color_backward", "title": "Цвет назад", "type": "color", "default": "#FF0000", "persist": "debounced" },
          { "name": "color_idle", "title": "Цвет покоя", "type": "color", "default": "#0060FF", "persist": "debounced" },
          { "name": "brightness_pct", "title": "Яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 100, "unit": "pct", "persist": "debounced", "description": "Используется, когда «адаптивная яркость» выключена." },
          { "name": "sensitivity_pct", "title": "Чувствительность", "type": "int", "min": 0, "max": 100, "step": 1, "default": 60, "unit": "pct", "persist": "debounced" },
          { "name": "adaptive_brightness", "title": "Адаптивная яркость", "type": "bool", "default": false, "persist": "debounced", "description": "Если включено, яркость зависит от активности." },
          { "name": "min_brightness_pct", "title": "Мин. яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 10, "unit": "pct", "persist": "debounced" },
          { "name": "max_brightness_pct", "title": "Макс. яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 100, "unit": "pct", "persist": "debounced" }
        ]
      },
      {
        "name": "dynamic_speed",
        "title": "Динамика: скорость",
        "description": "Цвет по скорости (зелёный→красный)",
        "ui_group": "dynamic",
        "params": [
          { "name": "brightness_pct", "title": "Яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 100, "unit": "pct", "persist": "debounced" },
          { "name": "sensitivity_pct", "title": "Чувствительность", "type": "int", "min": 0, "max": 100, "step": 1, "default": 60, "unit": "pct", "persist": "debounced" }
        ]
      },
      {
        "name": "dynamic_brightness_up",
        "title": "Динамика: яркость ↑",
        "description": "Яркость растёт с интенсивностью",
        "ui_group": "dynamic",
        "params": [
          { "name": "color", "title": "Цвет", "type": "color", "default": "#FFFFFF", "persist": "debounced" },
          { "name": "min_brightness_pct", "title": "Мин. яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 10, "unit": "pct", "persist": "debounced" },
          { "name": "max_brightness_pct", "title": "Макс. яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 100, "unit": "pct", "persist": "debounced" },
          { "name": "sensitivity_pct", "title": "Чувствительность", "type": "int", "min": 0, "max": 100, "step": 1, "default": 60, "unit": "pct", "persist": "debounced" }
        ]
      },
      {
        "name": "dynamic_brightness_down",
        "title": "Динамика: яркость ↓",
        "description": "Яркость падает с интенсивностью",
        "ui_group": "dynamic",
        "params": [
          { "name": "color", "title": "Цвет", "type": "color", "default": "#FFFFFF", "persist": "debounced" },
          { "name": "min_brightness_pct", "title": "Мин. яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 10, "unit": "pct", "persist": "debounced" },
          { "name": "max_brightness_pct", "title": "Макс. яркость", "type": "int", "min": 0, "max": 100, "step": 1, "default": 100, "unit": "pct", "persist": "debounced" },
          { "name": "sensitivity_pct", "title": "Чувствительность", "type": "int", "min": 0, "max": 100, "step": 1, "default": 60, "unit": "pct", "persist": "debounced" }
        ]
      }
    ],
    "telemetry_groups": [
      {
        "name": "cpu",
        "title": "CPU",
        "available": true
      },
      {
        "name": "imu",
        "title": "MPU/IMU",
        "available": false
      },
      {
        "name": "wifi",
        "title": "Wi-Fi",
        "available": true
      }
    ],
    "telemetry": [
      {
        "name": "cpu_temp",
        "title": "Температура CPU",
        "type": "float",
        "unit": "C",
        "group": "cpu"
      },
      {
        "name": "imu_acc_x",
        "title": "Ускорение X",
        "type": "float",
        "unit": "g",
        "group": "imu"
      },
      {
        "name": "wifi_sta_status",
        "title": "Wi-Fi STA статус",
        "type": "string",
        "group": "wifi"
      },
      {
        "name": "wifi_sta_message",
        "title": "Wi-Fi STA сообщение",
        "type": "string",
        "group": "wifi"
      },
      {
        "name": "wifi_sta_ip",
        "title": "Wi-Fi STA IP",
        "type": "string",
        "group": "wifi"
      },
      {
        "name": "wifi_sta_rssi",
        "title": "Wi-Fi STA RSSI",
        "type": "int",
        "unit": "dBm",
        "group": "wifi"
      }
    ]
  }
}
```

### 2) GET /api/state
Возвращает текущее состояние устройства.

Поле `persist_state` помогает UI понять:
- есть ли **несохранённые системные изменения** (показывать кнопку/индикатор “Сохранить”);
- идёт ли отложенное сохранение пользовательских настроек (debounce).

```json
{
  "status": "ok",
  "error": null,
  "meta": { "uptime_ms": 2234567, "unix_ts": null, "unix_ts_valid": false, "settings_revision": 12 },
  "data": {
    "active_mode": "wave",
    "settings_version": 3,
    "settings": {
      "global": {
        "user": {
          "max_brightness_pct": 80,
          "led_count": 60,
          "forward_axis": "Y",
          "forward_sign": 1
        },
        "system": {
          "wifi_mode": "sta",
          "ap_ssid": "KonkiLED",
          "ap_password": "",
          "sta_ssid": "Home",
          "sta_password": "secret"
        }
      },
      "wave": {
        "speed_pct": 30,
        "brightness_pct": 100
      }
    },
    "persist_state": {
      "user": { "policy": "debounced", "dirty": false, "saving": false },
      "system": { "policy": "manual", "dirty": false }
    },
    "telemetry_groups": {
      "cpu": { "available": true },
      "imu": { "available": false },
      "wifi": { "available": true }
    },
    "telemetry": {
      "cpu_temp": {
        "value": 58.3,
        "uptime_ms": 2234500,
        "valid": true
      },
      "imu_acc_x": {
        "value": null,
        "uptime_ms": 2234500,
        "valid": false,
        "stale": true
      },
      "wifi_sta_status": {
        "value": "disconnected",
        "uptime_ms": 2234500,
        "valid": true,
        "stale": false
      },
      "wifi_sta_message": {
        "value": "not connected",
        "uptime_ms": 2234500,
        "valid": true,
        "stale": false
      },
      "wifi_sta_ip": {
        "value": null,
        "uptime_ms": 2234500,
        "valid": false,
        "stale": true
      },
      "wifi_sta_rssi": {
        "value": null,
        "uptime_ms": 2234500,
        "valid": false,
        "stale": true
      }
    }
  }
}
```

### 3) POST /api/mode
Установка активного режима.

```json
{
  "mode": "wave"
}
```

Ответ:
```json
{
  "status": "ok",
  "error": null,
  "meta": { "uptime_ms": 2235000, "unix_ts": null, "unix_ts_valid": false, "settings_revision": 13 },
  "data": {
    "ok": true
  }
}
```

### 4) POST /api/settings
Изменение настроек (глобальных или параметров режима).

Формат `target`:
- `target.type = "mode"`: нужно поле `mode`
- `target.type = "global"`: нужно поле `scope` (`"user"` или `"system"`)

Сохранение:
- для параметров с `persist = "debounced"` бекенд применяет сразу и сохраняет в NVS с задержкой;
- для параметров с `persist = "manual"` бекенд применяет сразу, но сохраняет только после `POST /api/action { "name": "settings_commit", "scope": "system" }`.

```json
{
  "target": { "type": "mode", "mode": "wave" },
  "values": {
    "speed_pct": 40,
    "brightness_pct": 80
  }
}
```

Ответ:
```json
{
  "status": "ok",
  "error": null,
  "meta": { "uptime_ms": 2235200, "unix_ts": null, "unix_ts_valid": false, "settings_revision": 13 },
  "data": {
    "ok": true,
    "applied": true,
    "persist": "debounced"
  }
}
```

### Формат входящих пакетов (front -> back)

Для изменения настроек используется структурированный JSON.
Параметры могут быть:
- глобальные (`target.type = global`, `scope = user|system`)
- режимные (`target.type = mode`, `mode = <name>`)

```json
{
  "target": { "type": "mode", "mode": "wave" },
  "values": {
    "speed_pct": 40,
    "brightness_pct": 80
  }
}
```

Правила:
- Один target на один запрос.
- Ключи в `values` — это `name` параметров из схемы выбранного target.
- Формат `mode.param` не используется.

### 5) POST /api/action (опционально)
Одноразовые действия без параметров UI-формы.

```json
{
  "name": "reboot"
}
```

Также используется для явного сохранения системных настроек (кнопка “Сохранить”):

```json
{
  "name": "settings_commit",
  "scope": "system"
}
```

Ответ:
```json
{
  "status": "ok",
  "error": null,
  "meta": { "uptime_ms": 2235300, "unix_ts": null, "unix_ts_valid": false, "settings_revision": 13 },
  "data": {
    "ok": true
  }
}
```

После успешного `settings_commit` в `GET /api/state`:
- `persist_state.system.dirty` должен стать `false`.

### 6) GET /api/telemetry/stream (SSE)
Поток телеметрии в реальном времени. Подходит для UI в движении.

Важно: SSE — отдельный канал **сервер → клиент**. Пока открыт SSE‑стрим, UI всё равно
может управлять настройками обычными запросами (`POST /api/mode`, `POST /api/settings`).

#### Единый формат события (для SSE и WS)
Чтобы в будущем можно было без боли перейти на WebSocket (или поддерживать оба транспорта),
фиксируем **один JSON‑конверт** сообщения события:

```json
{
  "type": "telemetry",
  "meta": { "uptime_ms": 2236000, "unix_ts": null, "unix_ts_valid": false, "seq": 123 },
  "data": {}
}
```

Где:
- `type`: тип события (`telemetry`, `state`, `log`, …).
- `meta.uptime_ms`: монотонный timestamp (мс с момента загрузки устройства).
- `meta.unix_ts`: реальное время (Unix seconds) или `null`, если время не синхронизировано.
- `meta.unix_ts_valid`: `true`, если `unix_ts` валиден.
- `meta.seq`: монотонный номер события (удобен для отладки и для `id` в SSE).
- `data`: полезная нагрузка.

Пример события SSE (строка `data` содержит JSON‑конверт **в таком же виде, как в WS**):
```
id: 123
data: {"type":"telemetry","meta":{"uptime_ms":2236000,"unix_ts":null,"unix_ts_valid":false,"seq":123},"data":{"telemetry":{"cpu_temp":{"value":58.3,"uptime_ms":2236000,"valid":true}}}}
```

### 7) WS /api/ws (альтернатива SSE)
WebSocket для телеметрии и будущих событий.

Пример сообщения:
```json
{
  "type": "telemetry",
  "meta": { "uptime_ms": 2236000, "unix_ts": null, "unix_ts_valid": false, "seq": 123 },
  "data": {
    "telemetry": {
      "cpu_temp": { "value": 58.3, "uptime_ms": 2236000, "valid": true }
    }
  }
}
```

## Схема параметров режимов

```json
{
  "name": "speed_pct",
  "title": "Скорость",
  "description": "Пояснение для пользователя (1–4 предложения). Опционально.",
  "type": "int",
  "min": 0,
  "max": 100,
  "step": 1,
  "default": 30,
  "unit": "pct",
  "advanced": false,
  "readonly": false,
  "ui_group": "basic",
  "persist": "debounced"
}
```

### Поля
- `name`: техническое имя параметра, уникально в рамках режима.
- `title`: отображаемое название.
- `description` *(опционально)*: короткое пояснение «что делает параметр» человеческим языком (для UI/подсказок).
- `type`: `int` | `float` | `bool` | `string` | `color` | `enum` | `array`.
- `min`, `max`, `step`: для числовых типов.
- `default`: значение по умолчанию.
- `unit`: единицы измерения.
- `advanced`: признак расширенного параметра.
- `readonly`: параметр доступен только для чтения.
- `ui_group`: ключ группировки в UI.
- `options`: варианты выбора, обязательны для `enum`.
- `persist`: политика сохранения:
  - `debounced` — применить сразу, сохранить в NVS с задержкой (защита флеша)
  - `manual` — применить сразу, сохранить только по `settings_commit`
- Для `color`: значение `"#RRGGBB"`.
- Для `array`: поля `min_items`, `max_items`, `items`.

## Схема телеметрии

```json
{
  "name": "vcc",
  "title": "Питание",
  "type": "float",
  "unit": "V",
  "min": 0.0,
  "max": 5.5,
  "group": "power"
}
```

Состояние:
```json
{
  "value": 4.95,
  "uptime_ms": 2237000,
  "valid": true,
  "stale": false
}
```

### Группы телеметрии и доступность

```json
{
  "name": "imu",
  "title": "MPU/IMU",
  "available": false
}
```

Датчики возвращаются всегда, но при `available = false` их значения
могут быть `null` и помечены `valid = false`.

## Ошибки

```json
{
  "status": "error",
  "error": {
    "code": "INVALID_PARAM",
    "message": "speed_pct out of range"
  },
  "meta": { "uptime_ms": 2238000, "unix_ts": null, "unix_ts_valid": false, "settings_revision": 13 },
  "data": {}
}
```

## Рекомендации по кэшированию

- В MVP фронт **всегда** делает `GET /api/schema` на старте (простая и надёжная стратегия).
- `schema_version` можно использовать как “быстрый хэш” схемы, но функционально он не обязателен.
