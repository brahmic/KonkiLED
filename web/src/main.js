import { createApp } from "vue";
import { createPinia } from "pinia";
import App from "./App.vue";
import { create_api } from "./api/index.js";
import { provide_api } from "./api/provider.js";
import "./app.css";
import "uno.css";

const app = createApp(App);
app.use(createPinia());
provide_api(app, create_api({ base_url: "" }));
app.mount("#app");
