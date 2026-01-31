<template>
    <div
        class="card-fallback rounded-xl border border-slate-800 bg-slate-950 text-slate-100 shadow"
        v-bind="$attrs"
    >
        <slot />
    </div>
</template>
