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

export function useModeSettings({ api, store, route, router }) {
    const modeName = computed(() => String(route.params.mode ?? ""));
    const modeSchema = computed(() =>
        (store.schema?.modes ?? []).find((mode) => mode.name === modeName.value)
    );
    const paramsList = computed(() => modeSchema.value?.params ?? []);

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
        form,
        goBack,
        isNumericParam,
        isLogScaledParam,
        logScaleToValue,
        valueToLogScale,
        getDisplayTitle,
        formatDisplayValue,
    };
}
