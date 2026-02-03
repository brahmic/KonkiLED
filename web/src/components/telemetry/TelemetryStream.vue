<script setup>
import { computed, onBeforeUnmount, onMounted, ref, watch } from "vue";
import {
    Card,
    CardContent,
    CardDescription,
    CardHeader,
    CardTitle,
} from "../ui/card/index.js";
import { Badge } from "../ui/badge/index.js";
import { TabsContent, TabsList, TabsRoot, TabsTrigger } from "../ui/tabs/index.js";
import { use_api } from "../../api/provider.js";
import { use_settings_store } from "../../state/settingsStore.js";
import { useTelemetryStream } from "../../services/useTelemetryStream.js";
import TelemetryGroup from "./TelemetryGroup.vue";

const api = use_api();
const store = use_settings_store();

const {
    status,
    source,
    lastError,
    lastEvent,
    lastMeta,
    telemetry,
    connect,
    disconnect,
} = useTelemetryStream({ api, store });

const groups = computed(() => store.schema?.telemetry_groups ?? []);
const metrics = computed(() => store.schema?.telemetry ?? []);

const metricsByGroup = computed(() => {
    const map = new Map();
    for (const metric of metrics.value) {
        const group = metric.group ?? "default";
        if (!map.has(group)) {
            map.set(group, []);
        }
        map.get(group).push(metric);
    }
    return map;
});

const groupAvailability = computed(() => store.data?.telemetry_groups ?? {});

const activeTab = ref("");

watch(groups, (list) => {
    if (!activeTab.value && list.length) {
        activeTab.value = list[0].name;
    }
});

onMounted(async () => {
    if (!store.schema) {
        await store.load_schema(api);
    }
    if (!store.data) {
        await store.load_state(api);
    }
    connect();
});

onBeforeUnmount(() => {
    disconnect();
});

const statusBadge = computed(() => {
    if (status.value === "open") return { text: "online", variant: "success" };
    if (status.value === "connecting") return { text: "connecting", variant: "info" };
    if (status.value === "error") return { text: "error", variant: "danger" };
    return { text: "idle", variant: "warning" };
});

const rawEvent = computed(() =>
    lastEvent.value ? JSON.stringify(lastEvent.value, null, 2) : "—"
);
</script>

<template>
    <Card class="border-slate-800 bg-slate-900/60">
        <CardHeader>
            <CardTitle>Telemetry stream</CardTitle>
            <CardDescription>Поток телеметрии (SSE)</CardDescription>
        </CardHeader>
        <CardContent class="space-y-4">
            <div class="flex flex-wrap items-center gap-3 text-xs text-slate-400">
                <div class="flex items-center gap-2">
                    <span>Статус</span>
                    <Badge :variant="statusBadge.variant">{{ statusBadge.text }}</Badge>
                </div>
                <div class="flex items-center gap-2">
                    <span>Источник</span>
                    <Badge variant="default">{{ source }}</Badge>
                </div>
                <div v-if="lastMeta?.seq" class="flex items-center gap-2">
                    <span>seq</span>
                    <span class="text-slate-200">{{ lastMeta.seq }}</span>
                </div>
                <div v-if="lastMeta?.uptime_ms" class="flex items-center gap-2">
                    <span>uptime</span>
                    <span class="text-slate-200">{{ lastMeta.uptime_ms }} мс</span>
                </div>
            </div>

            <div v-if="lastError" class="text-xs text-red-400">
                Ошибка стрима: {{ lastError.message ?? "unknown" }}
            </div>

            <TabsRoot v-if="groups.length" v-model="activeTab" class="w-full">
                <TabsList class="flex flex-wrap">
                    <TabsTrigger
                        v-for="group in groups"
                        :key="group.name"
                        :value="group.name"
                    >
                        {{ group.title ?? group.name }}
                    </TabsTrigger>
                </TabsList>
                <TabsContent
                    v-for="group in groups"
                    :key="group.name"
                    :value="group.name"
                >
                    <TelemetryGroup
                        :group="group"
                        :metrics="metricsByGroup.get(group.name) ?? []"
                        :values="telemetry"
                        :available="groupAvailability[group.name]?.available ?? group.available ?? false"
                    />
                </TabsContent>
            </TabsRoot>

            <TelemetryGroup
                v-else
                :group="{ name: 'all', title: 'Все метрики' }"
                :metrics="metrics"
                :values="telemetry"
                :available="true"
            />

            <details class="rounded-md border border-slate-800 bg-slate-950 p-3 text-xs text-slate-400">
                <summary class="cursor-pointer text-slate-300">Raw event</summary>
                <pre class="mt-2 whitespace-pre-wrap">{{ rawEvent }}</pre>
            </details>
        </CardContent>
    </Card>
</template>
