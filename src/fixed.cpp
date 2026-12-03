#include "dantes/fixed.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace dantes {
namespace {

Error parse_error(std::string_view text, const char* why) {
  return Error{ErrorCode::parse,
               std::string("parse_fixed: ") + why + ": '" + std::string(text) + "'"};
}

__extension__ using u128 = unsigned __int128;

}  // namespace

Result<fixed> parse_fixed(std::string_view text) {
  using result_type = Result<fixed>;
  std::size_t i = 0;
  bool neg = false;
  if (i < text.size() && (text[i] == '-' || text[i] == '+')) {
    neg = text[i] == '-';
    ++i;
  }

  constexpr auto max_pos = static_cast<std::uint64_t>(std::numeric_limits<fixed>::max());
  const std::uint64_t limit = neg ? max_pos + 1 : max_pos;

  std::uint64_t mag = 0;
  bool overflow = false;
  auto push = [&](unsigned digit) {
    if (mag > (limit - digit) / 10) {
      overflow = true;
    } else {
      mag = mag * 10 + digit;
    }
  };

  std::size_t int_digits = 0;
  for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++int_digits) {
    push(static_cast<unsigned>(text[i] - '0'));
  }

  int frac_digits = 0;
  if (i < text.size() && text[i] == '.') {
    ++i;
    std::size_t n = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i, ++n) {
      const auto d = static_cast<unsigned>(text[i] - '0');
      if (frac_digits < kScaleExp) {
        push(d);
        ++frac_digits;
      } else if (d != 0) {
        return result_type::fail(parse_error(text, "more than 8 significant fractional digits"));
      }
    }
    if (n == 0) return result_type::fail(parse_error(text, "no digits after '.'"));
  } else if (int_digits == 0) {
    return result_type::fail(parse_error(text, "no digits"));
  }
  if (i != text.size()) return result_type::fail(parse_error(text, "unexpected character"));

  for (; frac_digits < kScaleExp; ++frac_digits) push(0);
  if (overflow) {
    return result_type::fail(Error{ErrorCode::out_of_range,
                                   "parse_fixed: value out of range: '" + std::string(text) + "'"});
  }
  if (neg) return result_type::ok(static_cast<fixed>(0 - mag));  // two's complement; mag <= 2^63
  return result_type::ok(static_cast<fixed>(mag));
}

std::string format_fixed(fixed value) {
  const bool neg = value < 0;
  const std::uint64_t mag =
      neg ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
  constexpr auto one = static_cast<std::uint64_t>(kFixedOne);
  std::uint64_t ip = mag / one;
  std::uint64_t fp = mag % one;

  std::string out = neg ? "-" : "";
  out += std::to_string(ip);
  if (fp != 0) {
    std::array<char, kScaleExp> buf{};
    for (std::size_t k = buf.size(); k-- > 0;) {
      buf.at(k) = static_cast<char>('0' + fp % 10);
      fp /= 10;
    }
    std::size_t len = buf.size();
    while (len > 0 && buf.at(len - 1) == '0') --len;
    out += '.';
    out.append(buf.data(), len);
  }
  return out;
}

Result<fixed> fixed_from_double(double value) {
  using result_type = Result<fixed>;
  auto range_error = [&] {
    return result_type::fail(Error{
        ErrorCode::out_of_range, "fixed_from_double: not representable: " + std::to_string(value)});
  };
  if (!std::isfinite(value)) return range_error();
  if (value == 0.0) return result_type::ok(0);

  // value = m * 2^e exactly, with m a 53-bit integer. Then raw = m * 10^8 * 2^e
  //       = (m * 5^8) * 2^(e + 8), where m * 5^8 < 2^72 fits in 128 bits.
  int exp2 = 0;
  const double frac = std::frexp(std::fabs(value), &exp2);  // in [0.5, 1)
  const auto m = static_cast<std::uint64_t>(std::ldexp(frac, 53));
  const int shift = exp2 - 53 + kScaleExp;
  const u128 prod = static_cast<u128>(m) * 390'625U;

  u128 raw = 0;
  if (shift >= 0) {
    if (shift >= 64) return range_error();  // prod >= 2^52, would exceed 2^63 anyway
    raw = prod << shift;
    if ((raw >> shift) != prod) return range_error();
  } else if (-shift >= 128) {
    raw = 0;
  } else {
    const int s = -shift;
    raw = prod >> s;
    const u128 rem = prod - (raw << s);
    const u128 half = static_cast<u128>(1) << (s - 1);
    if (rem > half || (rem == half && (raw & 1U) != 0)) ++raw;
  }

  const bool neg = value < 0;
  const u128 limit = static_cast<u128>(std::numeric_limits<fixed>::max()) + (neg ? 1 : 0);
  if (raw > limit) return range_error();
  const auto r64 = static_cast<std::uint64_t>(raw);
  return result_type::ok(neg ? static_cast<fixed>(0 - r64) : static_cast<fixed>(r64));
}

}  // namespace dantes
