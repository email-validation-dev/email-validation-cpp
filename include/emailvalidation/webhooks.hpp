// Webhook signatures (the Standard Webhooks scheme): HMAC-SHA256 over "<id>.<timestamp>.<raw body>".
#ifndef EMAILVALIDATION_WEBHOOKS_HPP
#define EMAILVALIDATION_WEBHOOKS_HPP

#include "errors.hpp"
#include "json.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace emailvalidation {

/** How far a delivery's timestamp may be from now. */
inline constexpr std::chrono::seconds DEFAULT_WEBHOOK_TOLERANCE{300};

namespace detail {

/** Overwrites memory that held a secret; the compiler may not drop it. */
inline void wipe(void *memory, std::size_t size) noexcept {
  volatile unsigned char *p = static_cast<unsigned char *>(memory);
  while (size-- > 0) {
    *p++ = 0;
  }
}
inline void wipe(std::string &s) noexcept { wipe(s.data(), s.size()); }

/** SHA-256 (FIPS 180-4). */
class Sha256 {
public:
  using Digest = std::array<unsigned char, 32>;

  void update(std::string_view data) noexcept {
    total_ += data.size();
    for (const char c : data) {
      block_[used_++] = static_cast<unsigned char>(c);
      if (used_ == block_.size()) {
        compress();
        used_ = 0;
      }
    }
  }

  Digest finish() noexcept {
    const std::uint64_t bits = total_ * 8;
    update(std::string_view("\x80", 1));
    while (used_ != 56) {
      update(std::string_view("\0", 1));
    }
    for (unsigned i = 0; i < 8; i++) {
      block_[56 + i] = static_cast<unsigned char>(bits >> (56 - 8 * i));
    }
    compress();
    Digest out{};
    for (std::size_t i = 0; i < 32; i++) {
      out[i] = static_cast<unsigned char>(h_[i / 4] >> (24 - 8 * (i % 4)));
    }
    wipe(block_.data(), block_.size());
    return out;
  }

private:
  static std::uint32_t rotate(std::uint32_t x, unsigned n) noexcept { return (x >> n) | (x << (32 - n)); }

  void compress() noexcept {
    static constexpr std::array<std::uint32_t, 64> K = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16; i++) {
      w[i] = static_cast<std::uint32_t>(block_[4 * i]) << 24 | static_cast<std::uint32_t>(block_[4 * i + 1]) << 16 |
             static_cast<std::uint32_t>(block_[4 * i + 2]) << 8 | static_cast<std::uint32_t>(block_[4 * i + 3]);
    }
    for (std::size_t i = 16; i < 64; i++) {
      const std::uint32_t s0 = rotate(w[i - 15], 7) ^ rotate(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const std::uint32_t s1 = rotate(w[i - 2], 17) ^ rotate(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    std::array<std::uint32_t, 8> v = h_;
    for (std::size_t i = 0; i < 64; i++) {
      const std::uint32_t s1 = rotate(v[4], 6) ^ rotate(v[4], 11) ^ rotate(v[4], 25);
      const std::uint32_t t1 = v[7] + s1 + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
      const std::uint32_t s0 = rotate(v[0], 2) ^ rotate(v[0], 13) ^ rotate(v[0], 22);
      const std::uint32_t t2 = s0 + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
    }
    for (std::size_t i = 0; i < 8; i++) {
      h_[i] += v[i];
    }
    wipe(w.data(), sizeof w);
  }

  std::array<std::uint32_t, 8> h_ = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::array<unsigned char, 64> block_{};
  std::size_t used_ = 0;
  std::uint64_t total_ = 0;
};

/** HMAC-SHA256 (RFC 2104) of the parts, one after the other. */
inline Sha256::Digest hmac_sha256(std::string_view key, const std::vector<std::string_view> &parts) {
  std::string block(64, '\0');
  if (key.size() > block.size()) {
    Sha256 hashed;
    hashed.update(key);
    const Sha256::Digest d = hashed.finish();
    std::memcpy(block.data(), d.data(), d.size());
  } else if (!key.empty()) {
    std::memcpy(block.data(), key.data(), key.size());
  }
  const auto pad = [&block](unsigned char x) {
    std::string out = block;
    for (char &c : out) {
      c = static_cast<char>(static_cast<unsigned char>(c) ^ x);
    }
    return out;
  };
  std::string inner_pad = pad(0x36);
  std::string outer_pad = pad(0x5c);
  Sha256 inner;
  inner.update(inner_pad);
  for (const std::string_view part : parts) {
    inner.update(part);
  }
  const Sha256::Digest d = inner.finish();
  Sha256 outer;
  outer.update(outer_pad);
  outer.update(std::string_view(reinterpret_cast<const char *>(d.data()), d.size()));
  wipe(block);
  wipe(inner_pad);
  wipe(outer_pad);
  return outer.finish();
}

/** Compares in constant time (the lengths are no secret). */
inline bool same_bytes(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  volatile unsigned char difference = 0;
  for (std::size_t i = 0; i < a.size(); i++) {
    difference = static_cast<unsigned char>(difference | (a[i] ^ b[i]));
  }
  return difference == 0;
}

inline constexpr std::string_view BASE64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/** Strict base64 (RFC 4648 section 4): its alphabet only, padding required, no whitespace. */
inline std::optional<std::string> base64_decode(std::string_view in) {
  if (in.size() % 4 != 0) {
    return std::nullopt;
  }
  std::size_t padding = 0;
  while (padding < 2 && padding < in.size() && in[in.size() - 1 - padding] == '=') {
    padding++;
  }
  std::string out;
  std::uint32_t bits = 0;
  for (std::size_t i = 0; i < in.size(); i++) {
    std::size_t value = 0;
    if (i < in.size() - padding) {
      value = BASE64.find(in[i]);
      if (value == std::string_view::npos) {
        return std::nullopt;
      }
    }
    bits = bits << 6 | static_cast<std::uint32_t>(value);
    if (i % 4 == 3) {
      out += static_cast<char>(bits >> 16 & 0xFF);
      out += static_cast<char>(bits >> 8 & 0xFF);
      out += static_cast<char>(bits & 0xFF);
      bits = 0;
    }
  }
  out.resize(out.size() - padding);
  return out;
}

inline std::string base64_encode(std::string_view in) {
  std::string out;
  for (std::size_t i = 0; i < in.size(); i += 3) {
    const auto byte = [&in, i](std::size_t k) {
      return i + k < in.size() ? static_cast<std::uint32_t>(static_cast<unsigned char>(in[i + k])) : 0U;
    };
    const std::uint32_t bits = byte(0) << 16 | byte(1) << 8 | byte(2);
    out += BASE64[bits >> 18 & 0x3F];
    out += BASE64[bits >> 12 & 0x3F];
    out += i + 1 < in.size() ? BASE64[bits >> 6 & 0x3F] : '=';
    out += i + 2 < in.size() ? BASE64[bits & 0x3F] : '=';
  }
  return out;
}

inline char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

/** ASCII letters in any case. */
inline bool same_name(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); i++) {
    if (lower(a[i]) != lower(b[i])) {
      return false;
    }
  }
  return true;
}

inline bool all_digits(std::string_view s) noexcept {
  return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos;
}

} // namespace detail

/**
 * A request's headers, from any collection of names and values: a std::map<std::string, std::string>, a
 * std::multimap, a std::vector of pairs, or a map whose values are lists of strings. Names in any case.
 */
class WebhookHeaders {
public:
  WebhookHeaders(std::initializer_list<std::pair<std::string, std::string>> headers) : headers_(headers) {}
  template <class Collection,
            class = std::enable_if_t<!std::is_same_v<std::decay_t<Collection>, WebhookHeaders>>>
  WebhookHeaders(const Collection &headers) {
    for (const auto &header : headers) {
      add(std::string(header.first), header.second);
    }
  }

  /** Every value of a name, joined with one space. */
  std::string joined(std::string_view name) const {
    std::string out;
    bool first = true;
    for (const auto &header : headers_) {
      if (detail::same_name(header.first, name)) {
        if (!first) {
          out += ' ';
        }
        first = false;
        out += header.second;
      }
    }
    return out;
  }

private:
  template <class Value> void add(const std::string &name, const Value &value) {
    if constexpr (std::is_convertible_v<const Value &, std::string_view>) {
      headers_.emplace_back(name, std::string(std::string_view(value)));
    } else {
      for (const auto &one : value) {
        headers_.emplace_back(name, std::string(one));
      }
    }
  }

  std::vector<std::pair<std::string, std::string>> headers_;
};

struct WebhookOptions {
  std::chrono::seconds tolerance = DEFAULT_WEBHOOK_TOLERANCE;
  /** For tests: the time to compare with, in seconds since 1970 (unset: the clock). */
  std::optional<std::int64_t> now;
};

/** A verified delivery. */
struct WebhookEvent {
  /** WEBHOOK_EVENTS; empty when the body has none. */
  std::string type;
  std::string timestamp;
  /** What the event says: for bulk.completed and bulk.failed `job_id`, `status`, `counts` and the like. */
  Json data;
  /** The whole body. */
  Json body;
};

namespace detail {

inline std::string webhook_key(std::string_view secret) {
  if (secret.empty()) {
    throw WebhookVerificationError("Missing webhook secret.");
  }
  if (secret.substr(0, 6) == "whsec_") {
    secret.remove_prefix(6);
  }
  std::optional<std::string> key = base64_decode(secret);
  if (!key || key->empty()) {
    throw WebhookVerificationError("The webhook secret is not valid (expected whsec_ followed by base64).");
  }
  return *std::move(key);
}

inline std::string webhook_mac(std::string_view secret, std::string_view id, std::string_view timestamp,
                               std::string_view payload) {
  std::string key = webhook_key(secret);
  const Sha256::Digest d = hmac_sha256(key, {id, ".", timestamp, ".", payload});
  wipe(key);
  return std::string(reinterpret_cast<const char *>(d.data()), d.size());
}

} // namespace detail

/**
 * Checks that a delivery is genuine and recent, and returns its event; throws WebhookVerificationError otherwise.
 * payload is the raw request body, read before any JSON parsing; secret is the endpoint's (whsec_...).
 */
inline WebhookEvent verify_webhook(std::string_view payload, const WebhookHeaders &headers, std::string_view secret,
                                   const WebhookOptions &options = {}) {
  const std::string id = headers.joined("webhook-id");
  const std::string timestamp = headers.joined("webhook-timestamp");
  const std::string signatures = headers.joined("webhook-signature");
  if (id.empty() || timestamp.empty() || signatures.empty()) {
    throw WebhookVerificationError("Missing webhook headers.");
  }
  if (timestamp.size() > 12 || !detail::all_digits(timestamp)) {
    throw WebhookVerificationError("Invalid webhook timestamp.");
  }
  const std::int64_t sent = std::stoll(timestamp);
  const std::int64_t now = options.now.value_or(
      std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
  if ((now > sent ? now - sent : sent - now) > options.tolerance.count()) {
    throw WebhookVerificationError("Webhook timestamp is outside the allowed tolerance.");
  }
  const std::string expected = detail::webhook_mac(secret, id, timestamp, payload);
  bool matched = false;
  std::string_view rest = signatures;
  while (!rest.empty() && !matched) {
    const std::size_t end = rest.find_first_of(" \t\r\n\v\f");
    std::string_view entry = rest.substr(0, end);
    rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
    if (!entry.empty() && entry.back() == ',') {
      entry.remove_suffix(1); // a server that joined repeated header lines with ", "
    }
    if (entry.substr(0, 3) == "v1,") {
      const std::optional<std::string> given = detail::base64_decode(entry.substr(3));
      matched = given && detail::same_bytes(*given, expected);
    }
  }
  if (!matched) {
    throw WebhookVerificationError("No webhook signature matched.");
  }
  std::optional<Json> body = Json::parse(payload);
  if (!body || !body->is_object()) {
    throw WebhookVerificationError("The webhook body is not JSON.");
  }
  WebhookEvent event;
  event.type = (*body)["type"].as_string().value_or(std::string());
  event.timestamp = (*body)["timestamp"].as_string().value_or(std::string());
  event.data = (*body)["data"];
  event.body = *std::move(body);
  return event;
}

/** The webhook-signature value of a payload, for your own tests. */
inline std::string sign_webhook(std::string_view message_id, std::int64_t timestamp, std::string_view payload,
                                std::string_view secret) {
  return "v1," + detail::base64_encode(detail::webhook_mac(secret, message_id, std::to_string(timestamp), payload));
}

} // namespace emailvalidation

#endif // EMAILVALIDATION_WEBHOOKS_HPP
