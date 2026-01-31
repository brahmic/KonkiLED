export class ApiError extends Error {
    constructor(code, message, options = {}) {
        super(message);
        this.name = "ApiError";
        this.code = code;
        this.status = options.status ?? null;
        this.retryable = options.retryable ?? false;
        this.cause = options.cause ?? null;
    }
}

export function normalize_error(err) {
    if (err instanceof ApiError) {
        return {
            code: err.code,
            message: err.message,
            retryable: err.retryable,
            status: err.status,
        };
    }
    return {
        code: "unknown",
        message: err instanceof Error ? err.message : String(err),
        retryable: false,
        status: null,
    };
}

export function is_retryable_status(status) {
    if (status == null) return false;
    return status === 408 || status === 429 || status >= 500;
}
