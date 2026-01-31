import { ApiError } from "../utils/errors.js";

export class SchemaService {
    constructor(client) {
        this.client = client;
    }

    async get_schema() {
        const response = await this.client.request("/api/schema");
        return response.data;
    }
}

export class StateService {
    constructor(client) {
        this.client = client;
    }

    async get_state() {
        const response = await this.client.request("/api/state");
        return response.data;
    }
}

export class SettingsService {
    constructor(client) {
        this.client = client;
    }

    async set_mode(mode) {
        const response = await this.client.request("/api/mode", {
            method: "POST",
            body: { mode },
        });
        return response.data;
    }

    async update_settings(target, values) {
        if (!target || !values) {
            throw new ApiError("invalid_input", "target and values are required");
        }
        const response = await this.client.request("/api/settings", {
            method: "POST",
            body: { target, values },
        });
        return response.data;
    }

    async commit_settings(scope = "system") {
        const response = await this.client.request("/api/action", {
            method: "POST",
            body: { name: "settings_commit", scope },
        });
        return response.data;
    }

    async action(name, payload = {}) {
        const response = await this.client.request("/api/action", {
            method: "POST",
            body: { name, ...payload },
        });
        return response.data;
    }
}

export class TelemetryService {
    constructor(client) {
        this.client = client;
    }

    open_sse({ on_message, on_error } = {}) {
        const url = this.client.resolve("/api/telemetry/stream");
        const source = new EventSource(url);

        source.onmessage = (event) => {
            if (!on_message) return;
            try {
                const parsed = JSON.parse(event.data);
                on_message(parsed);
            } catch (err) {
                on_error?.(err);
            }
        };

        source.onerror = (err) => {
            on_error?.(err);
        };

        return {
            close() {
                source.close();
            },
        };
    }
}
