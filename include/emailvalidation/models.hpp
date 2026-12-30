// The API's answers as plain structs, in the API's field order. A field that can be null is a std::optional.
//
// to_json() gives a value back under the API's own names, null kept; from_json() reads one, ignoring fields it does not
// know and keeping words it does not know as they are.
#ifndef EMAILVALIDATION_MODELS_HPP
#define EMAILVALIDATION_MODELS_HPP

#include "json.hpp"
#include "vocabulary.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace emailvalidation {

namespace detail {

inline std::string text(const Json &j, std::string_view name) { return j[name].as_string().value_or(std::string()); }
inline std::int64_t number(const Json &j, std::string_view name) { return j[name].as_int().value_or(0); }

} // namespace detail

/** Numbers by status, exactly the ones the API sent (a status added later included). */
class StatusCounts {
public:
  /** The count of one status; 0 when the API sent none. */
  std::int64_t operator[](std::string_view status_word) const noexcept {
    for (const auto &item : items_) {
      if (item.first == status_word) {
        return item.second;
      }
    }
    return 0;
  }
  const std::vector<std::pair<std::string, std::int64_t>> &items() const noexcept { return items_; }

  Json to_json() const {
    Json::Object out;
    for (const auto &item : items_) {
      out.emplace_back(item.first, item.second);
    }
    return Json(std::move(out));
  }
  static StatusCounts from_json(const Json &j) {
    StatusCounts out;
    for (const auto &member : j.members()) {
      if (const auto n = member.second.as_int()) {
        out.items_.emplace_back(member.first, *n);
      }
    }
    return out;
  }

private:
  std::vector<std::pair<std::string, std::int64_t>> items_;
};

/** The answer to one address. */
struct ValidationResult {
  /** The address as the API normalised it. */
  std::string email;
  /** valid, invalid, catch_all, unknown or disposable (STATUSES). */
  std::string status;
  /** Why (REASONS). */
  std::string reason;
  /** send, send_with_caution, remove or retry_later (ACTIONS). */
  std::string action;
  std::optional<std::string> account;
  std::optional<std::string> domain;
  /** The address the person may have meant. */
  std::optional<std::string> did_you_mean;
  std::optional<bool> free_email;
  std::optional<bool> role_account;
  std::optional<bool> disposable;
  std::optional<bool> catch_all_domain;
  std::optional<bool> mx_found;
  std::optional<std::string> mx_record;
  std::optional<std::string> smtp_provider;
  std::optional<std::int64_t> domain_age_days;
  /** When this result was produced: a result that was used again can be up to 12 months old. */
  std::string processed_at;
  /** 0 or 1. */
  std::int64_t credits_used = 0;
  std::string request_id;

  Json to_json() const {
    return Json(Json::Object{{"email", email},
                             {"status", status},
                             {"reason", reason},
                             {"action", action},
                             {"account", account},
                             {"domain", domain},
                             {"did_you_mean", did_you_mean},
                             {"free_email", free_email},
                             {"role_account", role_account},
                             {"disposable", disposable},
                             {"catch_all_domain", catch_all_domain},
                             {"mx_found", mx_found},
                             {"mx_record", mx_record},
                             {"smtp_provider", smtp_provider},
                             {"domain_age_days", domain_age_days},
                             {"processed_at", processed_at},
                             {"credits_used", credits_used},
                             {"request_id", request_id}});
  }
  static ValidationResult from_json(const Json &j) {
    ValidationResult r;
    r.email = detail::text(j, "email");
    r.status = detail::text(j, "status");
    r.reason = detail::text(j, "reason");
    r.action = detail::text(j, "action");
    r.account = j["account"].as_string();
    r.domain = j["domain"].as_string();
    r.did_you_mean = j["did_you_mean"].as_string();
    r.free_email = j["free_email"].as_bool();
    r.role_account = j["role_account"].as_bool();
    r.disposable = j["disposable"].as_bool();
    r.catch_all_domain = j["catch_all_domain"].as_bool();
    r.mx_found = j["mx_found"].as_bool();
    r.mx_record = j["mx_record"].as_string();
    r.smtp_provider = j["smtp_provider"].as_string();
    r.domain_age_days = j["domain_age_days"].as_int();
    r.processed_at = detail::text(j, "processed_at");
    r.credits_used = detail::number(j, "credits_used");
    r.request_id = detail::text(j, "request_id");
    return r;
  }
};

struct CreditLot {
  std::int64_t remaining = 0;
  std::string expires_at;
};

struct Credits {
  std::int64_t balance = 0;
  std::int64_t debt = 0;
  std::int64_t pending = 0;
  /** The lot that expires first comes first. */
  std::vector<CreditLot> lots;

  Json to_json() const {
    Json::Array list;
    for (const CreditLot &lot : lots) {
      list.emplace_back(Json::Object{{"remaining", lot.remaining}, {"expires_at", lot.expires_at}});
    }
    return Json(Json::Object{{"balance", balance}, {"debt", debt}, {"pending", pending}, {"lots", std::move(list)}});
  }
  static Credits from_json(const Json &j) {
    Credits c;
    c.balance = detail::number(j, "balance");
    c.debt = detail::number(j, "debt");
    c.pending = detail::number(j, "pending");
    for (const Json &lot : j["lots"].items()) {
      c.lots.push_back(CreditLot{detail::number(lot, "remaining"), detail::text(lot, "expires_at")});
    }
    return c;
  }
};

struct UsageDay {
  std::string date;
  std::int64_t credits_used = 0;
  /** Approximate. */
  StatusCounts by_status;
};

struct UsageKey {
  std::string key_id;
  /** Nothing for a deleted key. */
  std::optional<std::string> name;
  std::optional<std::string> last4;
  std::int64_t credits_used = 0;
};

/** Credits used: `days` is filled when grouped by day (the default), `keys` when grouped by key. */
struct Usage {
  std::string from;
  std::string to;
  std::string group_by;
  std::int64_t credits_used = 0;
  StatusCounts by_status;
  std::vector<UsageDay> days;
  std::vector<UsageKey> keys;

  Json to_json() const {
    Json::Array items;
    for (const UsageDay &d : days) {
      items.emplace_back(
          Json::Object{{"date", d.date}, {"credits_used", d.credits_used}, {"by_status", d.by_status.to_json()}});
    }
    for (const UsageKey &k : keys) {
      items.emplace_back(Json::Object{
          {"key_id", k.key_id}, {"name", k.name}, {"last4", k.last4}, {"credits_used", k.credits_used}});
    }
    return Json(Json::Object{
        {"from", from},
        {"to", to},
        {"group_by", group_by},
        {"totals", Json::Object{{"credits_used", credits_used}, {"by_status", by_status.to_json()}}},
        {"items", std::move(items)}});
  }
  static Usage from_json(const Json &j) {
    Usage u;
    u.from = detail::text(j, "from");
    u.to = detail::text(j, "to");
    u.group_by = detail::text(j, "group_by");
    u.credits_used = detail::number(j["totals"], "credits_used");
    u.by_status = StatusCounts::from_json(j["totals"]["by_status"]);
    for (const Json &item : j["items"].items()) {
      if (u.group_by == "key") {
        u.keys.push_back(UsageKey{detail::text(item, "key_id"), item["name"].as_string(), item["last4"].as_string(),
                                  detail::number(item, "credits_used")});
      } else {
        u.days.push_back(UsageDay{detail::text(item, "date"), detail::number(item, "credits_used"),
                                  StatusCounts::from_json(item["by_status"])});
      }
    }
    return u;
  }
};

/** The state of the service: operational, degraded or outage, as a whole and by part. */
struct ServiceStatus {
  std::string status;
  std::string website;
  std::string api;
  std::string bulk;
  std::string sign_in;
  std::string payments;
  std::string support;
  std::string updated_at;

  Json to_json() const {
    return Json(Json::Object{{"status", status},
                             {"components", Json::Object{{"website", website},
                                                         {"api", api},
                                                         {"bulk", bulk},
                                                         {"sign_in", sign_in},
                                                         {"payments", payments},
                                                         {"support", support}}},
                             {"updated_at", updated_at}});
  }
  static ServiceStatus from_json(const Json &j) {
    const Json &c = j["components"];
    return ServiceStatus{detail::text(j, "status"),   detail::text(c, "website"),  detail::text(c, "api"),
                         detail::text(c, "bulk"),     detail::text(c, "sign_in"),  detail::text(c, "payments"),
                         detail::text(c, "support"),  detail::text(j, "updated_at")};
  }
};

/** A bulk job. */
struct BulkJob {
  std::string id;
  /** BULK_JOB_STATUSES. */
  std::string status;
  std::optional<std::string> filename;
  /** This one and the next four: nothing while the job is analyzed. */
  std::optional<std::int64_t> total_rows;
  std::optional<std::int64_t> unique_emails;
  std::optional<std::int64_t> duplicates;
  std::optional<std::int64_t> syntax_invalid;
  std::optional<std::int64_t> local_answered;
  std::int64_t processed = 0;
  std::int64_t credits_reserved = 0;
  std::int64_t credits_charged = 0;
  StatusCounts counts;
  /** Why a job failed, or waits in ready. */
  std::optional<std::string> error_code;
  std::optional<std::string> webhook_endpoint_id;
  std::string created_at;
  std::optional<std::string> started_at;
  std::optional<std::string> finished_at;
  std::string expires_at;

  /** completed, failed, cancelled or expired: the job will not change again. */
  bool ended() const noexcept { return is_terminal_job_status(status); }

  Json to_json() const {
    return Json(Json::Object{{"id", id},
                             {"status", status},
                             {"filename", filename},
                             {"total_rows", total_rows},
                             {"unique_emails", unique_emails},
                             {"duplicates", duplicates},
                             {"syntax_invalid", syntax_invalid},
                             {"local_answered", local_answered},
                             {"processed", processed},
                             {"credits_reserved", credits_reserved},
                             {"credits_charged", credits_charged},
                             {"counts", counts.to_json()},
                             {"error_code", error_code},
                             {"webhook_endpoint_id", webhook_endpoint_id},
                             {"created_at", created_at},
                             {"started_at", started_at},
                             {"finished_at", finished_at},
                             {"expires_at", expires_at}});
  }
  static BulkJob from_json(const Json &j) {
    BulkJob b;
    b.id = detail::text(j, "id");
    b.status = detail::text(j, "status");
    b.filename = j["filename"].as_string();
    b.total_rows = j["total_rows"].as_int();
    b.unique_emails = j["unique_emails"].as_int();
    b.duplicates = j["duplicates"].as_int();
    b.syntax_invalid = j["syntax_invalid"].as_int();
    b.local_answered = j["local_answered"].as_int();
    b.processed = detail::number(j, "processed");
    b.credits_reserved = detail::number(j, "credits_reserved");
    b.credits_charged = detail::number(j, "credits_charged");
    b.counts = StatusCounts::from_json(j["counts"]);
    b.error_code = j["error_code"].as_string();
    b.webhook_endpoint_id = j["webhook_endpoint_id"].as_string();
    b.created_at = detail::text(j, "created_at");
    b.started_at = j["started_at"].as_string();
    b.finished_at = j["finished_at"].as_string();
    b.expires_at = detail::text(j, "expires_at");
    return b;
  }
};

} // namespace emailvalidation

#endif // EMAILVALIDATION_MODELS_HPP
