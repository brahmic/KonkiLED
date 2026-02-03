<script setup>
import { onMounted } from "vue";
import { use_api } from "./api/provider.js";
import { use_settings_store } from "./state/settingsStore.js";
import AppLayout from "./components/layouts/AppLayout.vue";
const api = use_api();
const store = use_settings_store();

onMounted(() => {
    store.load_state(api);
});
</script>

<template>
    <AppLayout>
        <router-view />
    </AppLayout>
</template>
