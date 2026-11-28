#undef NDEBUG
#include <cassert>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <ranges>
#include <span>
#include <vector>

#include <ebur128.h>
#include <ebur128.test.h>
#include <ebur128.test_signals.h>

namespace ebur128 {
using namespace ebur128::test;
}

namespace {

constexpr unsigned long test_samplerate = 48000;

struct peak_readings {
  double true_peak;
  double sample_peak;
  double prev_true_peak;
  double prev_sample_peak;
};

peak_readings read_peaks(const ebur128::state& state, unsigned int channel) {
  const ebur128::channel ch{channel};
  return peak_readings{state.true_peak(ch), state.sample_peak(ch),
                       state.prev_true_peak(ch), state.prev_sample_peak(ch)};
}

bool nearly_equal(double actual, double expected, double tolerance = 1e-12) {
  return std::fabs(actual - expected) <= tolerance;
}

double max_absolute_value(std::span<const double> samples) {
  double result = 0.0;
  for (const double sample : samples) {
    result = std::max(result, std::fabs(sample));
  }
  return result;
}

std::vector<double> sine(std::size_t frames,
                         unsigned long samplerate,
                         double frequency,
                         double amplitude,
                         double phase) {
  std::vector<double> result(frames);
  const double angular_step = 2.0 * std::numbers::pi * frequency /
                              static_cast<double>(samplerate);
  for (std::size_t frame = 0; frame < frames; ++frame) {
    result[frame] =
        amplitude * std::sin(angular_step * static_cast<double>(frame) + phase);
  }
  return result;
}

std::vector<double>
interleave(const std::vector<std::vector<double>>& channels) {
  const std::size_t frames = channels.empty() ? 0 : channels.front().size();
  for (const auto& channel : channels) {
    assert(channel.size() == frames);
  }

  std::vector<double> result;
  result.reserve(frames * channels.size());
  for (std::size_t frame = 0; frame < frames; ++frame) {
    for (const auto& channel : channels) {
      result.push_back(channel[frame]);
    }
  }
  return result;
}

void add_frames(ebur128::state& state,
                std::span<const double> samples,
                unsigned int channels,
                std::size_t first_frame,
                std::size_t frames) {
  state.add_frames(ebur128::audio_data_view(
      samples.subspan(first_frame * channels, frames * channels),
      ebur128::channel{channels}));
}

void add_frames_in_chunks(ebur128::state& state,
                          std::span<const double> samples,
                          unsigned int channels,
                          std::span<const std::size_t> chunk_sizes) {
  const std::size_t frames = samples.size() / channels;
  std::size_t offset = 0;
  std::size_t index = 0;
  while (offset < frames) {
    const std::size_t count =
        std::min(chunk_sizes[index % chunk_sizes.size()], frames - offset);
    add_frames(state, samples, channels, offset, count);
    offset += count;
    ++index;
  }
}

void add_frames_in_chunks(ebur128::state& state,
                          std::span<const double> samples,
                          unsigned int channels,
                          std::size_t chunk) {
  const std::array<std::size_t, 1> pattern{chunk};
  add_frames_in_chunks(state, samples, channels,
                       std::span<const std::size_t>(pattern));
}

} // namespace

static ebur128::test_signals::wav_file
open_file(const std::filesystem::path& path) {
  try {
    return ebur128::test_signals::wav_file(
        std::filesystem::path("ebu-loudness-test-setv05") / path);
  } catch (const ebur128::test_signals::file_not_found&) {
    throw ebur128::test::skipped{};
  }
}

// The true peak meter interprets each channel as the continuous waveform that
// the samples were taken from, so it may read above the largest digital sample.
static bool test_true_peak_reconstructs_intersample_crest() {
  // A 12 kHz sine at 48 kHz sampled at 45 degrees: the digital samples never
  // land on the crest, but the reconstructed waveform does reach the envelope.
  constexpr std::size_t frames = 960;
  constexpr double amplitude = 0.5;
  constexpr double phase = std::numbers::pi / 4.0;
  const auto samples =
      ::sine(frames, ::test_samplerate, 12000.0, amplitude, phase);

  const double digital_max = ::max_absolute_value(samples);
  assert(digital_max > 0.0);
  assert(digital_max < amplitude);

  ebur128::state state(ebur128::channel{1},
                       ebur128::samplerate{::test_samplerate},
                       ebur128::mode::true_peak);
  state.add_frames(
      ebur128::audio_data_view(samples, ebur128::channel{1}));

  const auto readings = ::read_peaks(state, 0);
  // Digital sample peak keeps its own amplitude meaning.
  assert(::nearly_equal(readings.sample_peak, digital_max));
  assert(::nearly_equal(readings.prev_sample_peak, digital_max));
  // True peak reconstructs the continuous crest above the digital samples.
  assert(readings.true_peak > readings.sample_peak);
  assert(readings.true_peak >= amplitude * 0.99);
  assert(readings.true_peak <= amplitude * 1.04);
  assert(::nearly_equal(readings.prev_true_peak, readings.true_peak));

  return true;
}

// When the samples already hit the crest, true peak and digital peak agree.
static bool test_true_peak_matches_samples_at_crest() {
  constexpr std::size_t frames = 960;
  constexpr double amplitude = 0.25;
  // 6 kHz at 48 kHz with a zero phase lands a sample on every crest.
  const auto samples =
      ::sine(frames, ::test_samplerate, 6000.0, amplitude, 0.0);

  ebur128::state state(ebur128::channel{1},
                       ebur128::samplerate{::test_samplerate},
                       ebur128::mode::true_peak);
  state.add_frames(ebur128::audio_data_view(samples, ebur128::channel{1}));

  const auto readings = ::read_peaks(state, 0);
  assert(::nearly_equal(readings.sample_peak, amplitude));
  assert(::nearly_equal(readings.true_peak, amplitude, 1e-6));
  assert(::nearly_equal(readings.prev_true_peak, amplitude, 1e-6));

  return true;
}

// At 192 kHz the library leaves the signal unchanged, so true peak equals the
// digital sample peak exactly.
static bool test_true_peak_at_192k_is_digital_peak() {
  constexpr unsigned long samplerate = 192000;
  constexpr std::size_t frames = 1920;
  constexpr double amplitude = 0.5;
  const auto samples =
      ::sine(frames, samplerate, 12000.0, amplitude, std::numbers::pi / 16.0);

  const double digital_max = ::max_absolute_value(samples);

  ebur128::state state(ebur128::channel{1}, ebur128::samplerate{samplerate},
                       ebur128::mode::true_peak);
  state.add_frames(ebur128::audio_data_view(samples, ebur128::channel{1}));

  const auto readings = ::read_peaks(state, 0);
  assert(::nearly_equal(readings.sample_peak, digital_max));
  assert(::nearly_equal(readings.true_peak, digital_max));
  assert(::nearly_equal(readings.prev_true_peak, digital_max));

  return true;
}

// Digital sample peak retains its amplitude meaning independent of the integer
// input format; true peak is never below it.
static bool test_true_peak_sample_peak_scaling_per_format() {
  constexpr std::size_t frames = 480;

  {
    std::vector<short> samples(frames, 0);
    samples[0] = 16384;
    samples[1] = -16384;
    samples[2] = 8192;
    ebur128::state state(ebur128::channel{1},
                         ebur128::samplerate{::test_samplerate},
                         ebur128::mode::true_peak);
    state.add_frames(
        ebur128::audio_data_view(samples, ebur128::channel{1}));
    const auto readings = ::read_peaks(state, 0);
    assert(::nearly_equal(readings.sample_peak, 0.5));
    assert(readings.true_peak >= readings.sample_peak);
  }

  {
    std::vector<int> samples(frames, 0);
    samples[0] = 1 << 30;
    samples[1] = -(1 << 30);
    ebur128::state state(ebur128::channel{1},
                         ebur128::samplerate{::test_samplerate},
                         ebur128::mode::true_peak);
    state.add_frames(
        ebur128::audio_data_view(samples, ebur128::channel{1}));
    const auto readings = ::read_peaks(state, 0);
    assert(::nearly_equal(readings.sample_peak, 0.5));
    assert(readings.true_peak >= readings.sample_peak);
  }

  {
    std::vector<float> samples(frames, 0.0f);
    samples[0] = 0.25f;
    samples[1] = -0.75f;
    ebur128::state state(ebur128::channel{1},
                         ebur128::samplerate{::test_samplerate},
                         ebur128::mode::true_peak);
    state.add_frames(
        ebur128::audio_data_view(samples, ebur128::channel{1}));
    const auto readings = ::read_peaks(state, 0);
    assert(::nearly_equal(readings.sample_peak, 0.75));
    assert(readings.true_peak >= readings.sample_peak);
  }

  {
    std::vector<double> samples(frames, 0.0);
    samples[0] = 0.125;
    samples[1] = -0.375;
    ebur128::state state(ebur128::channel{1},
                         ebur128::samplerate{::test_samplerate},
                         ebur128::mode::true_peak);
    state.add_frames(
        ebur128::audio_data_view(samples, ebur128::channel{1}));
    const auto readings = ::read_peaks(state, 0);
    assert(::nearly_equal(readings.sample_peak, 0.375));
    assert(readings.true_peak >= readings.sample_peak);
  }

  return true;
}

// Each channel is reconstructed independently and must match the same signal
// processed on its own.
static bool test_true_peak_per_channel_independent() {
  constexpr std::size_t frames = 480;
  const auto intersample =
      ::sine(frames, ::test_samplerate, 12000.0, 0.5, std::numbers::pi / 4.0);
  const auto at_crest =
      ::sine(frames, ::test_samplerate, 6000.0, 0.25, 0.0);
  const std::vector<double> silence(frames, 0.0);

  const auto interleaved =
      ::interleave({intersample, at_crest, silence});

  ebur128::state multi(ebur128::channel{3},
                       ebur128::samplerate{::test_samplerate},
                       ebur128::mode::true_peak);
  ::add_frames_in_chunks(multi, interleaved, 3, 48);

  const std::vector<std::vector<double>> channels{intersample, at_crest,
                                                  silence};
  for (unsigned int channel = 0; channel < 3; ++channel) {
    ebur128::state single(ebur128::channel{1},
                          ebur128::samplerate{::test_samplerate},
                          ebur128::mode::true_peak);
    ::add_frames_in_chunks(single, channels[channel], 1, 48);

    const auto expected = ::read_peaks(single, 0);
    const auto actual = ::read_peaks(multi, channel);
    assert(::nearly_equal(actual.true_peak, expected.true_peak));
    assert(::nearly_equal(actual.sample_peak, expected.sample_peak));
    assert(::nearly_equal(actual.prev_true_peak, expected.prev_true_peak));
    assert(::nearly_equal(actual.prev_sample_peak, expected.prev_sample_peak));
  }

  // The channel with intersample content exceeds its digital peak, the channel
  // at the crest does not, and the silent channel reads zero.
  const auto channel_0 = ::read_peaks(multi, 0);
  const auto channel_1 = ::read_peaks(multi, 1);
  const auto channel_2 = ::read_peaks(multi, 2);
  assert(channel_0.true_peak > channel_0.sample_peak);
  assert(::nearly_equal(channel_1.true_peak, channel_1.sample_peak, 1e-6));
  assert(channel_2.true_peak == 0.0);
  assert(channel_2.sample_peak == 0.0);

  return true;
}

// The whole-recording true peak keeps the highest reading across all calls,
// while the current true peak follows only the waveform produced by the most
// recent call.
static bool test_true_peak_recording_vs_current_scope() {
  constexpr std::size_t frames = 480;
  const auto loud =
      ::sine(frames, ::test_samplerate, 12000.0, 0.5, std::numbers::pi / 4.0);
  const auto quiet =
      ::sine(frames, ::test_samplerate, 12000.0, 0.25, std::numbers::pi / 4.0);
  const std::vector<double> silence(frames, 0.0);

  // Reference readings for each block processed from a fresh state.
  const auto measure = [](std::span<const double> block) {
    ebur128::state state(ebur128::channel{1},
                         ebur128::samplerate{::test_samplerate},
                         ebur128::mode::true_peak);
    state.add_frames(ebur128::audio_data_view(block, ebur128::channel{1}));
    return ::read_peaks(state, 0);
  };
  const auto loud_alone = measure(loud);
  const auto quiet_alone = measure(quiet);

  ebur128::state state(ebur128::channel{1},
                       ebur128::samplerate{::test_samplerate},
                       ebur128::mode::true_peak);

  state.add_frames(ebur128::audio_data_view(loud, ebur128::channel{1}));
  auto readings = ::read_peaks(state, 0);
  assert(::nearly_equal(readings.true_peak, loud_alone.true_peak));
  assert(::nearly_equal(readings.prev_true_peak, loud_alone.true_peak));
  assert(::nearly_equal(readings.prev_sample_peak, loud_alone.sample_peak));

  // A quiet block following a flush: the current reading is the quiet block,
  // the whole-recording reading still remembers the loud block.
  state.add_frames(ebur128::audio_data_view(silence, ebur128::channel{1}));
  state.add_frames(ebur128::audio_data_view(quiet, ebur128::channel{1}));
  readings = ::read_peaks(state, 0);
  assert(::nearly_equal(readings.prev_true_peak, quiet_alone.true_peak));
  assert(::nearly_equal(readings.prev_sample_peak, quiet_alone.sample_peak));
  assert(::nearly_equal(readings.true_peak, loud_alone.true_peak));
  assert(::nearly_equal(readings.sample_peak, loud_alone.sample_peak));
  assert(readings.true_peak > readings.prev_true_peak);

  // The first silent block still carries the filter tail of the previous
  // waveform; a second silent block has decayed to the silence.
  state.add_frames(ebur128::audio_data_view(silence, ebur128::channel{1}));
  state.add_frames(ebur128::audio_data_view(silence, ebur128::channel{1}));
  readings = ::read_peaks(state, 0);
  assert(readings.prev_true_peak == 0.0);
  assert(readings.prev_sample_peak == 0.0);
  assert(::nearly_equal(readings.true_peak, loud_alone.true_peak));
  assert(::nearly_equal(readings.sample_peak, loud_alone.sample_peak));

  return true;
}

// Re-feeding the same recording with a different call cadence must not change
// the whole-recording reading, while the current reading of the final call
// reflects only the waveform of that call.
static bool test_true_peak_cadence_invariance() {
  constexpr std::size_t loud_frames = 960;
  constexpr std::size_t quiet_frames = 480;

  std::vector<std::vector<double>> channels(3);
  {
    auto& channel = channels[0];
    channel = ::sine(loud_frames, ::test_samplerate, 12000.0, 0.5,
                     std::numbers::pi / 4.0);
    const auto tone =
        ::sine(quiet_frames, ::test_samplerate, 1000.0, 0.2, 0.0);
    channel.insert(channel.end(), tone.begin(), tone.end());
    channel.resize(channel.size() + 240, 0.0);
  }
  {
    auto& channel = channels[1];
    channel = ::sine(loud_frames, ::test_samplerate, 6000.0, 0.25,
                     std::numbers::pi / 4.0);
    const auto tone =
        ::sine(quiet_frames, ::test_samplerate, 12000.0, 0.3, 0.1);
    channel.insert(channel.end(), tone.begin(), tone.end());
    channel.resize(channel.size() + 240, 0.0);
  }
  {
    auto& channel = channels[2];
    channel.assign(loud_frames, 0.0);
    const auto tone =
        ::sine(quiet_frames, ::test_samplerate, 3000.0, 0.6, 0.2);
    channel.insert(channel.end(), tone.begin(), tone.end());
    channel.resize(channel.size() + 240, 0.0);
  }

  const auto recording = ::interleave(channels);

  ebur128::state reference(ebur128::channel{3},
                           ebur128::samplerate{::test_samplerate},
                           ebur128::mode::true_peak);
  reference.add_frames(
      ebur128::audio_data_view(recording, ebur128::channel{3}));

  std::array<peak_readings, 3> reference_readings{};
  for (unsigned int channel = 0; channel < 3; ++channel) {
    reference_readings[channel] = ::read_peaks(reference, channel);
  }

  const std::array<std::vector<std::size_t>, 8> cadences{
      std::vector<std::size_t>{1},
      std::vector<std::size_t>{2, 3},
      std::vector<std::size_t>{7},
      std::vector<std::size_t>{13, 1, 5},
      std::vector<std::size_t>{100},
      std::vector<std::size_t>{480},
      std::vector<std::size_t>{1, 2, 3, 5, 8, 13, 21, 34, 55, 89},
      std::vector<std::size_t>{recording.size() / 3},
  };

  for (const auto& cadence : cadences) {
    ebur128::state state(ebur128::channel{3},
                         ebur128::samplerate{::test_samplerate},
                         ebur128::mode::true_peak);
    ::add_frames_in_chunks(state, recording, 3, cadence);

    for (unsigned int channel = 0; channel < 3; ++channel) {
      const auto actual = ::read_peaks(state, channel);
      assert(::nearly_equal(actual.true_peak,
                            reference_readings[channel].true_peak));
      assert(::nearly_equal(actual.sample_peak,
                            reference_readings[channel].sample_peak));
    }
  }

  return true;
}

// The current reading of the final call is stable across cadences and matches
// the block measured alone.
static bool test_true_peak_current_reading_follows_last_call() {
  constexpr std::size_t prefix_frames = 960;
  constexpr std::size_t block_frames = 480;
  constexpr std::size_t flush_frames = 4800;

  const auto prefix =
      ::sine(prefix_frames, ::test_samplerate, 12000.0, 0.5,
             std::numbers::pi / 4.0);
  const auto final_block =
      ::sine(block_frames, ::test_samplerate, 12000.0, 0.25,
             std::numbers::pi / 4.0);
  const std::vector<double> flush(flush_frames, 0.0);

  // Measure the final block on its own as the reference for its current peak.
  ebur128::state block_state(ebur128::channel{1},
                             ebur128::samplerate{::test_samplerate},
                             ebur128::mode::true_peak);
  block_state.add_frames(
      ebur128::audio_data_view(final_block, ebur128::channel{1}));
  const auto block_alone = ::read_peaks(block_state, 0);

  // Measure the prefix on its own as the reference for the recording peak.
  ebur128::state prefix_state(ebur128::channel{1},
                              ebur128::samplerate{::test_samplerate},
                              ebur128::mode::true_peak);
  prefix_state.add_frames(
      ebur128::audio_data_view(prefix, ebur128::channel{1}));
  const auto prefix_alone = ::read_peaks(prefix_state, 0);

  const std::array<std::vector<std::size_t>, 7> cadences{
      std::vector<std::size_t>{1},
      std::vector<std::size_t>{2, 3},
      std::vector<std::size_t>{7},
      std::vector<std::size_t>{13, 1, 5},
      std::vector<std::size_t>{100},
      std::vector<std::size_t>{480},
      std::vector<std::size_t>{1, 2, 3, 5, 8, 13, 21, 34, 55, 89},
  };

  for (const auto& cadence : cadences) {
    ebur128::state state(ebur128::channel{1},
                         ebur128::samplerate{::test_samplerate},
                         ebur128::mode::true_peak);
    ::add_frames_in_chunks(state, prefix, 1, cadence);
    // Let the filter tail of the prefix decay so the next call is the only
    // contribution to the current reading.
    state.add_frames(ebur128::audio_data_view(flush, ebur128::channel{1}));
    state.add_frames(
        ebur128::audio_data_view(final_block, ebur128::channel{1}));

    const auto readings = ::read_peaks(state, 0);
    // The current reading reflects only the waveform of the last call.
    assert(::nearly_equal(readings.prev_true_peak, block_alone.true_peak));
    assert(::nearly_equal(readings.prev_sample_peak, block_alone.sample_peak));
    // The whole-recording reading still carries the louder prefix.
    assert(::nearly_equal(readings.true_peak, prefix_alone.true_peak));
    assert(readings.true_peak > readings.prev_true_peak);
  }

  return true;
}

static bool true_peak(const std::filesystem::path& path, double expected_peak) {
  {
    auto file = ::open_file(path);
    assert(file.channels() == 2);
    assert(file.bits() == 24);

    ebur128::state s(ebur128::channel{file.channels()},
                     ebur128::samplerate{file.samplerate()},
                     ebur128::mode::true_peak);

    s.add_frames(ebur128::audio_data_view(file.samples_32(),
                                          ebur128::channel{file.channels()}));

    double true_peak =
        std::ranges::max(std::views::iota(0u, file.channels()) |
                         std::views::transform([&](unsigned int channel) {
                           return s.true_peak(ebur128::channel{channel});
                         }));

    true_peak = 20 * std::log10(true_peak);
    assert(true_peak <= expected_peak + 0.2);
    assert(true_peak >= expected_peak - 0.4);
  }

  return true;
}

static bool test_true_peak_15() {
  return ::true_peak(std::filesystem::path("seq-3341-15-24bit.wav.wav"), -6.0);
}

static bool test_true_peak_16() {
  return ::true_peak(std::filesystem::path("seq-3341-16-24bit.wav.wav"), -6.0);
}

static bool test_true_peak_17() {
  return ::true_peak(std::filesystem::path("seq-3341-17-24bit.wav.wav"), -6.0);
}

static bool test_true_peak_18() {
  return ::true_peak(std::filesystem::path("seq-3341-18-24bit.wav.wav"), -6.0);
}

static bool test_true_peak_19() {
  return ::true_peak(std::filesystem::path("seq-3341-19-24bit.wav.wav"), 3.0);
}

static bool test_true_peak_20() {
  return ::true_peak(std::filesystem::path("seq-3341-20-24bit.wav.wav"), 0.0);
}

static bool test_true_peak_21() {
  return ::true_peak(std::filesystem::path("seq-3341-21-24bit.wav.wav"), 0.0);
}

static bool test_true_peak_22() {
  return ::true_peak(std::filesystem::path("seq-3341-22-24bit.wav.wav"), 0.0);
}

static bool test_true_peak_23() {
  return ::true_peak(std::filesystem::path("seq-3341-23-24bit.wav.wav"), 0.0);
}

int main(int argc, char** argv) {
  ebur128::test::suite suite(argc, argv);
  EBUR128_TEST_REGISTER(suite, test_true_peak_reconstructs_intersample_crest);
  EBUR128_TEST_REGISTER(suite, test_true_peak_matches_samples_at_crest);
  EBUR128_TEST_REGISTER(suite, test_true_peak_at_192k_is_digital_peak);
  EBUR128_TEST_REGISTER(suite, test_true_peak_sample_peak_scaling_per_format);
  EBUR128_TEST_REGISTER(suite, test_true_peak_per_channel_independent);
  EBUR128_TEST_REGISTER(suite, test_true_peak_recording_vs_current_scope);
  EBUR128_TEST_REGISTER(suite, test_true_peak_cadence_invariance);
  EBUR128_TEST_REGISTER(suite,
                        test_true_peak_current_reading_follows_last_call);
  EBUR128_TEST_REGISTER(suite, test_true_peak_15);
  EBUR128_TEST_REGISTER(suite, test_true_peak_16);
  EBUR128_TEST_REGISTER(suite, test_true_peak_17);
  EBUR128_TEST_REGISTER(suite, test_true_peak_18);
  EBUR128_TEST_REGISTER(suite, test_true_peak_19);
  EBUR128_TEST_REGISTER(suite, test_true_peak_20);
  EBUR128_TEST_REGISTER(suite, test_true_peak_21);
  EBUR128_TEST_REGISTER(suite, test_true_peak_22);
  EBUR128_TEST_REGISTER(suite, test_true_peak_23);
  return suite.run();
}
