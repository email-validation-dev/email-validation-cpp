// The seam between the SDK and HTTP: implement Transport to use your own HTTP client, or to test without a network.
#ifndef EMAILVALIDATION_TRANSPORT_HPP
#define EMAILVALIDATION_TRANSPORT_HPP

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace emailvalidation {

/** Seconds, with fractions; any std::chrono duration converts to it. */
using Seconds = std::chrono::duration<double>;

using Header = std::pair<std::string, std::string>;

/** Cancels calls from any thread. Copies share one state, and a cancelled token stays cancelled. */
class CancelToken {
public:
  void cancel() noexcept { state_->store(true); }
  bool cancelled() const noexcept { return state_->load(); }

private:
  std::shared_ptr<std::atomic<bool>> state_ = std::make_shared<std::atomic<bool>>(false);
};

/** One attempt to send. Its headers hold the key and its body the address: never log them (describe() does not). */
struct Request {
  std::string method;
  /** Absolute, with its query. */
  std::string url;
  std::vector<Header> headers;
  /** Whether there is a body; without one, send no Content-Type. */
  bool has_body = false;
  /** The same bytes on every attempt, alive until the answer's body is closed. Send them with a Content-Length. */
  std::string_view body;
  /**
   * transfer false: the bound on the whole attempt, reading the answer included. transfer true: the longest time
   * without a byte moving, while connecting, sending, waiting for the answer and during each read.
   */
  Seconds timeout{30};
  bool transfer = false;
  /** Added to the bound while a body is sent and its answer awaited: what is in the send buffer still has to leave. */
  Seconds drain{0};
  std::optional<CancelToken> cancel;

  bool cancelled() const noexcept { return cancel && cancel->cancelled(); }
  std::string describe() const { return "Request{" + method + " " + url + ", headers and body hidden}"; }
};

/** Thrown by a transport when no answer arrived, or the answer stopped before its end. */
class TransportError : public std::runtime_error {
public:
  enum class Kind { connection, timeout, aborted };
  explicit TransportError(Kind kind, const std::string &message = "no answer")
      : std::runtime_error(message), kind_(kind) {}
  Kind kind() const noexcept { return kind_; }

private:
  Kind kind_;
};

/** An answer's body. Its destructor closes it, also before its end. */
class BodyReader {
public:
  BodyReader() = default;
  BodyReader(const BodyReader &) = delete;
  BodyReader &operator=(const BodyReader &) = delete;
  virtual ~BodyReader() = default;
  /** Reads at most size bytes; 0 at the end. Throws TransportError. */
  virtual std::size_t read(char *buffer, std::size_t size) = 0;
};

/** A body that is already in memory. */
class StringBody : public BodyReader {
public:
  explicit StringBody(std::string text) : text_(std::move(text)) {}
  std::size_t read(char *buffer, std::size_t size) override {
    const std::size_t n = text_.copy(buffer, size, at_);
    at_ += n;
    return n;
  }

private:
  std::string text_;
  std::size_t at_ = 0;
};

struct Response {
  int status = 0;
  std::vector<Header> headers;
  /** May be null: no body. */
  std::unique_ptr<BodyReader> body;
};

/**
 * Sends one attempt; the client does the retries. A transport never follows a redirect (it returns the 3xx), never
 * sends a request again by itself, sends every request that is not a GET on a fresh connection that is not used again,
 * closes a connection whose answer was not read to its end, and keeps to the request's timeout and cancel token: the
 * SDK cannot interrupt a function that does not return. It is called from several threads when the client is shared.
 */
class Transport {
public:
  Transport() = default;
  Transport(const Transport &) = delete;
  Transport &operator=(const Transport &) = delete;
  virtual ~Transport() = default;
  virtual Response send(const Request &request) = 0;
};

} // namespace emailvalidation

#endif // EMAILVALIDATION_TRANSPORT_HPP
