<script setup>
import { useRoute, useRouter } from "vue-router";
import {
    Card,
    CardContent,
    CardDescription,
    CardHeader,
    CardTitle,
} from "../components/ui/card/index.js";
import { Slider } from "../components/ui/slider/index.js";
import { use_api } from "../api/provider.js";
import { use_settings_store } from "../state/settingsStore.js";
import { useModeSettings } from "../services/useModeSettings.js";

const api = use_api();
const store = use_settings_store();
const route = useRoute();
const router = useRouter();

const {
    modeSchema,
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
} = useModeSettings({ api, store, route, router });
</script>

<template>
        <div class="mb-6">
            <div class="flex flex-row items-center justify-between gap-3 space-y-0">
                <div>
                    <CardTitle>Настройка режима</CardTitle>                    
                </div>
                <div class="flex items-center gap-2">
                    <button
                        type="button"
                        class="rounded-md border border-slate-700 px-4 py-2 text-md font-semibold text-slate-200 hover:bg-slate-800"
                        @click="goBack"
                    >
                        Закрыть
                    </button>
                </div>
            </div>
        </div>
    
    <Card class="border-slate-800 bg-slate-900/60">
        <CardHeader>
            <CardTitle>{{ modeSchema?.title ?? "—" }} — </CardTitle>
            <CardDescription>{{ modeSchema?.description ?? "" }}</CardDescription>
        </CardHeader>
        <CardContent>
            <div v-if="store.schema_status === 'loading'" class="text-sm text-slate-400">
                Загрузка схемы...
            </div>
            <div v-else-if="!modeSchema" class="text-sm text-slate-400">
                Режим не найден.
            </div>
            <div v-else class="space-y-6">
                <div
                    v-for="param in renderParams"
                    :key="param.name"
                    class="rounded-lg border border-slate-800 bg-slate-950 p-4"
                >
                    <div class="flex items-start justify-between gap-4">
                        <div>
                            <div class="text-sm font-semibold text-slate-100">
                                {{ getDisplayTitle(param) }}
                            </div>
                            <div v-if="param.description" class="mt-1 text-xs text-slate-500">
                                {{ param.description }}
                            </div>
                            <div
                                v-if="isBrightnessParam(param) && isAdaptiveEnabled(param, form)"
                                class="mt-1 space-y-1 text-xs text-slate-500"
                            >
                                <div v-if="param.minDescription">
                                    Мин: {{ param.minDescription }}
                                </div>
                                <div v-if="param.maxDescription">
                                    Макс: {{ param.maxDescription }}
                                </div>
                            </div>
                        </div>
                        <div class="text-xs text-slate-400">
                            <span v-if="isBrightnessParam(param)">
                                {{ formatBrightnessValue(param, form) }}
                            </span>
                            <span v-else>
                                {{ formatDisplayValue(param, form[param.name]) }}
                            </span>
                        </div>
                    </div>

                    <div class="mt-3">
                        <Slider
                            v-if="isBrightnessParam(param) && isAdaptiveEnabled(param, form)"
                            :model-value="getRangeValues(param, form)"
                            :min="param.min ?? 0"
                            :max="param.max ?? 100"
                            :step="param.step ?? 1"
                            @update:modelValue="(val) => setRangeValues(param, val, form)"
                        />

                        <Slider
                            v-else-if="isBrightnessParam(param)"
                            v-model="form[param.valueField]"
                            :min="param.min ?? 0"
                            :max="param.max ?? 100"
                            :step="param.step ?? 1"
                        />

                        <label
                            v-if="isBrightnessParam(param)"
                            class="mt-3 flex items-center gap-2 text-sm text-slate-200"
                        >
                            <input v-model="form[param.adaptiveField]" type="checkbox" />
                            Адаптивная
                        </label>

                        <Slider
                            v-else-if="isNumericParam(param) && isLogScaledParam(param)"
                            :model-value="valueToLogScale(param, form[param.name])"
                            :min="0"
                            :max="100"
                            :step="1"
                            @update:modelValue="(val) => (form[param.name] = logScaleToValue(param, val))"
                        />

                        <Slider
                            v-else-if="isNumericParam(param)"
                            v-model="form[param.name]"
                            :min="param.min ?? 0"
                            :max="param.max ?? 100"
                            :step="param.step ?? 1"
                        />

                        <input
                            v-else-if="param.type === 'string'"
                            v-model="form[param.name]"
                            class="w-full rounded-md border border-slate-700 bg-slate-900 px-3 py-2 text-sm text-slate-100"
                            type="text"
                        />

                        <input
                            v-else-if="param.type === 'color'"
                            v-model="form[param.name]"
                            class="h-9 w-16 cursor-pointer rounded-md border border-slate-700 bg-slate-900"
                            type="color"
                        />

                        <select
                            v-else-if="param.type === 'enum'"
                            v-model="form[param.name]"
                            class="w-full rounded-md border border-slate-700 bg-slate-900 px-3 py-2 text-sm text-slate-100"
                        >
                            <option
                                v-for="option in param.options ?? []"
                                :key="option.value"
                                :value="option.value"
                            >
                                {{ option.title ?? option.value }}
                            </option>
                        </select>

                        <label
                            v-else-if="param.type === 'bool'"
                            class="flex items-center gap-2 text-sm text-slate-200"
                        >
                            <input v-model="form[param.name]" type="checkbox" />
                            Включено
                        </label>

                        <div v-else class="text-xs text-slate-500">
                            Тип {{ param.type }} пока не поддержан.
                        </div>
                    </div>
                </div>
            </div>
        </CardContent>
    </Card>
</template>
