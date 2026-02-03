<script setup>
import { computed } from "vue";
import { Badge } from "../ui/badge/index.js";

const props = defineProps({
    definition: {
        type: Object,
        required: true,
    },
    value: {
        type: Object,
        default: null,
    },
});

const UNIT_LABELS = {
    ms: "мс",
    pct: "%",
};

const displayUnit = computed(() => {
    const unit = props.definition?.unit ?? "";
    return UNIT_LABELS[unit] ?? unit;
});

const displayValue = computed(() => {
    const val = props.value?.value;
    if (val == null) return "—";
    if (typeof val === "number") {
        const hasFraction = Math.abs(val % 1) > 0.001;
        return hasFraction ? val.toFixed(2) : String(val);
    }
    return String(val);
});

const status = computed(() => {
    if (!props.value) return { text: "нет", variant: "warning" };
    if (props.value.valid === false) return { text: "invalid", variant: "danger" };
    if (props.value.stale) return { text: "stale", variant: "warning" };
    return { text: "ok", variant: "success" };
});
</script>

<template>
    <div class="flex items-center justify-between gap-4">
        <div>
            <div class="text-sm font-semibold text-slate-100">
                {{ props.definition.title ?? props.definition.name }}
            </div>
            <div v-if="displayUnit" class="text-xs text-slate-500">
                {{ displayUnit }}
            </div>
        </div>
        <div class="flex items-center gap-3">
            <div class="text-sm text-slate-200">
                {{ displayValue }}
            </div>
            <Badge :variant="status.variant">{{ status.text }}</Badge>
        </div>
    </div>
</template>
