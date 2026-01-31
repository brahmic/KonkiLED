import { inject } from "vue";

const API_SYMBOL = Symbol("api");

export function provide_api(app, api) {
    app.provide(API_SYMBOL, api);
}

export function use_api() {
    const api = inject(API_SYMBOL, null);
    if (!api) {
        throw new Error("API client is not provided");
    }
    return api;
}
