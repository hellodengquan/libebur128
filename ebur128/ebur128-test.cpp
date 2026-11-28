#undef NDEBUG
#include <cassert>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numbers>
#include <span>
#include <thread>
#include <vector>

#include <ebur128.h>
#include <ebur128.test.h>
#include <ebur128.test_signals.h>

namespace ebur128 {
using namespace ebur128::test;
using ebur128::test_signals::sample_type;
} // namespace ebur128

static bool test_simple() {
  ebur128::state s(ebur128::channel{2}, ebur128::samplerate{44100},
                   ebur128::mode::i);
  (void) s;
  return true;
}

static bool test_threaded_init() {
  const unsigned thread_count = 8;
  std::atomic<unsigned> ready = 0;
  std::atomic<bool> start = false;
  std::vector<std::thread> threads = {};
  threads.reserve(thread_count);

  for (unsigned i = 0; i < thread_count; ++i) {
    threads.emplace_back([&] {
      ready.fetch_add(1, std::memory_order_release);
      while (!start.load(std::memory_order_acquire)) {
      }

      ebur128::state s(ebur128::channel{1}, ebur128::samplerate{48000},
                       ebur128::mode::i);
      (void) s;
    });
  }

  while (ready.load(std::memory_order_acquire) < thread_count) {
  }
  start.store(true, std::memory_order_release);

  for (auto& thread : threads) {
    thread.join();
  }
  return true;
}

static bool test_init() {
  {
    (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{48000},
                          ebur128::mode::m);
    (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{48000},
                          ebur128::mode::s);
    (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{48000},
                          ebur128::mode::i);
  }

  {
    try {
      (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{48000},
                            ebur128::mode{});
      assert(false);
    } catch (const ebur128::error&) {
    }
  }

  {
    try {
      (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{48000},
                            ebur128::mode::histogram);
      assert(false);
    } catch (const ebur128::error&) {
    }
  }

  {
    try {
      (void) ebur128::state(ebur128::channel{0}, ebur128::samplerate{48000},
                            ebur128::mode::m);
      assert(false);
    } catch (const ebur128::error&) {
    }
  }

  {
    (void) ebur128::state(ebur128::channel{64}, ebur128::samplerate{48000},
                          ebur128::mode::m);
    try {
      (void) ebur128::state(ebur128::channel{65}, ebur128::samplerate{48000},
                            ebur128::mode::m);
      assert(false);
    } catch (const ebur128::error&) {
    }
  }

  {
    (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{16},
                          ebur128::mode::m);
    try {
      (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{15},
                            ebur128::mode::m);
      assert(false);
    } catch (const ebur128::error&) {
    }
  }

  {
    (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{2822400},
                          ebur128::mode::m);
    try {
      (void) ebur128::state(ebur128::channel{1}, ebur128::samplerate{2822401},
                            ebur128::mode::m);
      assert(false);
    } catch (const ebur128::error&) {
    }
  }

  return true;
}

static bool test_set_channel() {
  {
    ebur128::state s(ebur128::channel{1}, ebur128::samplerate{48000},
                     ebur128::mode::m);

    s.set_channel(ebur128::channel{0}, EBUR128_DUAL_MONO);
    s.set_channel(ebur128::channel{0}, EBUR128_CENTER);

    try {
      s.set_channel(ebur128::channel{1}, EBUR128_CENTER);
      assert(false);
    } catch (const ebur128::invalid_channel_index_error&) {
    }
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);

    try {
      s.set_channel(ebur128::channel{0}, EBUR128_DUAL_MONO);
      assert(false);
    } catch (const ebur128::invalid_channel_index_error&) {
    }
  }

  return true;
}

static bool test_dual_mono() {
  constexpr std::size_t samplerate = 48000;
  constexpr std::size_t frames = samplerate;
  constexpr double frequency = 1000.0;
  constexpr double amplitude = 0.25;

  std::vector<double> input(frames);
  for (std::size_t i = 0; i < frames; ++i) {
    input[i] = amplitude * std::sin(2.0 * std::numbers::pi * frequency *
                                    static_cast<double>(i) /
                                    static_cast<double>(samplerate));
  }

  ebur128::state single(ebur128::channel{1}, ebur128::samplerate{samplerate},
                        ebur128::mode::i);
  single.add_frames(ebur128::audio_data_view(input, ebur128::channel{1}));

  ebur128::state dual(ebur128::channel{1}, ebur128::samplerate{samplerate},
                      ebur128::mode::i);
  dual.set_channel(ebur128::channel{0}, EBUR128_DUAL_MONO);
  dual.add_frames(ebur128::audio_data_view(input, ebur128::channel{1}));

  assert(std::fabs((dual.loudness_global() - single.loudness_global()) -
                   10.0 * std::log10(2.0)) <= 1e-6);
  return true;
}

static bool test_surround_channels() {
  constexpr std::size_t samplerate = 48000;
  constexpr std::size_t frames = samplerate;
  constexpr double frequency = 1000.0;
  constexpr double amplitude = 0.25;

  std::vector<double> input(frames);
  for (std::size_t i = 0; i < frames; ++i) {
    input[i] = amplitude * std::sin(2.0 * std::numbers::pi * frequency *
                                    static_cast<double>(i) /
                                    static_cast<double>(samplerate));
  }

  ebur128::state left(ebur128::channel{1}, ebur128::samplerate{samplerate},
                      ebur128::mode::i);
  left.add_frames(ebur128::audio_data_view(input, ebur128::channel{1}));

  for (auto channel : {EBUR128_Mp110, EBUR128_Mm110, EBUR128_Mp060,
                       EBUR128_Mm060, EBUR128_Mp090, EBUR128_Mm090}) {
    ebur128::state surround(ebur128::channel{1},
                            ebur128::samplerate{samplerate}, ebur128::mode::i);
    surround.set_channel(ebur128::channel{0}, channel);
    surround.add_frames(ebur128::audio_data_view(input, ebur128::channel{1}));

    assert(std::fabs((surround.loudness_global() - left.loudness_global()) -
                     10.0 * std::log10(1.41)) <= 1e-6);
  }

  return true;
}

static bool test_loudness_window() {
  {
    ebur128::state s(ebur128::channel{1}, ebur128::samplerate{48000},
                     ebur128::mode::m);

    s.set_max_window(std::chrono::milliseconds{6000});

    assert(s.loudness_window(std::chrono::milliseconds{6000}) == -HUGE_VAL);

    try {
      s.loudness_window(std::chrono::milliseconds{6001});
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }

  return true;
}

// This tests for a (fixed) unsigned integer overflow in
// `ebur128_loudness_window`.
static bool test_loudness_window_overflow() {
  ebur128::state s(ebur128::channel{1}, ebur128::samplerate{48000},
                   ebur128::mode::m);

  s.set_max_window(std::chrono::milliseconds{89479});

  std::vector<short> input(19200);
  for (std::size_t i = 0; i < input.size(); ++i) {
    input[i] = static_cast<short>(32767.0 *
                                  std::sin(2.0 * std::numbers::pi * 1000.0 *
                                           static_cast<double>(i) / 48000.0));
  }
  s.add_frames(ebur128::audio_data_view(input, ebur128::channel{1}));

  const double long_window =
      s.loudness_window(std::chrono::milliseconds{89479});
  const double short_window = s.loudness_window(std::chrono::milliseconds{24});

  if (!(long_window < short_window - 10.0)) {
    std::fprintf(stderr,
                 "loudness_window overflow test failed: long=%.3f short=%.3f\n",
                 long_window, short_window);
    return false;
  }
  return true;
}

// Window cannot get smaller than the default 400ms/3000ms.
static bool test_set_max_window() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    try {
      s.set_max_window(std::chrono::milliseconds{100});
      assert(false);
    } catch (const ebur128::no_change_error&) {
    }
  }
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::s);
    try {
      s.set_max_window(std::chrono::milliseconds{100});
      assert(false);
    } catch (const ebur128::no_change_error&) {
    }
  }
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::i);
    try {
      s.set_max_window(std::chrono::milliseconds{100});
      assert(false);
    } catch (const ebur128::no_change_error&) {
    }
  }
  return true;
}

// 48 kHz mono, 2,796,200 ms allocates just under 1 GiB.
static bool test_set_max_window_large_allocation() {
  ebur128::state s(ebur128::channel{1}, ebur128::samplerate{48000},
                   ebur128::mode::m);
  s.set_max_window(std::chrono::milliseconds{2'796'200});
  return true;
}

static bool test_integer_overflow() {
  bool ok = true;
  const auto expect_nomem = [](const char* name, auto&& f) {
    try {
      f();
    } catch (const ebur128::nomem_error&) {
      return true;
    } catch (const ebur128::error& e) {
      std::fprintf(stderr, "%s: unexpected error: %s\n", name, e.what());
      return false;
    }
    std::fprintf(stderr, "%s: expected nomem_error\n", name);
    return false;
  };

  {
    ebur128::state s(ebur128::channel{1}, ebur128::samplerate{2822400},
                     ebur128::mode::m);

    constexpr auto a_hi = 2822400UL / 1000UL;
    constexpr auto q = std::numeric_limits<unsigned long>::max() / 1000UL;
    constexpr auto b_hi = q / a_hi;

    const auto term1_window = (b_hi + 1UL) * 1000UL;
    ok &= expect_nomem("mul_div_1000 term1", [&] {
      s.set_max_window(std::chrono::milliseconds{
          static_cast<std::chrono::milliseconds::rep>(term1_window)});
    });

    const auto add_term_window = b_hi * 1000UL + 999UL;
    ok &= expect_nomem("mul_div_1000 add term", [&] {
      s.set_max_window(std::chrono::milliseconds{
          static_cast<std::chrono::milliseconds::rep>(add_term_window)});
    });
  }

  if constexpr (sizeof(std::size_t) <= sizeof(unsigned long)) {
    constexpr auto samplerate = 2822000UL;
    constexpr auto a_hi = samplerate / 1000UL;
    constexpr auto q = std::numeric_limits<unsigned long>::max() / 1000UL;
    constexpr auto b_hi = q / a_hi;
    const auto term1 = a_hi * b_hi * 1000UL;
    const auto leftover = std::numeric_limits<unsigned long>::max() - term1;
    const auto b_lo = std::min(999UL, leftover / a_hi);
    const auto window = b_hi * 1000UL + b_lo;

    ebur128::state s(ebur128::channel{1}, ebur128::samplerate{samplerate},
                     ebur128::mode::m);
    ok &= expect_nomem("calculate_interval_frames", [&] {
      s.set_max_window(std::chrono::milliseconds{
          static_cast<std::chrono::milliseconds::rep>(window)});
    });
  }

  if constexpr (sizeof(std::size_t) <= sizeof(unsigned long)) {
    constexpr std::size_t size = std::size_t{64} * sizeof(double);
    constexpr auto max = std::numeric_limits<std::size_t>::max();
    const auto min_overflow_frames = max / size + 1;
    const auto frames = (min_overflow_frames + 1) / 2 * 2;
    const auto window = frames / 2 * 125;

    ebur128::state s(ebur128::channel{64}, ebur128::samplerate{16},
                     ebur128::mode::m);
    ok &= expect_nomem("safe_size_mul", [&] {
      s.set_max_window(std::chrono::milliseconds{
          static_cast<std::chrono::milliseconds::rep>(window)});
    });
  }

  return ok;
}

namespace {

template <ebur128::sample_type T>
using test_signal = ebur128::test_signals::test_signal<T>;

constexpr double test_signal_tolerance = 0.1;
constexpr double test_lra_tolerance = 1.0;
constexpr std::size_t test_signal_block_frames =
    static_cast<std::size_t>(test_signal<double>::default_samplerate) / 100;

template <ebur128::sample_type T>
void add_test_signal_frames(ebur128::state& s,
                            const test_signal<T>& signal,
                            std::size_t first_frame,
                            std::size_t frames) {
  const auto signal_channels = signal.channels();
  const auto channels = static_cast<std::size_t>(signal_channels);
  const auto samples = signal.samples();
  s.add_frames(ebur128::audio_data_view<T>(
      samples.subspan(first_frame * channels, frames * channels),
      ebur128::channel{signal_channels}));
}

void configure_test_signal_channels(ebur128::state& s, unsigned int channels) {
  if (channels != 5)
    return;

  s.set_channel(ebur128::channel{0}, EBUR128_LEFT);
  s.set_channel(ebur128::channel{1}, EBUR128_RIGHT);
  s.set_channel(ebur128::channel{2}, EBUR128_CENTER);
  s.set_channel(ebur128::channel{3}, EBUR128_LEFT_SURROUND);
  s.set_channel(ebur128::channel{4}, EBUR128_RIGHT_SURROUND);
}

ebur128::mode test_signal_mode(ebur128::mode mode, bool histogram) {
  return histogram ? mode | ebur128::mode::histogram : mode;
}

const char* test_signal_mode_name(bool histogram) {
  return histogram ? "histogram" : "plain";
}

void print_test_signal_success(const char* metric,
                               int signal,
                               bool histogram,
                               double actual,
                               double expected,
                               const char* item = nullptr,
                               int item_number = 0) {
  std::printf("PASS signal %d", signal);
  if (item != nullptr)
    std::printf(" %s %d", item, item_number);
  std::printf(" (%s): %s = %.3f (expected %.3f)\n",
              test_signal_mode_name(histogram), metric, actual, expected);
}

void print_test_signal_constant_success(const char* metric,
                                        int signal,
                                        bool histogram,
                                        double expected,
                                        std::size_t readings,
                                        double minimum,
                                        double maximum) {
  std::printf("PASS signal %d (%s): %s expected %.3f, %zu readings, "
              "range [%.3f, %.3f]\n",
              signal, test_signal_mode_name(histogram), metric, expected,
              readings, minimum, maximum);
}

void print_test_signal_lra_success(int signal,
                                   bool histogram,
                                   double actual,
                                   double expected) {
  std::printf("PASS LRA signal %d (%s): LRA = %.3f (expected %.3f +/- %.1f)\n",
              signal, test_signal_mode_name(histogram), actual, expected,
              test_lra_tolerance);
}

bool check_test_signal_loudness(const char* metric,
                                int signal,
                                int variant,
                                bool histogram,
                                double actual,
                                double expected) {
  if (std::fabs(actual - expected) <= test_signal_tolerance)
    return true;

  const char* mode_name = test_signal_mode_name(histogram);
  if (variant != 0) {
    std::fprintf(stderr,
                 "signal %d variant %d (%s): %s expected %.3f, got %.3f\n",
                 signal, variant, mode_name, metric, expected, actual);
  } else {
    std::fprintf(stderr, "signal %d (%s): %s expected %.3f, got %.3f\n", signal,
                 mode_name, metric, expected, actual);
  }
  return false;
}

bool check_and_print_test_signal_loudness(const char* metric,
                                          int signal,
                                          int variant,
                                          bool histogram,
                                          double actual,
                                          double expected) {
  if (!check_test_signal_loudness(metric, signal, variant, histogram, actual,
                                  expected))
    return false;

  print_test_signal_success(metric, signal, histogram, actual, expected,
                            variant != 0 ? "variant" : nullptr, variant);
  return true;
}

bool check_test_signal_lra(int signal,
                           bool histogram,
                           double actual,
                           double expected) {
  if (std::fabs(actual - expected) <= test_lra_tolerance) {
    print_test_signal_lra_success(signal, histogram, actual, expected);
    return true;
  }

  std::fprintf(stderr, "LRA signal %d (%s): expected %.3f +/- %.1f, got %.3f\n",
               signal, test_signal_mode_name(histogram), expected,
               test_lra_tolerance, actual);
  return false;
}

double max_test_signal_loudness(ebur128::state& s,
                                const auto& signal,
                                std::size_t threshold_frames,
                                auto measure) {
  const auto total_frames = signal.frames();
  double maximum = -std::numeric_limits<double>::infinity();

  for (std::size_t first = 0; first < total_frames;
       first += test_signal_block_frames) {
    const auto frames =
        std::min(test_signal_block_frames, total_frames - first);

    ::add_test_signal_frames(s, signal, first, frames);

    if (first + frames >= threshold_frames)
      maximum = std::max(maximum, measure());
  }

  return maximum;
}

bool check_test_signal_constant(ebur128::state& s,
                                const auto& signal,
                                std::size_t threshold_frames,
                                const char* metric,
                                int number,
                                int variant,
                                bool histogram,
                                double expected,
                                auto measure) {
  const auto total_frames = signal.frames();
  std::size_t readings = 0;
  double minimum = std::numeric_limits<double>::infinity();
  double maximum = -std::numeric_limits<double>::infinity();

  for (std::size_t first = 0; first < total_frames;
       first += test_signal_block_frames) {
    const auto frames =
        std::min(test_signal_block_frames, total_frames - first);

    ::add_test_signal_frames(s, signal, first, frames);

    if (first + frames < threshold_frames)
      continue;

    const double actual = measure();
    ++readings;
    minimum = std::min(minimum, actual);
    maximum = std::max(maximum, actual);

    if (!::check_test_signal_loudness(metric, number, variant, histogram,
                                      actual, expected)) {
      return false;
    }
  }

  if (readings != 0) {
    ::print_test_signal_constant_success(metric, number, histogram, expected,
                                         readings, minimum, maximum);
  }

  return true;
}

bool check_test_signal_m_s_constant(ebur128::state& s,
                                    const auto& signal,
                                    int number,
                                    bool histogram,
                                    double expected,
                                    auto momentary,
                                    auto shortterm) {
  const auto total_frames = signal.frames();
  const auto momentary_threshold = signal.frames_for_seconds(0.4);
  const auto shortterm_threshold = signal.frames_for_seconds(3.0);
  bool momentary_ok = true;
  bool shortterm_ok = true;
  std::size_t momentary_readings = 0;
  std::size_t shortterm_readings = 0;
  double momentary_minimum = std::numeric_limits<double>::infinity();
  double momentary_maximum = -std::numeric_limits<double>::infinity();
  double shortterm_minimum = std::numeric_limits<double>::infinity();
  double shortterm_maximum = -std::numeric_limits<double>::infinity();

  for (std::size_t first = 0; first < total_frames;
       first += test_signal_block_frames) {
    const auto frames =
        std::min(test_signal_block_frames, total_frames - first);

    ::add_test_signal_frames(s, signal, first, frames);

    const auto end = first + frames;

    if (end >= momentary_threshold && momentary_ok) {
      const double actual = momentary();
      ++momentary_readings;
      momentary_minimum = std::min(momentary_minimum, actual);
      momentary_maximum = std::max(momentary_maximum, actual);
      momentary_ok = ::check_test_signal_loudness("M", number, 0, histogram,
                                                  actual, expected);
    }
    if (end >= shortterm_threshold && shortterm_ok) {
      const double actual = shortterm();
      ++shortterm_readings;
      shortterm_minimum = std::min(shortterm_minimum, actual);
      shortterm_maximum = std::max(shortterm_maximum, actual);
      shortterm_ok = ::check_test_signal_loudness("S", number, 0, histogram,
                                                  actual, expected);
    }
  }

  if (momentary_ok && momentary_readings != 0) {
    ::print_test_signal_constant_success("M", number, histogram, expected,
                                         momentary_readings, momentary_minimum,
                                         momentary_maximum);
  }
  if (shortterm_ok && shortterm_readings != 0) {
    ::print_test_signal_constant_success("S", number, histogram, expected,
                                         shortterm_readings, shortterm_minimum,
                                         shortterm_maximum);
  }

  return momentary_ok && shortterm_ok;
}

bool check_test_signal_segment_maxima(ebur128::state& s,
                                      const auto& signal,
                                      double segment_seconds,
                                      std::size_t threshold_frames,
                                      const char* metric,
                                      int number,
                                      bool histogram,
                                      auto measure) {
  const auto total_frames = signal.frames();
  const auto segment_frames = signal.frames_for_seconds(segment_seconds);
  const auto segment_count = total_frames / segment_frames;
  std::vector<double> maxima(segment_count,
                             -std::numeric_limits<double>::infinity());

  for (std::size_t first = 0; first < total_frames;
       first += test_signal_block_frames) {
    const auto frames =
        std::min(test_signal_block_frames, total_frames - first);

    ::add_test_signal_frames(s, signal, first, frames);

    if (first + frames < threshold_frames)
      continue;

    const auto segment = first / segment_frames;
    if (segment >= segment_count)
      continue;

    maxima[segment] = std::max(maxima[segment], measure());
  }

  bool ok = true;
  for (std::size_t segment = 0; segment < segment_count; ++segment) {
    const double actual = maxima[segment];
    const double expected = -38.0 + static_cast<double>(segment);

    if (::check_test_signal_loudness(metric, number, 0, histogram, actual,
                                     expected)) {
      ::print_test_signal_success(metric, number, histogram, actual, expected,
                                  "segment", static_cast<int>(segment));
    } else {
      ok = false;
    }
  }
  return ok;
}

template <ebur128::sample_type T, bool histogram, bool m_s_only = false>
bool test_signals_1_to_6(int number, int variant = 0) {
  bool ok = true;

  const test_signal<T> signal(ebur128::test_signals::test_signal_kind::ebu3341,
                              number, variant);
  const double expected = number == 2 ? -33.0 : -23.0;

  auto mode = ebur128::mode::i;
  if (number <= 2)
    mode = mode | ebur128::mode::m | ebur128::mode::s;
  mode = ::test_signal_mode(mode, histogram);

  ebur128::state s(ebur128::channel{signal.channels()},
                   ebur128::samplerate{signal.samplerate()}, mode);
  ::configure_test_signal_channels(s, signal.channels());
  if (m_s_only) {
    // If we only check m and s, we can limit the history.
    s.set_max_history(std::chrono::milliseconds{400});
  }

  if (number <= 2) {
    ok &= ::check_test_signal_m_s_constant(
        s, signal, number, histogram, expected,
        [&] { return s.loudness_momentary(); },
        [&] { return s.loudness_shortterm(); });
  } else {
    ::add_test_signal_frames(s, signal, 0, signal.frames());
  }

  if (!m_s_only) {
    ok &= ::check_and_print_test_signal_loudness("I", number, 0, histogram,
                                                 s.loudness_global(), expected);
  }

  return ok;
}

template <ebur128::sample_type T, bool histogram> bool test_signal_1() {
  return ::test_signals_1_to_6<T, histogram, false>(1) &&
         ::test_signals_1_to_6<T, histogram, true>(1);
}
template <ebur128::sample_type T, bool histogram> bool test_signal_2() {
  return ::test_signals_1_to_6<T, histogram, false>(2) &&
         ::test_signals_1_to_6<T, histogram, true>(2);
}
template <ebur128::sample_type T, bool histogram> bool test_signal_3() {
  return ::test_signals_1_to_6<T, histogram>(3);
}
template <ebur128::sample_type T, bool histogram> bool test_signal_4() {
  return ::test_signals_1_to_6<T, histogram>(4);
}
template <ebur128::sample_type T, bool histogram> bool test_signal_5() {
  return ::test_signals_1_to_6<T, histogram>(5);
}
template <ebur128::sample_type T, bool histogram> bool test_signal_6() {
  return ::test_signals_1_to_6<T, histogram>(6, 1);
}
// Relies on the default channel map (see `ebur128_set_channel`).
template <ebur128::sample_type T, bool histogram> bool test_signal_6_51() {
  return ::test_signals_1_to_6<T, histogram>(6, 2);
}

template <ebur128::sample_type T, bool histogram> bool test_signal_9() {
  const test_signal<T> signal(ebur128::test_signals::test_signal_kind::ebu3341,
                              9);
  const auto threshold_frames = signal.frames_for_seconds(3.0);
  bool ok = true;

  ebur128::state s(ebur128::channel{signal.channels()},
                   ebur128::samplerate{signal.samplerate()},
                   ::test_signal_mode(ebur128::mode::s, histogram));
  ::configure_test_signal_channels(s, signal.channels());
  ok &= ::check_test_signal_constant(s, signal, threshold_frames, "S", 9, 0,
                                     histogram, -23.0,
                                     [&] { return s.loudness_shortterm(); });

  return ok;
}

template <ebur128::sample_type T, bool histogram> bool test_signal_10() {
  bool ok = true;

  for (int variant = 1; variant <= 20; ++variant) {
    const test_signal<T> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 10, variant);
    const auto threshold_frames = signal.frames_for_seconds(3.0);

    ebur128::state s(ebur128::channel{signal.channels()},
                     ebur128::samplerate{signal.samplerate()},
                     ::test_signal_mode(ebur128::mode::s, histogram));
    ::configure_test_signal_channels(s, signal.channels());
    const double maximum = ::max_test_signal_loudness(
        s, signal, threshold_frames, [&] { return s.loudness_shortterm(); });
    ok &= ::check_and_print_test_signal_loudness("max S", 10, variant,
                                                 histogram, maximum, -23.0);
  }

  return ok;
}

template <ebur128::sample_type T, bool histogram> bool test_signal_11() {
  const test_signal<T> signal(ebur128::test_signals::test_signal_kind::ebu3341,
                              11);
  const auto threshold_frames = signal.frames_for_seconds(3.0);
  bool ok = true;

  ebur128::state s(ebur128::channel{signal.channels()},
                   ebur128::samplerate{signal.samplerate()},
                   ::test_signal_mode(ebur128::mode::s, histogram));
  ::configure_test_signal_channels(s, signal.channels());
  ok &= ::check_test_signal_segment_maxima(
      s, signal, 6.0, threshold_frames, "max S", 11, histogram,
      [&] { return s.loudness_shortterm(); });

  return ok;
}

template <ebur128::sample_type T, bool histogram> bool test_signal_12() {
  const test_signal<T> signal(ebur128::test_signals::test_signal_kind::ebu3341,
                              12);
  const auto threshold_frames = signal.frames_for_seconds(1.0);
  bool ok = true;

  ebur128::state s(ebur128::channel{signal.channels()},
                   ebur128::samplerate{signal.samplerate()},
                   ::test_signal_mode(ebur128::mode::m, histogram));
  ::configure_test_signal_channels(s, signal.channels());
  ok &= ::check_test_signal_constant(s, signal, threshold_frames, "M", 12, 0,
                                     histogram, -23.0,
                                     [&] { return s.loudness_momentary(); });

  return ok;
}

template <ebur128::sample_type T, bool histogram> bool test_signal_13() {
  bool ok = true;

  for (int variant = 1; variant <= 20; ++variant) {
    const test_signal<T> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 13, variant);
    const auto threshold_frames = signal.frames_for_seconds(0.4);

    ebur128::state s(ebur128::channel{signal.channels()},
                     ebur128::samplerate{signal.samplerate()},
                     ::test_signal_mode(ebur128::mode::m, histogram));
    ::configure_test_signal_channels(s, signal.channels());
    const double maximum = ::max_test_signal_loudness(
        s, signal, threshold_frames, [&] { return s.loudness_momentary(); });
    ok &= ::check_and_print_test_signal_loudness("max M", 13, variant,
                                                 histogram, maximum, -23.0);
  }

  return ok;
}

template <ebur128::sample_type T, bool histogram> bool test_signal_14() {
  const test_signal<T> signal(ebur128::test_signals::test_signal_kind::ebu3341,
                              14);
  const auto threshold_frames = signal.frames_for_seconds(0.4);
  bool ok = true;

  ebur128::state s(ebur128::channel{signal.channels()},
                   ebur128::samplerate{signal.samplerate()},
                   ::test_signal_mode(ebur128::mode::m, histogram));
  ::configure_test_signal_channels(s, signal.channels());
  ok &= ::check_test_signal_segment_maxima(
      s, signal, 0.8, threshold_frames, "max M", 14, histogram,
      [&] { return s.loudness_momentary(); });

  return ok;
}

template <ebur128::sample_type T, bool histogram>
bool run_lra_case(int number, double expected) {
  const test_signal<T> signal(ebur128::test_signals::test_signal_kind::ebu3342,
                              number);

  ebur128::state s(ebur128::channel{signal.channels()},
                   ebur128::samplerate{signal.samplerate()},
                   ::test_signal_mode(ebur128::mode::lra, histogram));
  ::configure_test_signal_channels(s, signal.channels());
  ::add_test_signal_frames(s, signal, 0, signal.frames());

  return ::check_test_signal_lra(number, histogram, s.loudness_range(),
                                 expected);
}

template <ebur128::sample_type T, bool histogram> bool test_lra_1() {
  return ::run_lra_case<T, histogram>(1, 10.0);
}

template <ebur128::sample_type T, bool histogram> bool test_lra_2() {
  return ::run_lra_case<T, histogram>(2, 5.0);
}

template <ebur128::sample_type T, bool histogram> bool test_lra_3() {
  return ::run_lra_case<T, histogram>(3, 20.0);
}

template <ebur128::sample_type T, bool histogram> bool test_lra_4() {
  return ::run_lra_case<T, histogram>(4, 15.0);
}

// Broadcast programmes are measured chapter by chapter and delivered as one
// integrated loudness reading for the whole programme. The expected value is
// derived purely from the individual chapter readings using the EBU R 128
// gating definition, so the tests below check that every chapter contributes
// with both its duration (number of gating blocks) and its level.

struct programme_chapter {
  std::chrono::milliseconds duration;
  double dbfs;
  unsigned long samplerate = 48000;
};

constexpr unsigned int programme_channels = 2;

// A chapter is a constant 1 kHz tone at `dbfs`, so all of its gating blocks
// carry (nearly) the same energy and its integrated reading represents the
// mean block energy of the chapter.
std::vector<double> chapter_samples(const programme_chapter& chapter) {
  const auto frames = static_cast<std::size_t>(
      static_cast<std::uint64_t>(chapter.duration.count()) *
      chapter.samplerate / 1000);
  std::vector<double> samples(frames * programme_channels);
  const double amplitude = std::pow(10.0, chapter.dbfs / 20.0);
  for (std::size_t frame = 0; frame < frames; ++frame) {
    const double sample =
        amplitude *
        std::sin(2.0 * std::numbers::pi * 1000.0 * static_cast<double>(frame) /
                 static_cast<double>(chapter.samplerate));
    for (unsigned int channel = 0; channel < programme_channels; ++channel) {
      samples[frame * programme_channels + channel] = sample;
    }
  }
  return samples;
}

// R 128 gating blocks are 400 ms long with 75 % overlap, i.e. one block per
// 100 ms of programme after the initial 400 ms.
std::size_t gating_blocks(const programme_chapter& chapter) {
  const auto frames = static_cast<std::size_t>(
      static_cast<std::uint64_t>(chapter.duration.count()) *
      chapter.samplerate / 1000);
  const auto frames_in_100ms = (chapter.samplerate + 5) / 10;
  const auto chunks = frames / frames_in_100ms;
  return chunks > 3 ? chunks - 3 : 0;
}

double energy_from_loudness(double loudness) {
  return std::pow(10.0, (loudness + 0.691) / 10.0);
}

double loudness_from_energy(double energy) {
  return 10.0 * std::log10(energy) - 0.691;
}

struct programme_reading {
  double loudness;
  std::size_t gating_blocks;
};

std::vector<ebur128::state>
measure_chapters(const std::vector<programme_chapter>& chapters,
                 bool histogram) {
  std::vector<ebur128::state> states;
  states.reserve(chapters.size());
  for (const auto& chapter : chapters) {
    states.emplace_back(ebur128::channel{programme_channels},
                        ebur128::samplerate{chapter.samplerate},
                        histogram ? ebur128::mode::i | ebur128::mode::histogram
                                  : ebur128::mode::i);
    const auto samples = chapter_samples(chapter);
    states.back().add_frames(ebur128::audio_data_view(
        samples, ebur128::channel{programme_channels}));
  }
  return states;
}

std::vector<programme_reading>
chapter_readings(const std::vector<ebur128::state>& states,
                 const std::vector<programme_chapter>& chapters) {
  std::vector<programme_reading> readings;
  readings.reserve(chapters.size());
  for (std::size_t i = 0; i < chapters.size(); ++i) {
    readings.push_back(
        {states[i].loudness_global(), gating_blocks(chapters[i])});
  }
  return readings;
}

// Integrated loudness across separately measured chapters: the relative gate
// (-10 LU) is derived from the gating blocks of all chapters combined, and the
// remaining blocks are averaged with a weight equal to their block count.
double gated_mean_loudness(std::span<const programme_reading> readings) {
  double total_energy = 0.0;
  std::size_t total_blocks = 0;
  for (const auto& reading : readings) {
    if (!std::isfinite(reading.loudness) || reading.gating_blocks == 0)
      continue;
    total_energy += energy_from_loudness(reading.loudness) *
                    static_cast<double>(reading.gating_blocks);
    total_blocks += reading.gating_blocks;
  }
  if (total_blocks == 0)
    return -HUGE_VAL;

  const double relative_gate = total_energy /
                               static_cast<double>(total_blocks) *
                               std::pow(10.0, -10.0 / 10.0);

  double gated_energy = 0.0;
  std::size_t gated_blocks = 0;
  for (const auto& reading : readings) {
    if (!std::isfinite(reading.loudness) || reading.gating_blocks == 0)
      continue;
    const double energy = energy_from_loudness(reading.loudness);
    if (energy < relative_gate)
      continue;
    gated_energy += energy * static_cast<double>(reading.gating_blocks);
    gated_blocks += reading.gating_blocks;
  }
  if (gated_blocks == 0)
    return -HUGE_VAL;
  return loudness_from_energy(gated_energy / static_cast<double>(gated_blocks));
}

// Same weighting as above, but without the relative gate. Used to prove that
// the gate actually removed chapters from the merged reading.
double ungated_mean_loudness(std::span<const programme_reading> readings) {
  double total_energy = 0.0;
  std::size_t total_blocks = 0;
  for (const auto& reading : readings) {
    if (!std::isfinite(reading.loudness) || reading.gating_blocks == 0)
      continue;
    total_energy += energy_from_loudness(reading.loudness) *
                    static_cast<double>(reading.gating_blocks);
    total_blocks += reading.gating_blocks;
  }
  if (total_blocks == 0)
    return -HUGE_VAL;
  return loudness_from_energy(total_energy / static_cast<double>(total_blocks));
}

// Reconstructing a reading from its loudness only loses floating point
// precision, so plain merges must match the reference almost exactly.
constexpr double programme_merge_tolerance = 1e-6;
// Histogram readings are quantised to 0.1 dB bins, so they may deviate by at
// most half a bin from the exact value.
constexpr double histogram_bin_width = 0.1;
constexpr double histogram_tolerance = histogram_bin_width / 2.0 + 1e-9;

bool check_reading(const char* what,
                   double actual,
                   double expected,
                   double tolerance) {
  if (expected == -HUGE_VAL) {
    if (actual == -HUGE_VAL)
      return true;
    std::fprintf(stderr, "%s: expected -inf, got %.6f\n", what, actual);
    return false;
  }
  if (std::fabs(actual - expected) <= tolerance)
    return true;
  std::fprintf(stderr, "%s: expected %.6f, got %.6f (tolerance %g)\n", what,
               expected, actual, tolerance);
  return false;
}

bool check_programme_merge(std::string_view name,
                           const std::vector<programme_chapter>& chapters) {
  bool ok = true;
  for (const bool histogram : {false, true}) {
    const auto states = measure_chapters(chapters, histogram);
    const auto readings = chapter_readings(states, chapters);
    const double expected = gated_mean_loudness(readings);
    const double actual = ebur128::state::loudness_global_multiple(states);
    const char* mode_name = histogram ? "histogram" : "plain";
    const char* format = "%.*s (%s): expected %.6f, got %.6f\n";
    if (!check_reading("programme", actual, expected,
                       programme_merge_tolerance)) {
      std::fprintf(stderr, format, static_cast<int>(name.size()), name.data(),
                   mode_name, expected, actual);
      ok = false;
    }
  }
  return ok;
}

} // namespace

static bool test_version() {
  return ebur128::state::version() == std::tuple{1, 2, 6};
}

static bool test_change_parameters() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::i);

    try {
      s.change_parameters(ebur128::channel{2}, ebur128::samplerate{48000});
      assert(false);
    } catch (const ebur128::no_change_error&) {
    }

    try {
      s.change_parameters(ebur128::channel{0}, ebur128::samplerate{48000});
      assert(false);
    } catch (const ebur128::nomem_error&) {
    }

    try {
      s.change_parameters(ebur128::channel{2}, ebur128::samplerate{2822401});
      assert(false);
    } catch (const ebur128::nomem_error&) {
    }

    s.change_parameters(ebur128::channel{2}, ebur128::samplerate{44100});
    s.change_parameters(ebur128::channel{4}, ebur128::samplerate{44100});
    s.change_parameters(ebur128::channel{2}, ebur128::samplerate{48000});

    try {
      s.change_parameters(ebur128::channel{2}, ebur128::samplerate{48000});
      assert(false);
    } catch (const ebur128::no_change_error&) {
    }
  }
  return true;
}

static bool test_global_loudness() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    try {
      (void) s.loudness_global();
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::s);
    try {
      (void) s.loudness_global();
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::i);
    assert(s.loudness_global() == -HUGE_VAL);
  }
  return true;
}

static bool test_global_loudness_quiet() {
  constexpr std::size_t samplerate = 48000;
  constexpr std::size_t frames = samplerate;
  constexpr double frequency = 1000.0;
  const double amplitude = std::pow(10.0, -64.0 / 20.0);

  std::vector<double> input(frames * 2);
  for (std::size_t i = 0; i < frames; ++i) {
    const double sample =
        amplitude *
        std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) /
                 static_cast<double>(samplerate));
    input[i * 2] = sample;
    input[i * 2 + 1] = sample;
  }

  ebur128::state s(ebur128::channel{2}, ebur128::samplerate{samplerate},
                   ebur128::mode::i);
  s.add_frames(ebur128::audio_data_view(input, ebur128::channel{2}));

  assert(std::fabs(s.loudness_global() - -64.0) <= 0.1);
  return true;
}

static bool test_global_loudness_multiple() {
  {
    std::vector<ebur128::state> states = {};
    states.emplace_back(ebur128::channel{2}, ebur128::samplerate{48000},
                        ebur128::mode::i);
    states.emplace_back();

    const test_signal<double> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 3);
    ::add_test_signal_frames(states[0], signal, 0, signal.frames());

    // `ebur128_loudness_global_multiple` skips over NULL pointers
    // in the given array
    {
      double result = ebur128::state::loudness_global_multiple(states);
      assert(std::fabs(result - -23.0) <= test_signal_tolerance);
    }
  }

  return true;
}

static bool test_programme_merge_chapter_levels() {
  using namespace std::chrono_literals;

  // The quiet chapter lies below the relative gate and must not pull the
  // programme down; the loud chapter alone determines the reading.
  assert(::check_programme_merge("loud then gated quiet",
                                 {{20s, -23.0}, {20s, -45.0}}));
  assert(::check_programme_merge("gated quiet then loud",
                                 {{20s, -45.0}, {20s, -23.0}}));
  // Both chapters are within 10 LU of the combined mean, so both survive the
  // gate. The third chapter is far enough below the mean to be gated out.
  assert(::check_programme_merge("two gated-in chapters",
                                 {{20s, -23.0}, {20s, -30.0}}));
  assert(::check_programme_merge("three chapters, one gated out",
                                 {{20s, -23.0}, {20s, -30.0}, {20s, -40.0}}));
  // A chapter below the absolute -70 LUFS floor has no gating blocks at all.
  assert(
      ::check_programme_merge("absolute floor", {{20s, -23.0}, {20s, -75.0}}));
  return true;
}

static bool test_programme_merge_chapter_durations() {
  using namespace std::chrono_literals;

  // These pairs have identical levels but swapped durations, so the merged
  // reading must follow the block-count weighting and differ from each other.
  const std::vector<::programme_chapter> long_first = {{10s, -20.0},
                                                       {30s, -26.0}};
  const std::vector<::programme_chapter> long_last = {{30s, -20.0},
                                                      {10s, -26.0}};

  assert(::check_programme_merge("short loud chapter", long_first));
  assert(::check_programme_merge("long loud chapter", long_last));

  const auto first_states = ::measure_chapters(long_first, false);
  const auto second_states = ::measure_chapters(long_last, false);
  const double first = ebur128::state::loudness_global_multiple(first_states);
  const double second = ebur128::state::loudness_global_multiple(second_states);

  // Swapping the durations must change the reading by several LU: a reading
  // that simply averaged the two chapter readings would be identical.
  assert(first < second - 2.0);

  // Equal levels of different durations stay at that level: duration must not
  // bias the merged reading.
  assert(::check_programme_merge("equal level, 10 s and 30 s",
                                 {{10s, -23.0}, {30s, -23.0}}));
  assert(::check_programme_merge("equal level, 5 s and 20 s",
                                 {{5s, -23.0}, {20s, -23.0}}));
  return true;
}

static bool test_programme_merge_matches_single_state() {
  using namespace std::chrono_literals;

  // A merged measurement of chapters that all survive the gate must agree
  // with feeding the same audio into one state, up to block-boundary effects
  // at the chapter joins.
  for (const auto& chapters : std::vector<std::vector<::programme_chapter>>{
           {{20s, -20.0}, {20s, -30.0}},
           {{10s, -23.0}, {10s, -33.0}},
           {{30s, -20.0}, {10s, -26.0}},
       }) {
    const auto states = ::measure_chapters(chapters, false);
    const double merged = ebur128::state::loudness_global_multiple(states);

    std::vector<double> samples;
    for (const auto& chapter : chapters) {
      const auto chapter_data = ::chapter_samples(chapter);
      samples.insert(samples.end(), chapter_data.begin(), chapter_data.end());
    }
    ebur128::state single(ebur128::channel{::programme_channels},
                          ebur128::samplerate{48000}, ebur128::mode::i);
    single.add_frames(ebur128::audio_data_view(
        samples, ebur128::channel{::programme_channels}));

    // The concatenation produces slightly different block boundaries in this
    // implementation, but the readings must stay close.
    assert(std::fabs(merged - single.loudness_global()) <= 0.05);
  }
  return true;
}

static bool test_programme_merge_chapter_order() {
  using namespace std::chrono_literals;

  // A programme's integrated loudness must not depend on the order in which
  // its chapters are handed to the meter. Historically the relative threshold
  // was derived from only one state, which made the result order-dependent.
  const std::vector<::programme_chapter> forward = {
      {10s, -20.0}, {30s, -26.0}, {20s, -32.0}};
  const std::vector<::programme_chapter> backward = {
      {20s, -32.0}, {30s, -26.0}, {10s, -20.0}};

  for (const bool histogram : {false, true}) {
    const auto forward_states = ::measure_chapters(forward, histogram);
    const auto backward_states = ::measure_chapters(backward, histogram);
    const double merged_forward =
        ebur128::state::loudness_global_multiple(forward_states);
    const double merged_backward =
        ebur128::state::loudness_global_multiple(backward_states);

    assert(std::fabs(merged_forward - merged_backward) <=
           (histogram ? histogram_tolerance : programme_merge_tolerance));
  }

  // Chapters recorded at different sample rates can still be merged.
  assert(::check_programme_merge("mixed sample rates",
                                 {{5s, -20.0, 44100}, {15s, -26.0, 48000}}));
  return true;
}

static bool test_programme_merge_short_chapter() {
  using namespace std::chrono_literals;

  // A chapter shorter than a 400 ms gating block has no integrated reading,
  // so it cannot influence the merged reading even though it is louder than
  // everything else in the programme.
  const auto states_short =
      ::measure_chapters({{20s, -23.0}, {399ms, -10.0}}, false);
  const auto readings_short =
      ::chapter_readings(states_short, {{20s, -23.0}, {399ms, -10.0}});
  assert(!std::isfinite(readings_short[1].loudness));
  assert(readings_short[1].gating_blocks == 0);
  const double merged_short =
      ebur128::state::loudness_global_multiple(states_short);
  assert(std::fabs(merged_short - readings_short[0].loudness) <=
         programme_merge_tolerance);

  // Once the chapter reaches 400 ms it contributes one gating block and does
  // change the merged reading.
  const std::vector<::programme_chapter> with_block = {{20s, -23.0},
                                                       {400ms, -10.0}};
  assert(::check_programme_merge("chapter with one gating block", with_block));
  const auto states_block = ::measure_chapters(with_block, false);
  const double merged_block =
      ebur128::state::loudness_global_multiple(states_block);
  assert(merged_block > merged_short + 0.3);
  return true;
}

static bool test_programme_merge_relative_gate() {
  using namespace std::chrono_literals;

  // Two loud chapters plus one chapter far below the combined mean. The quiet
  // chapter falls below the relative gate, so adding it must not change the
  // reading of the first two chapters.
  const auto two = ::measure_chapters({{20s, -23.0}, {20s, -32.0}}, false);
  const auto three =
      ::measure_chapters({{20s, -23.0}, {20s, -32.0}, {20s, -45.0}}, false);
  const double merged_two = ebur128::state::loudness_global_multiple(two);
  const double merged_three = ebur128::state::loudness_global_multiple(three);
  assert(std::fabs(merged_two - merged_three) <= programme_merge_tolerance);

  // The ungated weighted mean would have been noticeably lower, proving that
  // the gate (not a weighting artefact) produced the result.
  const auto readings_three =
      ::chapter_readings(three, {{20s, -23.0}, {20s, -32.0}, {20s, -45.0}});
  assert(std::fabs(::ungated_mean_loudness(readings_three) - merged_three) >
         1.0);

  // The merged reading uses the gate of the combined programme, not the gate
  // of an individual chapter: here the loud chapter on its own is already
  // above the combined gate, so the quieter chapter is gated out completely
  // and the merged reading equals the loud chapter's reading.
  const auto mixed_levels =
      ::measure_chapters({{20s, -13.0}, {20s, -33.0}}, false);
  const double mixed = ebur128::state::loudness_global_multiple(mixed_levels);
  const auto mixed_readings =
      ::chapter_readings(mixed_levels, {{20s, -13.0}, {20s, -33.0}});
  assert(std::fabs(::ungated_mean_loudness(mixed_readings) - mixed) > 1.0);
  assert(std::fabs(mixed_readings[0].loudness - mixed) <=
         programme_merge_tolerance);
  return true;
}

static bool test_programme_merge_histogram_accuracy() {
  using namespace std::chrono_literals;

  // The histogram meter bins gating blocks into 0.1 dB steps. Its merged
  // reading must still land within half a bin of the exact reading, for the
  // same mixture of levels and durations.
  for (const auto& chapters : std::vector<std::vector<::programme_chapter>>{
           {{10s, -20.0}, {30s, -26.0}},
           {{20s, -23.0}, {20s, -32.0}},
           {{20s, -23.0}, {20s, -45.0}},
           {{5s, -20.0}, {15s, -26.0}},
           {{20000ms, -20.0}, {20000ms, -23.0}, {20000ms, -29.0}},
       }) {
    const auto exact_states = ::measure_chapters(chapters, false);
    const auto histogram_states = ::measure_chapters(chapters, true);
    const double exact = ebur128::state::loudness_global_multiple(exact_states);
    const double histogram =
        ebur128::state::loudness_global_multiple(histogram_states);

    assert(std::fabs(histogram - exact) <= histogram_tolerance);
  }
  return true;
}

static bool test_programme_merge_histogram_matches_reference() {
  using namespace std::chrono_literals;

  // A histogram merge is the gated mean of the histogram chapter readings
  // weighted by their block counts, i.e. binning may move a chapter reading
  // by up to half a bin but must not otherwise change the arithmetic.
  for (const auto& chapters : std::vector<std::vector<::programme_chapter>>{
           {{20s, -23.0}, {20s, -32.0}, {20s, -45.0}},
           {{10s, -20.0}, {30s, -26.0}},
           {{400ms, -10.0}, {20s, -23.0}},
       }) {
    const auto states = ::measure_chapters(chapters, true);
    const auto readings = ::chapter_readings(states, chapters);
    const double expected = ::gated_mean_loudness(readings);
    const double actual = ebur128::state::loudness_global_multiple(states);
    assert(std::fabs(actual - expected) <= histogram_tolerance);
  }
  return true;
}

static bool test_programme_merge_all_chapters_gated() {
  using namespace std::chrono_literals;

  // Every chapter below the absolute floor leaves no gating blocks at all.
  const auto silent_states =
      ::measure_chapters({{20s, -75.0}, {20s, -80.0}}, false);
  assert(ebur128::state::loudness_global_multiple(silent_states) == -HUGE_VAL);

  const auto silent_histogram_states =
      ::measure_chapters({{20s, -75.0}, {20s, -80.0}}, true);
  assert(ebur128::state::loudness_global_multiple(silent_histogram_states) ==
         -HUGE_VAL);

  // Chapters shorter than one gating block are equally absent.
  const auto short_states =
      ::measure_chapters({{300ms, -10.0}, {200ms, -20.0}}, false);
  assert(ebur128::state::loudness_global_multiple(short_states) == -HUGE_VAL);
  return true;
}

static bool test_loudness_range_quiet() {
  constexpr std::size_t samplerate = 48000;
  constexpr std::size_t frames = 3 * samplerate;
  constexpr double frequency = 1000.0;
  const double amplitude = std::pow(10.0, -71.0 / 20.0);

  std::vector<double> input(frames * 2);
  for (std::size_t i = 0; i < frames; ++i) {
    const double sample =
        amplitude *
        std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) /
                 static_cast<double>(samplerate));
    input[i * 2] = sample;
    input[i * 2 + 1] = sample;
  }

  ebur128::state s(ebur128::channel{2}, ebur128::samplerate{samplerate},
                   ebur128::mode::lra);
  s.add_frames(ebur128::audio_data_view(input, ebur128::channel{2}));

  assert(s.loudness_range() == 0.0);

  return true;
}

static bool test_loudness_range_multiple() {
  {
    std::vector<ebur128::state> states;
    states.emplace_back(ebur128::channel{2}, ebur128::samplerate{48000},
                        ebur128::mode::i);
    try {
      (void) ebur128::state::loudness_range_multiple(states);
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }
  {
    std::vector<ebur128::state> states;
    states.emplace_back(ebur128::channel{2}, ebur128::samplerate{48000},
                        ebur128::mode::lra);
    states.emplace_back(ebur128::channel{2}, ebur128::samplerate{48000},
                        ebur128::mode::lra | ebur128::mode::histogram);
    try {
      (void) ebur128::state::loudness_range_multiple(states);
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }
  {
    const test_signal<double> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 3);
    for (const bool histogram : {false, true}) {
      std::vector<ebur128::state> states;
      states.emplace_back(ebur128::channel{signal.channels()},
                          ebur128::samplerate{signal.samplerate()},
                          ::test_signal_mode(ebur128::mode::lra, histogram));
      states.emplace_back();
      ::add_test_signal_frames(states[0], signal, 0, signal.frames());

      assert(std::fabs(ebur128::state::loudness_range_multiple(states) -
                       13.0) <= test_lra_tolerance);
    }
  }
  {
    std::vector<ebur128::state> states;
    states.emplace_back();
    states.emplace_back();

    assert(std::fabs(ebur128::state::loudness_range_multiple(states) - 0.0) <=
           test_lra_tolerance);
  }
  {
    std::vector<ebur128::state> states;
    states.emplace_back(ebur128::channel{2}, ebur128::samplerate{48000},
                        ebur128::mode::lra | ebur128::mode::histogram);

    assert(std::fabs(ebur128::state::loudness_range_multiple(states) - 0.0) <=
           test_lra_tolerance);
  }
  {
    constexpr std::size_t samplerate = 48000;
    constexpr std::size_t frames = 4 * samplerate;
    constexpr double frequency = 1000.0;
    const double amplitude = std::pow(10.0, -64.0 / 20.0);

    std::vector<double> input(frames * 2);
    for (std::size_t i = 0; i < frames; ++i) {
      const double sample =
          amplitude *
          std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) /
                   static_cast<double>(samplerate));
      input[i * 2] = sample;
      input[i * 2 + 1] = sample;
    }

    std::vector<ebur128::state> states;
    states.emplace_back(ebur128::channel{2}, ebur128::samplerate{samplerate},
                        ebur128::mode::lra | ebur128::mode::histogram);
    states[0].add_frames(ebur128::audio_data_view(input, ebur128::channel{2}));

    assert(std::fabs(ebur128::state::loudness_range_multiple(states) - 0.0) <=
           test_lra_tolerance);
  }
  return true;
}

static bool test_loudness_range_partial_frames() {
  const test_signal<double> signal(
      ebur128::test_signals::test_signal_kind::ebu3342, 1);
  const auto initial_frames = signal.frames_for_seconds(1.0);
  const auto partial_frames = signal.frames_for_seconds(0.01);
  const auto remaining_frames =
      signal.frames() - initial_frames - partial_frames;

  ebur128::state s(ebur128::channel{signal.channels()},
                   ebur128::samplerate{signal.samplerate()},
                   ebur128::mode::lra);
  ::add_test_signal_frames(s, signal, 0, initial_frames);
  ::add_test_signal_frames(s, signal, initial_frames, partial_frames);
  ::add_test_signal_frames(s, signal, initial_frames + partial_frames,
                           remaining_frames);

  assert(std::fabs(s.loudness_range() - 10.0) <= test_lra_tolerance);
  return true;
}

static bool test_relative_threshold() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    try {
      (void) s.relative_threshold();
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::i);
    assert(s.relative_threshold() == -70.0);
  }
  {
    const test_signal<double> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 1);
    for (const bool histogram : {false, true}) {
      ebur128::state s(ebur128::channel{signal.channels()},
                       ebur128::samplerate{signal.samplerate()},
                       ::test_signal_mode(ebur128::mode::i, histogram));
      ::add_test_signal_frames(s, signal, 0, signal.frames());
      assert(std::fabs(s.relative_threshold() - -33.0) <=
             test_signal_tolerance);
    }
  }
  {
    const test_signal<double> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 4);
    for (const bool histogram : {false, true}) {
      ebur128::state s(ebur128::channel{signal.channels()},
                       ebur128::samplerate{signal.samplerate()},
                       ::test_signal_mode(ebur128::mode::i, histogram));
      ::configure_test_signal_channels(s, signal.channels());
      ::add_test_signal_frames(s, signal, 0, signal.frames());
      assert(std::fabs(s.relative_threshold() - -34.2) <=
             test_signal_tolerance);
    }
  }
  return true;
}

static bool test_momentary_loudness() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);

    assert(s.loudness_momentary() == -HUGE_VAL);
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::sample_peak);

    assert(s.loudness_momentary() == -HUGE_VAL);
  }

  return true;
}

static bool test_shortterm_loudness() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::s);

    assert(s.loudness_shortterm() == -HUGE_VAL);
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::sample_peak);

    try {
      (void) s.loudness_shortterm();
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }

  return true;
}

static bool test_set_max_history() {
  // History cannot get smaller than the default 400ms (m) / 3000ms (lra).
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    s.set_max_history(std::chrono::milliseconds{400});
    try {
      s.set_max_history(std::chrono::milliseconds{100});
      assert(false);
    } catch (const ebur128::no_change_error&) {
    }
  }
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::lra);
    s.set_max_history(std::chrono::milliseconds{3000});
    try {
      s.set_max_history(std::chrono::milliseconds{100});
      assert(false);
    } catch (const ebur128::no_change_error&) {
    }
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::i);

    const test_signal<double> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 3);
    ::add_test_signal_frames(s, signal, 0, signal.frames());

    assert(std::fabs(s.loudness_global() - -23.0) <= test_signal_tolerance);

    // Will set history to 400ms and cut off all blocks except for a few at the
    // end.
    s.set_max_history(std::chrono::milliseconds{0});

    assert(std::fabs(s.loudness_global() - -36.0) <= test_signal_tolerance);
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::lra);

    const test_signal<double> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 3);
    ::add_test_signal_frames(s, signal, 0, signal.frames());

    assert(std::fabs(s.loudness_range() - 13.0) <= test_lra_tolerance);

    s.set_max_history(std::chrono::seconds{30});
    assert(std::fabs(s.loudness_range() - 11.3466) <= test_lra_tolerance);

    s.set_max_history(std::chrono::milliseconds{0});
    assert(std::fabs(s.loudness_range() - 0.0) <= test_lra_tolerance);
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::lra);

    s.set_max_history(std::chrono::milliseconds{0});

    const test_signal<double> signal(
        ebur128::test_signals::test_signal_kind::ebu3341, 3);
    ::add_test_signal_frames(s, signal, 0, signal.frames());

    assert(std::fabs(s.loudness_range() - 0.0) <= test_lra_tolerance);
  }

  return true;
}

static bool test_true_peak() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    try {
      s.true_peak(ebur128::channel{0});
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::true_peak);
    assert(s.true_peak(ebur128::channel{0}) == 0.0);
    assert(s.true_peak(ebur128::channel{1}) == 0.0);
    try {
      s.true_peak(ebur128::channel{2});
      assert(false);
    } catch (const ebur128::invalid_channel_index_error&) {
    }
  }

  // At 192kHz true peak is the same as sample peak.
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{192000},
                     ebur128::mode::true_peak);

    const std::vector<double> first{0.25, 0.5, -0.75, -0.125};
    s.add_frames(ebur128::audio_data_view(first, ebur128::channel{2}));
    assert(s.true_peak(ebur128::channel{0}) == 0.75);
    assert(s.true_peak(ebur128::channel{1}) == 0.5);
    assert(s.sample_peak(ebur128::channel{0}) == 0.75);
    assert(s.sample_peak(ebur128::channel{1}) == 0.5);
  }

  return true;
}

static bool test_sample_peak() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    try {
      s.sample_peak(ebur128::channel{0});
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::sample_peak);
    assert(s.sample_peak(ebur128::channel{0}) == 0.0);
    assert(s.sample_peak(ebur128::channel{1}) == 0.0);
    try {
      s.sample_peak(ebur128::channel{2});
      assert(false);
    } catch (const ebur128::invalid_channel_index_error&) {
    }
  }

  return true;
}

static bool test_prev_sample_peak() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    try {
      s.prev_sample_peak(ebur128::channel{0});
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::sample_peak);
    assert(s.prev_sample_peak(ebur128::channel{0}) == 0.0);
    assert(s.prev_sample_peak(ebur128::channel{1}) == 0.0);
    try {
      s.prev_sample_peak(ebur128::channel{2});
      assert(false);
    } catch (const ebur128::invalid_channel_index_error&) {
    }

    const std::vector<double> first{0.25, 0.5, -0.75, -0.125};
    s.add_frames(ebur128::audio_data_view(first, ebur128::channel{2}));
    assert(s.prev_sample_peak(ebur128::channel{0}) == 0.75);
    assert(s.prev_sample_peak(ebur128::channel{1}) == 0.5);
    assert(s.sample_peak(ebur128::channel{0}) == 0.75);
    assert(s.sample_peak(ebur128::channel{1}) == 0.5);

    const std::vector<double> second{0.125, 0.25, -0.0625, -0.375};
    s.add_frames(ebur128::audio_data_view(second, ebur128::channel{2}));
    assert(s.prev_sample_peak(ebur128::channel{0}) == 0.125);
    assert(s.prev_sample_peak(ebur128::channel{1}) == 0.375);
    assert(s.sample_peak(ebur128::channel{0}) == 0.75);
    assert(s.sample_peak(ebur128::channel{1}) == 0.5);
  }

  return true;
}

static bool test_prev_true_peak() {
  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::m);
    try {
      s.prev_true_peak(ebur128::channel{0});
      assert(false);
    } catch (const ebur128::invalid_mode_error&) {
    }
  }

  {
    ebur128::state s(ebur128::channel{2}, ebur128::samplerate{48000},
                     ebur128::mode::true_peak);
    assert(s.prev_true_peak(ebur128::channel{0}) == 0.0);
    assert(s.prev_true_peak(ebur128::channel{1}) == 0.0);
    try {
      s.prev_true_peak(ebur128::channel{2});
      assert(false);
    } catch (const ebur128::invalid_channel_index_error&) {
    }
  }

  {
    constexpr std::size_t samplerate = 48000;
    constexpr std::size_t frames = 4800;
    constexpr std::size_t flush_frames = 64;
    constexpr double sample_amplitude = std::numbers::sqrt2 / 4.0;

    std::vector<double> loud(frames);
    std::vector<double> quiet(frames);
    for (std::size_t i = 0; i < frames; ++i) {
      const double sign = i % 4 < 2 ? 1.0 : -1.0;
      loud[i] = sign * sample_amplitude;
      quiet[i] = sign * sample_amplitude / 2.0;
    }
    const std::vector<double> flush(flush_frames);

    ebur128::state s(ebur128::channel{1}, ebur128::samplerate{samplerate},
                     ebur128::mode::true_peak);

    s.add_frames(ebur128::audio_data_view(loud, ebur128::channel{1}));
    const double loud_sample_peak = s.prev_sample_peak(ebur128::channel{0});
    const double loud_true_peak = s.prev_true_peak(ebur128::channel{0});
    assert(std::fabs(loud_sample_peak - sample_amplitude) <= 1e-12);
    assert(loud_true_peak > loud_sample_peak);
    assert(s.true_peak(ebur128::channel{0}) >= loud_true_peak);

    s.add_frames(ebur128::audio_data_view(flush, ebur128::channel{1}));
    s.add_frames(ebur128::audio_data_view(quiet, ebur128::channel{1}));
    const double quiet_sample_peak = s.prev_sample_peak(ebur128::channel{0});
    const double quiet_true_peak = s.prev_true_peak(ebur128::channel{0});
    assert(std::fabs(quiet_sample_peak - sample_amplitude / 2.0) <= 1e-12);
    assert(quiet_true_peak > quiet_sample_peak);
    assert(quiet_true_peak < loud_true_peak);
    assert(quiet_true_peak < s.true_peak(ebur128::channel{0}));
  }

  return true;
}

int main(int argc, char** argv) {
  ebur128::test::suite suite(argc, argv);

  constexpr bool plain = false;
  constexpr bool histogram = true;

#define register_test_all_types(name)                                          \
  EBUR128_TEST_REGISTER(suite, name<short, plain>);                            \
  EBUR128_TEST_REGISTER(suite, name<short, histogram>);                        \
  EBUR128_TEST_REGISTER(suite, name<int, plain>);                              \
  EBUR128_TEST_REGISTER(suite, name<int, histogram>);                          \
  EBUR128_TEST_REGISTER(suite, name<float, plain>);                            \
  EBUR128_TEST_REGISTER(suite, name<float, histogram>);                        \
  EBUR128_TEST_REGISTER(suite, name<double, plain>);                           \
  EBUR128_TEST_REGISTER(suite, name<double, histogram>)

  EBUR128_TEST_REGISTER(suite, test_simple);
  EBUR128_TEST_REGISTER(suite, test_threaded_init);
  EBUR128_TEST_REGISTER(suite, test_init);
  EBUR128_TEST_REGISTER(suite, test_set_channel);
  EBUR128_TEST_REGISTER(suite, test_dual_mono);
  EBUR128_TEST_REGISTER(suite, test_surround_channels);
  EBUR128_TEST_REGISTER(suite, test_loudness_window);
  EBUR128_TEST_REGISTER(suite, test_loudness_window_overflow);
  EBUR128_TEST_REGISTER(suite, test_set_max_window);
  EBUR128_TEST_REGISTER(suite, test_set_max_window_large_allocation);
  EBUR128_TEST_REGISTER(suite, test_set_max_history);
  EBUR128_TEST_REGISTER(suite, test_integer_overflow);
  EBUR128_TEST_REGISTER(suite, test_version);
  EBUR128_TEST_REGISTER(suite, test_change_parameters);
  EBUR128_TEST_REGISTER(suite, test_global_loudness);
  EBUR128_TEST_REGISTER(suite, test_global_loudness_quiet);
  EBUR128_TEST_REGISTER(suite, test_global_loudness_multiple);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_chapter_levels);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_chapter_durations);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_matches_single_state);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_chapter_order);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_short_chapter);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_relative_gate);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_histogram_accuracy);
  EBUR128_TEST_REGISTER(suite,
                        test_programme_merge_histogram_matches_reference);
  EBUR128_TEST_REGISTER(suite, test_programme_merge_all_chapters_gated);
  EBUR128_TEST_REGISTER(suite, test_loudness_range_quiet);
  EBUR128_TEST_REGISTER(suite, test_loudness_range_multiple);
  EBUR128_TEST_REGISTER(suite, test_loudness_range_partial_frames);
  EBUR128_TEST_REGISTER(suite, test_relative_threshold);
  EBUR128_TEST_REGISTER(suite, test_momentary_loudness);
  EBUR128_TEST_REGISTER(suite, test_shortterm_loudness);
  EBUR128_TEST_REGISTER(suite, test_true_peak);
  EBUR128_TEST_REGISTER(suite, test_sample_peak);
  EBUR128_TEST_REGISTER(suite, test_prev_true_peak);
  EBUR128_TEST_REGISTER(suite, test_prev_sample_peak);
  register_test_all_types(test_signal_1);
  register_test_all_types(test_signal_2);
  register_test_all_types(test_signal_3);
  register_test_all_types(test_signal_4);
  register_test_all_types(test_signal_5);
  register_test_all_types(test_signal_6);
  register_test_all_types(test_signal_6_51);
  register_test_all_types(test_signal_9);
  register_test_all_types(test_signal_10);
  register_test_all_types(test_signal_11);
  register_test_all_types(test_signal_12);
  register_test_all_types(test_signal_13);
  register_test_all_types(test_signal_14);
  register_test_all_types(test_lra_1);
  register_test_all_types(test_lra_2);
  register_test_all_types(test_lra_3);
  register_test_all_types(test_lra_4);

#undef register_test_all_types

  return suite.run();
}
