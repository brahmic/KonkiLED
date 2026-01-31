import {
    commit_settings,
    get_schema,
    get_state,
    set_mode,
    update_settings,
} from "./state.js";

function ok_response(data) {
    return {
        status: "ok",
        error: null,
        meta: data?.meta ?? null,
        data: data?.data ?? data,
    };
}

export default [
    {
        url: "/api/schema",
        method: "get",
        response: () => get_schema(),
    },
    {
        url: "/api/state",
        method: "get",
        response: () => get_state(),
    },
    {
        url: "/api/mode",
        method: "post",
        response: ({ body }) => {
            if (body?.mode) {
                set_mode(body.mode);
            }
            return ok_response({ ok: true });
        },
    },
    {
        url: "/api/settings",
        method: "post",
        response: ({ body }) => {
            update_settings(body?.target, body?.values);
            return ok_response({ ok: true, applied: true, persist: "debounced" });
        },
    },
    {
        url: "/api/action",
        method: "post",
        response: ({ body }) => {
            if (body?.name === "settings_commit") {
                commit_settings(body.scope);
            }
            return ok_response({ ok: true });
        },
    },
];
