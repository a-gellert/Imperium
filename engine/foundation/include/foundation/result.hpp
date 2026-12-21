#pragma once
// Result<T> / Status for explicit error handling without exceptions.

#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace sim::foundation {

// Codes required by the public session contract (architecture §4) plus the
// internal validation codes used by the modules and tools.
enum class ErrorCode : unsigned short {
    Ok = 0,
    // Session contract codes.
    StaleRevision,
    WrongPhase,
    InvalidReference,
    InsufficientResource,
    ContentMismatch,
    BufferTooSmall,
    InvariantFailed,
    RequestConflict,
    NoRetreatRoute,
    // General codes.
    InvalidArgument,
    NotFound,
    ParseError,
    ValidationFailed,
    Unsupported,
    Overflow,
    IoError,
};

inline const char* to_string(ErrorCode code) {
    switch (code) {
        case ErrorCode::Ok: return "OK";
        case ErrorCode::StaleRevision: return "STALE_REVISION";
        case ErrorCode::WrongPhase: return "WRONG_PHASE";
        case ErrorCode::InvalidReference: return "INVALID_REFERENCE";
        case ErrorCode::InsufficientResource: return "INSUFFICIENT_RESOURCE";
        case ErrorCode::ContentMismatch: return "CONTENT_MISMATCH";
        case ErrorCode::BufferTooSmall: return "BUFFER_TOO_SMALL";
        case ErrorCode::InvariantFailed: return "INVARIANT_FAILED";
        case ErrorCode::RequestConflict: return "REQUEST_CONFLICT";
        case ErrorCode::NoRetreatRoute: return "NO_RETREAT_ROUTE";
        case ErrorCode::InvalidArgument: return "INVALID_ARGUMENT";
        case ErrorCode::NotFound: return "NOT_FOUND";
        case ErrorCode::ParseError: return "PARSE_ERROR";
        case ErrorCode::ValidationFailed: return "VALIDATION_FAILED";
        case ErrorCode::Unsupported: return "UNSUPPORTED";
        case ErrorCode::Overflow: return "OVERFLOW";
        case ErrorCode::IoError: return "IO_ERROR";
    }
    return "UNKNOWN";
}

struct Error {
    ErrorCode code = ErrorCode::InvalidArgument;
    std::string field;   // Json pointer / field path / entity key where applicable
    std::string key;     // localisation key or symbolic reason
    std::string detail;  // human-readable detail for CLI diagnostics

    Error() = default;
    Error(ErrorCode c, std::string f, std::string k, std::string d = {})
        : code(c), field(std::move(f)), key(std::move(k)), detail(std::move(d)) {}
};

inline Error make_error(ErrorCode code, std::string field, std::string key, std::string detail = {}) {
    return Error{code, std::move(field), std::move(key), std::move(detail)};
}

template <typename T>
class Result {
public:
    Result(T value) : data_(std::move(value)) {}
    Result(Error error) : data_(std::move(error)) {}

    bool ok() const { return std::holds_alternative<T>(data_); }
    explicit operator bool() const { return ok(); }

    T& value() { return std::get<T>(data_); }
    const T& value() const { return std::get<T>(data_); }
    const Error& error() const { return std::get<Error>(data_); }

private:
    std::variant<T, Error> data_;
};

struct Status {
    std::optional<Error> error_;

    Status() = default;
    static Status success() { return Status{}; }
    static Status err(Error e) { return Status{std::move(e)}; }

    bool ok() const { return !error_.has_value(); }
    explicit operator bool() const { return ok(); }
    const Error& error() const { return *error_; }
};

}  // namespace sim::foundation
