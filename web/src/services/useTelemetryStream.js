import { onBeforeUnmount, ref } from "vue";

const POLL_INTERVAL_MS = 1000;

export function useTelemetryStream({ api, store }) {
    const status = ref("idle");
    const source = ref("sse");
    const lastError = ref(null);
    const lastEvent = ref(null);
    const lastMeta = ref(null);
    const telemetry = ref({});

    let streamHandle = null;
    let pollTimerId = null;

    function applyTelemetryPayload(payload) {
        if (!payload) return;
        if (payload.meta) {
            lastMeta.value = payload.meta;
        }
        const nextTelemetry = payload.data?.telemetry ?? payload.telemetry;
        if (nextTelemetry) {
            telemetry.value = nextTelemetry;
        }
    }

    async function pollOnce() {
        try {
            const state = await api.state.get_state();
            lastMeta.value = state?.meta ?? lastMeta.value;
            telemetry.value = state?.data?.telemetry ?? telemetry.value;
        } catch (err) {
            lastError.value = err;
        }
    }

    function startPolling() {
        if (pollTimerId) return;
        source.value = "poll";
        status.value = "open";
        pollOnce();
        pollTimerId = setInterval(pollOnce, POLL_INTERVAL_MS);
    }

    function stopPolling() {
        if (!pollTimerId) return;
        clearInterval(pollTimerId);
        pollTimerId = null;
    }

    function connect() {
        status.value = "connecting";
        lastError.value = null;
        source.value = "sse";
        try {
            streamHandle = api.telemetry.open_sse({
                on_message: (event) => {
                    status.value = "open";
                    lastEvent.value = event;
                    applyTelemetryPayload(event);
                },
                on_error: (err) => {
                    if (status.value !== "open") {
                        status.value = "error";
                    }
                    lastError.value = err;
                    startPolling();
                },
            });
        } catch (err) {
            status.value = "error";
            lastError.value = err;
            startPolling();
        }
    }

    function disconnect() {
        streamHandle?.close?.();
        streamHandle = null;
        stopPolling();
        status.value = "idle";
    }

    onBeforeUnmount(() => {
        disconnect();
    });

    return {
        status,
        source,
        lastError,
        lastEvent,
        lastMeta,
        telemetry,
        connect,
        disconnect,
    };
}
