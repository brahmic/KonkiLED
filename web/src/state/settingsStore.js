import { defineStore } from "pinia";
import { normalize_error } from "../utils/errors.js";

export const use_settings_store = defineStore("settings", {
    state: () => ({
        status: "idle",
        data: null,
        error: null,
    }),
    actions: {
        set_status(status) {
            this.status = status;
        },
        set_error(err) {
            this.error = normalize_error(err);
        },
        clear_error() {
            this.error = null;
        },
        set_data(data) {
            this.data = data;
        },
        async load_state(api) {
            this.set_status("loading");
            this.clear_error();
            try {
                const data = await api.state.get_state();
                this.set_data(data);
                this.set_status("ready");
            } catch (err) {
                this.set_error(err);
                this.set_status("error");
            }
        },
    },
});
