<script setup>
import {
    Card,
    CardContent,
    CardDescription,
    CardHeader,
    CardTitle,
} from "../components/ui/card/index.js";
import TelemetryStream from "../components/telemetry/TelemetryStream.vue";
import { use_settings_store } from "../state/settingsStore.js";

const store = use_settings_store();
</script>

<template>
    <div class="space-y-6">
        <Card class="border-slate-800 bg-slate-900/60">
            <CardHeader>
                <CardTitle>Тех. экран</CardTitle>
                <CardDescription>Проверка живых данных от устройства.</CardDescription>
            </CardHeader>
            <CardContent>
                <div class="space-y-3 text-sm text-slate-300">
                    <div class="flex items-center justify-between">
                        <span>Статус</span>
                        <span class="text-slate-100">{{ store.status }}</span>
                    </div>
                    <div v-if="store.error" class="flex items-center justify-between text-red-400">
                        <span>Ошибка</span>
                        <span>{{ store.error.code }}</span>
                    </div>
                    <div class="flex items-center justify-between">
                        <span>Активный режим</span>
                        <span class="text-slate-100">{{ store.data?.active_mode ?? "—" }}</span>
                    </div>
                    <div class="flex items-center justify-between">
                        <span>Версия настроек</span>
                        <span class="text-slate-100">{{ store.data?.settings_version ?? "—" }}</span>
                    </div>
                    <div class="flex items-center justify-between">
                        <span>Сохранение (user)</span>
                        <span class="text-slate-100">
                            {{ store.data?.persist_state?.user?.policy ?? "—" }}
                        </span>
                    </div>
                    <div class="flex items-center justify-between">
                        <span>Сохранение (system)</span>
                        <span class="text-slate-100">
                            {{ store.data?.persist_state?.system?.policy ?? "—" }}
                        </span>
                    </div>
                </div>
            </CardContent>
        </Card>

        <TelemetryStream />
    </div>
</template>
