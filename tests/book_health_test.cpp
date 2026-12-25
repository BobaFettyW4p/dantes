// book_health on hand-written message sequences (tick size 0.01, times in ms).
#include "dantes/book_health.hpp"

#include <fcntl.h>
#include <gtest/gtest.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "dantes/json.hpp"
#include "test_support.hpp"

extern char** environ;  // NOLINT

namespace {

namespace cb = cratchet::coinbase;
using dantes::unhealthy_reason;
using dantes::unhealthy_window;

constexpr std::int64_t ms = 1'000'000;

struct level {
  double price;
  double size;
};

class feed {
 public:
  feed() : health_(0.01) {}
  explicit feed(std::int64_t skew_ms) : health_(0.01, skew_ms * ms) {}

  void snapshot(std::int64_t t_ms, std::vector<cb::price_level> bids,
                std::vector<cb::price_level> asks) {
    health_.on_snapshot(t_ms * ms, cb::snapshot{"BTC-USD", std::nullopt, bids, asks});
  }
  // The usual book: bid 99.50, ask 100.50.
  void normal_snapshot(std::int64_t t_ms) { snapshot(t_ms, {{99.5, 1.0}}, {{100.5, 1.0}}); }
  void update(std::int64_t t_ms, std::vector<cb::level_change> changes) {
    health_.on_l2update(t_ms * ms, cb::l2update{"BTC-USD", 0, changes});
  }
  void set_bid(std::int64_t t_ms, double price, double size = 1.0) {
    update(t_ms, {{cb::side::buy, price, size}});
  }
  void ticker(std::int64_t t_ms, std::optional<double> bid, std::optional<double> ask) {
    cb::ticker tick{};
    tick.product_id = "BTC-USD";
    tick.best_bid = bid;
    tick.best_ask = ask;
    health_.on_ticker(t_ms * ms, tick);
  }
  dantes::book_health& health() { return health_; }

 private:
  dantes::book_health health_;
};

unhealthy_window window(std::int64_t start_ms, std::int64_t end_ms, unhealthy_reason reason) {
  return {start_ms * ms, end_ms * ms, reason};
}

void expect_windows(const dantes::book_health& h, const std::vector<unhealthy_window>& want) {
  const auto got = h.windows();
  ASSERT_EQ(got.size(), want.size());
  for (std::size_t i = 0; i < want.size(); ++i) {
    EXPECT_EQ(got[i].start_ns, want[i].start_ns) << i;
    EXPECT_EQ(got[i].end_ns, want[i].end_ns) << i;
    EXPECT_EQ(got[i].reason, want[i].reason) << i;
  }
}

TEST(book_health, consistent_feed_has_no_unhealthy_time) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, 99.5, 100.5);
  f.set_bid(2000, 99.6);
  f.ticker(2100, 99.6, 100.5);
  f.set_bid(3000, 99.7);
  f.ticker(4000, 99.7, 100.5);
  expect_windows(f.health(), {});
  EXPECT_TRUE(f.health().healthy());
  EXPECT_EQ(f.health().unhealthy_ns(), 0);
  EXPECT_EQ(f.health().observed_ns(), 4000 * ms);
  EXPECT_DOUBLE_EQ(f.health().healthy_fraction(), 1.0);
  const auto c = f.health().counters();
  EXPECT_EQ(c.tickers_checked, 3U);
  EXPECT_EQ(c.tickers_disagreed, 0U);
  EXPECT_EQ(c.snapshots, 1U);
  EXPECT_EQ(c.l2updates, 2U);
}

TEST(book_health, dropped_update_opens_a_window_at_the_first_persistent_disagreement) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, 99.5, 100.5);
  // The update moving the bid to 99.60 was dropped by the feed.
  f.ticker(2000, 99.6, 100.5);        // first disagreement
  EXPECT_TRUE(f.health().healthy());  // not yet persistent
  f.ticker(2100, 99.6, 100.5);        // within skew (100 ms)
  EXPECT_TRUE(f.health().healthy());
  f.ticker(2400, 99.6, 100.5);  // 400 ms > 250 ms
  EXPECT_FALSE(f.health().healthy());
  f.ticker(3000, 99.6, 100.5);
  // Agreement resuming does not end the window ...
  f.set_bid(3500, 99.6);
  f.ticker(4000, 99.6, 100.5);
  EXPECT_FALSE(f.health().healthy());
  // ... the next snapshot does.
  f.normal_snapshot(5000);
  EXPECT_TRUE(f.health().healthy());
  f.ticker(6000, 99.5, 100.5);
  expect_windows(f.health(), {window(2000, 5000, unhealthy_reason::top_of_book_mismatch)});
  EXPECT_EQ(f.health().unhealthy_ns(), 3000 * ms);
  EXPECT_NEAR(f.health().healthy_fraction(), 1.0 - 3000.0 / 6000.0, 1e-12);
  const auto c = f.health().counters();
  EXPECT_EQ(c.snapshots, 2U);
  EXPECT_EQ(c.tickers_disagreed, 4U);
  EXPECT_EQ(c.tickers_checked, 7U);
}

TEST(book_health, a_window_still_open_at_the_end_runs_to_the_last_message) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, 99.6, 100.5);
  f.ticker(2000, 99.6, 100.5);
  f.ticker(3000, 99.6, 100.5);
  expect_windows(f.health(), {window(1000, 3000, unhealthy_reason::top_of_book_mismatch)});
}

TEST(book_health, a_ticker_leading_the_book_by_less_than_the_skew_does_not_count) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, 99.6, 100.5);  // the ticker is ahead; the l2update follows 100 ms later
  f.set_bid(1100, 99.6);
  f.ticker(2000, 99.6, 100.5);
  f.ticker(3000, 99.6, 100.5);
  expect_windows(f.health(), {});
  EXPECT_TRUE(f.health().healthy());
  EXPECT_EQ(f.health().counters().tickers_disagreed, 1U);  // counted, though inside the skew
  EXPECT_EQ(f.health().counters().tickers_checked, 3U);
}

TEST(book_health, a_lead_that_is_still_open_at_the_next_ticker_after_the_skew_counts) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, 99.6, 100.5);
  f.set_bid(1400, 99.6);  // catches up, but a later ticker saw the book still behind
  f.ticker(1500, 99.6, 100.5);
  expect_windows(f.health(), {});
  feed g;
  g.normal_snapshot(0);
  g.ticker(1000, 99.6, 100.5);
  g.ticker(1300, 99.6, 100.5);  // 300 ms later still behind
  expect_windows(g.health(), {window(1000, 1300, unhealthy_reason::top_of_book_mismatch)});
}

TEST(book_health, the_skew_is_a_parameter) {
  feed f(1000);
  f.normal_snapshot(0);
  f.ticker(1000, 99.6, 100.5);
  f.ticker(1900, 99.6, 100.5);
  EXPECT_TRUE(f.health().healthy());
  f.ticker(2100, 99.6, 100.5);
  EXPECT_FALSE(f.health().healthy());
  // Exactly the skew does not count.
  feed g(250);
  g.normal_snapshot(0);
  g.ticker(1000, 99.6, 100.5);
  g.ticker(1250, 99.6, 100.5);
  EXPECT_TRUE(g.health().healthy());
}

TEST(book_health, an_ask_disagreement_counts_too) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, 99.5, 100.4);
  f.ticker(2000, 99.5, 100.4);
  expect_windows(f.health(), {window(1000, 2000, unhealthy_reason::top_of_book_mismatch)});
}

TEST(book_health, a_crossed_book_is_unhealthy_until_the_next_snapshot) {
  feed f;
  f.normal_snapshot(0);
  f.set_bid(1000, 100.6);  // bid above the ask
  EXPECT_FALSE(f.health().healthy());
  f.set_bid(1500, 100.6, 0.0);  // uncrossed again, but an update went wrong somewhere
  EXPECT_FALSE(f.health().healthy());
  f.normal_snapshot(2000);
  EXPECT_TRUE(f.health().healthy());
  expect_windows(f.health(), {window(1000, 2000, unhealthy_reason::crossed)});
}

TEST(book_health, a_crossed_snapshot_opens_a_window_at_once) {
  feed f;
  f.snapshot(0, {{101.0, 1.0}}, {{100.0, 1.0}});
  f.ticker(1000, 101.0, 100.0);
  expect_windows(f.health(), {window(0, 1000, unhealthy_reason::crossed)});
  EXPECT_FALSE(f.health().healthy());
}

TEST(book_health, nothing_is_healthy_before_the_first_snapshot) {
  feed f;
  EXPECT_FALSE(f.health().healthy());
  f.set_bid(0, 99.6);  // no book to apply it to
  f.ticker(500, 99.5, 100.5);
  f.ticker(1000, 99.5, 100.5);
  EXPECT_FALSE(f.health().healthy());
  EXPECT_EQ(f.health().counters().tickers_checked, 0U);
  EXPECT_EQ(f.health().counters().l2updates, 0U);
  f.normal_snapshot(2000);
  EXPECT_TRUE(f.health().healthy());
  f.ticker(4000, 99.5, 100.5);
  expect_windows(f.health(), {window(0, 2000, unhealthy_reason::no_snapshot)});
  EXPECT_DOUBLE_EQ(f.health().healthy_fraction(), 0.5);
  EXPECT_EQ(f.health().book().level_count(cb::side::buy), 1U);
}

TEST(book_health, nothing_observed_is_not_healthy_and_has_a_zero_fraction) {
  const dantes::book_health h(0.01);
  EXPECT_FALSE(h.healthy());
  EXPECT_EQ(h.observed_ns(), 0);
  EXPECT_DOUBLE_EQ(h.healthy_fraction(), 0.0);
  EXPECT_TRUE(h.windows().empty());
}

TEST(book_health, a_missing_ticker_field_is_not_a_disagreement) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, std::nullopt, 100.5);  // bid absent: only the ask is compared
  f.ticker(2000, std::nullopt, std::nullopt);
  f.ticker(3000, std::nullopt, std::nullopt);
  f.ticker(4000, std::nullopt, 100.5);
  expect_windows(f.health(), {});
  EXPECT_EQ(f.health().counters().tickers_checked, 2U);  // the empty ones were not checked
  EXPECT_EQ(f.health().counters().tickers_disagreed, 0U);
}

TEST(book_health, an_empty_book_side_is_not_compared) {
  feed f;
  f.snapshot(0, {{99.5, 1.0}}, {});
  f.ticker(1000, 99.5, 100.5);
  f.ticker(2000, 99.5, 100.5);
  expect_windows(f.health(), {});
  EXPECT_EQ(f.health().counters().tickers_checked, 2U);
}

TEST(book_health, a_snapshot_discards_a_pending_disagreement) {
  feed f;
  f.normal_snapshot(0);
  f.ticker(1000, 99.6, 100.5);
  f.normal_snapshot(1100);
  f.ticker(1200, 99.5, 100.5);
  f.ticker(2000, 99.5, 100.5);
  expect_windows(f.health(), {});
}

TEST(book_health, a_second_window_can_follow_the_first) {
  feed f;
  f.normal_snapshot(0);
  f.set_bid(1000, 100.6);  // crossed
  f.normal_snapshot(2000);
  f.ticker(3000, 99.7, 100.5);
  f.ticker(4000, 99.7, 100.5);
  f.normal_snapshot(5000);
  expect_windows(f.health(), {window(1000, 2000, unhealthy_reason::crossed),
                              window(3000, 5000, unhealthy_reason::top_of_book_mismatch)});
  EXPECT_EQ(f.health().unhealthy_ns(), 3000 * ms);
}

TEST(book_health, counts_rejected_changes_and_absent_removals) {
  feed f;
  f.normal_snapshot(0);
  f.update(100, {{cb::side::buy, 99.505, 1.0}});  // off the tick grid
  f.update(200, {{cb::side::sell, 150.0, 0.0}});  // removes a level that is not there
  const auto c = f.health().counters();
  EXPECT_EQ(c.rejected_changes, 1U);
  EXPECT_EQ(c.absent_removals, 1U);
}

TEST(book_health, a_recv_time_that_goes_back_is_treated_as_equal_to_the_previous) {
  feed f;
  f.normal_snapshot(1000);
  f.ticker(3000, 99.6, 100.5);
  f.ticker(2000, 99.6, 100.5);  // out of order: counts as 3000
  f.ticker(3400, 99.6, 100.5);
  expect_windows(f.health(), {window(3000, 3400, unhealthy_reason::top_of_book_mismatch)});
  EXPECT_EQ(f.health().observed_ns(), 2400 * ms);
}

TEST(book_health, on_message_dispatches_and_other_kinds_only_advance_the_clock) {
  dantes::book_health h(0.01);
  const std::array<cb::price_level, 1> bids{{{99.5, 1.0}}};
  const std::array<cb::price_level, 1> asks{{{100.5, 1.0}}};
  h.on_message(0, cb::snapshot{"BTC-USD", std::nullopt, bids, asks});
  h.on_message(5000 * ms, cb::heartbeat{});
  EXPECT_TRUE(h.healthy());
  EXPECT_EQ(h.observed_ns(), 5000 * ms);
  EXPECT_EQ(h.counters().snapshots, 1U);
}

TEST(book_health, rejects_a_bad_tick_size) {
  EXPECT_THROW(dantes::book_health(0.0), std::invalid_argument);
}

// ---- dantes-bars health ------------------------------------------------------------------------

namespace fs = std::filesystem;

const fs::path data_dir = fs::path(DANTES_TEST_DATA_DIR);

struct outcome {
  int exit_code = -1;
  std::string out;
  std::string err;
};

std::string slurp(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

outcome run_health(const fs::path& scratch, std::vector<std::string> args) {
  std::vector<std::string> storage{DANTES_BARS_EXE, "health"};
  storage.insert(storage.end(), args.begin(), args.end());
  std::vector<char*> argv;
  argv.reserve(storage.size() + 1);
  for (auto& s : storage) argv.push_back(s.data());
  argv.push_back(nullptr);
  const std::string out_path = (scratch / "stdout.txt").string();
  const std::string err_path = (scratch / "stderr.txt").string();
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, out_path.c_str(),
                                   O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, err_path.c_str(),
                                   O_WRONLY | O_CREAT | O_TRUNC, 0644);
  pid_t pid = 0;
  const int rc = ::posix_spawn(&pid, DANTES_BARS_EXE, &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  outcome result;
  if (rc != 0) return result;
  int status = 0;
  if (::waitpid(pid, &status, 0) < 0) return result;
  result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -2;
  result.out = slurp(out_path);
  result.err = slurp(err_path);
  return result;
}

std::vector<std::string> base_args(const std::string& product = "BTC-USD") {
  return {"--captures", (data_dir / "book_health" / "day").string(),       "--product", product,
          "--products", (data_dir / "products" / "products.json").string()};
}

TEST(book_health_cli, prints_the_window_then_the_summary_and_is_byte_identical) {
  const dantes::testing::temp_dir tmp;
  const auto a = run_health(tmp.path(), base_args());
  EXPECT_EQ(a.exit_code, 0) << a.err;
  const std::string want =
      R"({"duration_s":3,"end":"2026-12-01T00:00:08.000000000Z","product":"BTC-USD",)"
      R"("reason":"top_of_book_mismatch","start":"2026-12-01T00:00:05.000000000Z","type":"unhealthy"})"
      "\n"
      R"({"absent_removals":0,"bad_frames":0,"files":1,"frames":10,"healthy_fraction":0.6666666667,)"
      R"("l2updates":1,"product":"BTC-USD","rejected_changes":0,"skew_ms":250,"snapshots":2,)"
      R"("tick_size":"0.01","tickers_checked":7,"tickers_disagreed":3,"type":"summary",)"
      R"("unhealthy_s":3,"unhealthy_windows":1,"observed_s":9})"
      "\n";
  const auto b = run_health(tmp.path(), base_args());
  EXPECT_EQ(a.out, b.out);
  // Keys print sorted, so compare as parsed JSON lines rather than by hand-ordered text.
  const auto lines_of = [](const std::string& text) {
    std::vector<dantes::json> lines;
    std::size_t pos = 0;
    while (pos < text.size()) {
      const std::size_t eol = text.find('\n', pos);
      lines.push_back(dantes::parse_json(text.substr(pos, eol - pos)).value());
      pos = eol + 1;
    }
    return lines;
  };
  const auto got = lines_of(a.out);
  const auto expected = lines_of(want);
  ASSERT_EQ(got.size(), expected.size());
  for (std::size_t i = 0; i < got.size(); ++i) {
    EXPECT_EQ(dantes::to_json_text(got[i]), dantes::to_json_text(expected[i])) << i;
  }
}

TEST(book_health_cli, a_longer_skew_hides_the_window) {
  const dantes::testing::temp_dir tmp;
  auto args = base_args();
  args.insert(args.end(), {"--skew-ms", "1000"});
  const auto r = run_health(tmp.path(), args);
  EXPECT_EQ(r.exit_code, 0) << r.err;
  EXPECT_EQ(r.out.find(R"("type":"unhealthy")"), std::string::npos);
  EXPECT_NE(r.out.find(R"("healthy_fraction":1)"), std::string::npos) << r.out;
}

TEST(book_health_cli, the_other_product_is_healthy_from_its_own_frames) {
  const dantes::testing::temp_dir tmp;
  const auto r = run_health(tmp.path(), base_args("ETH-USD"));
  EXPECT_EQ(r.exit_code, 0) << r.err;
  // ETH's only ticker (10/11 against a book at 50.5/51.5) disagrees but never persists.
  EXPECT_NE(r.out.find(R"("tickers_disagreed":1)"), std::string::npos) << r.out;
  EXPECT_EQ(r.out.find(R"("type":"unhealthy")"), std::string::npos);
}

TEST(book_health_cli, exit_codes) {
  const dantes::testing::temp_dir tmp;
  EXPECT_EQ(run_health(tmp.path(), {}).exit_code, 2);
  EXPECT_EQ(run_health(tmp.path(), {"--bogus", "x"}).exit_code, 2);
  auto bad_skew = base_args();
  bad_skew.insert(bad_skew.end(), {"--skew-ms", "-5"});
  EXPECT_EQ(run_health(tmp.path(), bad_skew).exit_code, 2);
  auto bad_day = base_args();
  bad_day.insert(bad_day.end(), {"--first-day", "yesterday"});
  EXPECT_EQ(run_health(tmp.path(), bad_day).exit_code, 2);
  EXPECT_EQ(run_health(tmp.path(), base_args("DOGE-USD")).exit_code, 3);
  auto no_products = base_args();
  no_products[5] = (tmp.path() / "nope.json").string();
  EXPECT_EQ(run_health(tmp.path(), no_products).exit_code, 3);
  auto no_captures = base_args();
  no_captures[1] = (tmp.path() / "nodir").string();
  EXPECT_EQ(run_health(tmp.path(), no_captures).exit_code, 3);
}

}  // namespace
