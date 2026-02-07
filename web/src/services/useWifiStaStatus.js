import { computed, onMounted } from "vue";

export function useWifiStaStatus({ api, store }) {
    const available = computed(
        () => store.data?.telemetry_groups?.wifi?.available ?? false
    );

    const values = computed(() => store.data?.telemetry ?? {});

    const status = computed(() => values.value.wifi_sta_status?.value ?? "—");
    const message = computed(() => values.value.wifi_sta_message?.value ?? "—");
    const ip = computed(() => values.value.wifi_sta_ip?.value ?? "—");
    const rssi = computed(() => values.value.wifi_sta_rssi?.value ?? null);

    const badge = computed(() => {
        switch (status.value) {
            case "connected":
                return { text: "connected", variant: "success" };
            case "connecting":
                return { text: "connecting", variant: "warning" };
            case "disconnected":
                return { text: "disconnected", variant: "danger" };
            default:
                return { text: "unknown", variant: "warning" };
        }
    });

    onMounted(async () => {
        if (!store.schema) {
            await store.load_schema(api);
        }
        if (!store.data) {
            await store.load_state(api);
        }
    });

    return {
        available,
        status,
        message,
        ip,
        rssi,
        badge,
    };
}
