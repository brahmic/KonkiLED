<script setup>
import { computed, useAttrs } from "vue";
import { TabsContent } from "reka-ui";

defineOptions({
    inheritAttrs: false,
});

const attrs = useAttrs();
const classes = computed(() => ["mt-4", attrs.class]);
</script>

<template>
    <TabsContent v-bind="attrs" :class="classes">
        <slot />
    </TabsContent>
</template>
