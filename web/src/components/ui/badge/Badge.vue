<script setup>
import { computed } from "vue";

const props = defineProps({
    variant: {
        type: String,
        default: "default",
    },
});

const classes = computed(() => {
    switch (props.variant) {
        case "success":
            return "bg-green-600/20 text-green-400";
        case "warning":
            return "bg-amber-500/20 text-amber-300";
        case "danger":
            return "bg-red-500/20 text-red-400";
        case "info":
            return "bg-blue-500/20 text-blue-400";
        default:
            return "bg-slate-800 text-slate-200";
    }
});
</script>

<template>
    <span
        class="inline-flex items-center rounded-md px-2 py-0.5 text-xs font-semibold"
        :class="classes"
    >
        <slot />
    </span>
</template>
