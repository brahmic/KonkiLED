<script setup>
import { use_api } from "../../api/provider.js";
import { use_settings_store } from "../../state/settingsStore.js";
import { useWifiStaStatus } from "../../services/useWifiStaStatus.js";
import { Badge } from "../ui/badge/index.js";

const api = use_api();
const store = use_settings_store();

const { available, message, ip, rssi, badge } = useWifiStaStatus({ api, store });
</script>

<template>
    <div class="rounded-md border border-slate-800 bg-slate-950 px-3 py-2 text-xs text-slate-400">
        <div class="flex flex-wrap items-center gap-2">
            <span class="text-slate-500">Wi‑Fi STA</span>
            <Badge :variant="badge.variant">{{ badge.text }}</Badge>
            <span v-if="!available" class="text-slate-500">недоступно</span>
        </div>
        <div class="mt-2 grid gap-1 sm:grid-cols-2">
            <div>
                <span class="text-slate-500">Сообщение:</span>
                <span class="ml-1 text-slate-200">{{ message }}</span>
            </div>
            <div>
                <span class="text-slate-500">IP:</span>
                <span class="ml-1 text-slate-200">{{ ip }}</span>
            </div>
            <div>
                <span class="text-slate-500">RSSI:</span>
                <span class="ml-1 text-slate-200">
                    {{ rssi != null ? `${rssi} dBm` : "—" }}
                </span>
            </div>
        </div>
    </div>
</template>
