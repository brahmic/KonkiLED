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
import WifiStaStatus from "../telemetry/WifiStaStatus.vue";
</script>

<template>
    <Card class="border-slate-800 bg-slate-900/60">
        <CardHeader>
            <CardTitle>YARIS Skates LED</CardTitle>
            <CardDescription>
                Базовый фронт запущен. Дальше добавим реальный UI настроек.
            </CardDescription>
        </CardHeader>
        <CardContent>
            <p class="text-sm text-slate-400">
                Проверка загрузки статики и работы SPA.
            </p>
            <router-link
                class="mt-4 inline-flex items-center justify-center rounded-md bg-slate-200 px-3 py-1.5 text-xs font-semibold text-slate-900 hover:bg-slate-100"
                to="/test"
            >
                Перейти в тех. экран
            </router-link>
            <router-link
                class="ml-2 mt-4 inline-flex items-center justify-center rounded-md border border-slate-700 px-3 py-1.5 text-xs font-semibold text-slate-200 hover:bg-slate-800"
                to="/wifi"
            >
                Wi‑Fi настройки
            </router-link>
            <div class="mt-3 text-xs text-slate-500">
                <span>status: {{ props.status }}</span>
                <span v-if="props.error" class="ml-3 text-red-400">
                    error: {{ props.error.code }}
                </span>
            </div>
            <WifiStaStatus class="mt-3" />
        </CardContent>
    </Card>
</template>
