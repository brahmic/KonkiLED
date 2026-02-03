<script setup>
import {
    Card,
    CardContent,
    CardDescription,
    CardHeader,
    CardTitle,
} from "../components/ui/card/index.js";
import { Badge } from "../components/ui/badge/index.js";
import { useRouter } from "vue-router";
import { use_api } from "../api/provider.js";
import { use_settings_store } from "../state/settingsStore.js";
import { useWifiSettings } from "../services/useWifiSettings.js";

const api = use_api();
const store = use_settings_store();

const router = useRouter();
const {
    form,
    mode,
    modeOptions,
    apFields,
    staFields,
    showAp,
    showSta,
    isDirty,
    backendDirty,
    restarting,
    saving,
    error,
    goBack,
    resetForm,
    save,
} = useWifiSettings({ api, store, router });

function fieldLabel(field) {
    return field.title ?? field.name;
}
</script>

<template>
    <Card class="border-slate-800 bg-slate-900/60">
        <CardHeader class="flex flex-row items-start justify-between gap-3 space-y-0">
            <div>
                <CardTitle>Wi‑Fi настройки</CardTitle>
                <CardDescription>Системные настройки Wi‑Fi (manual commit)</CardDescription>
            </div>
            <div class="flex flex-col items-end gap-2">
                <div class="flex items-center gap-2">
                    <button
                        type="button"
                        class="rounded-md border border-slate-700 px-3 py-1.5 text-xs font-semibold text-slate-200 hover:bg-slate-800"
                        @click="goBack"
                    >
                        Назад
                    </button>
                    <button
                        type="button"
                        class="rounded-md border border-slate-700 px-3 py-1.5 text-xs font-semibold text-slate-200 hover:bg-slate-800"
                        :disabled="!isDirty || saving"
                        @click="resetForm"
                    >
                        Сброс
                    </button>
                    <button
                        type="button"
                        class="rounded-md bg-slate-200 px-3 py-1.5 text-xs font-semibold text-slate-900 hover:bg-slate-100 disabled:opacity-50"
                        :disabled="!isDirty || saving"
                        @click="save"
                    >
                        Применить
                    </button>
                </div>
                <div class="flex items-center gap-2">
                    <Badge v-if="backendDirty" variant="warning">ожидает применения</Badge>
                    <Badge v-else-if="isDirty" variant="warning">есть изменения</Badge>
                </div>
            </div>
        </CardHeader>
        <CardContent class="space-y-6">
            <div v-if="error" class="text-xs text-red-400">
                Ошибка: {{ error.message ?? "unknown" }}
            </div>
            <div v-if="restarting" class="text-xs text-amber-300">
                Перезапуск Wi‑Fi…
            </div>

            <div class="space-y-3">
                <div class="text-sm font-semibold text-slate-100">Режим</div>
                <select
                    v-model="form.wifi_mode"
                    class="w-full rounded-md border border-slate-700 bg-slate-900 px-3 py-2 text-sm text-slate-100"
                >
                    <option
                        v-for="option in modeOptions"
                        :key="option.value"
                        :value="option.value"
                    >
                        {{ option.title ?? option.value }}
                    </option>
                </select>
                <div class="text-xs text-slate-500">
                    Выбрано: {{ mode }}
                </div>
            </div>

            <div v-if="showAp" class="space-y-3">
                <div class="text-sm font-semibold text-slate-100">Access Point</div>
                <div
                    v-for="field in apFields"
                    :key="field.name"
                    class="space-y-2"
                >
                    <div class="text-xs text-slate-500">{{ fieldLabel(field) }}</div>
                    <input
                        v-model="form[field.name]"
                        :type="field.name.endsWith('password') ? 'password' : 'text'"
                        class="w-full rounded-md border border-slate-700 bg-slate-900 px-3 py-2 text-sm text-slate-100"
                    />
                </div>
            </div>

            <div v-if="showSta" class="space-y-3">
                <div class="text-sm font-semibold text-slate-100">Station</div>
                <div
                    v-for="field in staFields"
                    :key="field.name"
                    class="space-y-2"
                >
                    <div class="text-xs text-slate-500">{{ fieldLabel(field) }}</div>
                    <input
                        v-model="form[field.name]"
                        :type="field.name.endsWith('password') ? 'password' : 'text'"
                        class="w-full rounded-md border border-slate-700 bg-slate-900 px-3 py-2 text-sm text-slate-100"
                    />
                </div>
            </div>
        </CardContent>
    </Card>
</template>
