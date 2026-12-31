// The options of a client and of a call, and what every operation goes through: the request, its retries, its errors.
#ifndef EMAILVALIDATION_CORE_HPP
#define EMAILVALIDATION_CORE_HPP

#include "errors.hpp"
#include "json.hpp"
#include "transport.hpp"
#include "vocabulary.hpp"
#include "webhooks.hpp"
#ifndef EMAILVALIDATION_NO_CURL
#include "curl_transport.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace emailvalidation {

struct ClientOptions {
  /** https:// only (plain http:// to localhost, 127.0.0.1 or [::1], for tests). EU_BASE_URL keeps data in the EU. */
  std::string base_url{DEFAULT_BASE_URL};
  /** The bound on each attempt; for file uploads and results the longest time without a byte moving. */
  Seconds timeout{30};
  /** Attempts after the first one, for answers that are never charged, and for a GET or a list without an answer. */
  int max_retries = 2;
  /** The longest single wait before a retry; an answer that asks for more is thrown to you. */
  Seconds max_retry_wait{10};
  /** Your own HTTP client; the built-in one when empty. */
  std::shared_ptr<Transport> transport;
  /** For tests: called in place of a real wait. */
  std::function<void(Seconds)> sleep;
  /** For tests: the clock, in seconds since 1970. */
  std::function<double()> now;
};

/** Options that every call takes. */
struct CallOptions {
  /** In place of the client's timeout, for this call. */
  std::optional<Seconds> request_timeout;
  std::optional<CancelToken> cancel;
};

namespace detail {

inline bool usable(Seconds s) noexcept { return std::isfinite(s.count()) && s.count() > 0; }

/** Visible ASCII, as every key is. */
inline bool valid_key(std::string_view key) {
  return !key.empty() && std::all_of(key.begin(), key.end(), [](char c) { return c >= '!' && c <= '~'; });
}

/** A host, percent-decoded, has a character that is neither a dot nor a colon, and no space or control character. */
inline bool names_host(std::string_view host) {
  const auto hex = [](char c) {
    const std::size_t at = std::string_view("0123456789abcdef").find(lower(c));
    return at == std::string_view::npos ? -1 : static_cast<int>(at);
  };
  bool named = false;
  for (std::size_t i = 0; i < host.size(); i++) {
    int c = static_cast<unsigned char>(host[i]);
    if (c == '%') {
      if (host.size() - i < 3 || hex(host[i + 1]) < 0 || hex(host[i + 2]) < 0) {
        return false;
      }
      c = hex(host[i + 1]) * 16 + hex(host[i + 2]);
      i += 2;
    }
    if (c <= 0x20 || c == 0x7F) {
      return false;
    }
    named = named || (c != '.' && c != ':');
  }
  return named;
}

inline bool valid_base_url(std::string_view url) {
  const auto control = [](char c) { return static_cast<unsigned char>(c) <= 0x20 || c == 0x7F; };
  if (std::any_of(url.begin(), url.end(), control)) {
    return false;
  }
  const bool secure = url.substr(0, 8) == "https://";
  if (!secure && url.substr(0, 7) != "http://") {
    return false;
  }
  url.remove_prefix(secure ? 8 : 7);
  if (!secure) {
    // plain http only to this machine: exactly one of three hosts, then a port, a path or nothing
    bool local = false;
    for (const std::string_view host : {"localhost", "127.0.0.1", "[::1]"}) {
      if (url.substr(0, host.size()) == host) {
        std::string_view rest = url.substr(host.size());
        if (!rest.empty() && rest.front() == ':') {
          rest.remove_prefix(1);
          const std::size_t end = std::min(rest.find('/'), rest.size());
          local = all_digits(rest.substr(0, end));
        } else {
          local = rest.empty() || rest.front() == '/';
        }
        break;
      }
    }
    if (!local) {
      return false;
    }
  }
  std::string_view authority = url.substr(0, url.find_first_of("/\\?#"));
  const std::size_t at = authority.rfind('@');
  if (at != std::string_view::npos) {
    authority.remove_prefix(at + 1);
  }
  if (!authority.empty() && authority.front() == '[') {
    const std::size_t end = authority.find(']');
    return end != std::string_view::npos && names_host(authority.substr(1, end - 1));
  }
  return names_host(authority.substr(0, authority.find(':')));
}

inline std::int64_t days_from_civil(std::int64_t y, std::int64_t m, std::int64_t d) noexcept {
  y -= m <= 2 ? 1 : 0;
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const std::int64_t yoe = y - era * 400;
  const std::int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

/** An HTTP date in any of its three forms (RFC 9110 §5.6.7), in seconds since 1970. */
inline std::optional<std::int64_t> parse_http_date(std::string_view s) {
  static constexpr std::string_view MONTHS = "JanFebMarAprMayJunJulAugSepOctNovDec";
  static constexpr std::string_view DAYS[] = {"Monday", "Tuesday",  "Wednesday", "Thursday",
                                              "Friday", "Saturday", "Sunday"};
  // reads the text against a pattern: Y, N (the month's name), D, h, m and s are fields, the rest stands for itself
  const auto read = [&s](std::string_view pattern) -> std::optional<std::int64_t> {
    if (s.size() != pattern.size()) {
      return std::nullopt;
    }
    std::int64_t year = 0;
    std::int64_t day = 0;
    std::int64_t hour = 0;
    std::int64_t minute = 0;
    std::int64_t second = 0;
    std::string month;
    for (std::size_t i = 0; i < s.size(); i++) {
      if (pattern[i] == 'N') {
        month += s[i];
        continue;
      }
      std::int64_t *field = pattern[i] == 'Y'   ? &year
                            : pattern[i] == 'D' ? &day
                            : pattern[i] == 'h' ? &hour
                            : pattern[i] == 'm' ? &minute
                            : pattern[i] == 's' ? &second
                                                : nullptr;
      if (field == nullptr) {
        if (s[i] != pattern[i]) {
          return std::nullopt;
        }
      } else if (s[i] >= '0' && s[i] <= '9') {
        *field = *field * 10 + (s[i] - '0');
      } else {
        return std::nullopt;
      }
    }
    if (pattern.find("YYYY") == std::string_view::npos) {
      year += year < 69 ? 2000 : 1900;
    }
    const std::size_t at = MONTHS.find(month);
    if (month.size() != 3 || at == std::string_view::npos || at % 3 != 0) {
      return std::nullopt;
    }
    const auto m = static_cast<std::int64_t>(at / 3 + 1);
    const std::int64_t next = m == 12 ? days_from_civil(year + 1, 1, 1) : days_from_civil(year, m + 1, 1);
    const std::int64_t first = days_from_civil(year, m, 1);
    if (day < 1 || day > next - first || hour > 23 || minute > 59 || second > 59) {
      return std::nullopt;
    }
    return (first + day - 1) * 86400 + hour * 3600 + minute * 60 + second;
  };
  for (const std::string_view day : DAYS) {
    const std::string_view brief = day.substr(0, 3);
    if (s.substr(0, day.size()) == day) {
      s.remove_prefix(day.size());
      return read(", DD-NNN-YY hh:mm:ss GMT"); // RFC 850
    }
    if (s.substr(0, 3) == brief) {
      s.remove_prefix(3);
      if (!s.empty() && s.front() == ',') {
        return read(", DD NNN YYYY hh:mm:ss GMT");
      }
      const auto padded = read(" NNN  D hh:mm:ss YYYY"); // asctime, which has no zone: UTC
      return padded ? padded : read(" NNN DD hh:mm:ss YYYY");
    }
  }
  return std::nullopt;
}

/** Retry-After: digits, or an HTTP date; anything else is nothing. */
inline std::optional<std::int64_t> parse_retry_after(std::string_view value, double now) {
  while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
    value.remove_prefix(1);
  }
  while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
    value.remove_suffix(1);
  }
  if (all_digits(value)) {
    const std::int64_t most = std::numeric_limits<std::int64_t>::max();
    std::int64_t seconds = 0;
    for (const char c : value) {
      const int digit = c - '0';
      if (seconds > (most - digit) / 10) {
        return most; // longer than any wait the client accepts
      }
      seconds = seconds * 10 + digit;
    }
    return seconds;
  }
  if (const auto at = parse_http_date(value)) {
    return std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(static_cast<double>(*at) - now)));
  }
  return std::nullopt;
}

inline std::string percent_encode(std::string_view text) {
  static constexpr char hex[] = "0123456789ABCDEF";
  std::string out;
  for (const char ch : text) {
    const auto c = static_cast<unsigned char>(ch);
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
        c == '_' || c == '~') {
      out += ch;
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 0xF];
    }
  }
  return out;
}

/** One operation, before it is sent. */
struct Call {
  std::string method;
  /** The path, then its query. */
  std::string target;
  bool has_body = false;
  std::string_view body;
  std::string content_type;
  std::string accept = "application/json";
  std::string range;
  /** Bounded by idle time rather than as a whole. */
  bool transfer = false;
  /** An error status the caller wants to see as an answer (416, for a download that is already complete). */
  int pass_status = 0;
  /** Bulk::create's Idempotency-Key, on every attempt: sending the request again makes no second job. */
  std::string idempotency_key;

  void query(std::string_view name, const std::optional<std::string> &value) {
    if (value) {
      target += target.find('?') == std::string::npos ? '?' : '&';
      target += percent_encode(name) + "=" + percent_encode(*value);
    }
  }
  void query(std::string_view name, const std::optional<bool> &value) {
    if (value) {
      query(name, std::optional<std::string>(*value ? "true" : "false"));
    }
  }
};

/** An open answer. Reading keeps to the error family, and an answer that failed once keeps failing. */
class Answer {
public:
  Answer(Response response, std::optional<CancelToken> cancel)
      : response_(std::move(response)), cancel_(std::move(cancel)) {}

  int status() const noexcept { return response_.status; }
  std::optional<std::string> header(std::string_view name) const {
    for (const Header &h : response_.headers) {
      if (same_name(h.first, name)) {
        return h.second;
      }
    }
    return std::nullopt;
  }

  std::size_t read(char *buffer, std::size_t size) {
    if (failed_) {
      throw_failure();
    }
    if (!response_.body || size == 0) {
      return 0;
    }
    if (cancel_ && cancel_->cancelled()) {
      failed_ = TransportError::Kind::aborted;
      throw_failure();
    }
    try {
      const std::size_t n = response_.body->read(buffer, size);
      if (n == 0) {
        response_.body.reset();
      }
      return n;
    } catch (const TransportError &e) {
      failed_ = cancel_ && cancel_->cancelled() ? TransportError::Kind::aborted : e.kind();
    } catch (const std::bad_alloc &) {
      throw;
    } catch (const std::exception &) {
      failed_ = TransportError::Kind::connection;
    }
    throw_failure();
  }

  /** Closes the body unread: a refused answer can be a whole file. */
  void close() noexcept { response_.body.reset(); }

private:
  [[noreturn]] void throw_failure() const {
    switch (*failed_) {
    case TransportError::Kind::aborted:
      throw aborted();
    case TransportError::Kind::timeout:
      throw timed_out();
    case TransportError::Kind::connection:
      break;
    }
    throw unreachable();
  }

  Response response_;
  std::optional<CancelToken> cancel_;
  std::optional<TransportError::Kind> failed_;
};

/** What a client and its copies share. */
class Core {
public:
  using Clock = std::chrono::steady_clock;

  Core(std::string api_key, ClientOptions options) : options_(std::move(options)) {
    if (!valid_key(api_key)) {
      wipe(api_key);
      throw std::invalid_argument("An API key is required (visible ASCII characters, no whitespace).");
    }
    authorization_ = "Bearer " + api_key;
    wipe(api_key);
    if (!valid_base_url(options_.base_url)) {
      throw std::invalid_argument("The base URL must be an https URL (plain http only to localhost).");
    }
    while (options_.base_url.back() == '/') {
      options_.base_url.pop_back();
    }
    if (!usable(options_.timeout)) {
      throw std::invalid_argument("The timeout must be a positive number of seconds.");
    }
    options_.max_retries = std::max(options_.max_retries, 0);
    if (!(options_.max_retry_wait.count() > 0)) {
      options_.max_retry_wait = Seconds(0);
    }
    if (!options_.transport) {
#ifdef EMAILVALIDATION_NO_CURL
      throw std::invalid_argument("This build has no built-in transport: pass one in ClientOptions::transport.");
#else
      options_.transport = std::make_shared<CurlTransport>();
#endif
    }
  }
  Core(const Core &) = delete;
  Core &operator=(const Core &) = delete;
  ~Core() { wipe(authorization_); }

  std::string describe() const {
    return "Client{base_url: \"" + options_.base_url + "\", api_key: [redacted]}";
  }

  /** Sends a call and returns its open 2xx answer. */
  Answer open(const Call &call, const CallOptions &call_options) const {
    return run(call, call_options, [](Answer answer, Clock::time_point) { return answer; });
  }

  /** Sends a call and decodes its JSON answer. */
  template <class Model> Model json(const Call &call, const CallOptions &call_options) const {
    // read inside the attempt: a body that stops before its end is an attempt without an answer
    return run(call, call_options, [&call](Answer answer, Clock::time_point deadline) {
      const std::string text = read_all(answer, JSON_LIMIT, call.transfer ? std::nullopt : std::optional(deadline));
      const std::optional<Json> body = Json::parse(text);
      if (!body || !body->is_object()) {
        throw Error(unexpected(answer, "The API answered with something other than JSON."));
      }
      return Model::from_json(*body);
    });
  }

  /** The error of an answer that is not a 2xx, from the first part of its body. */
  [[noreturn]] void throw_answer(Answer &answer, std::optional<Clock::time_point> deadline) const {
    const std::optional<Json> body = Json::parse(read_all(answer, ERROR_LIMIT, deadline, true));
    ErrorInfo info = unexpected(answer, "Unexpected HTTP " + std::to_string(answer.status()) + " from the API.");
    if (const auto wait = answer.header("Retry-After")) {
      info.retry_after = parse_retry_after(*wait, now());
    }
    if (body) {
      const Json &error = (*body)["error"];
      const auto code = error["code"].as_string();
      if (code && contains(ERROR_CODES, *code)) {
        info.code = *code;
        const auto message = error["message"].as_string();
        info.message = message && !quotes_request(*message) ? *message : *code;
        if (auto id = error["request_id"].as_string(); id && !quotes_request(*id)) {
          info.request_id = std::move(id);
        }
      }
    }
    throw_for_status(std::move(info));
  }

  /** Refuses a 2xx that is not CSV, unread: a proxy's web page must never be taken for the results file. */
  static void only_csv(const Answer &answer) {
    std::string type = answer.header("Content-Type").value_or("");
    type.erase(std::min(type.find(';'), type.size()));
    type.erase(0, std::min(type.find_first_not_of(" \t"), type.size()));
    type.erase(type.find_last_not_of(" \t") + 1);
    for (char &c : type) {
      c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
    }
    if (type == CSV) {
      return;
    }
    if (type.empty()) {
      type = "no content type";
    } else if (type != "text/html" && type != "text/plain" && type != "application/json") {
      type = "another type"; // a stranger's text is not quoted
    }
    throw Error(unexpected(answer, "The API answered with something other than CSV (HTTP " +
                                       std::to_string(answer.status()) + ", " + type + ")."));
  }

  static ErrorInfo unexpected(const Answer &answer, std::string message) {
    return ErrorInfo{answer.status(), std::string(error_code::unexpected_response), std::move(message),
                     answer.header("X-Request-Id"), std::nullopt};
  }

  /** Waits; a cancelled token ends the wait. */
  void pause(Seconds wait, const std::optional<CancelToken> &cancel) const {
    const auto check = [&cancel] {
      if (cancel && cancel->cancelled()) {
        throw aborted();
      }
    };
    check();
    if (options_.sleep) {
      options_.sleep(wait);
    } else {
      const Clock::time_point start = Clock::now();
      for (Seconds left = wait; left.count() > 0; left = wait - Seconds(Clock::now() - start)) {
        std::this_thread::sleep_for(std::min(left, Seconds(0.02)));
        check();
      }
    }
    check();
  }

  double now() const {
    return options_.now ? options_.now() : Seconds(std::chrono::system_clock::now().time_since_epoch()).count();
  }
  /** For the deadline of a wait: a clock nobody sets back. */
  double wait_clock() const { return options_.now ? options_.now() : Seconds(Clock::now().time_since_epoch()).count(); }

private:
  /** The media type of a results file, and the Accept header that asks for one. */
  static constexpr std::string_view CSV = "text/csv";
  static constexpr std::size_t JSON_LIMIT = std::size_t{2} << 20;
  static constexpr std::size_t ERROR_LIMIT = std::size_t{64} << 10;

  static std::string read_all(Answer &answer, std::size_t limit, std::optional<Clock::time_point> deadline,
                              bool first_part = false) {
    std::string out;
    char piece[16384];
    bool late = false;
    for (;;) {
      const std::size_t n = answer.read(piece, sizeof piece);
      if (n == 0) {
        return out; // an answer that has arrived whole is never thrown away
      }
      if (late) {
        throw timed_out(); // an answer that trickles in cannot keep the attempt alive
      }
      late = deadline && Clock::now() >= *deadline;
      out.append(piece, n);
      if (out.size() > limit) {
        if (first_part) {
          return out;
        }
        throw Error(unexpected(answer, "The answer is larger than any this call can have."));
      }
    }
  }

  /** 4 MiB at 128 KiB/s at most: what may sit in the send buffer after the last byte was handed over. */
  static Seconds drain(std::size_t body) noexcept {
    return Seconds(static_cast<double>(std::min(body, std::size_t{4} << 20)) / (128.0 * 1024));
  }

  Seconds backoff(int attempt) const {
    const double base = std::min(8.0, 0.5 * std::pow(2.0, attempt));
    thread_local std::minstd_rand random{std::random_device{}()};
    return Seconds(base / 2 + std::uniform_real_distribution<double>(0, base / 2)(random));
  }

  template <class Use>
  auto run(const Call &call, const CallOptions &call_options, Use use) const
      -> decltype(use(std::declval<Answer>(), Clock::time_point())) {
    const Seconds timeout = call_options.request_timeout.value_or(options_.timeout);
    if (!usable(timeout)) {
      throw std::invalid_argument("The request timeout must be a positive number of seconds.");
    }
    for (const char c : call.range) {
      if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
        throw std::invalid_argument("The range must be a header value such as bytes=0-1048575.");
      }
    }
    Request request;
    request.method = call.method;
    request.url = options_.base_url + call.target;
    request.headers = {{"Authorization", authorization_},
                       {"Accept", call.accept},
                       {"User-Agent", "email-validation-cpp/" + std::string(VERSION)}};
    if (call.has_body) {
      request.headers.emplace_back("Content-Type", call.content_type);
    }
    if (!call.range.empty()) {
      request.headers.emplace_back("Range", call.range);
    }
    if (!call.idempotency_key.empty()) {
      request.headers.emplace_back("Idempotency-Key", call.idempotency_key);
    }
    request.has_body = call.has_body;
    request.body = call.body;
    request.timeout = timeout;
    request.transfer = call.transfer;
    request.drain = call.has_body ? drain(call.body.size()) : Seconds(0);
    request.cancel = call_options.cancel;
    for (int attempt = 0;; attempt++) {
      if (request.cancelled()) {
        throw aborted();
      }
      const bool last = attempt >= options_.max_retries;
      const Clock::time_point deadline =
          Clock::now() + std::chrono::duration_cast<Clock::duration>(
                             std::min(timeout + request.drain, Seconds(1e9))); // a clock's range is not endless
      std::optional<Seconds> wait;
      try {
        Response response = send(request);
        // a header that quotes the key or an address is dropped: a request id goes into errors
        response.headers.erase(std::remove_if(response.headers.begin(), response.headers.end(),
                                              [this](const Header &h) { return quotes_request(h.second); }),
                               response.headers.end());
        Answer answer(std::move(response), call_options.cancel);
        const int status = answer.status();
        if (status >= 200 && status < 300 && call.accept == CSV) {
          only_csv(answer);
        }
        if ((status >= 200 && status < 300) || (call.pass_status != 0 && status == call.pass_status)) {
          return use(std::move(answer), deadline);
        }
        throw_answer(answer, call.transfer ? std::nullopt : std::optional(deadline));
      } catch (const ConnectionError &e) {
        // only a GET, or a list with its key, is sent again without an answer: anything else may already have been
        // charged or applied
        if (e.code() == error_code::aborted || (call.method != "GET" && call.idempotency_key.empty()) || last) {
          throw;
        }
        wait = backoff(attempt);
      } catch (const Error &e) {
        // a 409 with Retry-After: the first upload with this key is still being stored
        const bool arriving = !call.idempotency_key.empty() && e.status() == 409 && e.retry_after();
        // these two are never charged
        // one of a proxy or gateway does not say whether the API got the request: like no answer
        const bool ours =
            e.code() != error_code::unexpected_response && e.request_id() && e.request_id()->rfind("req_", 0) == 0;
        const bool repeatable = ours || call.method == "GET" || !call.idempotency_key.empty();
        const bool busy =
            (e.status() == 429 || e.status() == 503) && e.code() != error_code::key_daily_cap && repeatable;
        if ((!arriving && !busy) || last) {
          throw;
        }
        wait = e.retry_after() ? Seconds(static_cast<double>(*e.retry_after())) : backoff(attempt);
        if (*wait > options_.max_retry_wait) {
          throw;
        }
      }
      pause(*wait, call_options.cancel);
    }
  }

  /** Whether a text holds 12 characters of the key in a row, a shorter key as a whole, or an address (an @, or the
   * %40 a URL has for it): a proxy in front of the API can repeat the request, and an error's text ends in logs. */
  bool quotes_request(std::string_view text) const {
    if (text.find('@') != std::string_view::npos || text.find("%40") != std::string_view::npos) {
      return true;
    }
    const std::string_view key = std::string_view(authorization_).substr(std::string_view("Bearer ").size());
    const std::size_t run = std::min<std::size_t>(key.size(), 12);
    for (std::size_t i = 0; i + run <= key.size(); i++) {
      if (text.find(key.substr(i, run)) != std::string_view::npos) {
        return true;
      }
    }
    return false;
  }

  Response send(const Request &request) const {
    TransportError::Kind kind = TransportError::Kind::connection;
    try {
      return options_.transport->send(request);
    } catch (const TransportError &e) {
      kind = e.kind();
    } catch (const std::bad_alloc &) {
      throw;
    } catch (const std::exception &) { // a transport's own error can quote the request, the key included: dropped
    }
    if (kind == TransportError::Kind::aborted || request.cancelled()) {
      throw aborted();
    }
    throw kind == TransportError::Kind::timeout ? timed_out() : unreachable();
  }

  ClientOptions options_;
  std::string authorization_;
};

} // namespace detail

} // namespace emailvalidation

#endif // EMAILVALIDATION_CORE_HPP
