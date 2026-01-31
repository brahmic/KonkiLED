<script setup>
const props = defineProps({
    modelValue: {
        type: Number,
        default: 50,
    },
    min: {
        type: Number,
        default: 0,
    },
    max: {
        type: Number,
        default: 100,
    },
    step: {
        type: Number,
        default: 1,
    },
    disabled: {
        type: Boolean,
        default: false,
    },
});

const emit = defineEmits(["update:modelValue"]);

function on_input(event) {
    emit("update:modelValue", Number(event.target.value));
}
</script>

<template>
    <input
        type="range"
        class="h-2 w-full cursor-pointer appearance-none rounded-full bg-slate-800 accent-slate-200"
        :min="props.min"
        :max="props.max"
        :step="props.step"
        :value="props.modelValue"
        :disabled="props.disabled"
        @input="on_input"
    />
</template>
