import { defineStore } from "pinia";
import { normalize_error } from "../utils/errors.js";

const PENDING_MODE_TIMEOUT_MS = 2000;
const PENDING_POLL_INTERVAL_MS = 300;
let pending_timer_id = null;

export const use_settings_store = defineStore("settings", {
    state: () => ({
        status: "idle",
        data: null,
        error: null,
        schema_status: "idle",
        schema: null,
        schema_error: null,
        pending_mode: null,
        pending_expires_at: 0,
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
        set_pending_mode(mode) {
            this.pending_mode = mode;
            this.pending_expires_at = Date.now() + PENDING_MODE_TIMEOUT_MS;
        },
        clear_pending_mode() {
            this.pending_mode = null;
            this.pending_expires_at = 0;
        },
        schedule_pending_check(api) {
            if (!this.pending_mode) return;
            if (Date.now() >= this.pending_expires_at) {
                this.clear_pending_mode();
                return;
            }
            if (pending_timer_id) return;
            pending_timer_id = setTimeout(async () => {
                pending_timer_id = null;
                await this.load_state(api);
                this.schedule_pending_check(api);
            }, PENDING_POLL_INTERVAL_MS);
        },
        set_schema(schema) {
            this.schema = schema;
        },
        set_schema_status(status) {
            this.schema_status = status;
        },
        set_schema_error(err) {
            this.schema_error = normalize_error(err);
        },
        async load_state(api) {
            this.set_status("loading");
            this.clear_error();
            try {
                const data = await api.state.get_state();
                const now = Date.now();
                let next_data = data;
                if (this.pending_mode) {
                    if (data?.active_mode === this.pending_mode) {
                        this.clear_pending_mode();
                    } else if (now < this.pending_expires_at) {
                        next_data = {
                            ...data,
                            active_mode: this.pending_mode,
                        };
                    } else {
                        this.clear_pending_mode();
                    }
                }
                this.set_data(next_data);
                this.set_status("ready");
            } catch (err) {
                this.set_error(err);
                this.set_status("error");
            }
        },
        async load_schema(api) {
            if (this.schema_status === "loading") return;
            this.set_schema_status("loading");
            this.schema_error = null;
            try {
                const schema = await api.schema.get_schema();
                this.set_schema(schema);
                this.set_schema_status("ready");
            } catch (err) {
                this.set_schema_error(err);
                this.set_schema_status("error");
            }
        },
        async set_mode(api, mode) {
            this.clear_error();
            try {
                this.set_pending_mode(mode);
                if (this.data) {
                    this.data = { ...this.data, active_mode: mode };
                }
                await api.settings.set_mode(mode);
                await this.load_state(api);
                this.schedule_pending_check(api);
            } catch (err) {
                this.set_error(err);
                this.clear_pending_mode();
            }
        },
    },
});
