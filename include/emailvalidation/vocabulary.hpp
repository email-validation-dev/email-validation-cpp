// The words of the email-validation.org API: statuses, reasons, actions and the other fixed lists.
//
// Every value is a plain string (std::string_view constants here, std::string in results), so a word the API adds later
// still reaches you as it is.
#ifndef EMAILVALIDATION_VOCABULARY_HPP
#define EMAILVALIDATION_VOCABULARY_HPP

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace emailvalidation {

/** The SDK's version, sent in the User-Agent header. */
inline constexpr std::string_view VERSION = "1.0.2";
inline constexpr std::string_view DEFAULT_BASE_URL = "https://api.email-validation.org";
/** EU data residency: the same API, validated and stored in the EU. */
inline constexpr std::string_view EU_BASE_URL = "https://api-eu.email-validation.org";
/** Addresses <reason>@SANDBOX_DOMAIN are free and answer that reason. */
inline constexpr std::string_view SANDBOX_DOMAIN = "sandbox.email-validation.org";

/** A result's status. */
namespace status {
inline constexpr std::string_view valid = "valid";
inline constexpr std::string_view invalid = "invalid";
inline constexpr std::string_view catch_all = "catch_all";
inline constexpr std::string_view unknown = "unknown";
inline constexpr std::string_view disposable = "disposable";
} // namespace status

inline constexpr std::array<std::string_view, 5> STATUSES = {
    "valid", "invalid", "catch_all", "unknown", "disposable",
};

/** Why a result has its status. */
namespace reason {
inline constexpr std::string_view accepted = "accepted";
inline constexpr std::string_view alias = "alias";
inline constexpr std::string_view normalized = "normalized";
inline constexpr std::string_view low_engagement = "low_engagement";
inline constexpr std::string_view high_engagement = "high_engagement";
inline constexpr std::string_view trusted_catch_all = "trusted_catch_all";
inline constexpr std::string_view ai_agent = "ai_agent";
inline constexpr std::string_view role_account = "role_account";
inline constexpr std::string_view abuse_linked = "abuse_linked";
inline constexpr std::string_view suppressed = "suppressed";
inline constexpr std::string_view trap_pattern = "trap_pattern";
inline constexpr std::string_view spamtrap = "spamtrap";
inline constexpr std::string_view complainer = "complainer";
inline constexpr std::string_view no_mailbox = "no_mailbox";
inline constexpr std::string_view no_inbound_mail = "no_inbound_mail";
inline constexpr std::string_view invalid_syntax = "invalid_syntax";
inline constexpr std::string_view likely_typo = "likely_typo";
inline constexpr std::string_view no_dns = "no_dns";
inline constexpr std::string_view mailbox_full = "mailbox_full";
inline constexpr std::string_view unroutable = "unroutable";
inline constexpr std::string_view unspecified = "unspecified";
inline constexpr std::string_view catch_all = "catch_all";
inline constexpr std::string_view role_catch_all = "role_catch_all";
inline constexpr std::string_view forwarding_domain = "forwarding_domain";
inline constexpr std::string_view disposable = "disposable";
inline constexpr std::string_view server_unavailable = "server_unavailable";
inline constexpr std::string_view temporary_error = "temporary_error";
inline constexpr std::string_view greylisted = "greylisted";
inline constexpr std::string_view anti_spam_block = "anti_spam_block";
inline constexpr std::string_view timeout = "timeout";
inline constexpr std::string_view internal_error = "internal_error";
} // namespace reason

/** Every reason, in the order of the statuses, `unknown` last. */
inline constexpr std::array<std::string_view, 31> REASONS = {
    "accepted", "alias", "normalized", "low_engagement", "high_engagement", "trusted_catch_all", "ai_agent",
    "role_account", "abuse_linked", "suppressed", "trap_pattern", "spamtrap", "complainer", "no_mailbox",
    "no_inbound_mail", "invalid_syntax", "likely_typo", "no_dns", "mailbox_full", "unroutable",
    "unspecified", "catch_all", "role_catch_all", "forwarding_domain", "disposable",
    "server_unavailable", "temporary_error", "greylisted", "anti_spam_block", "timeout",
    "internal_error",
};

/** What to do with an address. */
namespace action {
inline constexpr std::string_view send = "send";
inline constexpr std::string_view send_with_caution = "send_with_caution";
inline constexpr std::string_view remove = "remove";
inline constexpr std::string_view retry_later = "retry_later";
} // namespace action

inline constexpr std::array<std::string_view, 4> ACTIONS = {
    "send", "send_with_caution", "remove", "retry_later",
};

/** Where a bulk job stands. */
namespace job_status {
inline constexpr std::string_view analyzing = "analyzing";
inline constexpr std::string_view ready = "ready";
inline constexpr std::string_view queued = "queued";
inline constexpr std::string_view running = "running";
inline constexpr std::string_view cancelling = "cancelling";
inline constexpr std::string_view finalizing = "finalizing";
inline constexpr std::string_view completed = "completed";
inline constexpr std::string_view failed = "failed";
inline constexpr std::string_view cancelled = "cancelled";
inline constexpr std::string_view expired = "expired";
} // namespace job_status

inline constexpr std::array<std::string_view, 10> BULK_JOB_STATUSES = {
    "analyzing", "ready", "queued", "running", "cancelling", "finalizing", "completed", "failed", "cancelled",
    "expired",
};

/** A job in one of these never changes again. */
inline constexpr std::array<std::string_view, 4> TERMINAL_BULK_JOB_STATUSES = {
    "completed", "failed", "cancelled", "expired",
};

/** The mail provider behind an address's domain. */
inline constexpr std::array<std::string_view, 15> SMTP_PROVIDERS = {
    "google", "microsoft", "yahoo", "apple", "zoho", "proton", "fastmail", "gmx", "yandex", "mailru", "amazon",
    "mimecast", "proofpoint", "barracuda", "other",
};

/** Why a job failed, or waits in `ready`. */
inline constexpr std::array<std::string_view, 16> BULK_JOB_ERROR_CODES = {
    "invalid_csv", "too_many_rows", "empty_file", "email_column_not_found", "upload_missing", "pipeline_mismatch",
    "missing_results", "internal_error", "insufficient_credits", "upstream_capacity", "account_suspended",
    "billing_hold", "invalid_key", "forbidden_scope", "key_daily_cap", "upload_expired",
};

inline constexpr std::array<std::string_view, 5> WEBHOOK_EVENTS = {
    "bulk.completed", "bulk.failed", "credits.low", "credits.expiring", "webhook.test",
};

/** The API's error codes, then the client's own. */
namespace error_code {
inline constexpr std::string_view invalid_request = "invalid_request";
inline constexpr std::string_view unauthorized = "unauthorized";
inline constexpr std::string_view insufficient_credits = "insufficient_credits";
inline constexpr std::string_view forbidden = "forbidden";
inline constexpr std::string_view forbidden_origin = "forbidden_origin";
inline constexpr std::string_view not_found = "not_found";
inline constexpr std::string_view conflict = "conflict";
inline constexpr std::string_view length_required = "length_required";
inline constexpr std::string_view payload_too_large = "payload_too_large";
inline constexpr std::string_view rate_limited = "rate_limited";
inline constexpr std::string_view abuse_throttled = "abuse_throttled";
inline constexpr std::string_view key_daily_cap = "key_daily_cap";
inline constexpr std::string_view internal_error = "internal_error";
inline constexpr std::string_view service_unavailable = "service_unavailable";
inline constexpr std::string_view upstream_capacity = "upstream_capacity";
inline constexpr std::string_view connection_error = "connection_error";
inline constexpr std::string_view timeout = "timeout";
inline constexpr std::string_view unexpected_response = "unexpected_response";
inline constexpr std::string_view aborted = "aborted";
} // namespace error_code

inline constexpr std::array<std::string_view, 19> ALL_ERROR_CODES = {
    "invalid_request", "unauthorized", "insufficient_credits", "forbidden", "forbidden_origin", "not_found",
    "conflict", "length_required", "payload_too_large", "rate_limited", "abuse_throttled", "key_daily_cap",
    "internal_error", "service_unavailable", "upstream_capacity", "connection_error", "timeout",
    "unexpected_response", "aborted",
};

/** The API's own error codes, in the API's order. */
inline constexpr std::array<std::string_view, 15> ERROR_CODES = {
    "invalid_request", "unauthorized", "insufficient_credits", "forbidden", "forbidden_origin", "not_found",
    "conflict", "length_required", "payload_too_large", "rate_limited", "abuse_throttled", "key_daily_cap",
    "internal_error", "service_unavailable", "upstream_capacity",
};

namespace detail {

struct ReasonInfo {
  std::string_view reason;
  std::string_view status;
  std::string_view action;
};

inline constexpr std::array<ReasonInfo, 31> REASON_INFO = {{
    {"accepted", "valid", "send"},
    {"alias", "valid", "send"},
    {"normalized", "valid", "send"},
    {"low_engagement", "valid", "send_with_caution"},
    {"high_engagement", "valid", "send"},
    {"trusted_catch_all", "valid", "send"},
    {"ai_agent", "valid", "send_with_caution"},
    {"role_account", "valid", "send_with_caution"},
    {"abuse_linked", "valid", "remove"},
    {"suppressed", "valid", "remove"},
    {"trap_pattern", "valid", "remove"},
    {"spamtrap", "valid", "remove"},
    {"complainer", "valid", "remove"},
    {"no_mailbox", "invalid", "remove"},
    {"no_inbound_mail", "invalid", "remove"},
    {"invalid_syntax", "invalid", "remove"},
    {"likely_typo", "invalid", "remove"},
    {"no_dns", "invalid", "remove"},
    {"mailbox_full", "invalid", "remove"},
    {"unroutable", "invalid", "remove"},
    {"unspecified", "invalid", "remove"},
    {"catch_all", "catch_all", "send_with_caution"},
    {"role_catch_all", "catch_all", "send_with_caution"},
    {"forwarding_domain", "catch_all", "send_with_caution"},
    {"disposable", "disposable", "remove"},
    {"server_unavailable", "unknown", "retry_later"},
    {"temporary_error", "unknown", "retry_later"},
    {"greylisted", "unknown", "retry_later"},
    {"anti_spam_block", "unknown", "retry_later"},
    {"timeout", "unknown", "retry_later"},
    {"internal_error", "unknown", "retry_later"},
}};

template <std::size_t N>
constexpr bool contains(const std::array<std::string_view, N> &list, std::string_view word) noexcept {
  for (std::string_view w : list) {
    if (w == word) {
      return true;
    }
  }
  return false;
}

} // namespace detail

/** One of the five statuses. */
constexpr bool is_status(std::string_view word) noexcept { return detail::contains(STATUSES, word); }
/** A reason this version of the SDK knows. */
constexpr bool is_reason(std::string_view word) noexcept { return detail::contains(REASONS, word); }
/** completed, failed, cancelled or expired. */
constexpr bool is_terminal_job_status(std::string_view word) noexcept {
  return detail::contains(TERMINAL_BULK_JOB_STATUSES, word);
}

/** The status a reason belongs to; empty for a reason this SDK does not know. */
constexpr std::string_view reason_status(std::string_view word) noexcept {
  for (const detail::ReasonInfo &info : detail::REASON_INFO) {
    if (info.reason == word) {
      return info.status;
    }
  }
  return {};
}

/** The fixed action of a reason; empty for a reason this SDK does not know. */
constexpr std::string_view reason_action(std::string_view word) noexcept {
  for (const detail::ReasonInfo &info : detail::REASON_INFO) {
    if (info.reason == word) {
      return info.action;
    }
  }
  return {};
}

/** The reasons of one status, in the API's order (none for an unknown status). */
inline std::vector<std::string_view> reasons_of(std::string_view status_word) {
  std::vector<std::string_view> out;
  for (const detail::ReasonInfo &info : detail::REASON_INFO) {
    if (info.status == status_word) {
      out.push_back(info.reason);
    }
  }
  return out;
}

/** The free test address that answers this reason: "<reason>@sandbox.email-validation.org". */
inline std::string sandbox_address(std::string_view reason_word) {
  std::string out(reason_word);
  out += '@';
  out += SANDBOX_DOMAIN;
  return out;
}

} // namespace emailvalidation

#endif // EMAILVALIDATION_VOCABULARY_HPP
