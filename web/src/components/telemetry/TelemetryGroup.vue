<script setup>
import { computed } from "vue";
import { Badge } from "../ui/badge/index.js";
import { Separator } from "../ui/separator/index.js";
import TelemetryMetric from "./TelemetryMetric.vue";

const props = defineProps({
    group: {
        type: Object,
        required: true,
    },
    metrics: {
        type: Array,
        default: () => [],
    },
    values: {
        type: Object,
        default: () => ({}),
    },
    available: {
        type: Boolean,
        default: true,
    },
});

const status = computed(() =>
    props.available ? { text: "доступно", variant: "success" } : { text: "недоступно", variant: "danger" }
);
</script>

<template>
    <div class="space-y-4">
        <div class="flex items-center justify-between">
            <div class="text-sm font-semibold text-slate-100">
                {{ props.group.title ?? props.group.name }}
            </div>
            <Badge :variant="status.variant">{{ status.text }}</Badge>
        </div>
        <div v-if="props.metrics.length === 0" class="text-sm text-slate-400">
            Метрики не найдены.
        </div>
        <div v-else class="space-y-4">
            <div
                v-for="(metric, idx) in props.metrics"
                :key="metric.name"
                class="space-y-4"
            >
                <TelemetryMetric
                    :definition="metric"
                    :value="props.values[metric.name]"
                />
                <Separator v-if="idx < props.metrics.length - 1" />
            </div>
        </div>
    </div>
</template>
