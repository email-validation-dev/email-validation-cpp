// Bulk jobs: create, follow, start, cancel, and the results as text, as a stream or into a file.
#ifndef EMAILVALIDATION_BULK_HPP
#define EMAILVALIDATION_BULK_HPP

#include "core.hpp"
#include "models.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <istream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if !defined(__unix__) && !defined(__APPLE__)
#error "emailvalidation: this version runs on POSIX systems (Linux, macOS, BSD) only"
#endif
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace emailvalidation {

/** What a bulk job checks. Text is always a file's content; a path is given with file(). */
class BulkInput {
public:
  /** A list of addresses (up to 100,000). */
  static BulkInput emails(std::vector<std::string> addresses) {
    BulkInput input;
    input.is_list_ = true;
    input.addresses_ = std::move(addresses);
    return input;
  }
  /** The content of a CSV file, or of one with an address on each line. */
  static BulkInput text(std::string content) {
    BulkInput input;
    input.content_ = std::move(content);
    return input;
  }
  /** A stream of such a file, read to its end now. */
  static BulkInput stream(std::istream &in) {
    BulkInput input;
    input.content_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (in.bad()) {
      throw std::ios_base::failure("The stream could not be read.");
    }
    return input;
  }
  /** Such a file, read now. */
  static BulkInput file(const std::filesystem::path &path) {
    std::error_code error;
    if (std::filesystem::is_directory(path, error)) {
      throw std::filesystem::filesystem_error("cannot read a directory", path,
                                              std::make_error_code(std::errc::is_a_directory));
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      throw std::filesystem::filesystem_error("cannot open the file", path,
                                              std::error_code(errno, std::generic_category()));
    }
    return stream(in);
  }

private:
  BulkInput() = default;
  bool is_list_ = false;
  std::vector<std::string> addresses_;
  std::string content_;

  friend class Bulk;
};

struct BulkCreateOptions {
  /** Of a file: "text/csv" (the default) or "text/plain", one address per line. */
  std::string content_type = "text/csv";
  /** The column with the addresses: its header, or its number from 1 as text. Empty: found by the API. */
  std::string column;
  std::optional<bool> has_header;
  /** false: the job waits in `ready` after the analysis until you start it. */
  std::optional<bool> start;
  /** The id of a webhook endpoint of yours that hears when the job ends. */
  std::optional<std::string> webhook_endpoint_id;
  /**
   * Your own Idempotency-Key (1 to 255 visible ASCII characters, no personal data), the same each time you send the
   * same list, such as the SHA-256 of the file: within 24 hours the API answers with the first job and charges nothing
   * again. Unset: a new random key for each call, which protects only that call's own retries.
   */
  std::optional<std::string> idempotency_key;
};

/** Which rows of the results: every one, or those of some statuses. */
class ResultsFilter {
public:
  static ResultsFilter all() { return ResultsFilter({"all"}, false); }
  /** The rows of these statuses, one at least. */
  static ResultsFilter only(std::vector<std::string> statuses) { return ResultsFilter(std::move(statuses), true); }

  bool is_all() const noexcept { return words_.size() == 1 && words_[0] == "all"; }
  const std::vector<std::string> &words() const noexcept { return words_; }
  std::string joined(char separator) const {
    std::string out;
    for (const std::string &word : words_) {
      if (!out.empty()) {
        out += separator;
      }
      out += word;
    }
    return out;
  }

private:
  ResultsFilter(std::vector<std::string> words, bool check) : words_(std::move(words)) {
    if (check && (words_.empty() || !std::all_of(words_.begin(), words_.end(),
                                                 [](const std::string &word) { return is_status(word); }))) {
      throw std::invalid_argument("A results filter is one or more of the five statuses, or ResultsFilter::all().");
    }
  }
  std::vector<std::string> words_;
};

struct ResultsOptions {
  /** Unset: every row. */
  std::optional<ResultsFilter> filter;
  /** "original" (the default: your columns and ours) or "email_only". */
  std::optional<std::string> columns;
  /** Keeps a spreadsheet from running a cell as a formula (the default: true). */
  std::optional<bool> escape_formulas;
  /** Bytes of the file, such as "bytes=0-1048575"; empty: all of it. */
  std::string range;
};

struct DownloadOptions {
  std::optional<ResultsFilter> filter;
  std::optional<std::string> columns;
  std::optional<bool> escape_formulas;
  /** Continue this job's own partial file from an earlier call that did not finish. */
  bool resume = true;
};

struct WaitOptions {
  /** Between two looks; 1 s at least. */
  Seconds interval{5};
  /** Unset: until the job ends. */
  std::optional<Seconds> timeout;
  /** Called with the job at every look. */
  std::function<void(const BulkJob &)> on_progress;
};

/** The results file, read piece by piece; its destructor closes it. */
class ResultsStream {
public:
  /** Reads at most size bytes; 0 at the end. */
  std::size_t read(char *buffer, std::size_t size) { return answer_.read(buffer, size); }

private:
  explicit ResultsStream(detail::Answer answer) : answer_(std::move(answer)) {}
  detail::Answer answer_;

  friend class Bulk;
};

namespace detail {

/** The caller's Idempotency-Key, checked (a line break would add a header), or a new random one for this call. */
inline std::string list_key(const std::optional<std::string> &given) {
  if (given) {
    if (given->empty() || given->size() > 255 ||
        !std::all_of(given->begin(), given->end(), [](char c) { return c >= '!' && c <= '~'; })) {
      throw std::invalid_argument("idempotency_key must be 1 to 255 visible ASCII characters without spaces.");
    }
    return *given;
  }
  unsigned char bytes[16];
  std::ifstream random("/dev/urandom", std::ios::binary);
  if (!random.read(reinterpret_cast<char *>(bytes), sizeof bytes)) {
    throw std::invalid_argument("No random key: /dev/urandom could not be read. Set idempotency_key.");
  }
  std::string key;
  for (const unsigned char byte : bytes) {
    key += "0123456789abcdef"[byte >> 4];
    key += "0123456789abcdef"[byte & 15];
  }
  return key;
}

[[noreturn]] inline void file_error(const char *what, const std::filesystem::path &path, int code) {
  throw std::filesystem::filesystem_error(what, path, std::error_code(code, std::generic_category()));
}

/** An open file that closes itself. */
class OpenFile {
public:
  OpenFile(const std::filesystem::path &path, int flags) : path_(path) {
    // never through a link, and never waiting for the other end of a pipe someone put there
    fd_ = ::open(path.c_str(), flags | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (fd_ < 0) {
      file_error("cannot open the partial file", path, errno);
    }
  }
  OpenFile(const OpenFile &) = delete;
  OpenFile &operator=(const OpenFile &) = delete;
  ~OpenFile() {
    if (fd_ >= 0) {
      ::close(fd_);
    }
  }

  struct stat status() const {
    struct stat st {};
    if (::fstat(fd_, &st) != 0) {
      file_error("cannot read the partial file's status", path_, errno);
    }
    return st;
  }
  void permissions(mode_t mode) const {
    if (::fchmod(fd_, mode) != 0) {
      file_error("cannot set the partial file's permissions", path_, errno);
    }
  }
  void write(const char *data, std::size_t size) const {
    while (size > 0) {
      const ssize_t n = ::write(fd_, data, size);
      if (n < 0 && errno != EINTR) {
        file_error("cannot write the partial file", path_, errno);
      }
      if (n > 0) {
        data += n;
        size -= static_cast<std::size_t>(n);
      }
    }
  }
  void close() {
    const int fd = std::exchange(fd_, -1);
    if (::close(fd) != 0) {
      file_error("cannot write the partial file", path_, errno);
    }
  }

private:
  std::filesystem::path path_;
  int fd_ = -1;
};

/** Only a regular file of this user's own, with one name, is ever continued. */
inline bool own_file(const struct stat &st, uid_t user) noexcept {
  return S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_uid == user;
}

/**
 * The file a download writes until it is complete, beside the destination:
 * <path>.<job id>.<filter>-<columns>-<escaping>.part. Its name binds the job and the shape of its rows, so it holds
 * the start of exactly this file and nothing else is ever continued. It is never opened through a link; before every
 * use it is checked to be the very file this call looked at or made.
 */
class PartialFile {
public:
  PartialFile(const std::filesystem::path &path, std::string_view job_id, const std::string &shape)
      : destination_(settle(path)), path_(destination_) {
    path_ += "." + std::string(job_id) + "." + shape + ".part";
    struct stat st {};
    if (::lstat(path_.c_str(), &st) != 0) {
      if (errno != ENOENT) {
        file_error("cannot read the partial file's status", path_, errno);
      }
    } else if (!S_ISREG(st.st_mode)) {
      file_error("the download's partial file is not a regular file", path_, EINVAL);
    } else if (own_file(st, ::geteuid())) {
      found_ = st;
    }
  }

  /** How much of the file an earlier call wrote. */
  std::int64_t size() const noexcept { return found_ ? static_cast<std::int64_t>(found_->st_size) : 0; }

  /** Appends an answer; the file's size after it. */
  std::int64_t append(Answer &answer) {
    OpenFile file(path_, O_WRONLY | O_APPEND);
    const struct stat st = file.status();
    if (!same(st) || st.st_size != found_->st_size) {
      file_error("the partial file changed during the download", path_, EBUSY);
    }
    file.permissions(S_IRUSR | S_IWUSR);
    return copy(answer, file);
  }

  /** Writes an answer from the start, into a new file. */
  std::int64_t write(Answer &answer) {
    remove(); // the name itself, never what a link points to
    OpenFile file(path_, O_WRONLY | O_CREAT | O_EXCL);
    found_ = file.status();
    return copy(answer, file);
  }

  void remove() {
    if (::unlink(path_.c_str()) != 0 && errno != ENOENT) {
      file_error("cannot remove the partial file", path_, errno);
    }
  }
  void discard() noexcept { ::unlink(path_.c_str()); }

  /** Moves the complete file onto the destination, whose permissions it takes when there is one. */
  void move() {
    struct stat st {};
    const bool replaces = ::stat(destination_.c_str(), &st) == 0 && S_ISREG(st.st_mode);
    const auto mode = static_cast<mode_t>(replaces ? st.st_mode & 07777 : S_IRUSR | S_IWUSR);
    {
      const OpenFile file(path_, O_RDONLY);
      if (!same(file.status())) {
        file_error("the partial file changed during the download", path_, EBUSY);
      }
      file.permissions(mode);
    }
    checked_size();
    if (::rename(path_.c_str(), destination_.c_str()) != 0) {
      file_error("cannot move the complete download into place", destination_, errno);
    }
  }

private:
  /** Follows a link at the path to the real file; refuses what is not a regular file. */
  static std::filesystem::path settle(const std::filesystem::path &path) {
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0) {
      if (errno != ENOENT) {
        file_error("cannot use the download path", path, errno);
      }
      return path;
    }
    std::filesystem::path real = path;
    if (S_ISLNK(st.st_mode)) {
      real = std::filesystem::canonical(path); // throws for a link that leads nowhere
      if (::stat(real.c_str(), &st) != 0) {
        file_error("cannot use the download path", real, errno);
      }
    }
    if (!S_ISREG(st.st_mode)) {
      file_error("the download path is not a regular file", real, S_ISDIR(st.st_mode) ? EISDIR : EINVAL);
    }
    return real;
  }

  bool same(const struct stat &st) const noexcept {
    return found_ && S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_dev == found_->st_dev &&
           st.st_ino == found_->st_ino;
  }

  /** The size of the file at the partial file's name, which must still be ours. */
  std::int64_t checked_size() const {
    struct stat st {};
    if (::lstat(path_.c_str(), &st) != 0 || !same(st)) {
      file_error("the partial file changed during the download", path_, EBUSY);
    }
    return static_cast<std::int64_t>(st.st_size);
  }

  std::int64_t copy(Answer &answer, OpenFile &file) const {
    const std::unique_ptr<char[]> piece(new char[65536]);
    while (const std::size_t n = answer.read(piece.get(), 65536)) {
      file.write(piece.get(), n);
    }
    file.close();
    return checked_size();
  }

  std::filesystem::path destination_;
  std::filesystem::path path_;
  std::optional<struct stat> found_;
};

/** The total of a 206's "bytes <start>-<last>/<total>" that goes on at `size`; nothing for any other answer. */
inline std::optional<std::int64_t> continued_total(const std::optional<std::string> &content_range,
                                                   std::int64_t size) {
  std::string_view s = content_range ? std::string_view(*content_range) : std::string_view();
  if (s.substr(0, 6) != "bytes ") {
    return std::nullopt;
  }
  s.remove_prefix(6);
  const auto number = [&s](std::string_view end) -> std::int64_t {
    const std::size_t at = end.empty() ? s.size() : s.find(end);
    const std::string_view digits = s.substr(0, at);
    if (at == std::string_view::npos || !all_digits(digits) || digits.size() > 18) {
      return -1;
    }
    s.remove_prefix(at + end.size());
    return std::stoll(std::string(digits));
  };
  const std::int64_t start = number("-");
  const std::int64_t last = start < 0 ? -1 : number("/");
  const std::int64_t total = last < 0 ? -1 : number("");
  if (start != size || last < start || total <= last) {
    return std::nullopt;
  }
  return total;
}

} // namespace detail

/** The bulk operations of a client (Client::bulk). */
class Bulk {
public:
  explicit Bulk(std::shared_ptr<const detail::Core> core) : core_(std::move(core)) {}

  /**
   * Uploads the addresses and creates a job, which is analyzed first. It sends an Idempotency-Key, the same on every
   * attempt of the call, so a list sent again after a lost answer makes no second job.
   */
  BulkJob create(const BulkInput &input, const BulkCreateOptions &options = {}, const CallOptions &call = {}) const {
    detail::Call request;
    request.method = "POST";
    request.target = "/v1/bulk";
    if (!options.column.empty()) {
      request.query("column", options.column);
    }
    request.query("has_header", options.has_header);
    request.query("start", options.start);
    request.query("webhook_endpoint_id", options.webhook_endpoint_id);
    request.idempotency_key = detail::list_key(options.idempotency_key);
    request.has_body = true;
    std::string list;
    if (input.is_list_) {
      list = "{\"emails\":[";
      for (const std::string &address : input.addresses_) {
        if (list.back() != '[') {
          list += ',';
        }
        Json::write_string(list, address);
      }
      list += "]}";
      request.content_type = "application/json";
      request.body = list;
    } else {
      if (options.content_type != "text/csv" && options.content_type != "text/plain") {
        throw std::invalid_argument("content_type must be text/csv or text/plain.");
      }
      request.content_type = options.content_type;
      request.body = input.content_;
      request.transfer = true;
    }
    return core_->json<BulkJob>(request, call);
  }

  BulkJob get(std::string_view job_id, const CallOptions &call = {}) const { return job("GET", job_id, "", call); }
  /** Starts a job that is `ready`; its credits are held now. */
  BulkJob start(std::string_view job_id, const CallOptions &call = {}) const {
    return job("POST", job_id, "/start", call);
  }
  /** Cancels a job; the credits it held and did not use are free again. */
  BulkJob cancel(std::string_view job_id, const CallOptions &call = {}) const {
    return job("DELETE", job_id, "", call);
  }

  /**
   * Looks at the job until it has ended, or is `ready` with an error_code: it could not start and will not go on by
   * itself. A job created with start = false stays `ready`: start it first.
   */
  BulkJob wait(std::string_view job_id, const WaitOptions &options = {}, const CallOptions &call = {}) const {
    check(job_id);
    const double interval = detail::usable(options.interval) ? std::max(1.0, options.interval.count()) : 5.0;
    const std::optional<double> deadline =
        options.timeout ? std::optional<double>(core_->wait_clock() + options.timeout->count()) : std::nullopt;
    for (;;) {
      BulkJob now = get(job_id, call);
      if (options.on_progress) {
        options.on_progress(now);
      }
      if (now.ended() || (now.status == job_status::ready && now.error_code && !now.error_code->empty())) {
        return now;
      }
      if (deadline && core_->wait_clock() + interval > *deadline) {
        // the status only when it is one of ours: the answer could quote the key
        const std::string state = detail::contains(BULK_JOB_STATUSES, now.status) ? now.status : "in an unknown state";
        throw detail::no_answer(error_code::timeout, "Bulk job " + std::string(job_id) + " is still " + state + ".");
      }
      core_->pause(Seconds(interval), call.cancel);
    }
  }

  /** The results as CSV text, the bytes unchanged. For a large file use results_stream or download. */
  std::string results(std::string_view job_id, const ResultsOptions &options = {}, const CallOptions &call = {}) const {
    ResultsStream stream = results_stream(job_id, options, call);
    const std::unique_ptr<char[]> piece(new char[65536]);
    std::string out;
    while (const std::size_t n = stream.read(piece.get(), 65536)) {
      out.append(piece.get(), n);
    }
    return out;
  }

  /** The results as a stream; a job must have ended first. */
  ResultsStream results_stream(std::string_view job_id, const ResultsOptions &options = {},
                               const CallOptions &call = {}) const {
    detail::Call request = results_call(job_id, options.filter, options.columns, options.escape_formulas);
    request.range = options.range;
    detail::Answer answer = core_->open(request, call);
    if (!options.range.empty() && answer.status() != 206) {
      answer.close(); // unread: it can be the whole file
      throw InvalidRequestError(ErrorInfo{
          answer.status(), std::string(error_code::invalid_request),
          "This download cannot be fetched in parts: use filter \"all\" (or valid, invalid or unknown alone with "
          "escape_formulas false) and columns \"original\" with a range.",
          answer.header("X-Request-Id"), std::nullopt});
    }
    return ResultsStream(std::move(answer));
  }

  /**
   * Writes the results into a file without holding them in memory, and returns its size in bytes. The bytes go into a
   * partial file beside `path` that is moved onto it when complete: a file already there is replaced only then. The
   * next call continues the partial file where the API can serve parts. Run one download per path at a time.
   */
  std::int64_t download(std::string_view job_id, const std::filesystem::path &path, const DownloadOptions &options = {},
                        const CallOptions &call = {}) const {
    detail::Call request = results_call(job_id, options.filter, options.columns, options.escape_formulas);
    const ResultsFilter filter = options.filter.value_or(ResultsFilter::all());
    const bool original = !options.columns || *options.columns == "original";
    const bool escaped = options.escape_formulas.value_or(true);
    const bool resumable = original && (filter.is_all() || (!escaped && filter.words().size() == 1 &&
                                                            served_in_parts(filter.words().front())));
    detail::PartialFile part(path, job_id,
                             filter.joined('+') + (original ? "-original" : "-email_only") +
                                 (escaped ? "-escaped" : "-raw"));
    const std::int64_t have = resumable && options.resume ? part.size() : 0;
    if (have > 0) {
      request.range = "bytes=" + std::to_string(have) + "-";
      request.pass_status = 416;
    }
    try {
      const std::int64_t size = receive(request, call, part, have);
      part.move();
      return size;
    } catch (...) {
      if (!resumable) {
        part.discard(); // no later call can continue it
      }
      throw;
    }
  }

private:
  static void check(std::string_view job_id) {
    const auto letter_or_digit = [](char c) {
      return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    };
    if (job_id.size() != 26 || job_id.substr(0, 4) != "job_" ||
        !std::all_of(job_id.begin() + 4, job_id.end(), letter_or_digit)) {
      throw InvalidRequestError(ErrorInfo{0, std::string(error_code::invalid_request),
                                          "Not a bulk job id (expected job_ followed by 22 letters and digits).",
                                          std::nullopt, std::nullopt});
    }
  }

  BulkJob job(const char *method, std::string_view job_id, const char *suffix, const CallOptions &call) const {
    check(job_id);
    detail::Call request;
    request.method = method;
    request.target = "/v1/bulk/" + std::string(job_id) + suffix;
    return core_->json<BulkJob>(request, call);
  }

  static detail::Call results_call(std::string_view job_id, const std::optional<ResultsFilter> &filter,
                                   const std::optional<std::string> &columns,
                                   const std::optional<bool> &escape_formulas) {
    check(job_id);
    detail::Call request;
    request.method = "GET";
    request.target = "/v1/bulk/" + std::string(job_id) + "/results";
    if (filter) {
      request.query("filter", filter->joined(','));
    }
    request.query("columns", columns);
    request.query("escape_formulas", escape_formulas);
    request.accept = "text/csv";
    request.transfer = true;
    return request;
  }

  /** The API has a file of its own for these; the rows of the other two are put together for each answer. */
  static bool served_in_parts(std::string_view word) noexcept {
    return word == status::valid || word == status::invalid || word == status::unknown;
  }

  std::int64_t receive(const detail::Call &request, const CallOptions &call, detail::PartialFile &part,
                       std::int64_t have) const {
    detail::Answer answer = core_->open(request, call);
    if (have > 0 && answer.status() == 206) {
      const auto total = detail::continued_total(answer.header("Content-Range"), have);
      if (!total || part.append(answer) != *total) {
        throw Error(detail::Core::unexpected(answer, "The partial download does not match the result file."));
      }
      return *total;
    }
    if (have > 0 && answer.status() == 416) {
      if (answer.header("Content-Range") == "bytes */" + std::to_string(have)) {
        return have; // the partial file is already complete
      }
      part.remove(); // longer than the results: not a start of them
      core_->throw_answer(answer, std::nullopt);
    }
    return part.write(answer); // a new download, or the whole file in answer to a part
  }

  std::shared_ptr<const detail::Core> core_;
};

} // namespace emailvalidation

#endif // EMAILVALIDATION_BULK_HPP
