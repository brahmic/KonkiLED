import { ApiError, is_retryable_status } from "../utils/errors.js";

const DEFAULT_TIMEOUT_MS = 5000;

function build_url(base_url, path) {
    if (path.startsWith("http://") || path.startsWith("https://")) {
        return path;
    }
    const base = base_url.endsWith("/") ? base_url.slice(0, -1) : base_url;
    const suffix = path.startsWith("/") ? path : `/${path}`;
    return `${base}${suffix}`;
}

async function parse_json_safe(response) {
    try {
        return await response.json();
    } catch (err) {
        throw new ApiError("invalid_response", "Invalid JSON response", {
            status: response.status,
            retryable: is_retryable_status(response.status),
            cause: err,
        });
    }
}

export class ApiClient {
    constructor(options = {}) {
        this.base_url = options.base_url ?? "";
        this.timeout_ms = options.timeout_ms ?? DEFAULT_TIMEOUT_MS;
        this.default_headers = options.headers ?? {};
    }

    resolve(path) {
        return build_url(this.base_url, path);
    }

    async request(path, options = {}) {
        const method = options.method ?? "GET";
        const headers = { ...this.default_headers, ...(options.headers ?? {}) };
        const timeout_ms = options.timeout_ms ?? this.timeout_ms;
        const controller = new AbortController();

        let body = options.body ?? null;
        if (body != null && typeof body === "object") {
            body = JSON.stringify(body);
            if (!headers["Content-Type"]) {
                headers["Content-Type"] = "application/json";
            }
        }

        const timeout_id = setTimeout(() => controller.abort(), timeout_ms);
        let response;
        try {
            response = await fetch(this.resolve(path), {
                method,
                headers,
                body,
                signal: controller.signal,
            });
        } catch (err) {
            const code = err?.name === "AbortError" ? "timeout" : "network";
            throw new ApiError(code, "Network request failed", {
                retryable: true,
                cause: err,
            });
        } finally {
            clearTimeout(timeout_id);
        }

        const payload = await parse_json_safe(response);
        if (payload?.status === "error") {
            const code = payload?.error?.code ?? "server_error";
            const message = payload?.error?.message ?? "Server error";
            throw new ApiError(code, message, {
                status: response.status,
                retryable: is_retryable_status(response.status),
            });
        }

        if (!response.ok) {
            throw new ApiError("http_error", "HTTP error", {
                status: response.status,
                retryable: is_retryable_status(response.status),
            });
        }

        return {
            status: payload?.status ?? "ok",
            meta: payload?.meta ?? null,
            data: payload?.data ?? null,
        };
    }
}
