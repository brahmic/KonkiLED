## Web UI (SPA)

Фронтенд живет отдельно в `web/`, собирается в `dist/` и прошивается
в файловую систему устройства. Цель — легкий SPA для управления
настройками через HTTP API.

### Ключевые принципы
- SRP (Single Responsibility): каждый слой делает одно.
- DRY: общий код только в одном месте (api, ui, utils).
- Ясные границы: UI не знает деталей транспорта, только API-слой.
- Предсказуемые цепочки данных: view → store → api → backend → store → view.

### Рекомендуемая структура
```
web/
  src/
    api/
      client.js        # fetch/timeout/retry/error normalize
      services.js      # сервисы под доменные задачи
      index.js         # фабрика API-клиента
      types.js         # DTO и контракты
    components/
      ui/              # базовые элементы: Button, Select, Slider
    features/
      settings/        # экран/виджеты настроек
    state/
      settingsStore.js # единый источник правды для UI
    utils/
      errors.js        # формат ошибок, helpers
    app.js             # композиция приложения
  public/
  dist/                # build output (не коммитится)
```

### Архитектура и слои
- **UI** (`components`, `features`): отображение и ввод, без сетевой логики.
- **State** (`state`): хранит актуальные настройки и статус сети.
- **API** (`api`): единственная точка общения с бекендом.
- **Utils** (`utils`): общие помощники и нормализация ошибок.

### API контракт
Контракты и принятые форматы описаны в:
- `web/docs/web_api_spec.md` (HTTP API для SPA, schema-driven UI)
- `/.docs/contracts/settings_api.md` и `/.docs/contracts/settings.md` (внутренняя модель настроек/команд)

Фронт должен доверять только этим документам (никаких "угадываний" структуры).

### Типовой поток запроса
1) Пользователь меняет настройку в UI.
2) Store валидирует и вызывает `api.updateSettings(...)`.
3) API-слой делает HTTP запрос.
4) Ответ нормализуется, ошибки приводятся к общему виду.
5) Store обновляет state → UI перерисовывается.

### Централизованные ошибки
Все ошибки приводятся к единому формату:
- `code` (например, network/timeout/invalid_response)
- `message` (человеческое описание)
- `retryable` (можно ли повторить)

UI не обрабатывает `fetch` напрямую, только читает state.

### Интеграция с прошивкой
- `dist/` копируется в FS-раздел (SPIFFS/LittleFS).
- HTTP сервер ESP32 отдаёт статику и делает SPA fallback на `index.html`.

### Стек
- Vite + Vue 3
- UnoCSS
- VueUse
- shadcn-vue (адаптация под UnoCSS)

### Запуск (локально)
```
npm install
npm run dev
```
### Примеры юзкейсов
1) **Изменить яркость**
   - UI → `settingsStore.setBrightness(...)`
   - Store → `api.updateSettings({ max_brightness_pct })`
   - Backend применяет и возвращает новые настройки

2) **Смена режима**
   - UI выбирает режим
   - Store → `api.updateSettings({ mode })`
   - Store обновляет локальное состояние, UI показывает новый режим

3) **Потеря Wi‑Fi**
   - API возвращает `network/timeout`
   - Store ставит `state.network = "offline"`
   - UI показывает предупреждение и блокирует действия
