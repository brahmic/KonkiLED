<script setup>
import { computed, onMounted, ref, watch } from "vue";
import {
    Card,
    CardContent,
    CardDescription,
    CardHeader,
    CardTitle,
} from "./card/index.js";
import { use_api } from "../../api/provider.js";
import { use_settings_store } from "../../state/settingsStore.js";

const api = use_api();
const store = use_settings_store();

const index = ref(0);
const container = ref(null);
const drag = ref({ start_x: 0, delta_x: 0, active: false });

const modes = computed(() => store.schema?.modes ?? []);
const active_mode = computed(() => store.data?.active_mode ?? null);
const pending_mode = computed(() => store.pending_mode ?? null);

const active_index = computed(() => {
    const idx = modes.value.findIndex((m) => m.name === active_mode.value);
    return idx >= 0 ? idx : 0;
});

function clamp_index(value) {
    if (modes.value.length === 0) return 0;
    const max = modes.value.length - 1;
    if (value < 0) return 0;
    if (value > max) return max;
    return value;
}

function go_to(value) {
    index.value = clamp_index(value);
}

function prev() {
    go_to(index.value - 1);
}

function next() {
    go_to(index.value + 1);
}

function on_pointer_down(event) {
    if (event.target?.closest?.("button, a")) return;
    drag.value = {
        start_x: event.clientX ?? 0,
        delta_x: 0,
        active: true,
    };
    if (event.currentTarget?.setPointerCapture) {
        event.currentTarget.setPointerCapture(event.pointerId);
    }
}

function on_pointer_move(event) {
    if (!drag.value.active) return;
    drag.value.delta_x = (event.clientX ?? 0) - drag.value.start_x;
}

function on_pointer_end(event) {
    if (!drag.value.active) return;
    const delta = drag.value.delta_x;
    drag.value.active = false;
    drag.value.delta_x = 0;
    if (event.currentTarget?.releasePointerCapture) {
        event.currentTarget.releasePointerCapture(event.pointerId);
    }
    if (delta <= -40) next();
    if (delta >= 40) prev();
}

onMounted(() => {
    if (!store.schema) {
        store.load_schema(api);
    }
});

watch(active_index, (value) => {
    if (value !== index.value) {
        index.value = value;
    }
});

async function set_mode(mode_name) {
    if (!mode_name || mode_name === active_mode.value) return;
    await store.set_mode(api, mode_name);
}

function initials(mode) {
    if (!mode?.title) return "M";
    return mode.title.trim().slice(0, 1).toUpperCase();
}
</script>

<template>
                        <CardTitle>Режим работы</CardTitle>
                    <CardDescription>Выбор активного режима</CardDescription>

    <Card class="border-slate-800 bg-slate-900/60">
        <CardHeader class="">
            <div class="flex flex-row items-start justify-between gap-3 space-y-0">
                <div>
                    <CardTitle>Режим работы</CardTitle>
                    <CardDescription>Выбор активного режима</CardDescription>
                </div>
                <div class="text-xs text-slate-400">
                    <CardTitle v-if="modes.length">{{ index + 1 }} / {{ modes.length }}</CardTitle>
                    <span v-else>—</span>
                </div>
            </div>
        </CardHeader>
        <CardContent>
            <div v-if="store.schema_status === 'loading'" class="text-sm text-slate-400">
                Загрузка схемы...
            </div>
            <div v-else-if="store.schema_error" class="text-sm text-red-400">
                Ошибка: {{ store.schema_error.code }}
            </div>
            <div v-else-if="modes.length === 0" class="text-sm text-slate-400">
                Режимы не найдены.
            </div>
            <div v-else class="relative">
                <div
                    ref="container"
                    class="overflow-hidden"
                    style="touch-action: pan-y"
                    @pointerdown="on_pointer_down"
                    @pointermove="on_pointer_move"
                    @pointerup="on_pointer_end"
                    @pointercancel="on_pointer_end"
                >
                    <div
                        class="flex transition-transform duration-300"
                        :style="{ transform: `translateX(-${index * 100}%)` }"
                    >
                        <div
                            v-for="mode in modes"
                            :key="mode.name"
                            class="w-full flex-none px-1"
                        >
                            <div class="rounded-lg border border-slate-800 bg-slate-950 p-4">
                                <div class="flex items-start gap-4">
                                    <div
                                        class="flex h-12 w-12 items-center justify-center rounded-full bg-slate-800 text-lg font-semibold text-slate-100"
                                    >
                                        {{ initials(mode) }}
                                    </div>
                                    <div class="flex-1">
                                        <div class="text-base font-semibold text-slate-100">
                                            {{ mode.title }}
                                        </div>
                                        <div class="mt-1 text-sm text-slate-400">
                                            {{ mode.description }}
                                        </div>
                                        <div class="mt-4">
                                            <span
                                                v-if="pending_mode === mode.name"
                                                class="inline-flex items-center rounded-md bg-amber-500/20 px-3 py-1.5 text-xs font-semibold text-amber-300"
                                            >
                                                Применяется…
                                            </span>
                                            <button
                                                v-else-if="mode.name !== active_mode"
                                                class="rounded-md bg-slate-200 px-3 py-1.5 text-xs font-semibold text-slate-900 hover:bg-slate-100"
                                                type="button"
                                                @click="set_mode(mode.name)"
                                            >
                                                Включить
                                            </button>
                                            <router-link
                                                v-else
                                                class="inline-flex items-center rounded-md bg-green-600/20 px-3 py-1.5 text-xs font-semibold text-green-400 hover:bg-green-600/30"
                                                :to="`/mode/${mode.name}/settings`"
                                                @pointerdown.stop
                                                @pointerup.stop
                                            >
                                                Настройки
                                            </router-link>
                                        </div>
                                    </div>
                                </div>
                            </div>
                        </div>
                    </div>
                </div>
            </div>
        </CardContent>
    </Card>
</template>
