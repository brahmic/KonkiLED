<script setup>
import { onMounted } from "vue";
import { use_api } from "./api/provider.js";
import { use_settings_store } from "./state/settingsStore.js";

const api = use_api();
const store = use_settings_store();

onMounted(() => {
    store.load_state(api);
});
</script>

<template>
    <main class="min-h-screen bg-slate-950 text-slate-100">
        <div class="mx-auto max-w-3xl px-6 py-10">
            <h1 class="text-2xl font-semibold">KonkiLED Web</h1>
            <p class="mt-3 text-slate-300">
                Базовый фронт запущен. Дальше добавим реальный UI настроек.
            </p>
            <div class="mt-6 rounded-lg border border-slate-800 bg-slate-900/60 p-4">
                <p class="text-sm text-slate-400">
                    Проверка загрузки статики и работы SPA.
                </p>
                <div class="mt-3 text-xs text-slate-500">
                    <span>status: {{ store.status }}</span>
                    <span v-if="store.error" class="ml-3 text-red-400">
                        error: {{ store.error.code }}
                    </span>
                </div>
            </div>
        </div>
    </main>
</template>
