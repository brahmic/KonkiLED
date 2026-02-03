<script setup>
import { useAttrs } from "vue";
import { TabsRoot } from "reka-ui";

defineOptions({
    inheritAttrs: false,
});

const props = defineProps({
    modelValue: {
        type: String,
        default: undefined,
    },
    defaultValue: {
        type: String,
        default: undefined,
    },
});

const emit = defineEmits(["update:modelValue"]);
const attrs = useAttrs();
</script>

<template>
    <TabsRoot
        v-bind="attrs"
        :model-value="props.modelValue"
        :default-value="props.defaultValue"
        @update:modelValue="emit('update:modelValue', $event)"
    >
        <slot />
    </TabsRoot>
</template>
