<script setup>
import { onMounted } from "vue";
import { use_api } from "./api/provider.js";
import { use_settings_store } from "./state/settingsStore.js";
import Welcome from "./components/ui/Welcome.vue";

const api = use_api();
const store = use_settings_store();

onMounted(() => {
    store.load_state(api);
});
</script>

<template>
    <main class="min-h-screen bg-slate-950 text-slate-100">
        <div class="mx-auto max-w-3xl px-6 py-10">
            <Welcome :status="store.status" :error="store.error" />
        </div>
    </main>
</template>
