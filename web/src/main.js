import { createApp } from "vue";
import { createPinia } from "pinia";
import { createRouter, createWebHashHistory } from "vue-router";
import App from "./App.vue";
import { create_api } from "./api/index.js";
import { provide_api } from "./api/provider.js";
import "@unocss/reset/tailwind.css";
import "./app.css";
import "uno.css";
import { routes } from "./router/index.js";

const app = createApp(App);
app.use(createPinia());
app.use(
    createRouter({
        history: createWebHashHistory(),
        routes,
    })
);
provide_api(app, create_api({ base_url: "" }));
app.mount("#app");
