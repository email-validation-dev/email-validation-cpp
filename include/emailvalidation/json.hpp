// A small strict JSON reader and writer (RFC 8259, UTF-8). Webhook events hand their data over as a Json value.
#ifndef EMAILVALIDATION_JSON_HPP
#define EMAILVALIDATION_JSON_HPP

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace emailvalidation {

/** One JSON value. An object keeps the order of its members, a number the text it had. */
class Json {
public:
  enum class Type { null, boolean, number, string, array, object };
  using Array = std::vector<Json>;
  using Object = std::vector<std::pair<std::string, Json>>;

  Json() = default;
  Json(std::nullptr_t) {}
  Json(bool value) : type_(Type::boolean), boolean_(value) {}
  Json(int value) : Json(static_cast<std::int64_t>(value)) {}
  Json(std::int64_t value) : type_(Type::number), text_(std::to_string(value)) {}
  Json(const char *value) : type_(Type::string), text_(value) {}
  Json(std::string_view value) : type_(Type::string), text_(value) {}
  Json(std::string value) : type_(Type::string), text_(std::move(value)) {}
  Json(Array value) : type_(Type::array), array_(std::move(value)) {}
  Json(Object value) : type_(Type::object), object_(std::move(value)) {}
  template <class T> Json(const std::optional<T> &value) {
    if (value) {
      *this = Json(*value);
    }
  }

  /** Reads one JSON document; nothing when the text is not valid JSON. */
  static std::optional<Json> parse(std::string_view text);

  Type type() const noexcept { return type_; }
  bool is_null() const noexcept { return type_ == Type::null; }
  bool is_object() const noexcept { return type_ == Type::object; }
  bool is_array() const noexcept { return type_ == Type::array; }

  std::optional<bool> as_bool() const {
    return type_ == Type::boolean ? std::optional<bool>(boolean_) : std::nullopt;
  }
  std::optional<std::string> as_string() const {
    return type_ == Type::string ? std::optional<std::string>(text_) : std::nullopt;
  }
  /** A whole number that fits; nothing for a fraction, an exponent or a larger one (see number_text). */
  std::optional<std::int64_t> as_int() const;
  /** A number's own text, as it was in the document. */
  std::optional<std::string> number_text() const {
    return type_ == Type::number ? std::optional<std::string>(text_) : std::nullopt;
  }
  /** An array's items (none for any other type). */
  const Array &items() const & noexcept { return array_; }
  Array items() && { return std::move(array_); }
  /** An object's members, in order (none for any other type). */
  const Object &members() const & noexcept { return object_; }
  Object members() && { return std::move(object_); }
  /** An object's member (the last one of that name); a null value when there is none. */
  const Json &operator[](std::string_view name) const noexcept {
    const Json *found = find(name);
    return found != nullptr ? *found : null_value();
  }
  const Json *find(std::string_view name) const noexcept {
    for (auto it = object_.rbegin(); it != object_.rend(); ++it) {
      if (it->first == name) {
        return &it->second;
      }
    }
    return nullptr;
  }

  /** The value as compact JSON. */
  std::string dump() const {
    std::string out;
    write(out);
    return out;
  }

  /** Appends a JSON string, quotes included. */
  static void write_string(std::string &out, std::string_view text);

private:
  static const Json &null_value() noexcept {
    static const Json none;
    return none;
  }
  void write(std::string &out) const;

  Type type_ = Type::null;
  bool boolean_ = false;
  std::string text_;
  Array array_;
  Object object_;

  friend class JsonParser;
};

inline std::optional<std::int64_t> Json::as_int() const {
  if (type_ != Type::number || text_.find_first_of(".eE") != std::string::npos) {
    return std::nullopt;
  }
  const bool negative = text_[0] == '-';
  const std::int64_t lowest = std::numeric_limits<std::int64_t>::min();
  std::int64_t value = 0; // built up as a negative number, so that the lowest one fits
  for (std::size_t i = negative ? 1 : 0; i < text_.size(); i++) {
    const int digit = text_[i] - '0';
    if (value < (lowest + digit) / 10) {
      return std::nullopt;
    }
    value = value * 10 - digit;
  }
  if (!negative && value == lowest) {
    return std::nullopt;
  }
  return negative ? value : -value;
}

inline void Json::write_string(std::string &out, std::string_view text) {
  static constexpr char hex[] = "0123456789abcdef";
  out += '"';
  for (const char ch : text) {
    const auto c = static_cast<unsigned char>(ch);
    switch (ch) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20) {
        out += "\\u00";
        out += hex[c >> 4];
        out += hex[c & 0xF];
      } else {
        out += ch;
      }
    }
  }
  out += '"';
}

inline void Json::write(std::string &out) const {
  switch (type_) {
  case Type::null:
    out += "null";
    break;
  case Type::boolean:
    out += boolean_ ? "true" : "false";
    break;
  case Type::number:
    out += text_;
    break;
  case Type::string:
    write_string(out, text_);
    break;
  case Type::array: {
    out += '[';
    bool first = true;
    for (const Json &item : array_) {
      if (!first) {
        out += ',';
      }
      first = false;
      item.write(out);
    }
    out += ']';
    break;
  }
  case Type::object: {
    out += '{';
    bool first = true;
    for (const auto &member : object_) {
      if (!first) {
        out += ',';
      }
      first = false;
      write_string(out, member.first);
      out += ':';
      member.second.write(out);
    }
    out += '}';
    break;
  }
  }
}

/** The reader behind Json::parse. */
class JsonParser {
public:
  explicit JsonParser(std::string_view text) noexcept : text_(text) {}

  bool document(Json &out) {
    if (!value(out, 0)) {
      return false;
    }
    blanks();
    return at_ == text_.size();
  }

private:
  static constexpr int MAX_DEPTH = 64;

  bool more() const noexcept { return at_ < text_.size(); }
  bool digit() const noexcept { return more() && text_[at_] >= '0' && text_[at_] <= '9'; }
  bool take(char c) noexcept {
    if (more() && text_[at_] == c) {
      at_++;
      return true;
    }
    return false;
  }
  bool word(std::string_view w) noexcept {
    if (text_.substr(at_, w.size()) != w) {
      return false;
    }
    at_ += w.size();
    return true;
  }
  void blanks() noexcept {
    while (more() && (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\n' || text_[at_] == '\r')) {
      at_++;
    }
  }
  bool digits() noexcept {
    if (!digit()) {
      return false;
    }
    while (digit()) {
      at_++;
    }
    return true;
  }

  bool value(Json &out, int depth) {
    blanks();
    if (!more()) {
      return false;
    }
    switch (text_[at_]) {
    case 'n':
      return word("null");
    case 't':
      out = Json(true);
      return word("true");
    case 'f':
      out = Json(false);
      return word("false");
    case '"': {
      std::string s;
      if (!string(s)) {
        return false;
      }
      out = Json(std::move(s));
      return true;
    }
    case '[':
      return array(out, depth);
    case '{':
      return object(out, depth);
    default:
      return number(out);
    }
  }

  bool array(Json &out, int depth) {
    if (depth >= MAX_DEPTH) {
      return false;
    }
    at_++;
    out.type_ = Json::Type::array;
    blanks();
    if (take(']')) {
      return true;
    }
    do {
      Json item;
      if (!value(item, depth + 1)) {
        return false;
      }
      out.array_.push_back(std::move(item));
      blanks();
    } while (take(','));
    return take(']');
  }

  bool object(Json &out, int depth) {
    if (depth >= MAX_DEPTH) {
      return false;
    }
    at_++;
    out.type_ = Json::Type::object;
    blanks();
    if (take('}')) {
      return true;
    }
    do {
      blanks();
      std::string name;
      if (!more() || text_[at_] != '"' || !string(name)) {
        return false;
      }
      blanks();
      if (!take(':')) {
        return false;
      }
      Json item;
      if (!value(item, depth + 1)) {
        return false;
      }
      out.object_.emplace_back(std::move(name), std::move(item));
      blanks();
    } while (take(','));
    return take('}');
  }

  bool number(Json &out) {
    const std::size_t start = at_;
    take('-');
    if (take('0')) {
      if (digit()) {
        return false; // a leading zero
      }
    } else if (!digits()) {
      return false;
    }
    if (take('.') && !digits()) {
      return false;
    }
    if (take('e') || take('E')) {
      if (!take('+')) {
        take('-');
      }
      if (!digits()) {
        return false;
      }
    }
    out.type_ = Json::Type::number;
    out.text_ = std::string(text_.substr(start, at_ - start));
    return true;
  }

  int hex4() noexcept {
    if (text_.size() - at_ < 4) {
      return -1;
    }
    int v = 0;
    for (int i = 0; i < 4; i++) {
      const char c = text_[at_++];
      if (c >= '0' && c <= '9') {
        v = v * 16 + (c - '0');
      } else if (c >= 'a' && c <= 'f') {
        v = v * 16 + (c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        v = v * 16 + (c - 'A' + 10);
      } else {
        return -1;
      }
    }
    return v;
  }

  static void utf8(std::string &out, unsigned cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0U | (cp >> 6));
      out += static_cast<char>(0x80U | (cp & 0x3FU));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0U | (cp >> 12));
      out += static_cast<char>(0x80U | ((cp >> 6) & 0x3FU));
      out += static_cast<char>(0x80U | (cp & 0x3FU));
    } else {
      out += static_cast<char>(0xF0U | (cp >> 18));
      out += static_cast<char>(0x80U | ((cp >> 12) & 0x3FU));
      out += static_cast<char>(0x80U | ((cp >> 6) & 0x3FU));
      out += static_cast<char>(0x80U | (cp & 0x3FU));
    }
  }

  bool escape(std::string &out) {
    if (!more()) {
      return false;
    }
    const char c = text_[at_++];
    switch (c) {
    case '"':
    case '\\':
    case '/':
      out += c;
      return true;
    case 'b':
      out += '\b';
      return true;
    case 'f':
      out += '\f';
      return true;
    case 'n':
      out += '\n';
      return true;
    case 'r':
      out += '\r';
      return true;
    case 't':
      out += '\t';
      return true;
    case 'u': {
      int cp = hex4();
      if (cp < 0 || (cp >= 0xDC00 && cp <= 0xDFFF)) {
        return false; // not hexadecimal, or the second half of a pair alone
      }
      if (cp >= 0xD800 && cp <= 0xDBFF) {
        if (!take('\\') || !take('u')) {
          return false;
        }
        const int low = hex4();
        if (low < 0xDC00 || low > 0xDFFF) {
          return false;
        }
        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
      }
      utf8(out, static_cast<unsigned>(cp));
      return true;
    }
    default:
      return false;
    }
  }

  /** The length of the valid UTF-8 sequence here, 0 when it is not valid. */
  std::size_t sequence() const noexcept {
    const auto byte = [this](std::size_t i) {
      return at_ + i < text_.size() ? static_cast<unsigned char>(text_[at_ + i]) : static_cast<unsigned char>(0);
    };
    const unsigned char c = byte(0);
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    std::size_t n = 0;
    if (c < 0x80) {
      return 1;
    }
    if (c >= 0xC2 && c <= 0xDF) {
      n = 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
      n = 3;
      low = c == 0xE0 ? 0xA0 : low;
      high = c == 0xED ? 0x9F : high; // no halves of UTF-16 pairs
    } else if (c >= 0xF0 && c <= 0xF4) {
      n = 4;
      low = c == 0xF0 ? 0x90 : low;
      high = c == 0xF4 ? 0x8F : high; // nothing above U+10FFFF
    } else {
      return 0;
    }
    if (byte(1) < low || byte(1) > high) {
      return 0;
    }
    for (std::size_t i = 2; i < n; i++) {
      if (byte(i) < 0x80 || byte(i) > 0xBF) {
        return 0;
      }
    }
    return n;
  }

  bool string(std::string &out) {
    at_++;
    while (more()) {
      const char c = text_[at_];
      if (c == '"') {
        at_++;
        return true;
      }
      if (c == '\\') {
        at_++;
        if (!escape(out)) {
          return false;
        }
        continue;
      }
      if (static_cast<unsigned char>(c) < 0x20) {
        return false; // a bare control character
      }
      const std::size_t n = sequence();
      if (n == 0) {
        return false;
      }
      out.append(text_.substr(at_, n));
      at_ += n;
    }
    return false;
  }

  std::string_view text_;
  std::size_t at_ = 0;
};

inline std::optional<Json> Json::parse(std::string_view text) {
  Json out;
  if (!JsonParser(text).document(out)) {
    return std::nullopt;
  }
  return out;
}

} // namespace emailvalidation

#endif // EMAILVALIDATION_JSON_HPP
