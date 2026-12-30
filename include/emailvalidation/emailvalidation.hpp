// The official C++ SDK of the email-validation.org API: header-only C++17, this one include.
//
//   emailvalidation::Client client(std::getenv("EV_API_KEY"));
//   auto result = client.validate("accepted@sandbox.email-validation.org");
//   // result.status == "valid", result.action == "send"
//
// Docs: https://email-validation.org/docs/sdks/cpp/
#ifndef EMAILVALIDATION_HPP
#define EMAILVALIDATION_HPP

#include "bulk.hpp"
#include "core.hpp"
#include "errors.hpp"
#include "json.hpp"
#include "models.hpp"
#include "transport.hpp"
#include "vocabulary.hpp"
#include "webhooks.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace emailvalidation {

struct ValidateOptions {
  /** The IP address the person gave you the address from. */
  std::optional<std::string> ip_address;
  /** Seconds the API may spend, 5 to 15 (its own default is 10). Keep the client's timeout a few seconds above it. */
  std::optional<int> timeout;
  /** true: check again, also when the address was checked in the last 12 months. */
  std::optional<bool> fresh;
};

struct UsageOptions {
  /** YYYY-MM-DD, UTC. */
  std::optional<std::string> from;
  std::optional<std::string> to;
  /** "day" (the default) or "key". */
  std::optional<std::string> group_by;
};

/**
 * A client of the API. Make one and share it: every call may run on any thread, and copies share its connections.
 * The key is a secret: keep it on a server, never in a program you hand out.
 */
class Client {
public:
  explicit Client(std::string api_key, ClientOptions options = {})
      : core_(std::make_shared<const detail::Core>(std::move(api_key), std::move(options))) {}
  /** For std::getenv: a null pointer is a missing key. */
  explicit Client(const char *api_key, ClientOptions options = {})
      : Client(api_key != nullptr ? std::string(api_key) : std::string(), std::move(options)) {}

  /** Checks one address, sent in the body of a POST and never in a URL. */
  ValidationResult validate(std::string_view email, const ValidateOptions &options = {},
                            const CallOptions &call = {}) const {
    std::string body = "{\"email\":";
    Json::write_string(body, email);
    if (options.ip_address) {
      body += ",\"ip_address\":";
      Json::write_string(body, *options.ip_address);
    }
    if (options.timeout) {
      body += ",\"timeout\":" + std::to_string(*options.timeout);
    }
    if (options.fresh) {
      body += *options.fresh ? ",\"fresh\":true" : ",\"fresh\":false";
    }
    body += '}';
    detail::Call request;
    request.method = "POST";
    request.target = "/v1/validate";
    request.has_body = true;
    request.body = body;
    request.content_type = "application/json";
    return core_->json<ValidationResult>(request, call);
  }

  Credits credits(const CallOptions &call = {}) const { return get<Credits>("/v1/credits", call); }

  /** Credits used, by day or by key. Without `from` and `to` the API picks the latest days. */
  Usage usage(const UsageOptions &options = {}, const CallOptions &call = {}) const {
    detail::Call request;
    request.method = "GET";
    request.target = "/v1/usage";
    request.query("from", options.from);
    request.query("to", options.to);
    request.query("group_by", options.group_by);
    return core_->json<Usage>(request, call);
  }

  /** Whether the service is working; costs nothing. */
  ServiceStatus status(const CallOptions &call = {}) const { return get<ServiceStatus>("/v1/status", call); }

  Bulk bulk() const { return Bulk(core_); }

  /** The client in words, without its key. */
  std::string describe() const { return core_->describe(); }

private:
  template <class Model> Model get(const char *target, const CallOptions &call) const {
    detail::Call request;
    request.method = "GET";
    request.target = target;
    return core_->json<Model>(request, call);
  }

  std::shared_ptr<const detail::Core> core_;
};

} // namespace emailvalidation

#endif // EMAILVALIDATION_HPP
