# email-validation.org C++ SDK

Official C++ client for the [email-validation.org](https://email-validation.org) API: validate single addresses, read
credits, usage and service status, run bulk jobs (upload, wait, results, download with resume) and verify webhook
signatures. Header-only C++17: results are plain structs with `std::string` and `std::optional`, errors are exceptions,
and nothing needs freeing. It carries its own JSON reader and its own SHA-256, so its only dependency is the system's
libcurl for HTTP, which you can leave out. For POSIX systems (Linux, macOS, BSD). Tested with Apple clang 21 on macOS
with Apple's libcurl 8.14.1; other compilers and systems have not been run yet.

Documentation: https://email-validation.org/docs/sdks/cpp/

There is also a C SDK, for programs in C and for a stable binary interface. The two are separate, and one program can
use both.

## Install

It is header-only. Copy the headers to your include path and link libcurl:

```bash
git clone --depth 1 --branch v1.0.2 https://github.com/email-validation-dev/email-validation-cpp.git
sudo make -C email-validation-cpp install PREFIX=/usr/local
c++ -std=c++17 app.cpp -lcurl -o app
```

Or let CMake fetch it (not tried with CMake yet):

```cmake
include(FetchContent)
FetchContent_Declare(emailvalidation
  GIT_REPOSITORY https://github.com/email-validation-dev/email-validation-cpp.git
  GIT_TAG v1.0.2)
FetchContent_MakeAvailable(emailvalidation)
target_link_libraries(app PRIVATE emailvalidation::emailvalidation)
```

The built-in transport needs libcurl 8.24.0 or later, and the build stops on an older one. An operating system's own
libcurl often keeps an older version number while its vendor puts the security fixes in. For such a libcurl, with its
vendor's updates installed, define `EMAILVALIDATION_CURL_VENDOR_PATCHED` (`-DEMAILVALIDATION_CURL_VENDOR_PATCHED`, or
the CMake option of that name); it must then be 7.85.0 or later. The libcurl that is loaded when the program runs is
checked again: the first client throws a `std::runtime_error` when it is too old. Define `EMAILVALIDATION_NO_CURL` to
build without libcurl and [bring your own HTTP client](#bring-your-own-http-client).

## Quick start

```cpp
#include <emailvalidation/emailvalidation.hpp>

#include <cstdlib>
#include <iostream>

int main() {
  const emailvalidation::Client client(std::getenv("EV_API_KEY"));
  const auto result = client.validate("accepted@sandbox.email-validation.org");
  std::cout << result.status << ' ' << result.reason << ' ' << result.action << '\n'; // valid accepted send
}
```

Every result has one of five statuses: `valid`, `invalid`, `catch_all`, `unknown` or `disposable`. Addresses at
`sandbox.email-validation.org` are free and answer with the reason in their local part (`sandbox_address`).

Keep the API key on your server: read it from the environment, never put it into a program you hand out.

## Client options

```cpp
#include <chrono>

emailvalidation::ClientOptions options;
options.base_url = emailvalidation::EU_BASE_URL; // default DEFAULT_BASE_URL
options.timeout = std::chrono::seconds(30);      // per attempt
options.max_retries = 2;                         // retries after the first attempt
options.max_retry_wait = std::chrono::seconds(10); // the longest wait before a retry it accepts
const emailvalidation::Client client(std::getenv("EV_API_KEY"), options);
```

- `base_url`: `DEFAULT_BASE_URL` (`https://api.email-validation.org`), or `EU_BASE_URL`
  (`https://api-eu.email-validation.org`) for EU data residency: the same API, with addresses validated and stored in
  the EU. Only `https://` (plain `http://` to `localhost`, `127.0.0.1` or `[::1]` for local testing).
- `timeout` (default 30 s) bounds each attempt. A JSON call (validate, credits, a job's status, ...) must finish
  within it: connecting, sending and reading the whole answer. A file upload or a results download is a transfer: it
  fails only when no byte has moved for that long, so a slow but steady transfer is never cut.
- `max_retries` (default 2) and `max_retry_wait` (default 10 s): see "Retries, timeouts and cancellation".
- `transport`: your own HTTP layer (see "Bring your own HTTP client").

Make one client and share it: its functions are `const` and safe to call from any thread, and copies share its
connections. A missing or malformed key, a base URL that is not allowed or a timeout that is not positive is a
`std::invalid_argument` when the client is made.

## Validate an address

```cpp
emailvalidation::ValidateOptions options;
options.ip_address = "203.0.113.7"; // the sign-up's IP
options.timeout = 10;               // seconds the API may spend (5 to 15)
options.fresh = false;              // true: check again instead of reusing a recent result
const auto result = client.validate("accepted@sandbox.email-validation.org", options);

namespace action = emailvalidation::action;
if (result.disposable == true || result.action == action::remove) { // disposable: its check finished or not
  std::cout << "refuse: " << result.reason << '\n';
  if (result.did_you_mean) {
    std::cout << "did you mean " << *result.did_you_mean << "?\n";
  }
} else if (result.action == action::send || result.action == action::send_with_caution) {
  std::cout << "accept\n";
} else {
  std::cout << "no answer for now: accept, and check again later\n"; // retry_later, or a word newer than this SDK
}
```

For a sign-up form, follow the
[sign-up guide's rules](https://email-validation.org/docs/guides/signup-form-validation/#decide). They also
refuse a throwaway address whose check did not finish: its action is `retry_later`, but `disposable` is true.

The address is always sent in a POST body, never in a URL. `ValidateOptions::timeout` is the time the API may spend;
keep the client's `timeout` a few seconds above it. The API's words are strings, so a value the SDK does not know yet (a
new reason or provider) still reaches you. `result.to_json().dump()` has the API's own field names.

## Credits, usage and status

```cpp
std::cout << client.credits().balance << " credits\n";

emailvalidation::UsageOptions october;
october.from = "2026-10-01";
october.to = "2026-10-31";
for (const auto &day : client.usage(october).days) {
  std::cout << day.date << ' ' << day.credits_used << '\n';
}

emailvalidation::UsageOptions by_key;
by_key.group_by = "key";
for (const auto &key : client.usage(by_key).keys) {
  std::cout << key.name.value_or(key.key_id) << ' ' << key.credits_used << '\n';
}

std::cout << client.status().status << '\n'; // operational, degraded or outage
```

## Bulk jobs

```cpp
#include <chrono>
#include <stdexcept>

const auto job = client.bulk().create(
    emailvalidation::BulkInput::emails({"accepted@sandbox.email-validation.org", "catch_all@sandbox.email-validation.org"}));
emailvalidation::WaitOptions wait;
wait.timeout = std::chrono::hours(1);
wait.on_progress = [](const emailvalidation::BulkJob &j) { std::cout << j.status << ' ' << j.processed << '\n'; };
const auto done = client.bulk().wait(job.id, wait);
if (done.status == emailvalidation::job_status::completed) {
  // all rows, to a file, streamed, resumable: mail only the rows whose ev_action is "send"
  std::cout << client.bulk().download(done.id, "results.csv") << " bytes\n";
} else {
  // failed, cancelled or expired; or still ready: it could not start, e.g. insufficient_credits
  // (buy credits, then client.bulk().start(done.id))
  throw std::runtime_error("job " + done.id + ": " + done.status + " (" + done.error_code.value_or("-") + ")");
}
```

Each example creates one job: copy one of them, not several (every create is a new job, and a job that starts uses
credits). Or from a file (`BulkInput::file`, `::text` or `::stream`), reviewed before it starts:

```cpp
#include <chrono>
#include <stdexcept>
#include <thread>

emailvalidation::BulkCreateOptions options;
options.column = "email";
options.start = false;
auto job = client.bulk().create(emailvalidation::BulkInput::file("list.csv"), options);

// start = false: the job is analyzed first, and a start before it is ready answers 409. Ask until it is ready.
const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
while (job.status == emailvalidation::job_status::analyzing && std::chrono::steady_clock::now() < deadline) {
  std::this_thread::sleep_for(std::chrono::seconds(5));
  job = client.bulk().get(job.id);
}
if (job.status != emailvalidation::job_status::ready) {
  throw std::runtime_error("not ready: " + job.status); // still analyzing, or failed
}
std::cout << job.id << ": " << job.unique_emails.value_or(0) << " addresses to check\n";
```

Stop here and look at the number: nothing has started, and nothing is charged yet. Starting a list of your own spends
credits, at most one for each address counted. To start it, use the id printed above:

```cpp
#include <chrono>

const std::string id = "job_3Fv8QpL2xM7nC1rT9kW4yB"; // the id printed above
client.bulk().start(id);

emailvalidation::WaitOptions wait;
wait.timeout = std::chrono::hours(1);
wait.on_progress = [](const emailvalidation::BulkJob &j) { std::cout << j.processed << '\n'; };
if (client.bulk().wait(id, wait).status == emailvalidation::job_status::completed) {
  client.bulk().download(id, "results.csv"); // to a file, streamed, resumable: the best way for a large list
}
```

`results` gives the whole file as a string and `results_stream` one to read piece by piece, both with a filter, the
columns or a range:

```cpp
#include <array>

emailvalidation::ResultsOptions two_statuses;
two_statuses.filter = emailvalidation::ResultsFilter::only({"valid", "catch_all"});
two_statuses.columns = "email_only";
std::cout << client.bulk().results(job_id, two_statuses).size() << " bytes\n";

auto stream = client.bulk().results_stream(job_id);
std::array<char, 65536> buffer;
while (const auto n = stream.read(buffer.data(), buffer.size())) {
  std::cout.write(buffer.data(), static_cast<std::streamsize>(n));
}

emailvalidation::ResultsOptions first_megabyte;
first_megabyte.range = "bytes=0-1048575";
client.bulk().results(job_id, first_megabyte);
```

The filter goes by status, and `valid` also holds known spam traps and people who report mail as spam. Before you mail,
keep only the rows whose `ev_action` is `send` ([actions](https://email-validation.org/docs/statuses/#actions)).

A job created with `start = false` is analyzed first and then waits in `ready`: call `start` once it is `ready` (a
start while it is still `analyzing` answers `409`), then `wait`, and check the job's `status` before downloading.
`wait` also returns a job that waits in `ready` with an `error_code` (its start was refused).

`download` writes into `<path>.<job id>.<shape>.part` beside your file (`<shape>` names the filter, the columns and
the formula escaping of the request) and moves it onto the path once complete, replacing what was there (a symbolic
link's target is replaced, and the file keeps its permission bits). A failed or cancelled download leaves the path as
it was, and the next call continues the partial file where the API can serve parts (the original columns with every
row, or `valid`, `invalid` or `unknown` alone with `escape_formulas` false); `resume = false` starts it over, which is
also the way out if a call keeps failing with "The partial download does not match the result file.". Run one download
per path at a time; leftover `*.part` files beside the path can be deleted. A `range` that the API answers with the
whole file (`200`) is an `InvalidRequestError`, its body unread.

The partial file is never opened through a link: a symbolic link, directory or other non-file at its name is a
`std::filesystem::filesystem_error` before any request and is left there. Only your own partial file with one name (no
other hard link) is continued; any other is replaced, never appended to. A new partial file is readable only by its
owner (`0600`), and so is a new file at the path.

## Handle errors

Every failure of a call is an `emailvalidation::Error` with `status()` (0 when no answer arrived), `code()`,
`message()`, `request_id()` and `retry_after()` (whole seconds). Branch on the class or the code, never on the message.

```cpp
try {
  std::cout << client.validate("accepted@sandbox.email-validation.org").status << '\n';
} catch (const emailvalidation::InsufficientCreditsError &) {
  std::cout << "Buy credits; nothing was charged.\n";
} catch (const emailvalidation::RateLimitError &e) {
  if (e.retry_after()) {
    std::cout << "Retry in " << *e.retry_after() << " seconds.\n";
  } else {
    std::cout << "Wait a few seconds, then retry.\n";
  }
} catch (const emailvalidation::ConnectionError &e) {
  std::cout << "No answer: " << e.code() << '\n'; // connection_error, timeout or aborted
} catch (const emailvalidation::Error &e) {
  std::cout << e.what() << '\n'; // the kind, the status, the code and the request id
}
```

Classes: `InvalidRequestError` (400, 411, 413 and other 4xx, a malformed job id before any request),
`AuthenticationError` (401), `InsufficientCreditsError` (402), `PermissionDeniedError` (403), `NotFoundError` (404),
`ConflictError` (409), `RateLimitError` (429), `ServiceUnavailableError` (503), `ServerError` (500, other 5xx, a
redirect), `ConnectionError` (no answer) and `Error` itself (an answer that is not what the API sends). A wrong
argument, such as an empty results filter, is a `std::invalid_argument` before any request. A file that cannot be read
or written is a `std::filesystem::filesystem_error`.

## Retries, timeouts and cancellation

- A `429` or `503` answer of the API is never charged, so it is retried for every call (except `key_daily_cap`, which
  resets the next day), after its `Retry-After` (seconds or an HTTP date) or else a backoff with jitter (0.25 to 0.5 s,
  then 0.5 to 1 s, doubling up to 4 to 8 s), at most `max_retries` times and only when the wait is at most
  `max_retry_wait`.
- A `429` or `503` of something in between (a proxy, a gateway) does not say whether the API got the request: after it
  only a read, and a list with its `Idempotency-Key`, are sent again. A check sent twice could be charged twice.
  Starting a list again yourself is safe: a list that has begun is returned as it is and charged once, so do not cancel
  it because of such an answer.
- Results are taken only from an answer that says `text/csv`. A web page in its place (a company proxy, the sign-in page
  of a hotel network) is an error that names the status and the type, and an older results file stays as it was. If you
  put an HTTP client of your own into the SDK, it has to pass the answer's `Content-Type` on: without it, results are
  refused.
- A call that got no answer (network failure or timeout) is retried only when it is a GET or `bulk().create`. A
  validate, a bulk start or cancel may already have been charged or applied, so it is never sent twice.
- Nothing else is retried (other 4xx, 500, 502, 504). A results stream or download is never retried once a byte has
  reached you or the file.
- `bulk().create` sends an `Idempotency-Key`, the same on every attempt of one call, so a list whose answer was lost
  is sent again and still makes one job, charged once. That key is random and ends with the call. **If your program
  may run twice** (a cron job, a queue, a restart), pass your own `idempotency_key`, the same for the same list, such
  as the SHA-256 of the file: within 24 hours the API answers with the first job, also when that one failed or was
  canceled. The API does not compare the content: another list of the same size under the same key gets the first job.
  The same key with another size, type or option is a `ConflictError`. A conflict with a `Retry-After` means the first
  upload is still being stored: look for its job before you send the list without that key.
- A bulk upload that still ends in a timeout, connection error or cancellation may have created the job (and, unless
  `start` was false, charged it). Call it again with the same key of your own; without one, look first under **Bulk
  lists** in the dashboard (`/app/bulk/`, where an API job is an "Untitled list" with its upload time). A webhook
  cannot tell you: an API job sends `bulk.completed` or `bulk.failed` only to the endpoint passed as
  `webhook_endpoint_id`, and only when it ends.

Every call takes a `CallOptions` last: another timeout, and a token that cancels it from any thread. A cancelled
request, retry wait or poll wait stops at once with a `ConnectionError` whose code is `aborted`.

```cpp
#include <chrono>

emailvalidation::CancelToken token;
emailvalidation::CallOptions call;
call.request_timeout = std::chrono::seconds(5);
call.cancel = token; // token.cancel() in another thread stops the call
std::cout << client.credits(call).balance << '\n';
```

Every call blocks its thread. To run several at once, use `std::async` or your own threads, or a bulk job.

## Verify webhooks

```cpp
#include <map>
#include <string>

// body: the request body exactly as received; headers: its names and values, names in any case
int handle(const std::string &body, const std::multimap<std::string, std::string> &headers) {
  const char *secret = std::getenv("EV_WEBHOOK_SECRET");
  try {
    const auto event = emailvalidation::verify_webhook(body, headers, secret != nullptr ? secret : "");
    if (event.type == "bulk.completed" || event.type == "bulk.failed") {
      std::cout << event.data["job_id"].as_string().value_or("") << " has ended\n";
    } else if (event.type == "credits.low") {
      std::cout << event.data["balance"].as_int().value_or(0) << " credits left\n";
    } // else "Send test" in the dashboard, or a newer event
    return 204;
  } catch (const emailvalidation::WebhookVerificationError &) {
    return 400;
  }
}
```

The headers can be any collection of names and values, or of names and lists of values. A failed check throws a
`WebhookVerificationError` with a fixed message. The timestamp may be at most `WebhookOptions::tolerance` (default 300
seconds) from now. Retries reuse the `webhook-id` header: deduplicate on it, and answer 2xx quickly. `sign_webhook`
signs a body to test your endpoint locally.

## Constants

```cpp
for (const auto word : emailvalidation::STATUSES) {
  std::cout << word << ' '; // valid invalid catch_all unknown disposable
}
std::cout << emailvalidation::reason_status(emailvalidation::reason::no_mailbox) << '\n'; // invalid
std::cout << emailvalidation::reason_action(emailvalidation::reason::no_mailbox) << '\n'; // remove
std::cout << emailvalidation::reasons_of(emailvalidation::status::valid).size() << " reasons for valid\n";
std::cout << emailvalidation::sandbox_address(emailvalidation::reason::catch_all) << '\n';
```

Also `REASONS`, `ACTIONS`, `SMTP_PROVIDERS`, `BULK_JOB_STATUSES`, `TERMINAL_BULK_JOB_STATUSES`,
`BULK_JOB_ERROR_CODES`, `ERROR_CODES` and `WEBHOOK_EVENTS`, the namespaces `status`, `reason`, `action`, `job_status`
and `error_code`, and `DEFAULT_BASE_URL`, `EU_BASE_URL`, `SANDBOX_DOMAIN` and `DEFAULT_WEBHOOK_TOLERANCE`.

## Bring your own HTTP client

Implement `Transport`: one function from a request to a response, whose body is a `BodyReader` (`StringBody` for one
that is already in memory). Throw a `TransportError` when no answer arrived.

```cpp
#include <memory>

// a transport for your tests, which sends nothing
class FakeTransport : public emailvalidation::Transport {
public:
  emailvalidation::Response send(const emailvalidation::Request &request) override {
    if (request.method != "GET") {
      throw emailvalidation::TransportError(emailvalidation::TransportError::Kind::connection);
    }
    return {200, {}, std::make_unique<emailvalidation::StringBody>(R"({"balance": 5})")};
  }
};

int main() {
  emailvalidation::ClientOptions options;
  options.transport = std::make_shared<FakeTransport>();
  std::cout << emailvalidation::Client("test", options).credits().balance << '\n'; // 5
}
```

The SDK does the retries. A transport of your own must never follow redirects (the key must not travel to another
host), never retry by itself, send every non-GET request on a fresh connection that is not reused, send a body with its
`Content-Length`, and close a connection whose answer it did not read to the end. It must also keep to
`Request::timeout`, `drain` and `cancel` itself: the SDK cannot interrupt a function that does not return.

## Privacy

The API key travels only in the `Authorization` header: never in a URL, a log line, an error message, or the text of
`describe()`. Checked addresses and file contents are never in an error. The SDK writes nothing to stdout or stderr and
has no telemetry.

## Licence

MIT, see LICENSE.
