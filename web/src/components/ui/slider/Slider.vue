<script setup>
import { computed, useAttrs } from "vue";
import { SliderRange, SliderRoot, SliderThumb, SliderTrack } from "reka-ui";

defineOptions({
    inheritAttrs: false,
});

const props = defineProps({
    modelValue: {
        type: [Number, Array],
        default: undefined,
    },
    defaultValue: {
        type: Array,
        default: undefined,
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
    minStepsBetweenThumbs: {
        type: Number,
        default: 0,
    },
});

const emit = defineEmits(["update:modelValue", "valueCommit"]);
const attrs = useAttrs();

const isRange = computed(() => Array.isArray(props.modelValue));

const sliderValue = computed({
    get() {
        if (Array.isArray(props.modelValue)) {
            return props.modelValue;
        }
        if (props.modelValue == null) {
            if (Array.isArray(props.defaultValue)) {
                return props.defaultValue;
            }
            return [props.min];
        }
        return [props.modelValue];
    },
    set(values) {
        if (isRange.value) {
            emit("update:modelValue", values);
        } else {
            emit("update:modelValue", values?.[0] ?? props.min);
        }
    },
});

const thumbValues = computed(() =>
    sliderValue.value?.length ? sliderValue.value : [props.min]
);

function onValueCommit(values) {
    if (isRange.value) {
        emit("valueCommit", values);
    } else {
        emit("valueCommit", values?.[0] ?? props.min);
    }
}
</script>

<template>
    <SliderRoot
        v-bind="attrs"
        v-model="sliderValue"
        class="relative flex w-full touch-none select-none items-center"
        :min="props.min"
        :max="props.max"
        :step="props.step"
        :disabled="props.disabled"
        :min-steps-between-thumbs="props.minStepsBetweenThumbs"
        @valueCommit="onValueCommit"
    >
        <SliderTrack class="relative h-2 w-full grow overflow-hidden rounded-full bg-slate-800">
            <SliderRange class="absolute h-full bg-slate-200" />
        </SliderTrack>
        <SliderThumb
            v-for="(_, idx) in thumbValues"
            :key="idx"
            class="block h-4 w-4 rounded-full border border-slate-200 bg-slate-50 shadow transition-colors focus-visible:outline-none focus-visible:ring-2 focus-visible:ring-slate-300 disabled:pointer-events-none"
        />
    </SliderRoot>
</template>
