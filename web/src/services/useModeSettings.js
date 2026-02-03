import { computed, onMounted, reactive, ref, watch } from "vue";
import { useDebounceFn } from "@vueuse/core";

const LOG_PARAM_NAMES = new Set(["interval_ms"]);
const DEBOUNCE_MS = 400;
const UNIT_LABELS = {
    ms: "мс",
    pct: "%",
};
const PARAM_DISPLAY_OVERRIDES = {
    interval_ms: {
        unit: "с",
        precision: 2,
        toDisplay: (value) => value / 1000,
        fromDisplay: (value) => value * 1000,
    },
};
const BRIGHTNESS_FIELDS = {
    adaptive: "adaptive_brightness",
    value: "brightness_pct",
    min: "min_brightness_pct",
    max: "max_brightness_pct",
};

function isNumericParam(param) {
    return param?.type === "int" || param?.type === "float";
}

function isLogScaledParam(param) {
    return LOG_PARAM_NAMES.has(param?.name);
}

function getLogScaleBounds(param) {
    const min = Math.max(Number(param?.min ?? 1), 1);
    const max = Math.max(Number(param?.max ?? 1000), min + 1);
    return { min, max };
}

function logScaleToValue(param, scale) {
    const { min, max } = getLogScaleBounds(param);
    const t = Number(scale ?? 0) / 100;
    const value = min * Math.pow(max / min, t);
    return Math.round(value);
}

function valueToLogScale(param, value) {
    const { min, max } = getLogScaleBounds(param);
    const current = Math.max(Number(value ?? min), min);
    const t = Math.log(current / min) / Math.log(max / min);
    return Math.round(t * 100);
}

function getDisplayUnit(param) {
    const override = PARAM_DISPLAY_OVERRIDES[param?.name];
    const unit = override?.unit ?? param?.unit ?? "";
    return UNIT_LABELS[unit] ?? unit;
}

function getDisplayTitle(param) {
    const title = param?.title ?? param?.name ?? "";
    const unit = getDisplayUnit(param);
    return unit ? `${title}, ${unit}` : title;
}

function formatDisplayValue(param, value) {
    if (value == null || value === "") return "—";
    const override = PARAM_DISPLAY_OVERRIDES[param?.name];
    let numeric = Number(value);
    if (Number.isNaN(numeric)) return value;
    if (override?.toDisplay) {
        numeric = override.toDisplay(numeric);
    }
    if (override?.precision != null) {
        numeric = Number(numeric.toFixed(override.precision));
    }
    return numeric;
}

function createBrightnessParam(byName) {
    const valueParam = byName.get(BRIGHTNESS_FIELDS.value);
    const adaptiveParam = byName.get(BRIGHTNESS_FIELDS.adaptive);
    const minParam = byName.get(BRIGHTNESS_FIELDS.min);
    const maxParam = byName.get(BRIGHTNESS_FIELDS.max);
    if (!valueParam || !adaptiveParam || !minParam || !maxParam) return null;

    return {
        type: "brightness",
        name: "brightness_block",
        title: "Яркость",
        description: valueParam.description ?? null,
        minDescription: minParam.description ?? null,
        maxDescription: maxParam.description ?? null,
        unit: valueParam.unit ?? null,
        adaptiveField: BRIGHTNESS_FIELDS.adaptive,
        valueField: BRIGHTNESS_FIELDS.value,
        minField: BRIGHTNESS_FIELDS.min,
        maxField: BRIGHTNESS_FIELDS.max,
        min: minParam.min ?? 0,
        max: maxParam.max ?? 100,
        step: minParam.step ?? valueParam.step ?? 1,
        valueParam,
        minParam,
        maxParam,
    };
}

function buildRenderParams(params) {
    if (!params?.length) return [];
    const byName = new Map(params.map((param) => [param.name, param]));
    const brightnessParam = createBrightnessParam(byName);
    const result = [];

    for (const param of params) {
        if (brightnessParam) {
            if (param.name === BRIGHTNESS_FIELDS.value) {
                result.push(brightnessParam);
                continue;
            }
            if (
                param.name === BRIGHTNESS_FIELDS.adaptive
                || param.name === BRIGHTNESS_FIELDS.min
                || param.name === BRIGHTNESS_FIELDS.max
            ) {
                continue;
            }
        }
        result.push(param);
    }

    return result;
}

function getRangeValues(param, values) {
    const minValue = Number(values?.[param.minField] ?? param.min ?? 0);
    const maxValue = Number(values?.[param.maxField] ?? param.max ?? minValue);
    return [Math.min(minValue, maxValue), Math.max(minValue, maxValue)];
}

function setRangeValues(param, values, form) {
    if (!Array.isArray(values)) return;
    let [minValue, maxValue] = values;
    if (minValue > maxValue) {
        [minValue, maxValue] = [maxValue, minValue];
    }
    form[param.minField] = minValue;
    form[param.maxField] = maxValue;
}

function formatRangeValue(param, values, minParam, maxParam) {
    if (!param?.minField || !param?.maxField) return "—";
    const minValue = formatDisplayValue(minParam, values?.[param.minField]);
    const maxValue = formatDisplayValue(maxParam, values?.[param.maxField]);
    if (minValue === "—" && maxValue === "—") return "—";
    return `${minValue}–${maxValue}`;
}

function isBrightnessParam(param) {
    return param?.type === "brightness";
}

function isAdaptiveEnabled(param, values) {
    return Boolean(values?.[param.adaptiveField]);
}

function formatBrightnessValue(param, values) {
    if (!param) return "—";
    if (isAdaptiveEnabled(param, values)) {
        return formatRangeValue(param, values, param.minParam, param.maxParam);
    }
    return formatDisplayValue(param.valueParam, values?.[param.valueField]);
}

export function useModeSettings({ api, store, route, router }) {
    const modeName = computed(() => String(route.params.mode ?? ""));
    const modeSchema = computed(() =>
        (store.schema?.modes ?? []).find((mode) => mode.name === modeName.value)
    );
    const paramsList = computed(() => modeSchema.value?.params ?? []);
    const renderParams = computed(() => buildRenderParams(paramsList.value));

    const form = reactive({});
    const ready = ref(false);

    function initForm() {
        ready.value = false;
        for (const param of paramsList.value) {
            const current = store.data?.settings?.[modeName.value]?.[param.name];
            const fallback = param.default ?? null;
            form[param.name] = current ?? fallback;
        }
        ready.value = true;
    }

    const debouncedSave = useDebounceFn(async () => {
        if (!modeName.value) return;
        await api.settings.update_settings(
            { type: "mode", mode: modeName.value },
            { ...form }
        );
        await store.load_state(api);
    }, DEBOUNCE_MS);

    watch(
        form,
        () => {
            if (!ready.value || !modeSchema.value) return;
            debouncedSave();
        },
        { deep: true }
    );

    watch([modeName, paramsList], () => {
        if (!modeSchema.value) return;
        initForm();
    });

    onMounted(async () => {
        if (!store.schema) {
            await store.load_schema(api);
        }
        if (!store.data) {
            await store.load_state(api);
        }
        initForm();
    });

    function goBack() {
        router.push("/");
    }

    return {
        store,
        modeName,
        modeSchema,
        paramsList,
        renderParams,
        form,
        goBack,
        isNumericParam,
        isLogScaledParam,
        logScaleToValue,
        valueToLogScale,
        getDisplayTitle,
        formatDisplayValue,
        isBrightnessParam,
        isAdaptiveEnabled,
        formatBrightnessValue,
        getRangeValues,
        setRangeValues,
    };
}
