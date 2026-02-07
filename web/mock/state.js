const started_at = Date.now();

const schema = {
    schema_version: 1,
    settings_version: 3,
    device: {
        model: "KonkiLED",
        fw_version: "dev",
        build: "local",
        caps: {
            led_count_physical: 60,
            has_imu: true,
            has_button: true,
        },
    },
    global_settings: {
        user: [
            {
                name: "max_brightness_pct",
                title: "Максимальная яркость (лимитер)",
                type: "int",
                min: 0,
                max: 100,
                step: 1,
                default: 30,
                unit: "pct",
                persist: "debounced",
            },
            {
                name: "led_count",
                title: "Кол-во диодов (логическое)",
                type: "int",
                min: 1,
                max: 60,
                step: 1,
                default: 60,
                unit: "count",
                persist: "debounced",
            },
        ],
        system: [
            {
                name: "wifi_mode",
                title: "Режим Wi‑Fi",
                type: "enum",
                default: "ap",
                options: [
                    { value: "ap", title: "Точка доступа (AP)" },
                    { value: "sta", title: "Клиент (STA)" },
                    { value: "ap+sta", title: "AP + STA" },
                ],
                persist: "manual",
            },
            {
                name: "ap_ssid",
                title: "AP SSID",
                type: "string",
                default: "KonkiLED",
                persist: "manual",
            },
            {
                name: "ap_password",
                title: "AP пароль",
                type: "string",
                default: "",
                persist: "manual",
            },
            {
                name: "sta_ssid",
                title: "STA SSID",
                type: "string",
                default: "",
                persist: "manual",
            },
            {
                name: "sta_password",
                title: "STA пароль",
                type: "string",
                default: "",
                persist: "manual",
            },
        ],
    },
    modes: [
        {
            name: "static",
            title: "Статичный",
            description: "Однотонное свечение, можно выбрать цвет",
            ui_group: "effects",
            params: [
                {
                    name: "color",
                    title: "Цвет",
                    type: "color",
                    default: "#FFFFFF",
                    description: "Основной цвет заливки.",
                    persist: "debounced",
                },
                {
                    name: "brightness_pct",
                    title: "Яркость",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 100,
                    unit: "pct",
                    description: "Итоговая яркость для статичного режима.",
                    persist: "debounced",
                },
            ],
        },
        {
            name: "color_cycle",
            title: "Смена цветов",
            description: "Плавная смена цветов по списку",
            ui_group: "effects",
            params: [
                {
                    name: "colors",
                    title: "Цвета",
                    type: "array",
                    min_items: 2,
                    max_items: 8,
                    items: { type: "color" },
                    default: ["#FF0000", "#00FF00", "#0000FF"],
                    description: "Список цветов, которые будут сменяться по кругу.",
                    persist: "debounced",
                },
                {
                    name: "interval_ms",
                    title: "Интервал",
                    type: "int",
                    min: 50,
                    max: 10000,
                    step: 10,
                    default: 1200,
                    unit: "ms",
                    description: "Интервал между сменой цветов.",
                    persist: "debounced",
                },
                {
                    name: "brightness_pct",
                    title: "Яркость",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 100,
                    unit: "pct",
                    description: "Итоговая яркость для эффекта.",
                    persist: "debounced",
                },
            ],
        },
        {
            name: "wave",
            title: "Волна",
            description: "Цветовая волна",
            ui_group: "effects",
            params: [
                {
                    name: "speed_pct",
                    title: "Скорость",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 30,
                    unit: "pct",
                    description: "Скорость изменения радуги.",
                    persist: "debounced",
                },
                {
                    name: "brightness_pct",
                    title: "Яркость",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 100,
                    unit: "pct",
                    description: "Итоговая яркость режима.",
                    persist: "debounced",
                },
            ],
        },
        {
            name: "dynamic_direction",
            title: "Динамика: направление",
            description: "Цвет по направлению движения",
            ui_group: "dynamic",
            params: [
                {
                    name: "color_forward",
                    title: "Цвет вперёд",
                    type: "color",
                    default: "#0060FF",
                    persist: "debounced",
                },
                {
                    name: "color_backward",
                    title: "Цвет назад",
                    type: "color",
                    default: "#FF0000",
                    persist: "debounced",
                },
                {
                    name: "color_idle",
                    title: "Цвет покоя",
                    type: "color",
                    default: "#0060FF",
                    description: "Цвет, когда движение отсутствует.",
                    persist: "debounced",
                },
                {
                    name: "brightness_pct",
                    title: "Яркость",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 100,
                    unit: "pct",
                    description: "Используется, когда адаптивная яркость выключена.",
                    persist: "debounced",
                },
                {
                    name: "sensitivity_pct",
                    title: "Чувствительность",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 60,
                    unit: "pct",
                    description: "Насколько быстро режим реагирует на смену направления.",
                    persist: "debounced",
                },
                {
                    name: "adaptive_brightness",
                    title: "Адаптивная яркость",
                    type: "bool",
                    default: false,
                    description: "Если включено, яркость зависит от скорости движения.",
                    persist: "debounced",
                },
                {
                    name: "min_brightness_pct",
                    title: "Мин. яркость",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 10,
                    unit: "pct",
                    description: "Минимальная яркость при спокойствии.",
                    persist: "debounced",
                },
                {
                    name: "max_brightness_pct",
                    title: "Макс. яркость",
                    type: "int",
                    min: 0,
                    max: 100,
                    step: 1,
                    default: 100,
                    unit: "pct",
                    description: "Максимальная яркость при активном движении.",
                    persist: "debounced",
                },
            ],
        },
    ],
    telemetry_groups: [
        { name: "cpu", title: "CPU", available: true },
        { name: "imu", title: "MPU/IMU", available: false },
        { name: "wifi", title: "Wi-Fi", available: true },
    ],
    telemetry: [
        { name: "cpu_temp", title: "Температура CPU", type: "float", unit: "C", group: "cpu" },
        { name: "imu_acc_x", title: "Ускорение X", type: "float", unit: "g", group: "imu" },
        { name: "wifi_sta_status", title: "Wi-Fi STA статус", type: "string", group: "wifi" },
        { name: "wifi_sta_message", title: "Wi-Fi STA сообщение", type: "string", group: "wifi" },
        { name: "wifi_sta_ip", title: "Wi-Fi STA IP", type: "string", group: "wifi" },
        { name: "wifi_sta_rssi", title: "Wi-Fi STA RSSI", type: "int", unit: "dBm", group: "wifi" },
    ],
};

const state = {
    active_mode: "wave",
    settings_version: 3,
    settings: {
        global: {
            user: {
                max_brightness_pct: 80,
                led_count: 60,
            },
            system: {
                wifi_mode: "ap",
                ap_ssid: "KonkiLED",
                ap_password: "",
                sta_ssid: "",
                sta_password: "",
            },
        },
        wave: {
            speed_pct: 30,
            brightness_pct: 100,
        },
        dynamic_direction: {
            color_forward: "#0060FF",
            color_backward: "#FF0000",
            color_idle: "#0060FF",
            brightness_pct: 100,
            sensitivity_pct: 60,
            adaptive_brightness: false,
            min_brightness_pct: 10,
            max_brightness_pct: 100,
        },
    },
    persist_state: {
        user: { policy: "debounced", dirty: false, saving: false },
        system: { policy: "manual", dirty: false },
    },
    telemetry_groups: {
        cpu: { available: true },
        imu: { available: false },
        wifi: { available: true },
    },
    telemetry: {
        cpu_temp: { value: 58.3, uptime_ms: 0, valid: true },
        imu_acc_x: { value: null, uptime_ms: 0, valid: false, stale: true },
        wifi_sta_status: { value: "disconnected", uptime_ms: 0, valid: true, stale: false },
        wifi_sta_message: { value: "not connected", uptime_ms: 0, valid: true, stale: false },
        wifi_sta_ip: { value: null, uptime_ms: 0, valid: false, stale: true },
        wifi_sta_rssi: { value: null, uptime_ms: 0, valid: false, stale: true },
    },
};

let settings_revision = 1;

function uptime_ms() {
    return Date.now() - started_at;
}

function meta() {
    return {
        uptime_ms: uptime_ms(),
        unix_ts: null,
        unix_ts_valid: false,
        settings_revision,
    };
}

function bump_revision() {
    settings_revision += 1;
}

export function get_schema() {
    return {
        status: "ok",
        error: null,
        meta: meta(),
        data: schema,
    };
}

export function get_state() {
    const now = uptime_ms();
    state.telemetry.cpu_temp.uptime_ms = now;
    state.telemetry.imu_acc_x.uptime_ms = now;
    return {
        status: "ok",
        error: null,
        meta: meta(),
        data: state,
    };
}

export function set_mode(mode) {
    state.active_mode = mode;
    bump_revision();
}

export function update_settings(target, values) {
    if (!target || !values) return;
    if (target.type === "mode" && target.mode) {
        state.settings[target.mode] = {
            ...(state.settings[target.mode] ?? {}),
            ...values,
        };
        bump_revision();
        return;
    }
    if (target.type === "global" && target.scope) {
        if (!state.settings.global[target.scope]) {
            state.settings.global[target.scope] = {};
        }
        Object.assign(state.settings.global[target.scope], values);
        if (target.scope === "system") {
            state.persist_state.system.dirty = true;
        } else {
            state.persist_state.user.dirty = true;
        }
        bump_revision();
    }
}

export function commit_settings(scope) {
    if (scope === "system") {
        state.persist_state.system.dirty = false;
    }
}
