#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "dantes/bar_store.hpp"

// Records are written as raw little-endian structs; refuse to build anywhere else.
static_assert(std::endian::native == std::endian::little, "binary bar format is little-endian");

namespace dantes {
namespace {

namespace fs = std::filesystem;

constexpr std::array<char, 8> magic = {'D', 'N', 'T', 'S', 'B', 'A', 'R', '\0'};
constexpr std::uint16_t format_version = 1;
constexpr std::size_t header_size = 64;
constexpr std::size_t record_size = sizeof(Bar);
constexpr std::size_t product_len = 16;
constexpr std::int64_t ns_per_sec = 1'000'000'000;
constexpr std::int64_t ns_per_day = 86'400 * ns_per_sec;

// Header field offsets (docs/bar-format.md).
constexpr std::size_t off_version = 8;
constexpr std::size_t off_record_size = 10;
constexpr std::size_t off_bar_seconds = 12;
constexpr std::size_t off_scale_exp = 16;
constexpr std::size_t off_product = 17;
constexpr std::size_t off_count = 40;
constexpr std::size_t off_crc = 48;

Error err(ErrorCode code, std::string msg) { return Error{code, std::move(msg)}; }

// ---- CRC-32 (IEEE 802.3, reflected, as zlib) with slicing-by-8 ------------------------------

using crc_tables = std::array<std::array<std::uint32_t, 256>, 8>;

// NOLINTBEGIN(cppcoreguidelines-pro-bounds-constant-array-index)
constexpr crc_tables make_crc_tables() {
  crc_tables t{};
  for (std::uint32_t i = 0; i < 256; ++i) {
    std::uint32_t c = i;
    for (int k = 0; k < 8; ++k) c = (c & 1U) != 0 ? (c >> 1) ^ 0xEDB88320U : c >> 1;
    t[0][i] = c;
  }
  for (std::size_t s = 1; s < 8; ++s) {
    for (std::size_t i = 0; i < 256; ++i) {
      t[s][i] = (t[s - 1][i] >> 8) ^ t[0][t[s - 1][i] & 0xFFU];
    }
  }
  return t;
}
// NOLINTEND(cppcoreguidelines-pro-bounds-constant-array-index)
constexpr crc_tables crc_table = make_crc_tables();

// Table lookups are indexed by data bytes, which the constant-index rule cannot express.
// NOLINTBEGIN(cppcoreguidelines-pro-bounds-constant-array-index)
std::uint32_t crc32(const void* data, std::size_t n) {
  const auto* p = static_cast<const unsigned char*>(data);
  std::uint32_t c = 0xFFFFFFFFU;
  while (n >= 8) {
    std::uint32_t a = 0;
    std::uint32_t b = 0;
    std::memcpy(&a, p, 4);
    std::memcpy(&b, p + 4, 4);
    a ^= c;
    c = crc_table[7][a & 0xFFU] ^ crc_table[6][(a >> 8) & 0xFFU] ^ crc_table[5][(a >> 16) & 0xFFU] ^
        crc_table[4][a >> 24] ^ crc_table[3][b & 0xFFU] ^ crc_table[2][(b >> 8) & 0xFFU] ^
        crc_table[1][(b >> 16) & 0xFFU] ^ crc_table[0][b >> 24];
    p += 8;
    n -= 8;
  }
  while (n-- > 0) c = (c >> 8) ^ crc_table[0][(c ^ *p++) & 0xFFU];
  return ~c;
}
// NOLINTEND(cppcoreguidelines-pro-bounds-constant-array-index)

// ---- calendar -------------------------------------------------------------------------------

// Timestamps outside [1900, 2200) are rejected so month bounds never overflow int64 ns.
constexpr std::int64_t min_year = 1900;
constexpr std::int64_t max_year = 2199;

std::int64_t floor_div(std::int64_t a, std::int64_t b) {
  std::int64_t q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
  return q;
}

std::int64_t month_start_ns(int year, unsigned month) {
  using namespace std::chrono;
  const sys_days d = std::chrono::year{year} / std::chrono::month{month} / 1;
  return static_cast<std::int64_t>(d.time_since_epoch().count()) * ns_per_day;
}

std::int64_t month_end_ns(int year, unsigned month) {
  return month < 12 ? month_start_ns(year, month + 1) : month_start_ns(year + 1, 1);
}

struct month_id {
  int year;
  unsigned month;
  bool operator<(const month_id& o) const {
    return year != o.year ? year < o.year : month < o.month;
  }
  bool operator==(const month_id& o) const { return year == o.year && month == o.month; }
  [[nodiscard]] std::int64_t start() const { return month_start_ns(year, month); }
  [[nodiscard]] std::int64_t end() const { return month_end_ns(year, month); }
  [[nodiscard]] std::string file_name() const {
    std::string y = std::to_string(year);
    y.insert(0, 4 - y.size(), '0');
    return y + (month < 10 ? "-0" : "-") + std::to_string(month) + ".bin";
  }
};

month_id month_of(std::int64_t ts_ns) {
  using namespace std::chrono;
  const year_month_day ymd{sys_days{days{floor_div(ts_ns, ns_per_day)}}};
  return month_id{static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month())};
}

bool parse_month_file(const std::string& name, month_id& out) {
  // yyyy-mm.bin
  if (name.size() != 11 || name.compare(7, 4, ".bin") != 0 || name[4] != '-') return false;
  int y = 0;
  unsigned m = 0;
  auto r1 = std::from_chars(name.data(), name.data() + 4, y);
  auto r2 = std::from_chars(name.data() + 5, name.data() + 7, m);
  if (r1.ec != std::errc{} || r1.ptr != name.data() + 4) return false;
  if (r2.ec != std::errc{} || r2.ptr != name.data() + 7) return false;
  if (m < 1 || m > 12 || y < min_year || y > max_year) return false;
  out = month_id{y, m};
  return true;
}

// ---- keys and paths -------------------------------------------------------------------------

std::string bar_dir_name(std::chrono::seconds bar) {
  const auto s = bar.count();
  if (s % 86'400 == 0) return std::to_string(s / 86'400) + "d";
  if (s % 3'600 == 0) return std::to_string(s / 3'600) + "h";
  if (s % 60 == 0) return std::to_string(s / 60) + "m";
  return std::to_string(s) + "s";
}

Result<void> validate_key(const BarKey& key) {
  const auto& p = key.product;
  if (p.empty() || p.size() > product_len) {
    return Result<void>::fail(
        err(ErrorCode::invalid_argument, "product must be 1-16 bytes: '" + p + "'"));
  }
  for (char ch : p) {
    const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                    (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    if (!ok) {
      return Result<void>::fail(
          err(ErrorCode::invalid_argument, "product has an illegal character: '" + p + "'"));
    }
  }
  if (key.bar.count() <= 0 || key.bar.count() > std::numeric_limits<std::uint32_t>::max() ||
      86'400 % key.bar.count() != 0) {
    return Result<void>::fail(
        err(ErrorCode::invalid_argument, "bar size must be a positive divisor of one day, got " +
                                             std::to_string(key.bar.count()) + "s"));
  }
  return Result<void>::ok({});
}

// ---- mmap ------------------------------------------------------------------------------------

class mapping {
 public:
  mapping() = default;
  mapping(void* p, std::size_t n) : p_(p), n_(n) {}
  mapping(const mapping&) = delete;
  mapping& operator=(const mapping&) = delete;
  mapping(mapping&& o) noexcept : p_(std::exchange(o.p_, nullptr)), n_(std::exchange(o.n_, 0)) {}
  mapping& operator=(mapping&& o) noexcept {
    if (this != &o) {
      reset();
      p_ = std::exchange(o.p_, nullptr);
      n_ = std::exchange(o.n_, 0);
    }
    return *this;
  }
  ~mapping() { reset(); }
  [[nodiscard]] const unsigned char* data() const { return static_cast<const unsigned char*>(p_); }
  [[nodiscard]] std::size_t size() const { return n_; }

 private:
  void reset() {
    if (p_ != nullptr) ::munmap(p_, n_);
    p_ = nullptr;
    n_ = 0;
  }
  void* p_ = nullptr;
  std::size_t n_ = 0;
};

struct month_file {
  mapping map;
  std::span<const Bar> bars;  // points into map
};

template <typename T>
T load(const unsigned char* p) {
  T v;
  std::memcpy(&v, p, sizeof v);
  return v;
}

// Maps and fully validates a month file. Returns nullopt-like "not found" via ok with empty
// optional semantic: callers check existence first.
Result<month_file> open_month(const fs::path& path, const BarKey& key, const month_id& month) {
  using result_type = Result<month_file>;
  const std::string where = path.string();

  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg)  (POSIX open is variadic)
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    return result_type::fail(
        err(ErrorCode::io, "cannot open " + where + ": " + std::strerror(errno)));
  }
  struct stat st {};
  if (::fstat(fd, &st) != 0) {
    const int e = errno;
    ::close(fd);
    return result_type::fail(err(ErrorCode::io, "cannot stat " + where + ": " + std::strerror(e)));
  }
  const auto size = static_cast<std::size_t>(st.st_size);
  if (!S_ISREG(st.st_mode) || size < header_size) {
    ::close(fd);
    return result_type::fail(err(ErrorCode::corrupt, "truncated or not a regular file: " + where));
  }
  void* p = ::mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
  const int map_errno = errno;
  ::close(fd);
  if (p == MAP_FAILED) {
    return result_type::fail(
        err(ErrorCode::io, "cannot mmap " + where + ": " + std::strerror(map_errno)));
  }
  month_file mf;
  mf.map = mapping(p, size);
  const unsigned char* h = mf.map.data();

  if (std::memcmp(h, magic.data(), magic.size()) != 0) {
    return result_type::fail(err(ErrorCode::corrupt, "bad magic: " + where));
  }
  if (load<std::uint16_t>(h + off_version) != format_version) {
    return result_type::fail(err(ErrorCode::corrupt, "unsupported version: " + where));
  }
  if (load<std::uint16_t>(h + off_record_size) != record_size ||
      static_cast<std::int8_t>(h[off_scale_exp]) != kScaleExp) {
    return result_type::fail(err(ErrorCode::corrupt, "unsupported record size or scale: " + where));
  }
  if (load<std::uint32_t>(h + off_bar_seconds) != static_cast<std::uint32_t>(key.bar.count())) {
    return result_type::fail(err(ErrorCode::mismatch, "bar size mismatch: " + where));
  }
  std::array<char, product_len> want{};
  std::memcpy(want.data(), key.product.data(), key.product.size());
  if (std::memcmp(h + off_product, want.data(), product_len) != 0) {
    return result_type::fail(
        err(ErrorCode::mismatch, "product mismatch (expected " + key.product + "): " + where));
  }
  const auto count = load<std::uint64_t>(h + off_count);
  if (count != (size - header_size) / record_size || (size - header_size) % record_size != 0) {
    return result_type::fail(
        err(ErrorCode::corrupt, "record count does not match file size: " + where));
  }
  const auto* rec_bytes = h + header_size;
  if (load<std::uint32_t>(h + off_crc) != crc32(rec_bytes, size - header_size)) {
    return result_type::fail(err(ErrorCode::corrupt, "CRC mismatch: " + where));
  }
  // mmap is page aligned and the header is 64 bytes, so records are 8-byte aligned.
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  mf.bars = std::span<const Bar>(reinterpret_cast<const Bar*>(rec_bytes),
                                 static_cast<std::size_t>(count));

  const std::int64_t lo = month.start();
  const std::int64_t hi = month.end();
  const std::int64_t step = key.bar.count() * ns_per_sec;
  std::int64_t prev = lo - 1;
  for (const Bar& b : mf.bars) {
    if (b.ts_open_ns <= prev || b.ts_open_ns >= hi || b.ts_open_ns % step != 0) {
      return result_type::fail(
          err(ErrorCode::corrupt, "records unsorted, duplicated or outside month: " + where));
    }
    prev = b.ts_open_ns;
  }
  return result_type::ok(std::move(mf));
}

// ---- reader ----------------------------------------------------------------------------------

class binary_bar_reader final : public BarReader {
 public:
  binary_bar_reader(std::vector<month_file> files, std::vector<std::span<const Bar>> chunks)
      : files_(std::move(files)), chunks_(std::move(chunks)) {}

  std::span<const Bar> next_chunk() override {
    return next_ < chunks_.size() ? chunks_[next_++] : std::span<const Bar>{};
  }

 private:
  std::vector<month_file> files_;  // keeps the mappings alive
  std::vector<std::span<const Bar>> chunks_;
  std::size_t next_ = 0;
};

// ---- writing ---------------------------------------------------------------------------------

Result<void> write_month_file(const fs::path& path, const BarKey& key,
                              const std::vector<Bar>& bars) {
  using result_type = Result<void>;
  std::array<unsigned char, header_size> h{};
  std::memcpy(h.data(), magic.data(), magic.size());
  const std::uint16_t version = format_version;
  const auto rec_size = static_cast<std::uint16_t>(record_size);
  const auto bar_seconds = static_cast<std::uint32_t>(key.bar.count());
  const std::uint64_t count = bars.size();
  const std::uint32_t crc = crc32(bars.data(), bars.size() * record_size);
  std::memcpy(h.data() + off_version, &version, sizeof version);
  std::memcpy(h.data() + off_record_size, &rec_size, sizeof rec_size);
  std::memcpy(h.data() + off_bar_seconds, &bar_seconds, sizeof bar_seconds);
  h[off_scale_exp] = static_cast<unsigned char>(kScaleExp);
  std::memcpy(h.data() + off_product, key.product.data(), key.product.size());
  std::memcpy(h.data() + off_count, &count, sizeof count);
  std::memcpy(h.data() + off_crc, &crc, sizeof crc);

  const fs::path tmp = path.string() + ".tmp." + std::to_string(::getpid());
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg,hicpp-vararg)  (POSIX open is variadic)
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) {
    return result_type::fail(
        err(ErrorCode::io, "cannot create " + tmp.string() + ": " + std::strerror(errno)));
  }
  auto write_all = [&](const void* data, std::size_t n) {
    const auto* p = static_cast<const char*>(data);
    while (n > 0) {
      const ssize_t w = ::write(fd, p, n);
      if (w < 0) {
        if (errno == EINTR) continue;
        return false;
      }
      p += w;
      n -= static_cast<std::size_t>(w);
    }
    return true;
  };
  bool ok = write_all(h.data(), h.size()) && write_all(bars.data(), bars.size() * record_size) &&
            ::fsync(fd) == 0;
  const int write_errno = errno;
  ok = (::close(fd) == 0) && ok;
  if (!ok) {
    std::error_code ec;
    fs::remove(tmp, ec);
    return result_type::fail(
        err(ErrorCode::io, "cannot write " + tmp.string() + ": " + std::strerror(write_errno)));
  }
  std::error_code ec;
  fs::rename(tmp, path, ec);
  if (ec) {
    std::error_code ignore;
    fs::remove(tmp, ignore);
    return result_type::fail(
        err(ErrorCode::io, "cannot rename onto " + path.string() + ": " + ec.message()));
  }
  return result_type::ok({});
}

// ---- store -----------------------------------------------------------------------------------

class binary_bar_store_impl final : public BarStore {
 public:
  explicit binary_bar_store_impl(fs::path root) : root_(std::move(root)) {}

  Result<std::unique_ptr<BarReader>> read(const BarKey& key, std::int64_t start_ns,
                                          std::int64_t end_ns) override {
    using result_type = Result<std::unique_ptr<BarReader>>;
    if (auto v = validate_key(key); !v) return result_type::fail(std::move(v).error());

    std::vector<month_file> files;
    std::vector<std::span<const Bar>> chunks;
    if (start_ns < end_ns) {
      std::error_code ec;
      const fs::path dir = key_dir(key);
      std::vector<month_id> months;
      if (fs::is_directory(dir, ec)) {
        for (fs::directory_iterator it(dir, ec), last; !ec && it != last; it.increment(ec)) {
          month_id m{};
          if (parse_month_file(it->path().filename().string(), m) && m.end() > start_ns &&
              m.start() < end_ns) {
            months.push_back(m);
          }
        }
        if (ec)
          return result_type::fail(
              err(ErrorCode::io, "cannot list " + dir.string() + ": " + ec.message()));
      }
      std::sort(months.begin(), months.end());
      for (const month_id& m : months) {
        auto mf = open_month(dir / m.file_name(), key, m);
        if (!mf) return result_type::fail(std::move(mf).error());
        const std::span<const Bar> all = mf.value().bars;
        const auto lo =
            std::lower_bound(all.begin(), all.end(), start_ns,
                             [](const Bar& b, std::int64_t t) { return b.ts_open_ns < t; });
        const auto hi = std::lower_bound(
            lo, all.end(), end_ns, [](const Bar& b, std::int64_t t) { return b.ts_open_ns < t; });
        if (lo != hi) chunks.emplace_back(&*lo, static_cast<std::size_t>(hi - lo));
        files.push_back(std::move(mf).value());
      }
    }
    return result_type::ok(
        std::make_unique<binary_bar_reader>(std::move(files), std::move(chunks)));
  }

  Result<void> write(const BarKey& key, std::span<const Bar> bars) override {
    using result_type = Result<void>;
    if (auto v = validate_key(key); !v) return v;

    const std::int64_t step = key.bar.count() * ns_per_sec;
    const std::int64_t min_ts = month_start_ns(min_year, 1);
    const std::int64_t max_ts = month_start_ns(max_year + 1, 1);
    for (const Bar& b : bars) {
      if (b.ts_open_ns < min_ts || b.ts_open_ns >= max_ts) {
        return result_type::fail(
            err(ErrorCode::invalid_argument,
                "bar timestamp outside 1900..2199: " + std::to_string(b.ts_open_ns)));
      }
      if (b.ts_open_ns % step != 0) {
        return result_type::fail(err(ErrorCode::invalid_argument,
                                     "bar not aligned to " + std::to_string(key.bar.count()) +
                                         "s: " + std::to_string(b.ts_open_ns)));
      }
    }
    if (bars.empty()) return result_type::ok({});

    // Stable sort, then keep the last of each run of equal timestamps.
    std::vector<Bar> sorted(bars.begin(), bars.end());
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const Bar& a, const Bar& b) { return a.ts_open_ns < b.ts_open_ns; });
    std::vector<Bar> unique;
    unique.reserve(sorted.size());
    for (const Bar& b : sorted) {
      if (!unique.empty() && unique.back().ts_open_ns == b.ts_open_ns) {
        unique.back() = b;
      } else {
        unique.push_back(b);
      }
    }

    const fs::path dir = key_dir(key);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec)
      return result_type::fail(
          err(ErrorCode::io, "cannot create " + dir.string() + ": " + ec.message()));

    // Merge month by month. A corrupt existing month aborts before that month is touched;
    // earlier months of the same call may already be written (each file is atomic on its own).
    std::size_t i = 0;
    while (i < unique.size()) {
      const month_id m = month_of(unique[i].ts_open_ns);
      const std::int64_t m_end = m.end();
      std::size_t j = i;
      while (j < unique.size() && unique[j].ts_open_ns < m_end) ++j;

      const fs::path path = dir / m.file_name();
      std::vector<Bar> merged;
      if (fs::exists(path, ec)) {
        auto existing = open_month(path, key, m);
        if (!existing) return result_type::fail(std::move(existing).error());
        const std::span<const Bar> old = existing.value().bars;
        merged.reserve(old.size() + (j - i));
        std::size_t a = 0;
        std::size_t b = i;
        while (a < old.size() && b < j) {
          if (old[a].ts_open_ns < unique[b].ts_open_ns) {
            merged.push_back(old[a++]);
          } else if (old[a].ts_open_ns > unique[b].ts_open_ns) {
            merged.push_back(unique[b++]);
          } else {
            merged.push_back(unique[b++]);  // new bar replaces the old one
            ++a;
          }
        }
        merged.insert(merged.end(), old.begin() + static_cast<std::ptrdiff_t>(a), old.end());
        merged.insert(merged.end(), unique.begin() + static_cast<std::ptrdiff_t>(b),
                      unique.begin() + static_cast<std::ptrdiff_t>(j));
      } else {
        merged.assign(unique.begin() + static_cast<std::ptrdiff_t>(i),
                      unique.begin() + static_cast<std::ptrdiff_t>(j));
      }
      if (auto w = write_month_file(path, key, merged); !w) return w;
      i = j;
    }
    return result_type::ok({});
  }

 private:
  [[nodiscard]] fs::path key_dir(const BarKey& key) const {
    return root_ / key.product / bar_dir_name(key.bar);
  }

  fs::path root_;
};

}  // namespace

std::unique_ptr<BarStore> make_binary_bar_store(std::filesystem::path root) {
  return std::make_unique<binary_bar_store_impl>(std::move(root));
}

}  // namespace dantes
