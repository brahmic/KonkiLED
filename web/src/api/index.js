import { ApiClient } from "./client.js";
import { SchemaService, SettingsService, StateService, TelemetryService } from "./services.js";

export function create_api(options = {}) {
    const client = new ApiClient(options);
    return {
        client,
        schema: new SchemaService(client),
        state: new StateService(client),
        settings: new SettingsService(client),
        telemetry: new TelemetryService(client),
    };
}
