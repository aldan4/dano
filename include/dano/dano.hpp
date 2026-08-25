// SPDX-FileCopyrightText: 2026 Andrei Ilin <ortfero@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

#pragma once

#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef DANO_WITH_TESTS
#include <doctest/doctest.h>
#endif

namespace dano {

using u8 = std::uint8_t;
using i64 = std::int64_t;
using u64 = std::uint64_t;

inline constexpr std::string_view version = "0.1.0";

// The failures a parser must report; see doc/dano_spec.md, section 5.
enum struct error {
  ok = 0,
  not_enough_memory,
  bare_word,
  key_expected,
  value_expected,
  identifier_expected,
  unterminated_string,
  unterminated_map,
  unterminated_list,
  line_break_in_string,
  malformed_number,
  number_out_of_range,
  duplicate_key,
  unexpected_character
}; // error

namespace detail {

class error_category : public std::error_category {
public:

  char const* name() const noexcept override {
    return "dano";
  }

  std::string message(int code) const override {
    switch (static_cast<dano::error>(code)) {
    case dano::error::ok:
      return "no error";
    case dano::error::not_enough_memory:
      return "not enough memory";
    case dano::error::bare_word:
      return "bare word in value position";
    case dano::error::key_expected:
      return "value where a key is expected";
    case dano::error::value_expected:
      return "key where a value is expected";
    case dano::error::identifier_expected:
      return "colon not immediately followed by an identifier";
    case dano::error::unterminated_string:
      return "unterminated string";
    case dano::error::unterminated_map:
      return "unterminated map";
    case dano::error::unterminated_list:
      return "unterminated list";
    case dano::error::line_break_in_string:
      return "line terminator inside a string";
    case dano::error::malformed_number:
      return "malformed number";
    case dano::error::number_out_of_range:
      return "number out of range";
    case dano::error::duplicate_key:
      return "duplicate key within one map";
    case dano::error::unexpected_character:
      return "character that cannot begin a token here";
    }
    return "unknown error";
  }

}; // error_category

inline const class error_category error_category;

} // namespace detail

inline std::error_code make_error_code(error e) noexcept {
  return std::error_code{static_cast<int>(e), detail::error_category};
}

// The lexer. Every routine works on a NUL-terminated source (the reader owns it
// and appends the sentinel), so none of them needs an end pointer, none of them
// allocates, and none of them recurses.
namespace detail {

inline bool is_ws(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

inline bool is_digit(char c) noexcept {
  return c >= '0' && c <= '9';
}

inline bool is_ident_start(char c) noexcept {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

inline bool is_ident_char(char c) noexcept {
  return is_ident_start(c) || is_digit(c);
}

// Comments are lexically whitespace. A lone `-` starts a number, so it ends the
// skip: `--` is the only two-character lookahead in the grammar.
inline void skip_blanks(char const*& p) noexcept {
  for (;;) {
    while (is_ws(*p))
      ++p;
    if (p[0] != '-' || p[1] != '-')
      return;
    p += 2;
    while (*p != '\n' && *p != '\0')
      ++p;
  }
}

// `p` sits on the opening quote. Contents pass through uninterpreted: there are
// no escape sequences, so a backslash is an ordinary byte.
inline std::expected<std::string_view, std::error_code>
scan_string(char const*& p) noexcept {
  char const* const first = p + 1;
  char const* q = first;
  for (;;) {
    switch (*q) {
    case '"':
      p = q + 1;
      return std::string_view{first, static_cast<std::size_t>(q - first)};
    [[unlikely]] case '\n':
    [[unlikely]] case '\r':
      return std::unexpected{make_error_code(error::line_break_in_string)};
    [[unlikely]] case '\0':
      return std::unexpected{make_error_code(error::unterminated_string)};
    default:
      ++q;
    }
  }
}

struct number_token {
  char const* first{nullptr};
  char const* last{nullptr};
  bool is_real{false};
  bool negative{false};
}; // number_token

// Validates section 2 exactly; a fraction or an exponent makes the number real.
inline std::expected<number_token, std::error_code>
scan_number(char const*& p) noexcept {
  number_token token;
  token.first = p;
  char const* q = p;
  if (*q == '-') {
    token.negative = true;
    ++q;
  }
  if (*q == '0') {
    ++q;
  } else if (is_digit(*q)) {
    while (is_digit(*q))
      ++q;
  } else {
    return std::unexpected{make_error_code(error::malformed_number)};
  }
  if (*q == '.') {
    ++q;
    if (!is_digit(*q)) [[unlikely]]
      return std::unexpected{make_error_code(error::malformed_number)};
    while (is_digit(*q))
      ++q;
    token.is_real = true;
  }
  if (*q == 'e' || *q == 'E') {
    ++q;
    if (*q == '+' || *q == '-')
      ++q;
    if (!is_digit(*q)) [[unlikely]]
      return std::unexpected{make_error_code(error::malformed_number)};
    while (is_digit(*q))
      ++q;
    token.is_real = true;
  }
  // A number may not run straight into another token: this is what rejects `01`
  // (a leading zero), `1x` and `1.2.3`.
  if (is_ident_char(*q) || *q == '.') [[unlikely]]
    return std::unexpected{make_error_code(error::malformed_number)};
  token.last = q;
  p = q;
  return token;
}

inline std::string_view lex_word(char const*& p) noexcept {
  char const* const first = p;
  while (is_ident_char(*p))
    ++p;
  return std::string_view{first, static_cast<std::size_t>(p - first)};
}

inline std::expected<dano::i64, std::error_code>
as_i64(number_token const& token) noexcept {
  char const* p = token.negative ? token.first + 1 : token.first;
  // Accumulate the magnitude: it reaches one past i64 max for the sign bit.
  u64 const limit = token.negative ? (u64{1} << 63) : (u64{1} << 63) - 1;
  u64 magnitude = 0;
  for (; p != token.last; ++p) {
    u64 const digit = static_cast<u64>(*p - '0');
    if (magnitude > (limit - digit) / 10) [[unlikely]]
      return std::unexpected{make_error_code(error::number_out_of_range)};
    magnitude = magnitude * 10 + digit;
  }
  if (token.negative)
    return static_cast<dano::i64>(u64{0} - magnitude);
  return static_cast<dano::i64>(magnitude);
}

inline std::expected<dano::u64, std::error_code>
as_u64(number_token const& token) noexcept {
  if (token.negative)
    return std::unexpected{make_error_code(error::number_out_of_range)};
  u64 const limit = ~u64{0};
  u64 value = 0;
  for (char const* p = token.first; p != token.last; ++p) {
    u64 const digit = static_cast<u64>(*p - '0');
    if (value > (limit - digit) / 10) [[unlikely]]
      return std::unexpected{make_error_code(error::number_out_of_range)};
    value = value * 10 + digit;
  }
  return value;
}

inline std::expected<double, std::error_code>
as_f64(number_token const& token) noexcept {
#if defined(__cpp_lib_to_chars)
  double result = 0.;
  auto const converted = std::from_chars(token.first, token.last, result);
  if (converted.ec == std::errc::result_out_of_range) [[unlikely]]
    return std::unexpected{make_error_code(error::number_out_of_range)};
  if (converted.ec != std::errc{} || converted.ptr != token.last) [[unlikely]]
    return std::unexpected{make_error_code(error::malformed_number)};
  return result;
#else
  // libc++ still lacks from_chars for floating point. The token is already
  // validated and the source is NUL-terminated, so strtod cannot read past it.
  // It does take the decimal point from the C locale; a program that switched
  // LC_NUMERIC away from "." gets malformed_number instead of a wrong value.
  errno = 0;
  char* end = nullptr;
  double const result = std::strtod(token.first, &end);
  if (end != token.last) [[unlikely]]
    return std::unexpected{make_error_code(error::malformed_number)};
  if (errno == ERANGE) [[unlikely]]
    return std::unexpected{make_error_code(error::number_out_of_range)};
  return result;
#endif
}

// Steps over one value without interpreting it, so a consumer that skips a value
// (or reads only part of one) can still walk on to the next.
inline std::expected<void, std::error_code>
skip_value(char const*& p) noexcept {
  skip_blanks(p);
  char const opener = *p;
  switch (opener) {
  case '"': {
    auto const scanned = scan_string(p);
    if (!scanned) [[unlikely]]
      return std::unexpected{scanned.error()};
    return {};
  }
  case '{':
  case '[':
    break;
  [[unlikely]] case ':':
  [[unlikely]] case '\0':
    return std::unexpected{make_error_code(error::value_expected)};
  default:
    if (opener == '-' || is_digit(opener)) {
      auto const scanned = scan_number(p);
      if (!scanned) [[unlikely]]
        return std::unexpected{scanned.error()};
      return {};
    }
    if (is_ident_start(opener)) {
      char const* q = p;
      auto const word = lex_word(q);
      if (word != "true" && word != "false" && word != "none") [[unlikely]]
        return std::unexpected{make_error_code(error::bare_word)};
      p = q;
      return {};
    }
    return std::unexpected{make_error_code(error::unexpected_character)};
  }
  // Containers are skipped with a depth counter rather than recursion, so no
  // document can overflow the stack. `kinds` remembers what each open bracket
  // was, to name the right error when one is closed by the wrong bracket; past
  // 64 levels that check is dropped, but the depth count stays exact.
  u64 kinds = 0; // bit set = map
  unsigned depth = 0;
  char const* q = p;
  for (;;) {
    char const c = *q;
    switch (c) {
    case '"': {
      auto const scanned = scan_string(q);
      if (!scanned) [[unlikely]]
        return std::unexpected{scanned.error()};
      continue;
    }
    case '{':
    case '[': {
      if (depth < 64) {
        u64 const bit = u64{1} << depth;
        kinds = c == '{' ? (kinds | bit) : (kinds & ~bit);
      }
      ++depth;
      ++q;
      continue;
    }
    case '}':
    case ']': {
      --depth;
      if (depth < 64) {
        bool const in_map = ((kinds >> depth) & 1) != 0;
        if (in_map != (c == '}')) [[unlikely]]
          return std::unexpected{make_error_code(
            in_map ? error::unterminated_map : error::unterminated_list)};
      }
      ++q;
      if (depth == 0) {
        p = q;
        return {};
      }
      continue;
    }
    [[unlikely]] case '\0':
      return std::unexpected{make_error_code(
        opener == '{' ? error::unterminated_map : error::unterminated_list)};
    case '-':
      if (q[1] == '-') {
        q += 2;
        while (*q != '\n' && *q != '\0')
          ++q;
      } else {
        ++q;
      }
      continue;
    default:
      ++q;
    }
  }
}

// Rescans the pairs a map has already handed out, looking for `key`. Byte-for-
// byte comparison, no memory: quadratic in the size of the map, linear for the
// small maps that documents are actually made of.
inline bool
contains_key(char const* from, char const* to, std::string_view key) noexcept {
  char const* p = from;
  while (p < to) {
    skip_blanks(p);
    if (p >= to || *p != ':')
      return false;
    ++p;
    if (lex_word(p) == key)
      return true;
    if (!skip_value(p)) [[unlikely]]
      return false;
  }
  return false;
}

// Steps the shared cursor over the value the previous next() handed out, however
// much of it the consumer read. On a malformed value the cursor is left on it,
// so the caller reports the error at the offending token.
inline std::expected<void, std::error_code>
settle(char const** cursor, char const*& pending) noexcept {
  if (pending == nullptr)
    return {};
  char const* p = pending;
  auto const skipped = skip_value(p);
  if (!skipped) {
    *cursor = pending;
    return std::unexpected{skipped.error()};
  }
  pending = nullptr;
  *cursor = p;
  return {};
}

// The spec has no code for "you asked for the wrong type", so a value of another
// class reuses the nearest lexical error.
inline std::error_code value_position_error(char c) noexcept {
  if (c == ':' || c == '\0')
    return make_error_code(error::value_expected);
  return make_error_code(error::unexpected_character);
}

// Where a key belongs, a token that could have begun a value is the spec's
// "value where a key is expected"; anything else cannot begin a token at all.
inline std::error_code key_position_error(char c) noexcept {
  if (c == '"' || c == '{' || c == '[' || c == '-' || is_digit(c)
      || is_ident_start(c))
    return make_error_code(error::key_expected);
  return make_error_code(error::unexpected_character);
}

} // namespace detail

class list;
class map;
class value {
  char const** cursor_{nullptr};
  bool root_{false};
public:

  value() noexcept = default;
  value(value const&) noexcept = default;
  value& operator = (value const&) noexcept = default;
  value(char const** c, bool root = false) noexcept: cursor_{c}, root_{root} { }

  bool is_none() noexcept;
  std::expected<bool, std::error_code>
    boolean() noexcept;
  std::expected<dano::i64, std::error_code>
    i64() noexcept;
  std::expected<dano::u64, std::error_code>
    u64() noexcept;
  std::expected<double, std::error_code>
    f64() noexcept;
  std::expected<std::string_view, std::error_code>
    string() noexcept;
  std::expected<dano::list, std::error_code>
    list() noexcept;
  std::expected<dano::map, std::error_code>
    map() noexcept;
}; // value

class list {
  char const** cursor_ {nullptr};
  char const* pending_ {nullptr};
  bool done_ {false};
public:

  list() noexcept = default;
  list(list const&) noexcept = default;
  list& operator = (list const&) noexcept = default;
  list(char const** c) noexcept: cursor_{c} { }

  bool has_next() noexcept {
    if (cursor_ == nullptr || done_) [[unlikely]]
      return false;
    if (!detail::settle(cursor_, pending_))
      return true; // let next() report it, with the cursor on the bad value
    char const* p = *cursor_;
    detail::skip_blanks(p);
    if (*p == ']') {
      *cursor_ = p + 1;
      done_ = true;
      return false;
    }
    *cursor_ = p;
    return true;
  }

  std::expected<value, std::error_code>
  next() noexcept {
    if (cursor_ == nullptr) [[unlikely]]
      return std::unexpected{make_error_code(error::unexpected_character)};
    if (done_) [[unlikely]]
      return std::unexpected{make_error_code(error::value_expected)};
    auto const settled = detail::settle(cursor_, pending_);
    if (!settled) [[unlikely]]
      return std::unexpected{settled.error()};
    char const* p = *cursor_;
    detail::skip_blanks(p);
    if (*p == ']') {
      *cursor_ = p + 1;
      done_ = true;
      return std::unexpected{make_error_code(error::value_expected)};
    }
    // End of input, or the list closed by a map's bracket.
    if (*p == '\0' || *p == '}') [[unlikely]] {
      *cursor_ = p;
      return std::unexpected{make_error_code(error::unterminated_list)};
    }
    *cursor_ = p;
    pending_ = p;
    return value{cursor_};
  }
}; // list

class map {
  char const** cursor_ {nullptr};
  char const* first_ {nullptr};
  char const* pending_ {nullptr};
  char term_ {'}'};
  bool done_ {false};
public:

  map() noexcept = default;
  map(map const&) noexcept = default;
  map& operator = (map const&) noexcept = default;
  // `term` is '}' for a written map and '\0' for the document, which is a map
  // with its braces left off.
  map(char const** c, char term = '}') noexcept
  : cursor_{c}, first_{*c}, term_{term} { }

  bool has_next() noexcept {
    if (cursor_ == nullptr || done_) [[unlikely]]
      return false;
    if (!detail::settle(cursor_, pending_))
      return true; // let next() report it, with the cursor on the bad value
    char const* p = *cursor_;
    detail::skip_blanks(p);
    if (*p == term_) {
      *cursor_ = term_ == '\0' ? p : p + 1;
      done_ = true;
      return false;
    }
    *cursor_ = p;
    return true;
  }

  std::expected<std::pair<std::string_view, value>, std::error_code>
  next() noexcept {
    if (cursor_ == nullptr) [[unlikely]]
      return std::unexpected{make_error_code(error::unexpected_character)};
    if (done_) [[unlikely]]
      return std::unexpected{make_error_code(error::key_expected)};
    auto const settled = detail::settle(cursor_, pending_);
    if (!settled) [[unlikely]]
      return std::unexpected{settled.error()};
    char const* p = *cursor_;
    detail::skip_blanks(p);
    if (*p == term_) {
      *cursor_ = term_ == '\0' ? p : p + 1;
      done_ = true;
      return std::unexpected{make_error_code(error::key_expected)};
    }
    // End of input, or the map closed by a list's bracket.
    if (*p == '\0' || (term_ != '\0' && *p == ']')) [[unlikely]] {
      *cursor_ = p;
      return std::unexpected{make_error_code(error::unterminated_map)};
    }
    if (*p != ':') [[unlikely]] {
      *cursor_ = p;
      return std::unexpected{detail::key_position_error(*p)};
    }
    char const* const key_first = p;
    ++p;
    // The colon must touch the identifier: no whitespace, no comment between.
    if (!detail::is_ident_start(*p)) [[unlikely]] {
      *cursor_ = key_first;
      return std::unexpected{make_error_code(error::identifier_expected)};
    }
    auto const key = detail::lex_word(p);
    if (detail::contains_key(first_, key_first, key)) [[unlikely]] {
      *cursor_ = key_first;
      return std::unexpected{make_error_code(error::duplicate_key)};
    }
    *cursor_ = p;
    pending_ = p;
    return std::pair<std::string_view, value>{key, value{cursor_}};
  }
}; // map

// Each accessor parses from a copy of the cursor and moves the real one only on
// success, so a failed read costs nothing: the value can be tried as another
// type, or reported with the cursor still on it.

inline bool value::is_none() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return false;
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (!detail::is_ident_start(*p))
    return false;
  if (detail::lex_word(p) != "none")
    return false;
  *cursor_ = p;
  return true;
}

inline std::expected<bool, std::error_code>
value::boolean() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return std::unexpected{make_error_code(error::unexpected_character)};
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (!detail::is_ident_start(*p))
    return std::unexpected{detail::value_position_error(*p)};
  auto const word = detail::lex_word(p);
  if (word == "none")
    return std::unexpected{make_error_code(error::unexpected_character)};
  if (word != "true" && word != "false") [[unlikely]]
    return std::unexpected{make_error_code(error::bare_word)};
  *cursor_ = p;
  return word == "true";
}

inline std::expected<dano::u64, std::error_code>
value::u64() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return std::unexpected{make_error_code(error::unexpected_character)};
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (*p != '-' && !detail::is_digit(*p))
    return std::unexpected{detail::value_position_error(*p)};
  auto const token = detail::scan_number(p);
  if (!token) [[unlikely]]
    return std::unexpected{token.error()};
  if (token->is_real)
    return std::unexpected{make_error_code(error::number_out_of_range)};
  auto const parsed = detail::as_u64(*token);
  if (!parsed) [[unlikely]]
    return std::unexpected{parsed.error()};
  *cursor_ = p;
  return *parsed;
}

inline std::expected<dano::i64, std::error_code>
value::i64() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return std::unexpected{make_error_code(error::unexpected_character)};
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (*p != '-' && !detail::is_digit(*p))
    return std::unexpected{detail::value_position_error(*p)};
  auto const token = detail::scan_number(p);
  if (!token) [[unlikely]]
    return std::unexpected{token.error()};
  if (token->is_real)
    return std::unexpected{make_error_code(error::number_out_of_range)};
  auto const parsed = detail::as_i64(*token);
  if (!parsed) [[unlikely]]
    return std::unexpected{parsed.error()};
  *cursor_ = p;
  return *parsed;
}

inline std::expected<double, std::error_code>
value::f64() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return std::unexpected{make_error_code(error::unexpected_character)};
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (*p != '-' && !detail::is_digit(*p))
    return std::unexpected{detail::value_position_error(*p)};
  auto const token = detail::scan_number(p);
  if (!token) [[unlikely]]
    return std::unexpected{token.error()};
  auto const parsed = detail::as_f64(*token);
  if (!parsed) [[unlikely]]
    return std::unexpected{parsed.error()};
  *cursor_ = p;
  return *parsed;
}

inline std::expected<std::string_view, std::error_code>
value::string() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return std::unexpected{make_error_code(error::unexpected_character)};
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (*p != '"')
    return std::unexpected{detail::value_position_error(*p)};
  auto const scanned = detail::scan_string(p);
  if (!scanned) [[unlikely]]
    return std::unexpected{scanned.error()};
  *cursor_ = p;
  return *scanned;
}

inline std::expected<dano::list, std::error_code>
value::list() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return std::unexpected{make_error_code(error::unexpected_character)};
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (*p != '[')
    return std::unexpected{detail::value_position_error(*p)};
  *cursor_ = p + 1;
  return dano::list{cursor_};
}

inline std::expected<dano::map, std::error_code>
value::map() noexcept {
  if (cursor_ == nullptr) [[unlikely]]
    return std::unexpected{make_error_code(error::unexpected_character)};
  char const* p = *cursor_;
  detail::skip_blanks(p);
  *cursor_ = p; // blanks belong to no value: stop on the token
  if (root_)
    return dano::map{cursor_, '\0'};
  if (*p != '{')
    return std::unexpected{detail::value_position_error(*p)};
  *cursor_ = p + 1;
  return dano::map{cursor_, '}'};
}

// The text a reader owns. Both readers hold one of these: it is the only thing
// in the library that allocates, and the only thing that knows where the bytes
// came from.
namespace detail {

class source {
  std::unique_ptr<char[]> text_;

  char const* cursor_ {nullptr};

public:

  source() noexcept = default;
  source(source const&) = delete;
  source& operator = (source const&) = delete;
  source(source&&) noexcept = default;
  source& operator = (source&&) noexcept = default;

  // Puts the cursor back on the first byte and hands out its address. Views
  // share that one cursor, so they are valid only while this source stays where
  // it is: moving or destroying it invalidates them.
  char const** rewind() noexcept {
    static constexpr char empty = '\0';
    cursor_ = text_ ? text_.get() : &empty;
    return &cursor_;
  }

  // Byte offset the cursor stands on - the position of the offending token
  // after a failed read (section 5 asks for the position of an error).
  std::size_t offset() const noexcept {
    if (!text_ || cursor_ == nullptr) [[unlikely]]
      return 0;
    return static_cast<std::size_t>(cursor_ - text_.get());
  }

  // Where that offset falls, counted in lines and in bytes from the start of
  // the line, both from 1. Counting happens here rather than as the parser
  // walks: an error path can afford one pass over the text, and every read
  // would otherwise pay for a counter it almost never looks at.
  std::size_t line() const noexcept {
    if (!text_ || cursor_ == nullptr) [[unlikely]]
      return 1;
    std::size_t line = 1;
    for (char const* p = text_.get(); p != cursor_; ++p)
      if (*p == '\n')
        ++line;
    return line;
  }

  std::size_t column() const noexcept {
    if (!text_ || cursor_ == nullptr) [[unlikely]]
      return 1;
    char const* const first = text_.get();
    for (char const* p = cursor_; p != first; --p)
      if (p[-1] == '\n')
        return static_cast<std::size_t>(cursor_ - p) + 1;
    return static_cast<std::size_t>(cursor_ - first) + 1;
  }

  static std::expected<source, std::error_code>
  from_text(std::string_view text) noexcept {
    auto owned = std::unique_ptr<char[]>{
      new (std::nothrow) char[text.size() + 1]};
    if (!owned) [[unlikely]]
      return std::unexpected{make_error_code(error::not_enough_memory)};
    if (!text.empty())
      std::memcpy(owned.get(), text.data(), text.size());
    owned[text.size()] = '\0';
    // The lexer stops on that sentinel, so the text itself must not hold a NUL.
    if (std::memchr(owned.get(), '\0', text.size()) != nullptr) [[unlikely]]
      return std::unexpected{make_error_code(error::unexpected_character)};
    return source{std::move(owned)};
  }

  static std::expected<source, std::error_code>
  from_file(std::string_view path) noexcept {
    char name[1024];
    if (path.size() >= sizeof(name)) [[unlikely]]
      return std::unexpected{
        std::error_code{ENAMETOOLONG, std::generic_category()}};
    if (!path.empty())
      std::memcpy(name, path.data(), path.size());
    name[path.size()] = '\0';
    std::FILE* const file = std::fopen(name, "rb");
    if (file == nullptr) [[unlikely]]
      return std::unexpected{std::error_code{errno, std::generic_category()}};
    long size = -1;
    if (std::fseek(file, 0, SEEK_END) == 0)
      size = std::ftell(file);
    if (size < 0) [[unlikely]] {
      int const code = errno;
      std::fclose(file);
      return std::unexpected{std::error_code{code, std::generic_category()}};
    }
    std::rewind(file);
    auto const length = static_cast<std::size_t>(size);
    auto owned = std::unique_ptr<char[]>{new (std::nothrow) char[length + 1]};
    if (!owned) [[unlikely]] {
      std::fclose(file);
      return std::unexpected{make_error_code(error::not_enough_memory)};
    }
    std::size_t const count = std::fread(owned.get(), 1, length, file);
    int const code = std::ferror(file) == 0 ? 0 : errno;
    std::fclose(file);
    if (code != 0) [[unlikely]]
      return std::unexpected{std::error_code{code, std::generic_category()}};
    owned[count] = '\0';
    if (std::memchr(owned.get(), '\0', count) != nullptr) [[unlikely]]
      return std::unexpected{make_error_code(error::unexpected_character)};
    return source{std::move(owned)};
  }

private:

  explicit source(std::unique_ptr<char[]> text) noexcept
  : text_{std::move(text)}
  { }

}; // source

} // namespace detail

class reader {
  detail::source source_;

public:

  reader() noexcept = default;
  reader(reader const&) = delete;
  reader& operator = (reader const&) = delete;
  reader(reader&&) noexcept = default;
  reader& operator = (reader&&) noexcept = default;

  // The document is a map with its braces left off. The views it hands out live
  // only as long as this reader stays put; calling root() again rewinds, and
  // the document can be read from the top.
  value root() noexcept {
    return value{source_.rewind(), true};
  }

  // Where the cursor stands: the byte offset of the offending token after a
  // failed read, and the line and column it falls on, both counted from 1.
  std::size_t offset() const noexcept {
    return source_.offset();
  }

  std::size_t line() const noexcept {
    return source_.line();
  }

  std::size_t column() const noexcept {
    return source_.column();
  }

  static std::expected<reader, std::error_code>
  from_text(std::string_view text) noexcept {
    auto loaded = detail::source::from_text(text);
    if (!loaded) [[unlikely]]
      return std::unexpected{loaded.error()};
    return reader{std::move(*loaded)};
  }

  static std::expected<reader, std::error_code>
  from_file(std::string_view path) noexcept {
    auto loaded = detail::source::from_file(path);
    if (!loaded) [[unlikely]]
      return std::unexpected{loaded.error()};
    return reader{std::move(*loaded)};
  }

private:

  explicit reader(detail::source source) noexcept
  : source_{std::move(source)}
  { }

}; // reader

} // namespace dano

// A .danl file is a stream of independent values, one to a line: the same lexer
// and the same value grammar, with the line terminator promoted to a separator.
// See doc/dano_spec.md, section 4.
namespace danl {

using error = dano::error;
using value = dano::value;
using list = dano::list;
using map = dano::map;

class stream {
  char const** cursor_ {nullptr};
  char const* next_ {nullptr};
  bool done_ {false};

public:

  stream() noexcept = default;
  stream(stream const&) noexcept = default;
  stream& operator = (stream const&) noexcept = default;
  stream(char const** c) noexcept: cursor_{c} { }

  bool has_next() noexcept {
    if (cursor_ == nullptr || done_) [[unlikely]]
      return false;
    settle();
    char const* p = *cursor_;
    // Empty and comment-only lines carry no record.
    dano::detail::skip_blanks(p);
    *cursor_ = p;
    if (*p == '\0') {
      done_ = true;
      return false;
    }
    return true;
  }

  // A record is checked whole before it is handed out: one value, ending on the
  // line it began, with nothing but blanks or a comment after it.
  std::expected<value, std::error_code>
  next() noexcept {
    if (cursor_ == nullptr) [[unlikely]]
      return std::unexpected{dano::make_error_code(error::unexpected_character)};
    if (done_) [[unlikely]]
      return std::unexpected{dano::make_error_code(error::value_expected)};
    settle();
    char const* p = *cursor_;
    dano::detail::skip_blanks(p);
    *cursor_ = p;
    if (*p == '\0') {
      done_ = true;
      return std::unexpected{dano::make_error_code(error::value_expected)};
    }
    char const* end = p;
    auto const skipped = dano::detail::skip_value(end);
    if (!skipped) [[unlikely]]
      return std::unexpected{skipped.error()};
    // Nothing but a string can hold a line break, and a string may not, so a
    // record that runs over the end of its line is an unclosed container.
    char const* const line_end = std::strchr(p, '\n'); // nullptr on the last line
    if (line_end != nullptr && end > line_end) [[unlikely]] {
      auto const unclosed = *p == '{' ? error::unterminated_map
                          : *p == '[' ? error::unterminated_list
                                      : error::unexpected_character;
      return std::unexpected{dano::make_error_code(unclosed)};
    }
    char const* rest = end;
    while (rest != line_end && *rest != '\0' && dano::detail::is_ws(*rest))
      ++rest;
    // Only a comment may share the line with a record.
    if (rest != line_end && *rest != '\0'
        && !(rest[0] == '-' && rest[1] == '-')) [[unlikely]] {
      *cursor_ = rest;
      return std::unexpected{dano::make_error_code(error::unexpected_character)};
    }
    next_ = end;
    return value{cursor_};
  }

  // An error stops the stream on the record that caused it. Section 4 lets a
  // reader report a bad line and go on with the next one; this is how. It steps
  // over the rest of the line, whatever it holds, and says whether more remains.
  bool skip_record() noexcept {
    if (cursor_ == nullptr || done_) [[unlikely]]
      return false;
    next_ = nullptr;
    char const* p = *cursor_;
    while (*p != '\n' && *p != '\0')
      ++p;
    if (*p == '\n')
      ++p;
    *cursor_ = p;
    return has_next();
  }

private:

  // Steps over the record handed out last, read or not: next() already knows
  // where it ends, so unlike a map or a list this costs nothing.
  void settle() noexcept {
    if (next_ == nullptr)
      return;
    *cursor_ = next_;
    next_ = nullptr;
  }

}; // stream

class reader {
  dano::detail::source source_;

public:

  reader() noexcept = default;
  reader(reader const&) = delete;
  reader& operator = (reader const&) = delete;
  reader(reader&&) noexcept = default;
  reader& operator = (reader&&) noexcept = default;

  // The stream it hands out lives only as long as this reader stays put;
  // calling records() again rewinds to the first line.
  stream records() noexcept {
    return stream{source_.rewind()};
  }

  // Where the cursor stands: the byte offset of the offending token after a
  // failed read, and the line and column it falls on, both counted from 1.
  std::size_t offset() const noexcept {
    return source_.offset();
  }

  std::size_t line() const noexcept {
    return source_.line();
  }

  std::size_t column() const noexcept {
    return source_.column();
  }

  static std::expected<reader, std::error_code>
  from_text(std::string_view text) noexcept {
    auto loaded = dano::detail::source::from_text(text);
    if (!loaded) [[unlikely]]
      return std::unexpected{loaded.error()};
    return reader{std::move(*loaded)};
  }

  static std::expected<reader, std::error_code>
  from_file(std::string_view path) noexcept {
    auto loaded = dano::detail::source::from_file(path);
    if (!loaded) [[unlikely]]
      return std::unexpected{loaded.error()};
    return reader{std::move(*loaded)};
  }

private:

  explicit reader(dano::detail::source source) noexcept
  : source_{std::move(source)}
  { }

}; // reader

} // namespace danl

// Lets a dano::error convert and compare as a std::error_code on its own.
template<>
struct std::is_error_code_enum<dano::error> : std::true_type {};

#ifdef DANO_WITH_TESTS

namespace {

// Reads a value whole, whatever it turns out to be, and returns the first error
// the document produces. Used by the tests to force a full parse.
std::error_code dano_walk(dano::value v);

// A value of another type is not a defect in the document, only a wrong guess.
inline bool dano_is_mismatch(std::error_code ec) {
  return ec == dano::error::unexpected_character
      || ec == dano::error::value_expected;
}

inline std::error_code dano_walk_list(dano::list l) {
  while (l.has_next()) {
    auto const item = l.next();
    if (!item.has_value())
      return item.error();
    auto const ec = dano_walk(*item);
    if (ec)
      return ec;
  }
  return {};
}

inline std::error_code dano_walk_map(dano::map m) {
  while (m.has_next()) {
    auto pair = m.next();
    if (!pair.has_value())
      return pair.error();
    auto const ec = dano_walk(pair->second);
    if (ec)
      return ec;
  }
  return {};
}

inline std::error_code dano_walk(dano::value v) {
  if (v.is_none())
    return {};
  auto const b = v.boolean();
  if (b.has_value())
    return {};
  if (!dano_is_mismatch(b.error()))
    return b.error();
  auto const s = v.string();
  if (s.has_value())
    return {};
  if (!dano_is_mismatch(s.error()))
    return s.error();
  auto const f = v.f64();
  if (f.has_value())
    return {};
  if (!dano_is_mismatch(f.error()))
    return f.error();
  auto l = v.list();
  if (l.has_value())
    return dano_walk_list(*l);
  auto m = v.map();
  if (m.has_value())
    return dano_walk_map(*m);
  return f.error();
}

} // anonymous namespace

TEST_SUITE("dano") {

SCENARIO("version") {
    static_assert(dano::version == "0.1.0");
}

SCENARIO("error code") {
    std::error_code const ok = dano::error::ok;
    REQUIRE_FALSE(ok);

    std::error_code const ec = dano::error::duplicate_key;
    REQUIRE(bool(ec));
    REQUIRE_EQ(ec, dano::error::duplicate_key);
    REQUIRE_EQ(ec.value(), static_cast<int>(dano::error::duplicate_key));
    REQUIRE_EQ(ec.category().name(), std::string_view{"dano"});
    REQUIRE_EQ(ec.message(), "duplicate key within one map");
}

SCENARIO("empty document") {
    auto empty = dano::reader::from_text("");
    REQUIRE(empty.has_value());
    auto root = empty->root().map();
    REQUIRE(root.has_value());
    REQUIRE_FALSE(root->has_next());

    // Comments and CRLF line ends carry nothing.
    auto blank = dano::reader::from_text("-- a note\r\n\r\n-- another\r\n");
    REQUIRE(blank.has_value());
    auto blank_root = blank->root().map();
    REQUIRE(blank_root.has_value());
    REQUIRE_FALSE(blank_root->has_next());
}

SCENARIO("scalar values") {
    auto source = dano::reader::from_text(
      R"(:i 42 :n -7 :r -1.5 :e 6.02e23 :s "text" :t true :f false :z none)");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    auto i = root->next();
    REQUIRE(i.has_value());
    REQUIRE_EQ(i->first, "i");
    REQUIRE_EQ(i->second.i64(), 42);

    auto n = root->next();
    REQUIRE(n.has_value());
    REQUIRE_EQ(n->first, "n");
    REQUIRE_EQ(n->second.i64(), -7);

    // A successful read consumes the value, so each one is read once.
    auto r = root->next();
    REQUIRE(r.has_value());
    REQUIRE_EQ(r->first, "r");
    auto const r_value = r->second.f64();
    REQUIRE(r_value.has_value());
    REQUIRE_EQ(*r_value, doctest::Approx(-1.5));

    auto e = root->next();
    REQUIRE(e.has_value());
    auto const e_value = e->second.f64();
    REQUIRE(e_value.has_value());
    REQUIRE_EQ(*e_value, doctest::Approx(6.02e23));

    auto s = root->next();
    REQUIRE(s.has_value());
    REQUIRE_EQ(s->second.string(), "text");

    auto t = root->next();
    REQUIRE(t.has_value());
    REQUIRE_EQ(t->second.boolean(), true);

    auto f = root->next();
    REQUIRE(f.has_value());
    REQUIRE_EQ(f->second.boolean(), false);

    auto z = root->next();
    REQUIRE(z.has_value());
    REQUIRE(z->second.is_none());

    REQUIRE_FALSE(root->has_next());
}

SCENARIO("integer range") {
    auto source = dano::reader::from_text(
      ":max 9223372036854775807 :min -9223372036854775808"
      " :big 18446744073709551615 :over 18446744073709551616 :zero -0");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    auto max = root->next();
    REQUIRE(max.has_value());
    REQUIRE_EQ(max->second.i64(), 9223372036854775807LL);

    auto min = root->next();
    REQUIRE(min.has_value());
    REQUIRE_EQ(min->second.i64(), (-9223372036854775807LL - 1));

    auto big = root->next();
    REQUIRE(big.has_value());
    // The failed read comes first: it leaves the value there to be read again.
    REQUIRE_EQ(big->second.i64().error(), dano::error::number_out_of_range);
    REQUIRE_EQ(big->second.u64(), 18446744073709551615ULL);

    auto over = root->next();
    REQUIRE(over.has_value());
    REQUIRE_EQ(over->second.u64().error(), dano::error::number_out_of_range);

    auto zero = root->next();
    REQUIRE(zero.has_value());
    // A negative token is never unsigned, even at zero.
    REQUIRE_EQ(zero->second.u64().error(), dano::error::number_out_of_range);
    REQUIRE_EQ(zero->second.i64(), 0);
}

SCENARIO("reals") {
    auto source = dano::reader::from_text(
      ":whole 42 :frac 0.125 :exp 1E+3 :tiny -2.5e-4 :huge 1e400");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    auto whole = root->next();
    REQUIRE(whole.has_value());
    auto const whole_value = whole->second.f64();
    REQUIRE(whole_value.has_value());
    REQUIRE_EQ(*whole_value, doctest::Approx(42.));

    auto frac = root->next();
    REQUIRE(frac.has_value());
    // A real is not an integer, whatever it looks like.
    REQUIRE_EQ(frac->second.i64().error(), dano::error::number_out_of_range);
    auto const frac_value = frac->second.f64();
    REQUIRE(frac_value.has_value());
    REQUIRE_EQ(*frac_value, doctest::Approx(0.125));

    auto exp = root->next();
    REQUIRE(exp.has_value());
    auto const exp_value = exp->second.f64();
    REQUIRE(exp_value.has_value());
    REQUIRE_EQ(*exp_value, doctest::Approx(1000.));

    auto tiny = root->next();
    REQUIRE(tiny.has_value());
    auto const tiny_value = tiny->second.f64();
    REQUIRE(tiny_value.has_value());
    REQUIRE_EQ(*tiny_value, doctest::Approx(-2.5e-4));

    auto huge = root->next();
    REQUIRE(huge.has_value());
    REQUIRE_EQ(huge->second.f64().error(), dano::error::number_out_of_range);
}

SCENARIO("strings pass through uninterpreted") {
    auto source = dano::reader::from_text(
      R"(:empty "" :spaced " a b " :slash "c:\path\n" :dash "-- not a comment")");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    auto empty = root->next();
    REQUIRE(empty.has_value());
    REQUIRE_EQ(empty->second.string(), "");

    auto spaced = root->next();
    REQUIRE(spaced.has_value());
    REQUIRE_EQ(spaced->second.string(), " a b ");

    auto slash = root->next();
    REQUIRE(slash.has_value());
    REQUIRE_EQ(slash->second.string(), R"(c:\path\n)");

    auto dash = root->next();
    REQUIRE(dash.has_value());
    REQUIRE_EQ(dash->second.string(), "-- not a comment");
}

SCENARIO("literals are ordinary keys") {
    auto source = dano::reader::from_text(":true 1 :none 2 :_x 3 :a9 4");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    std::string_view keys[4];
    for (auto& key: keys) {
        auto pair = root->next();
        REQUIRE(pair.has_value());
        key = pair->first;
    }
    REQUIRE_EQ(keys[0], "true");
    REQUIRE_EQ(keys[1], "none");
    REQUIRE_EQ(keys[2], "_x");
    REQUIRE_EQ(keys[3], "a9");
    REQUIRE_FALSE(root->has_next());
}

SCENARIO("nesting") {
    auto source = dano::reader::from_text(R"(
      :outer {
        :items [ 1 "two" [ 3 ] { :four 4 } true ]  -- heterogeneous
        :inner { :deep { :deeper none } }
      }
    )");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    auto outer = root->next();
    REQUIRE(outer.has_value());
    auto outer_map = outer->second.map();
    REQUIRE(outer_map.has_value());

    auto items = outer_map->next();
    REQUIRE(items.has_value());
    REQUIRE_EQ(items->first, "items");
    auto items_list = items->second.list();
    REQUIRE(items_list.has_value());

    REQUIRE(items_list->has_next());
    auto one = items_list->next();
    REQUIRE(one.has_value());
    REQUIRE_EQ(one->i64(), 1);

    auto two = items_list->next();
    REQUIRE(two.has_value());
    REQUIRE_EQ(two->string(), "two");

    auto three = items_list->next();
    REQUIRE(three.has_value());
    auto three_list = three->list();
    REQUIRE(three_list.has_value());
    auto three_item = three_list->next();
    REQUIRE(three_item.has_value());
    REQUIRE_EQ(three_item->i64(), 3);
    REQUIRE_FALSE(three_list->has_next());

    auto four = items_list->next();
    REQUIRE(four.has_value());
    auto four_map = four->map();
    REQUIRE(four_map.has_value());
    auto four_pair = four_map->next();
    REQUIRE(four_pair.has_value());
    REQUIRE_EQ(four_pair->first, "four");
    REQUIRE_EQ(four_pair->second.i64(), 4);

    auto last = items_list->next();
    REQUIRE(last.has_value());
    REQUIRE_EQ(last->boolean(), true);
    REQUIRE_FALSE(items_list->has_next());

    // The parent picks up where the list left off.
    auto inner = outer_map->next();
    REQUIRE(inner.has_value());
    REQUIRE_EQ(inner->first, "inner");
    REQUIRE_FALSE(dano_walk(inner->second));
    REQUIRE_FALSE(outer_map->has_next());
    REQUIRE_FALSE(root->has_next());
}

SCENARIO("values may be left unread") {
    auto source = dano::reader::from_text(
      R"(:a { :b [1 2 3] } :c 7 :d "z" :e [ { :f none } ])");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    // Walk the document reading keys only: every value is stepped over, however
    // deeply nested, and iteration stays on the top level.
    std::string_view keys[4];
    for (auto& key: keys) {
        auto pair = root->next();
        REQUIRE(pair.has_value());
        key = pair->first;
    }
    REQUIRE_EQ(keys[0], "a");
    REQUIRE_EQ(keys[1], "c");
    REQUIRE_EQ(keys[2], "d");
    REQUIRE_EQ(keys[3], "e");
    REQUIRE_FALSE(root->has_next());
}

SCENARIO("partly read values do not derail the walk") {
    auto source = dano::reader::from_text(
      R"(:a { :x 1 :y 2 :z 3 } :b [ 1 2 3 ] :c "done")");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    auto a = root->next();
    REQUIRE(a.has_value());
    REQUIRE_EQ(a->first, "a");
    auto a_map = a->second.map();
    REQUIRE(a_map.has_value());
    auto x = a_map->next();       // read one pair of three, then walk away
    REQUIRE(x.has_value());
    REQUIRE_EQ(x->first, "x");

    auto b = root->next();
    REQUIRE(b.has_value());
    REQUIRE_EQ(b->first, "b");
    auto b_list = b->second.list();
    REQUIRE(b_list.has_value());
    auto b_first = b_list->next(); // read one item of three, then walk away
    REQUIRE(b_first.has_value());
    REQUIRE_EQ(b_first->i64(), 1);

    auto c = root->next();
    REQUIRE(c.has_value());
    REQUIRE_EQ(c->first, "c");
    REQUIRE_EQ(c->second.string(), "done");
    REQUIRE_FALSE(root->has_next());
}

SCENARIO("a failed read leaves the cursor alone") {
    auto source = dano::reader::from_text(R"(:s "hi" :n 5)");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());

    auto s = root->next();
    REQUIRE(s.has_value());
    // Guess wrong four times, then read the value for what it is.
    REQUIRE_EQ(s->second.i64().error(), dano::error::unexpected_character);
    REQUIRE_EQ(s->second.f64().error(), dano::error::unexpected_character);
    REQUIRE_EQ(s->second.boolean().error(), dano::error::unexpected_character);
    REQUIRE_FALSE(s->second.is_none());
    REQUIRE_EQ(s->second.string(), "hi");

    auto n = root->next();
    REQUIRE(n.has_value());
    REQUIRE_EQ(n->second.string().error(), dano::error::unexpected_character);
    REQUIRE_EQ(n->second.i64(), 5);
    REQUIRE_FALSE(root->has_next());
}

SCENARIO("a document can be read again") {
    auto source = dano::reader::from_text(":a 1 :b 2");
    REQUIRE(source.has_value());
    for (int pass = 0; pass != 2; ++pass) {
        auto root = source->root().map();
        REQUIRE(root.has_value());
        auto a = root->next();
        REQUIRE(a.has_value());
        REQUIRE_EQ(a->first, "a");
        REQUIRE_EQ(a->second.i64(), 1);
        auto b = root->next();
        REQUIRE(b.has_value());
        REQUIRE_EQ(b->first, "b");
        REQUIRE_EQ(b->second.i64(), 2);
        REQUIRE_FALSE(root->has_next());
    }
}

SCENARIO("duplicate keys") {
    auto source = dano::reader::from_text(":a 1 :b 2 :a 3");
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());
    REQUIRE_EQ(dano_walk_map(*root), dano::error::duplicate_key);
    // The cursor stands on the offending token: the third pair's colon.
    REQUIRE_EQ(source->offset(), 10);

    // The same key in a sibling or a nested map is a different map's business.
    auto siblings = dano::reader::from_text(":x { :k 1 } :y { :k 2 } :k { :k 3 }");
    REQUIRE(siblings.has_value());
    auto siblings_root = siblings->root().map();
    REQUIRE(siblings_root.has_value());
    REQUIRE_FALSE(dano_walk_map(*siblings_root));
}

SCENARIO("an error carries a line and a column") {
    auto source = dano::reader::from_text(
      ":a 1\n"
      ":b {\n"
      "  :c yes\n"
      "}\n");
    REQUIRE(source.has_value());
    // Nothing has been read yet: the cursor is on the first byte.
    REQUIRE_EQ(source->line(), 1);
    REQUIRE_EQ(source->column(), 1);

    auto root = source->root().map();
    REQUIRE(root.has_value());
    REQUIRE_EQ(dano_walk_map(*root), dano::error::bare_word);
    // The bare word, not the key in front of it or the blanks before it.
    REQUIRE_EQ(source->line(), 3);
    REQUIRE_EQ(source->column(), 6);
    REQUIRE_EQ(source->offset(), 15);
}

SCENARIO("syntax errors") {
    auto rejects = [](std::string_view text, dano::error expected) {
        auto source = dano::reader::from_text(text);
        REQUIRE(source.has_value());
        auto root = source->root().map();
        REQUIRE(root.has_value());
        REQUIRE_EQ(dano_walk_map(*root), expected);
    };

    rejects(":a yes", dano::error::bare_word);
    rejects(":a TRUE", dano::error::bare_word);
    rejects(":a 1 2", dano::error::key_expected);
    rejects(R"(:a 1 "b" 2)", dano::error::key_expected);
    rejects(":a :b 1", dano::error::value_expected);
    rejects(": a 1", dano::error::identifier_expected);
    rejects(":-a 1", dano::error::identifier_expected);
    rejects(R"(:a "abc)", dano::error::unterminated_string);
    rejects(":a { :b 1", dano::error::unterminated_map);
    rejects(":a [ 1 2", dano::error::unterminated_list);
    rejects(":a [ 1 }", dano::error::unterminated_list);
    rejects(":a \"one\ntwo\"", dano::error::line_break_in_string);
    rejects(":a 01", dano::error::malformed_number);
    rejects(":a 1.", dano::error::malformed_number);
    rejects(":a 1e", dano::error::malformed_number);
    rejects(":a -", dano::error::malformed_number);
    rejects(":a 1.2.3", dano::error::malformed_number);
    rejects(":a @", dano::error::unexpected_character);
    rejects("@ 1", dano::error::unexpected_character);
    rejects(":a [ 1 @ ]", dano::error::unexpected_character);

    // A document is a map; a bare value at the top is a value where a key belongs.
    rejects("42", dano::error::key_expected);
}

SCENARIO("deep nesting does not recurse") {
    // A recursive skip would run out of stack here; the lexer counts depth.
    int const depth = 4000;
    std::string text = ":deep ";
    for (int i = 0; i != depth; ++i)
        text += i % 2 == 0 ? "[ " : "{ :k ";
    text += "1 ";
    for (int i = depth - 1; i >= 0; --i)
        text += i % 2 == 0 ? "] " : "} ";
    text += ":after 2";

    auto source = dano::reader::from_text(text);
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());
    auto deep = root->next();
    REQUIRE(deep.has_value());
    REQUIRE_EQ(deep->first, "deep");
    // The value is never read: stepping over it must land on the next pair.
    auto after = root->next();
    REQUIRE(after.has_value());
    REQUIRE_EQ(after->first, "after");
    REQUIRE_EQ(after->second.i64(), 2);
    REQUIRE_FALSE(root->has_next());
}

SCENARIO("reading from a file") {
    char const* const path = "/tmp/dano-from-file-test.dano";
    std::FILE* const file = std::fopen(path, "wb");
    REQUIRE(file != nullptr);
    std::string_view const text = ":greeting \"hello\" :count 3";
    REQUIRE_EQ(std::fwrite(text.data(), 1, text.size(), file), text.size());
    std::fclose(file);

    auto source = dano::reader::from_file(path);
    REQUIRE(source.has_value());
    auto root = source->root().map();
    REQUIRE(root.has_value());
    auto greeting = root->next();
    REQUIRE(greeting.has_value());
    REQUIRE_EQ(greeting->first, "greeting");
    REQUIRE_EQ(greeting->second.string(), "hello");
    auto count = root->next();
    REQUIRE(count.has_value());
    REQUIRE_EQ(count->second.i64(), 3);
    REQUIRE_FALSE(root->has_next());
    std::remove(path);

    auto missing = dano::reader::from_file("/tmp/dano-no-such-file-4a1b.dano");
    REQUIRE_FALSE(missing.has_value());
    REQUIRE_EQ(missing.error(), std::errc::no_such_file_or_directory);
}

SCENARIO("a source with a NUL byte is rejected") {
    auto const source = dano::reader::from_text(std::string_view{":a 1\0:b 2", 9});
    REQUIRE_FALSE(source.has_value());
    REQUIRE_EQ(source.error(), dano::error::unexpected_character);
}

} // dano

TEST_SUITE("danl") {

SCENARIO("empty stream") {
    auto empty = danl::reader::from_text("");
    REQUIRE(empty.has_value());
    auto empty_records = empty->records();
    REQUIRE_FALSE(empty_records.has_next());

    // Blank and comment-only lines carry no record.
    auto blank = danl::reader::from_text("\n\n-- just a note\n   \r\n");
    REQUIRE(blank.has_value());
    auto blank_records = blank->records();
    REQUIRE_FALSE(blank_records.has_next());
}

SCENARIO("records of any type") {
    auto source = danl::reader::from_text(
      "42\n"
      "\"a string\"\n"
      "true\n"
      "none\n"
      "\n"
      "[ 1 2 3 ]\n"
      "{ :k \"v\" }   -- a record may share its line with a comment\n"
      "-1.5\n");
    REQUIRE(source.has_value());
    auto records = source->records();

    REQUIRE(records.has_next());
    auto number = records.next();
    REQUIRE(number.has_value());
    REQUIRE_EQ(number->i64(), 42);

    auto text = records.next();
    REQUIRE(text.has_value());
    REQUIRE_EQ(text->string(), "a string");

    auto flag = records.next();
    REQUIRE(flag.has_value());
    REQUIRE_EQ(flag->boolean(), true);

    auto nothing = records.next();
    REQUIRE(nothing.has_value());
    REQUIRE(nothing->is_none());

    auto items = records.next();
    REQUIRE(items.has_value());
    auto item_list = items->list();
    REQUIRE(item_list.has_value());
    for (int i = 1; i != 4; ++i) {
        REQUIRE(item_list->has_next());
        auto item = item_list->next();
        REQUIRE(item.has_value());
        REQUIRE_EQ(item->i64(), i);
    }
    REQUIRE_FALSE(item_list->has_next());

    auto pairs = records.next();
    REQUIRE(pairs.has_value());
    auto pair_map = pairs->map();
    REQUIRE(pair_map.has_value());
    auto pair = pair_map->next();
    REQUIRE(pair.has_value());
    REQUIRE_EQ(pair->first, "k");
    REQUIRE_EQ(pair->second.string(), "v");

    auto real = records.next();
    REQUIRE(real.has_value());
    auto const real_value = real->f64();
    REQUIRE(real_value.has_value());
    REQUIRE_EQ(*real_value, doctest::Approx(-1.5));

    REQUIRE_FALSE(records.has_next());
}

SCENARIO("a record must fit on one line") {
    auto broken_list = danl::reader::from_text("[ 1 2\n3 ]\n");
    REQUIRE(broken_list.has_value());
    auto list_records = broken_list->records();
    REQUIRE(list_records.has_next());
    auto over_a_line = list_records.next();
    REQUIRE_FALSE(over_a_line.has_value());
    REQUIRE_EQ(over_a_line.error(), danl::error::unterminated_list);

    auto broken_map = danl::reader::from_text("{ :k\n1 }\n");
    REQUIRE(broken_map.has_value());
    auto map_records = broken_map->records();
    auto split_map = map_records.next();
    REQUIRE_FALSE(split_map.has_value());
    REQUIRE_EQ(split_map.error(), danl::error::unterminated_map);

    // Nothing closes it at all: the lexer reports that on its own.
    auto truncated = danl::reader::from_text("[ 1 2\n");
    REQUIRE(truncated.has_value());
    auto truncated_records = truncated->records();
    auto unclosed = truncated_records.next();
    REQUIRE_FALSE(unclosed.has_value());
    REQUIRE_EQ(unclosed.error(), danl::error::unterminated_list);
}

SCENARIO("one value to a line") {
    auto source = danl::reader::from_text("1 2\n");
    REQUIRE(source.has_value());
    auto records = source->records();
    auto crowded = records.next();
    REQUIRE_FALSE(crowded.has_value());
    REQUIRE_EQ(crowded.error(), danl::error::unexpected_character);
    // The cursor stands on the value that should have been on its own line.
    REQUIRE_EQ(source->offset(), 2);
    REQUIRE_EQ(source->line(), 1);
    REQUIRE_EQ(source->column(), 3);
}

SCENARIO("a bad line can be stepped over") {
    auto source = danl::reader::from_text("1\nyes\n3\n");
    REQUIRE(source.has_value());
    auto records = source->records();

    auto first = records.next();
    REQUIRE(first.has_value());
    REQUIRE_EQ(first->i64(), 1);

    REQUIRE(records.has_next());
    auto bare = records.next();
    REQUIRE_FALSE(bare.has_value());
    REQUIRE_EQ(bare.error(), danl::error::bare_word);
    REQUIRE_EQ(source->offset(), 2);
    // The stream stays on the bad record until it is told to give up on it.
    auto again = records.next();
    REQUIRE_FALSE(again.has_value());
    REQUIRE_EQ(again.error(), danl::error::bare_word);

    REQUIRE(records.skip_record());
    auto last = records.next();
    REQUIRE(last.has_value());
    REQUIRE_EQ(last->i64(), 3);
    REQUIRE_FALSE(records.has_next());
}

SCENARIO("an error carries a line and a column") {
    auto source = danl::reader::from_text("1\n2\nyes\n4\n");
    REQUIRE(source.has_value());
    auto records = source->records();
    for (int i = 1; i != 3; ++i) {
        auto record = records.next();
        REQUIRE(record.has_value());
        REQUIRE_EQ(record->i64(), i);
    }
    auto bare = records.next();
    REQUIRE_FALSE(bare.has_value());
    REQUIRE_EQ(bare.error(), danl::error::bare_word);
    REQUIRE_EQ(source->line(), 3);
    REQUIRE_EQ(source->column(), 1);

    // And the line goes on being right after a record is stepped over.
    REQUIRE(records.skip_record());
    auto last = records.next();
    REQUIRE(last.has_value());
    REQUIRE_EQ(last->i64(), 4);
    REQUIRE_EQ(source->line(), 4);
}

SCENARIO("records may be left unread") {
    auto source = danl::reader::from_text(
      "[ 1 2 3 ]\n{ :a 1 :b 2 }\n\"last\"\n");
    REQUIRE(source.has_value());
    auto records = source->records();

    auto skipped = records.next();   // never read at all
    REQUIRE(skipped.has_value());

    auto partial = records.next();   // read one pair of two
    REQUIRE(partial.has_value());
    auto partial_map = partial->map();
    REQUIRE(partial_map.has_value());
    auto pair = partial_map->next();
    REQUIRE(pair.has_value());
    REQUIRE_EQ(pair->first, "a");

    auto last = records.next();
    REQUIRE(last.has_value());
    REQUIRE_EQ(last->string(), "last");
    REQUIRE_FALSE(records.has_next());
}

SCENARIO("CRLF, and a last line without a terminator") {
    auto source = danl::reader::from_text("1\r\n2\r\n3");
    REQUIRE(source.has_value());
    auto records = source->records();
    for (int i = 1; i != 4; ++i) {
        REQUIRE(records.has_next());
        auto record = records.next();
        REQUIRE(record.has_value());
        REQUIRE_EQ(record->i64(), i);
    }
    REQUIRE_FALSE(records.has_next());
}

SCENARIO("a stream can be read again") {
    auto source = danl::reader::from_text("1\n2\n");
    REQUIRE(source.has_value());
    for (int pass = 0; pass != 2; ++pass) {
        auto records = source->records();
        for (int i = 1; i != 3; ++i) {
            auto record = records.next();
            REQUIRE(record.has_value());
            REQUIRE_EQ(record->i64(), i);
        }
        REQUIRE_FALSE(records.has_next());
    }
}

SCENARIO("the lexer errors are the same ones") {
    auto unterminated = danl::reader::from_text("\"one\ntwo\"\n");
    REQUIRE(unterminated.has_value());
    auto unterminated_records = unterminated->records();
    auto split_string = unterminated_records.next();
    REQUIRE_FALSE(split_string.has_value());
    REQUIRE_EQ(split_string.error(), danl::error::line_break_in_string);

    auto number = danl::reader::from_text("01\n");
    REQUIRE(number.has_value());
    auto number_records = number->records();
    auto malformed = number_records.next();
    REQUIRE_FALSE(malformed.has_value());
    REQUIRE_EQ(malformed.error(), danl::error::malformed_number);

    // A record may be a map, and a map still rejects a repeated key.
    auto duplicate = danl::reader::from_text("{ :a 1 :a 2 }\n");
    REQUIRE(duplicate.has_value());
    auto duplicate_records = duplicate->records();
    auto record = duplicate_records.next();
    REQUIRE(record.has_value());
    auto record_map = record->map();
    REQUIRE(record_map.has_value());
    REQUIRE_EQ(dano_walk_map(*record_map), danl::error::duplicate_key);
}

SCENARIO("reading from a file") {
    char const* const path = "/tmp/dano-stream-test.danl";
    std::FILE* const file = std::fopen(path, "wb");
    REQUIRE(file != nullptr);
    std::string_view const text = "1\n\"two\"\n";
    REQUIRE_EQ(std::fwrite(text.data(), 1, text.size(), file), text.size());
    std::fclose(file);

    auto source = danl::reader::from_file(path);
    REQUIRE(source.has_value());
    auto records = source->records();
    auto number = records.next();
    REQUIRE(number.has_value());
    REQUIRE_EQ(number->i64(), 1);
    auto word = records.next();
    REQUIRE(word.has_value());
    REQUIRE_EQ(word->string(), "two");
    REQUIRE_FALSE(records.has_next());
    std::remove(path);
}

} // danl

#endif
