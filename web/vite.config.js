import { defineConfig } from "vite";
import vue from "@vitejs/plugin-vue";
import UnoCSS from "unocss/vite";
import { viteMockServe } from "vite-plugin-mock";

export default defineConfig(({ command }) => ({
    base: "./",
    plugins: [
        vue(),
        UnoCSS(),
        viteMockServe({
            mockPath: "mock",
            localEnabled: command === "serve",
            watchFiles: true,
        }),
    ],
}));
