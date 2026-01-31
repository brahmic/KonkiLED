<script setup>
import {
    Card,
    CardContent,
    CardDescription,
    CardHeader,
    CardTitle,
} from "./card/index.js";

const props = defineProps({
    status: {
        type: String,
        default: "idle",
    },
    error: {
        type: Object,
        default: null,
    },
});
</script>

<template>
    <Card class="border-slate-800 bg-slate-900/60">
        <CardHeader>
            <CardTitle>KonkiLED Web</CardTitle>
            <CardDescription>
                Базовый фронт запущен. Дальше добавим реальный UI настроек.
            </CardDescription>
        </CardHeader>
        <CardContent>
            <p class="text-sm text-slate-400">
                Проверка загрузки статики и работы SPA.
            </p>
            <div class="mt-3 text-xs text-slate-500">
                <span>status: {{ props.status }}</span>
                <span v-if="props.error" class="ml-3 text-red-400">
                    error: {{ props.error.code }}
                </span>
            </div>
        </CardContent>
    </Card>
</template>
