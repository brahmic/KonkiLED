<script setup>
import Welcome from "../components/ui/Welcome.vue";
import ModeCarousel from "../components/ui/ModeCarousel.vue";
import { use_settings_store } from "../state/settingsStore.js";

const store = use_settings_store();
</script>

<template>
    <div class="space-y-6">
        <Welcome :status="store.status" :error="store.error" />
        <ModeCarousel />
    </div>
</template>
