// The built-in transport, on the system's libcurl (link with -lcurl). Define EMAILVALIDATION_NO_CURL to build the SDK
// without it and pass a transport of your own.
//
// It never follows a redirect, sends every request that is not a GET on a fresh connection that is not used again
// (libcurl would otherwise repeat a request whose old connection died), closes a connection whose answer was not read
// to its end, and reads an answer only as fast as the caller asks.
#ifndef EMAILVALIDATION_CURL_TRANSPORT_HPP
#define EMAILVALIDATION_CURL_TRANSPORT_HPP

#include "transport.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <utility>
#include <vector>

// The oldest libcurl. Releases before 8.24.0 have known vulnerabilities (https://curl.se/docs/security.html), so the
// build stops on one. An operating system's own libcurl often keeps an older number while its vendor puts the fixes
// in: define EMAILVALIDATION_CURL_VENDOR_PATCHED only for such a libcurl, with its vendor's security updates
// installed.
#define EMAILVALIDATION_CURL_MIN 0x081800     /* 8.24.0 */
#define EMAILVALIDATION_CURL_API_MIN 0x075500 /* 7.85.0: CURLOPT_PROTOCOLS_STR */
#if LIBCURL_VERSION_NUM < EMAILVALIDATION_CURL_API_MIN
#error "emailvalidation: libcurl 7.85.0 or later is needed (8.24.0 without EMAILVALIDATION_CURL_VENDOR_PATCHED)"
#elif LIBCURL_VERSION_NUM < EMAILVALIDATION_CURL_MIN && !defined(EMAILVALIDATION_CURL_VENDOR_PATCHED)
#error "emailvalidation: libcurl before 8.24.0 has known CVEs: update it, or see EMAILVALIDATION_CURL_VENDOR_PATCHED"
#endif

namespace emailvalidation {

namespace detail {

/** The program can load another libcurl than the one it was built with: the same floor again, at run time. */
inline void check_curl_version(unsigned int loaded) {
#ifdef EMAILVALIDATION_CURL_VENDOR_PATCHED
  const unsigned int oldest = EMAILVALIDATION_CURL_API_MIN;
#else
  const unsigned int oldest = EMAILVALIDATION_CURL_MIN;
#endif
  if (loaded < oldest) {
    const auto name = [](unsigned int v) {
      return std::to_string(v >> 16 & 0xFF) + "." + std::to_string(v >> 8 & 0xFF) + "." + std::to_string(v & 0xFF);
    };
    throw std::runtime_error("The libcurl loaded at run time (" + name(loaded) + ") is older than " + name(oldest) +
                             ", the oldest the built-in transport accepts.");
  }
}

/** Once per process; curl_global_init was not safe to call from several threads before libcurl 7.84. */
inline void init_curl() {
  static const CURLcode result = curl_global_init(CURL_GLOBAL_DEFAULT);
  if (result != CURLE_OK) {
    throw std::runtime_error("libcurl could not start.");
  }
  check_curl_version(curl_version_info(CURLVERSION_NOW)->version_num);
}

/** One libcurl handle and the multi handle it runs on. */
class CurlConnection {
public:
  CurlConnection() : multi_(curl_multi_init()), easy_(curl_easy_init()) {
    if (multi_ == nullptr || easy_ == nullptr) {
      close();
      throw std::bad_alloc();
    }
  }
  CurlConnection(CurlConnection &&other) noexcept
      : multi_(std::exchange(other.multi_, nullptr)), easy_(std::exchange(other.easy_, nullptr)) {}
  CurlConnection &operator=(CurlConnection &&) = delete;
  CurlConnection(const CurlConnection &) = delete;
  CurlConnection &operator=(const CurlConnection &) = delete;
  ~CurlConnection() { close(); }

  CURLM *multi() const noexcept { return multi_; }
  CURL *easy() const noexcept { return easy_; }

private:
  void close() noexcept {
    if (multi_ != nullptr && easy_ != nullptr) {
      curl_multi_remove_handle(multi_, easy_);
    }
    if (easy_ != nullptr) {
      curl_easy_cleanup(easy_);
    }
    if (multi_ != nullptr) {
      curl_multi_cleanup(multi_);
    }
    easy_ = nullptr;
    multi_ = nullptr;
  }

  CURLM *multi_;
  CURL *easy_;
};

/** The connections whose last GET ended cleanly, for the next one. */
class CurlPool {
public:
  std::unique_ptr<CurlConnection> take() {
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      if (!idle_.empty()) {
        std::unique_ptr<CurlConnection> c = std::move(idle_.back());
        idle_.pop_back();
        curl_easy_reset(c->easy());
        return c;
      }
    }
    return std::make_unique<CurlConnection>();
  }
  void give(std::unique_ptr<CurlConnection> c) {
    curl_multi_remove_handle(c->multi(), c->easy());
    const std::lock_guard<std::mutex> lock(mutex_);
    if (idle_.size() < 4) {
      idle_.push_back(std::move(c));
    }
  }

private:
  std::mutex mutex_;
  std::vector<std::unique_ptr<CurlConnection>> idle_;
};

/** One transfer: libcurl's callbacks, and the reader of its answer. */
class CurlTransfer final : public BodyReader {
public:
  using Clock = std::chrono::steady_clock;

  CurlTransfer(std::shared_ptr<CurlPool> pool, const Request &request)
      : pool_(std::move(pool)), connection_(pool_->take()), transfer_(request.transfer), timeout_(request.timeout),
        drain_(request.drain), cancel_(request.cancel), start_(Clock::now()), progress_(start_),
        get_(request.method == "GET") {}

  ~CurlTransfer() override {
    if (done_ && result_ == CURLE_OK && get_ && at_ == chunk_.size()) {
      try {
        pool_->give(std::move(connection_));
      } catch (...) { // no room for the list to grow: the connection is closed instead
      }
    }
    connection_.reset(); // before the header list and the callbacks' state go
    curl_slist_free_all(headers_);
  }

  /** Sends the request and waits for the answer's head. */
  void send(const Request &request, Response &response) {
    for (const Header &h : request.headers) {
      append(h.first + ": " + h.second);
    }
    append("Expect:"); // what libcurl would add by itself
    append("Transfer-Encoding:");
    if (!request.has_body) {
      append("Content-Type:");
    }
    set(CURLOPT_URL, request.url.c_str());
    set(CURLOPT_PROTOCOLS_STR, "http,https");
    set(CURLOPT_FOLLOWLOCATION, 0L); // the key stays with the API's own host
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_HTTPHEADER, headers_);
    set(CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    set(CURLOPT_HEADERFUNCTION, &CurlTransfer::on_header);
    set(CURLOPT_HEADERDATA, this);
    set(CURLOPT_WRITEFUNCTION, &CurlTransfer::on_write);
    set(CURLOPT_WRITEDATA, this);
    set(CURLOPT_XFERINFOFUNCTION, &CurlTransfer::on_progress);
    set(CURLOPT_XFERINFODATA, this);
    set(CURLOPT_NOPROGRESS, 0L);
    set(CURLOPT_CONNECTTIMEOUT_MS, milliseconds(timeout_));
    if (get_) {
      set(CURLOPT_HTTPGET, 1L);
    } else {
      set(CURLOPT_FRESH_CONNECT, 1L);
      set(CURLOPT_FORBID_REUSE, 1L);
      if (request.method == "POST") {
        set(CURLOPT_POST, 1L);
      }
      if (request.method == "POST" || request.has_body) {
        set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.size()));
        set(CURLOPT_POSTFIELDS, request.body.empty() ? "" : request.body.data()); // not copied
      }
      if (request.method != "POST") {
        set(CURLOPT_CUSTOMREQUEST, request.method.c_str());
      }
    }
    if (curl_multi_add_handle(connection_->multi(), connection_->easy()) != CURLM_OK) {
      throw TransportError(TransportError::Kind::connection);
    }
    pump([this] { return head_done_; }, start_);
    if (!head_done_) {
      throw TransportError(TransportError::Kind::connection);
    }
    response.status = status_;
    response.headers = std::move(answer_headers_);
  }

  std::size_t read(char *buffer, std::size_t size) override {
    if (size == 0) {
      return 0;
    }
    if (at_ == chunk_.size()) {
      const Clock::time_point start = Clock::now(); // the idle bound runs only while a read waits
      if (paused_) {
        paused_ = false;
        if (curl_easy_pause(connection_->easy(), CURLPAUSE_CONT) != CURLE_OK) {
          fail(TransportError::Kind::connection);
        }
      }
      pump([this] { return at_ < chunk_.size(); }, start);
      if (at_ == chunk_.size()) {
        return 0;
      }
    }
    const std::size_t n = chunk_.copy(buffer, size, at_);
    at_ += n;
    return n;
  }

private:
  template <class Value> void set(CURLoption option, Value value) {
    const CURLcode code = curl_easy_setopt(connection_->easy(), option, value);
    if (code == CURLE_OUT_OF_MEMORY) {
      throw std::bad_alloc();
    }
    if (code != CURLE_OK) {
      throw TransportError(TransportError::Kind::connection);
    }
  }

  void append(const std::string &line) {
    curl_slist *longer = curl_slist_append(headers_, line.c_str());
    if (longer == nullptr) {
      throw std::bad_alloc();
    }
    headers_ = longer;
  }

  static long milliseconds(Seconds s) {
    return static_cast<long>(std::clamp(std::ceil(s.count() * 1000), 1.0, 2147483647.0));
  }

  [[noreturn]] void fail(TransportError::Kind kind) {
    done_ = false; // the connection is closed, never used again
    throw TransportError(kind);
  }

  bool cancelled() const noexcept { return cancel_ && cancel_->cancelled(); }

  /** Seconds left before the wait that began at `start` is over. */
  double left(Clock::time_point start) const {
    const Clock::time_point now = Clock::now();
    if (!transfer_) {
      return (timeout_ + drain_ - Seconds(now - start_)).count();
    }
    const Seconds idle = !head_done_ && uploading_ ? timeout_ + drain_ : timeout_;
    return (idle - Seconds(now - std::max(start, progress_))).count();
  }

  /** Runs the transfer until `enough`, its end, or a bound. */
  template <class Enough> void pump(Enough enough, Clock::time_point start) {
    for (;;) {
      int running = 0;
      const CURLMcode code = curl_multi_perform(connection_->multi(), &running);
      if (code == CURLM_OUT_OF_MEMORY || out_of_memory_) {
        done_ = false;
        throw std::bad_alloc();
      }
      if (code != CURLM_OK) {
        fail(TransportError::Kind::connection);
      }
      int queued = 0;
      while (const CURLMsg *message = curl_multi_info_read(connection_->multi(), &queued)) {
        if (message->msg == CURLMSG_DONE) {
          done_ = true;
          result_ = message->data.result;
        }
      }
      if (enough()) {
        return;
      }
      if (cancelled()) {
        fail(TransportError::Kind::aborted);
      }
      if (done_) {
        if (result_ == CURLE_OK) {
          return;
        }
        if (result_ == CURLE_OUT_OF_MEMORY) {
          throw std::bad_alloc();
        }
        fail(result_ == CURLE_OPERATION_TIMEDOUT ? TransportError::Kind::timeout : TransportError::Kind::connection);
      }
      const double seconds = left(start);
      if (seconds <= 0) {
        fail(TransportError::Kind::timeout);
      }
      const int wait = static_cast<int>(std::ceil(std::min(seconds, 0.02) * 1000)); // a cancel is seen within 20 ms
      if (curl_multi_poll(connection_->multi(), nullptr, 0, wait, nullptr) != CURLM_OK) {
        fail(TransportError::Kind::connection);
      }
    }
  }

  // libcurl's callbacks: no exception may cross libcurl's frames

  static std::size_t on_header(char *data, std::size_t size, std::size_t count, void *self) noexcept {
    auto *t = static_cast<CurlTransfer *>(self);
    try {
      return t->header_line(std::string_view(data, size * count)) ? size * count : 0;
    } catch (...) {
      t->out_of_memory_ = true;
      return 0;
    }
  }

  bool header_line(std::string_view line) {
    if (head_done_) {
      return true; // trailers
    }
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
      line.remove_suffix(1);
    }
    if (line.substr(0, 5) == "HTTP/") {
      answer_headers_.clear(); // a new head: the one before was an interim answer
      return true;
    }
    if (line.empty()) {
      long code = 0;
      curl_easy_getinfo(connection_->easy(), CURLINFO_RESPONSE_CODE, &code);
      status_ = static_cast<int>(code);
      head_done_ = code >= 200;
      return true;
    }
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos) {
      return true;
    }
    std::string_view value = line.substr(colon + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
      value.remove_prefix(1);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
      value.remove_suffix(1);
    }
    answer_headers_.emplace_back(line.substr(0, colon), value);
    return answer_headers_.size() <= 1024; // more than any answer of the API has
  }

  static std::size_t on_write(char *data, std::size_t size, std::size_t count, void *self) noexcept {
    auto *t = static_cast<CurlTransfer *>(self);
    if (t->at_ < t->chunk_.size()) {
      t->paused_ = true; // the caller has not read the last piece: libcurl keeps this one
      return CURL_WRITEFUNC_PAUSE;
    }
    try {
      t->chunk_.assign(data, size * count);
    } catch (...) {
      t->out_of_memory_ = true;
      return 0;
    }
    t->at_ = 0;
    t->progress_ = Clock::now();
    return size * count;
  }

  static int on_progress(void *self, curl_off_t, curl_off_t down, curl_off_t, curl_off_t up) noexcept {
    auto *t = static_cast<CurlTransfer *>(self);
    if (t->cancelled()) {
      return 1;
    }
    if (up != t->up_ || down != t->down_) {
      t->uploading_ = t->uploading_ || up != t->up_;
      t->up_ = up;
      t->down_ = down;
      t->progress_ = Clock::now();
    }
    return 0;
  }

  std::shared_ptr<CurlPool> pool_;
  std::unique_ptr<CurlConnection> connection_;
  bool transfer_;
  Seconds timeout_;
  Seconds drain_;
  std::optional<CancelToken> cancel_;
  Clock::time_point start_;
  Clock::time_point progress_;
  bool get_;
  curl_slist *headers_ = nullptr;
  std::vector<Header> answer_headers_;
  int status_ = 0;
  bool head_done_ = false;
  std::string chunk_; // the piece the caller reads now, from at_ on
  std::size_t at_ = 0;
  bool paused_ = false;
  bool done_ = false;
  CURLcode result_ = CURLE_OK;
  bool out_of_memory_ = false;
  bool uploading_ = false;
  curl_off_t up_ = 0;
  curl_off_t down_ = 0;
};

} // namespace detail

/** The built-in transport. One can serve several clients. */
class CurlTransport final : public Transport {
public:
  CurlTransport() { detail::init_curl(); }

  Response send(const Request &request) override {
    auto transfer = std::make_unique<detail::CurlTransfer>(pool_, request);
    Response response;
    transfer->send(request, response);
    response.body = std::move(transfer);
    return response;
  }

private:
  std::shared_ptr<detail::CurlPool> pool_ = std::make_shared<detail::CurlPool>();
};

} // namespace emailvalidation

#endif // EMAILVALIDATION_CURL_TRANSPORT_HPP
