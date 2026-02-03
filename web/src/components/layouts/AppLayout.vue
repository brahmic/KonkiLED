<template>
    <main
        class="min-h-screen bg-slate-950 text-slate-100"
        style="background-image: url('/bg.jpg'); background-size: cover; background-position: center;"
    >
        <div class="min-h-screen bg-slate-950/70">
            <div class="mx-auto max-w-3xl px-2 py-10">
                <slot />
            </div>
        </div>
    </main>
</template>
