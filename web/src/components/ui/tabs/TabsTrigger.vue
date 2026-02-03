<script setup>
import { computed, useAttrs } from "vue";
import { TabsTrigger } from "reka-ui";

defineOptions({
    inheritAttrs: false,
});

const attrs = useAttrs();
const classes = computed(() => [
    "inline-flex items-center justify-center rounded-sm px-3 py-1.5 text-xs font-semibold",
    "text-slate-200 hover:text-slate-50",
    "data-[state=active]:bg-slate-200 data-[state=active]:text-slate-900",
    attrs.class,
]);
</script>

<template>
    <TabsTrigger v-bind="attrs" :class="classes">
        <slot />
    </TabsTrigger>
</template>
