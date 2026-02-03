<script setup>
import { computed, useAttrs } from "vue";
import { TabsList } from "reka-ui";

defineOptions({
    inheritAttrs: false,
});

const attrs = useAttrs();
const classes = computed(() => [
    "inline-flex h-9 items-center rounded-md bg-slate-800 p-1 text-slate-200",
    attrs.class,
]);
</script>

<template>
    <TabsList v-bind="attrs" :class="classes">
        <slot />
    </TabsList>
</template>
