import { computed, onMounted, reactive, ref } from "vue";

const WIFI_FIELDS = {
    mode: "wifi_mode",
    apSsid: "ap_ssid",
    apPassword: "ap_password",
    staSsid: "sta_ssid",
    staPassword: "sta_password",
};
const RESTART_TIMEOUT_MS = 15000;
const RESTART_POLL_MS = 1500;

export function useWifiSettings({ api, store, router }) {
    const saving = ref(false);
    const error = ref(null);
    const restarting = ref(false);
    let restartTimerId = null;
    let restartPollId = null;
    let restartStartedAt = 0;

    const schemaFields = computed(() => store.schema?.global_settings?.system ?? []);
    const schemaByName = computed(() => {
        const map = new Map();
        for (const field of schemaFields.value) {
            map.set(field.name, field);
        }
        return map;
    });

    const form = reactive({});
    const baseline = ref({});

    function initForm() {
        const next = {};
        for (const field of schemaFields.value) {
            const current = store.data?.settings?.global?.system?.[field.name];
            next[field.name] = current ?? field.default ?? "";
        }
        Object.assign(form, next);
        baseline.value = { ...next };
    }

    function resetForm() {
        Object.assign(form, baseline.value);
    }

    const mode = computed(() => form[WIFI_FIELDS.mode] ?? "ap");
    const modeOptions = computed(() => schemaByName.value.get(WIFI_FIELDS.mode)?.options ?? []);

    const showAp = computed(() => mode.value === "ap" || mode.value === "ap+sta");
    const showSta = computed(() => mode.value === "sta" || mode.value === "ap+sta");

    const apFields = computed(() =>
        [WIFI_FIELDS.apSsid, WIFI_FIELDS.apPassword]
            .map((name) => schemaByName.value.get(name))
            .filter(Boolean)
    );

    const staFields = computed(() =>
        [WIFI_FIELDS.staSsid, WIFI_FIELDS.staPassword]
            .map((name) => schemaByName.value.get(name))
            .filter(Boolean)
    );

    const isDirty = computed(() => {
        for (const field of schemaFields.value) {
            if (form[field.name] !== baseline.value[field.name]) {
                return true;
            }
        }
        return false;
    });

    const backendDirty = computed(
        () => store.data?.persist_state?.system?.dirty ?? false
    );

    async function save() {
        if (saving.value) return;
        saving.value = true;
        error.value = null;
        restarting.value = false;
        try {
            restartStartedAt = Date.now();
            await api.settings.update_settings(
                { type: "global", scope: "system" },
                { ...form }
            );
            await api.settings.commit_settings("system");
            restarting.value = true;
            await store.load_state(api);
            baseline.value = { ...form };
        } catch (err) {
            error.value = err;
        } finally {
            saving.value = false;
            startRestartMonitor();
        }
    }

    function stopRestartMonitor() {
        if (restartTimerId) clearTimeout(restartTimerId);
        if (restartPollId) clearInterval(restartPollId);
        restartTimerId = null;
        restartPollId = null;
    }

    function startRestartMonitor() {
        stopRestartMonitor();
        restartTimerId = setTimeout(() => {
            restarting.value = false;
            stopRestartMonitor();
        }, RESTART_TIMEOUT_MS);

        restartPollId = setInterval(async () => {
            await store.load_state(api);
            const dirty = store.data?.persist_state?.system?.dirty ?? false;
            const uptime = store.data?.meta?.uptime_ms ?? store.data?.uptime_ms ?? null;
            if (!dirty && uptime != null) {
                if (Date.now() - restartStartedAt >= 2000) {
                    restarting.value = false;
                    stopRestartMonitor();
                }
            }
        }, RESTART_POLL_MS);
    }

    function goBack() {
        router.push("/");
    }

    onMounted(async () => {
        if (!store.schema) {
            await store.load_schema(api);
        }
        if (!store.data) {
            await store.load_state(api);
        }
        initForm();
    });

    return {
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
    };
}
