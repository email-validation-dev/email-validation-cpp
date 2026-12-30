// The errors: one family for every failed call, WebhookVerificationError for a delivery that is not genuine.
//
// A wrong argument (an empty key, an empty results filter) is a std::invalid_argument before anything is sent, and a
// file the download cannot use a std::filesystem::filesystem_error.
#ifndef EMAILVALIDATION_ERRORS_HPP
#define EMAILVALIDATION_ERRORS_HPP

#include "vocabulary.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace emailvalidation {

/** What every error of a call carries. */
struct ErrorInfo {
  /** The HTTP status; 0 when no answer arrived, or the call was refused before it was sent. */
  int status = 0;
  /** An API error code, or connection_error, timeout, unexpected_response or aborted. */
  std::string code;
  /** For people; it may change. Branch on the class or the code. */
  std::string message;
  std::optional<std::string> request_id;
  /** Whole seconds, when the answer said how long to wait. */
  std::optional<std::int64_t> retry_after;
};

/**
 * The base of every failed call; thrown itself for an answer that is not what the API sends. what() names the kind,
 * the status, the code and the request id, never the key or an address.
 */
class Error : public std::runtime_error {
public:
  explicit Error(ErrorInfo info) : Error("EmailValidationError", std::move(info)) {}

  const char *kind() const noexcept { return kind_; }
  int status() const noexcept { return info_.status; }
  const std::string &code() const noexcept { return info_.code; }
  const std::string &message() const noexcept { return info_.message; }
  const std::optional<std::string> &request_id() const noexcept { return info_.request_id; }
  const std::optional<std::int64_t> &retry_after() const noexcept { return info_.retry_after; }

protected:
  Error(const char *kind, ErrorInfo info)
      : std::runtime_error(describe(kind, info)), kind_(kind), info_(std::move(info)) {}

private:
  static std::string describe(const char *kind, const ErrorInfo &info) {
    std::string out(kind);
    out += " (status " + std::to_string(info.status) + ", code " + info.code;
    if (info.request_id) {
      out += ", request id " + *info.request_id;
    }
    return out + "): " + info.message;
  }

  const char *kind_;
  ErrorInfo info_;
};

/** 400, 411, 413 and other 4xx; status 0 for a malformed job id. */
class InvalidRequestError : public Error {
public:
  explicit InvalidRequestError(ErrorInfo info) : Error("InvalidRequestError", std::move(info)) {}
};
/** 401: a missing, wrong or revoked key. */
class AuthenticationError : public Error {
public:
  explicit AuthenticationError(ErrorInfo info) : Error("AuthenticationError", std::move(info)) {}
};
/** 402: not enough credits; nothing was charged. */
class InsufficientCreditsError : public Error {
public:
  explicit InsufficientCreditsError(ErrorInfo info) : Error("InsufficientCreditsError", std::move(info)) {}
};
/** 403: the key lacks the permission. */
class PermissionDeniedError : public Error {
public:
  explicit PermissionDeniedError(ErrorInfo info) : Error("PermissionDeniedError", std::move(info)) {}
};
/** 404 */
class NotFoundError : public Error {
public:
  explicit NotFoundError(ErrorInfo info) : Error("NotFoundError", std::move(info)) {}
};
/** 409: the job is not in a state that allows this. */
class ConflictError : public Error {
public:
  explicit ConflictError(ErrorInfo info) : Error("ConflictError", std::move(info)) {}
};
/** 429: see retry_after(). */
class RateLimitError : public Error {
public:
  explicit RateLimitError(ErrorInfo info) : Error("RateLimitError", std::move(info)) {}
};
/** 503: temporarily unavailable; nothing was charged. */
class ServiceUnavailableError : public Error {
public:
  explicit ServiceUnavailableError(ErrorInfo info) : Error("ServiceUnavailableError", std::move(info)) {}
};
/** 500, other 5xx, and a redirect (never followed). */
class ServerError : public Error {
public:
  explicit ServerError(ErrorInfo info) : Error("ServerError", std::move(info)) {}
};
/** No answer: code connection_error, timeout or aborted (cancelled). */
class ConnectionError : public Error {
public:
  explicit ConnectionError(ErrorInfo info) : Error("ConnectionError", std::move(info)) {}
};

/** A webhook delivery that is not genuine, too old or unreadable: answer it with a 400. */
class WebhookVerificationError : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

namespace detail {

/** Throws the error of an HTTP status. */
[[noreturn]] inline void throw_for_status(ErrorInfo info) {
  switch (info.status) {
  case 401:
    throw AuthenticationError(std::move(info));
  case 402:
    throw InsufficientCreditsError(std::move(info));
  case 403:
    throw PermissionDeniedError(std::move(info));
  case 404:
    throw NotFoundError(std::move(info));
  case 409:
    throw ConflictError(std::move(info));
  case 429:
    throw RateLimitError(std::move(info));
  case 503:
    throw ServiceUnavailableError(std::move(info));
  default:
    if (info.status >= 400 && info.status < 500) {
      throw InvalidRequestError(std::move(info));
    }
    throw ServerError(std::move(info));
  }
}

inline ConnectionError no_answer(std::string_view code, std::string message) {
  return ConnectionError(ErrorInfo{0, std::string(code), std::move(message), std::nullopt, std::nullopt});
}
inline ConnectionError aborted() { return no_answer(error_code::aborted, "The request was aborted."); }
inline ConnectionError timed_out() { return no_answer(error_code::timeout, "The request timed out."); }
inline ConnectionError unreachable() {
  return no_answer(error_code::connection_error, "The API could not be reached.");
}

} // namespace detail

} // namespace emailvalidation

#endif // EMAILVALIDATION_ERRORS_HPP
