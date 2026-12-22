// SPDX-License-Identifier: GPL-2.0-or-later
#include "doctest.h"
#include "repeater_spectrum.hpp"
#include "repeater_channel.hpp"
#include "repeater_input.hpp"
#include "repeater_monitor.hpp"
#include "repeater_guidance.hpp"
#include "dsp_squelch.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
using namespace repeater;
constexpr double tau = 6.283185307179586;

struct Signal {
    double deviation = 2500;
    double modulation = 1000;
    double offset = 24;
    double amplitude = 16000;
    double sub_hz = 0;
    double sub_peak = 0;
    double harmonic = 0;
};

// Integrate a known instantaneous frequency and feed consecutive samples to
// exactly the same discriminator as the M4, including across 32-sample blocks.
struct Source {
    Analyzer analyzer{};
    Spectrum spectrum{};
    unsigned index{};
    double phase{};

    Measurement run(Signal signal, bool clip = false, bool quantize = false) {
        for (unsigned n = 0; n < Analyzer::sample_rate; ++n) {
            const double t = tau * index++ / Analyzer::sample_rate;
            const double hz = signal.offset + signal.deviation * std::sin(signal.modulation * t) +
                              signal.sub_peak * std::sin(signal.sub_hz * t) +
                              signal.harmonic * std::sin(2 * signal.modulation * t);
            phase += tau * hz / Analyzer::sample_rate;
            float i = signal.amplitude * std::cos(phase);
            float q = signal.amplitude * std::sin(phase);
            if (quantize) {
                i = std::round(i / 256) * 256;
                q = std::round(q / 256) * 256;
            }
            const bool active = !analyzer.settling();
            const bool ready = analyzer.push(i, q, clip);
            if (active) spectrum.push(i, q, analyzer.deviation());
            if (ready) {
                auto result = analyzer.reading();
                spectrum.finish(result);
                return result;
            }
        }
        FAIL("Missing report");
        return {};
    }
};

// Scalar reference for the M4's SIMD filters. Generate a periodic 10 ms
// block at the ADC rate so each FIR sees steady state across block edges.
using IQ = std::complex<double>;

TEST_CASE("Packed ADC clip check detects either rail in every lane") {
    std::array<complex8_t, 5> samples{};
    CHECK_FALSE(adc_clipped(samples.data(), 0));
    for (unsigned lane = 0; lane < samples.size() * 2; ++lane) {
        for (int v = -128; v <= 127; ++v) {
            samples.fill({-127, 126});
            const auto component = static_cast<int8_t>(v);
            if (lane % 2)
                samples[lane / 2].imag(component);
            else
                samples[lane / 2].real(component);
            CHECK(adc_clipped(samples.data(), samples.size()) == (v == -128 || v == 127));
        }
    }
}

template <size_t N>
std::vector<IQ> filter(const std::vector<IQ>& in, const std::array<int16_t, N>& taps, unsigned decimation, double divisor) {
    std::vector<IQ> out(in.size() / decimation);
    for (size_t n = 0; n < out.size(); ++n) {
        IQ sum{};
        for (size_t k = 0; k < N; ++k)
            sum += in[(n * decimation + k) % in.size()] * static_cast<double>(taps[k]);
        const auto scale = [=](double x) {
            return std::floor(x / divisor + (decimation == 1 ? 0 : 0.5));
        };
        out[n] = IQ{scale(sum.real()), scale(sum.imag())};
    }
    return out;
}

TEST_CASE("Simulated 8-bit ADC and the production FIR chain preserve known FM") {
    for (int level : {24, 88}) {
        for (int tone : {300, 1000, 3000}) {
            for (int dev : {300, 1000, 1500, 2500, 5000}) {
                CAPTURE(level);
                CAPTURE(tone);
                CAPTURE(dev);
                std::vector<IQ> adc(30720);
                for (unsigned n = 0; n < adc.size(); ++n) {
                    const double t = tau * n / 3072000;
                    // Fs/4 mixing is a sign/swap, so commutes with rounding.
                    const double phase = 100 * t - double(dev) / tone * std::cos(tone * t);
                    adc[n] = IQ{std::round(level * std::cos(phase)), std::round(level * std::sin(phase))};
                }
                const auto coarse = filter(adc, taps_16k0_decim_0.taps, 8, 128);
                const auto baseband = filter(coarse, taps_16k0_decim_1.taps, 8, 32768);
                // Verify that the narrower, decimated speaker filter does
                // not turn a strong modulated carrier into a false dropout.
                const auto speaker = filter(baseband, taps_16k0_channel.taps, 2, 65536);
                Monitor monitor;
                std::array<complex16_t, Monitor::chunk> iq{};
                std::array<int16_t, Monitor::chunk> pcm{};
                for (unsigned n = 0; n < Monitor::block_samples * 5; n += Monitor::chunk) {
                    for (unsigned i = 0; i < iq.size(); ++i) {
                        const auto z = speaker[(n + i) % speaker.size()];
                        iq[i] = {int16_t(z.real()), int16_t(z.imag())};
                    }
                    monitor.process(iq.data(), pcm.data(), true, 99);
                    if (n + Monitor::chunk >= Monitor::block_samples * 2) CHECK(monitor.carrier());
                }
                const auto channel = filter(baseband, channel_taps, 1, 65536);
                Analyzer analyzer;
                for (unsigned repeat = 0; repeat < 60; ++repeat)
                    for (auto sample : channel)
                        analyzer.push(sample.real(), sample.imag());
                const auto& r = analyzer.reading();
                CHECK(r.status == Status::Valid);
                CHECK(r.test_hz == tone);
                CHECK(std::abs(r.offset - 100) < 0.5);
                CHECK(std::abs(r.flat_peak - dev) < 5 + 0.025 * dev);
                CHECK(std::abs(r.rms * std::sqrt(2.) - dev) < 5 + 0.025 * dev);
                CHECK(std::abs(r.positive - dev) < 20 + 0.05 * dev);
                CHECK(std::abs(r.negative + dev) < 20 + 0.05 * dev);
            }
        }
    }
}

TEST_CASE("FM deviation and carrier offset are independent of RF level") {
    for (double dev : {300., 1000., 1500., 2500., 5000.}) {
        for (double amplitude : {1200., 24000.}) {
            Source s;
            CAPTURE(dev);
            CAPTURE(amplitude);
            const auto r = s.run({dev, 1000, -417, amplitude});
            CHECK(s.index == Analyzer::sample_rate / 5 + Analyzer::window_samples);
            CHECK(r.status == Status::Valid);
            CHECK(std::abs(r.offset + 417) < 0.1);
            CHECK(std::abs(r.positive - dev) < dev * 0.005);
            CHECK(std::abs(r.negative + dev) < dev * 0.005);
            CHECK(std::abs(r.rms - dev / std::sqrt(2.0)) < dev * 0.002);
            CHECK(std::abs(r.rf_dbfs - 20 * std::log10(amplitude / 32768)) < 0.01);
            CHECK(r.ctcss_tenths == 0);
        }
    }
}

TEST_CASE("Quantized I/Q recovers modulation with simultaneous CTCSS") {
    for (double tone : {67., 69.3, 88.5, 123., 131.8, 159.8, 162.2, 203.5, 254.1}) {
        Source s;
        const auto r = s.run({1500, 1000, 24, 20000, tone, 310}, false, true);
        CAPTURE(tone);
        CHECK(r.status == Status::Valid);
        CHECK(r.ctcss_tenths == std::round(10 * tone));
        CHECK(std::abs(r.ctcss_peak - 310) < 5);
        CHECK(std::abs(r.offset - 24) < 5);
        CHECK(std::abs(r.rms - std::hypot(1500., 310.) / std::sqrt(2.0)) < 4);
    }
    Source s;
    CHECK(s.run({1500, 1000, 24, 16000, 120, 310}).ctcss_tenths == 0);
    Source low_audio;
    const auto mixed = low_audio.run({1500, 300, 24, 16000, 123, 310});
    CHECK(mixed.ctcss_tenths == 1230);
    CHECK(std::abs(mixed.ctcss_peak - 310) < 10);
}

TEST_CASE("An audio producer cannot overwrite queued IQ or hide a gap") {
    MeterInput queue;
    CHECK(queue.front() == nullptr);
    std::array<complex16_t, MeterInput::block_samples> block{};
    for (unsigned n = 0; n < MeterInput::capacity; ++n) {
        block.fill({static_cast<int16_t>(n), -23});
        REQUIRE(queue.push(block.data(), 3, n, n == 9));
    }
    block.fill({-1, 0});
    CHECK_FALSE(queue.push(block.data(), 3, 150, false));
    CHECK_FALSE(queue.push(block.data(), 3, 151, false));
    for (unsigned n = 0; n < MeterInput::capacity; ++n) {
        auto* b = queue.front();
        REQUIRE(b);
        CHECK(b->samples.front().real() == static_cast<int>(n));
        CHECK(b->samples.back().imag() == -23);
        CHECK(b->generation == 3);
        CHECK(b->dma_missed == n);
        CHECK(b->clipped == (n == 9));
        CHECK_FALSE(b->overflow);
        queue.pop();
    }
    CHECK(queue.front() == nullptr);
    for (unsigned n = 0; n < 4 * MeterInput::capacity; ++n) {
        REQUIRE(queue.push(block.data(), 4, 152, false));
        REQUIRE(queue.front());
        CHECK(queue.front()->overflow == (n == 0));
        CHECK(queue.front()->generation == 4);
        queue.pop();
    }
    Source s;
    s.analyzer.mark_gap(true);
    CHECK(s.run({1500}).status == Status::MeterBusy);
    const auto recovered = s.run({1500});
    CHECK(recovered.status == Status::Valid);
    CHECK(recovered.valid_windows == 1);
}

TEST_CASE("Mayhem 24 kHz NFM playback filters pass voice and suppress CTCSS") {
    for (double sub : {0., 310.}) {
        IIRBiquadFilter hpf{audio_24k_hpf_300hz_config};
        IIRBiquadFilter deemph{audio_24k_deemph_300_6_config};
        FMSquelch squelch;
        squelch.set_threshold(0.8f);
        std::array<float, 32> audio{};
        buffer_f32_t buf{audio.data(), audio.size(), 24000};
        double energy = 0;
        bool passed = true;
        for (unsigned block = 0; block < 750; ++block) {
            for (unsigned n = 0; n < audio.size(); ++n) {
                const double t = tau * (block * audio.size() + n) / 24000;
                audio[n] = (1500 * std::sin(1000 * t) + sub * std::sin(131.8 * t)) / 5000;
            }
            passed &= squelch.execute(buf);
            hpf.execute_in_place(buf);
            deemph.execute_in_place(buf);
            if (block >= 375)
                for (float v : audio) energy += v * v;
        }
        CHECK(passed);
        CHECK(std::abs(std::sqrt(energy / 12000) - 0.0604) < 0.002);
    }
}

TEST_CASE("Mayhem open monitor bypasses squelch even for loud high frequency noise") {
    std::array<float, 32> noise{};
    for (unsigned n = 0; n < noise.size(); ++n) noise[n] = n % 2 ? -0.99f : 0.99f;
    buffer_f32_t buf{noise.data(), noise.size(), 24000};
    FMSquelch gate;
    gate.set_threshold(0.8f);
    CHECK_FALSE(gate.execute(buf));
    gate.set_threshold(0.0f);
    CHECK(gate.execute(buf));
}

TEST_CASE("Fixed speech path matches an independent mono loudness reference") {
    Source s;
    const auto full = s.run({});
    // FFmpeg ebur128, 48 kHz mono sine at 1 kHz, peak 0.14348 after
    // de-emphasis and the 5 kHz full-scale conversion, gives -19.9 LUFS.
    CHECK(full.loudness_valid);
    CHECK(std::abs(full.lufs + 19.9f) < 0.10f);
    Source other;
    const auto half = other.run({1250, 1000, 200, 2000});
    CHECK(std::abs(full.lufs - half.lufs - 6.0206f) < 0.02f);
    Source silence;
    const auto unmodulated = silence.run({0, 0, 0});
    CHECK(unmodulated.status == Status::Valid);
    CHECK_FALSE(unmodulated.loudness_valid);
    CHECK(unmodulated.test_hz == 0);
    CHECK(unmodulated.ctcss_tenths == 0);
}

TEST_CASE("Three-second loudness averages energy and requires continuous valid reception") {
    Source s;
    for (int n = 0; n < 7; ++n) CHECK_FALSE(s.run({}).short_loudness_valid);
    const auto steady = s.run({});
    CHECK(steady.short_loudness_valid);
    CHECK(std::abs(steady.short_lufs - steady.lufs) < 0.02);
    const auto reduced = s.run({1250});
    // 2.6 s at full level, 0.4 s at half amplitude.
    CHECK(std::abs(reduced.short_lufs - steady.lufs - 10 * std::log10(0.9)) < 0.03);
    CHECK_FALSE(s.run({}, true).short_loudness_valid);
    CHECK_FALSE(s.run({}).short_loudness_valid);
}

TEST_CASE("Test tone response, distortion and spectral measurements") {
    for (unsigned hz : {300u, 500u, 1000u, 1500u, 2000u, 2500u, 3000u}) {
        Source s;
        CAPTURE(hz);
        const auto r = s.run({1500, static_cast<double>(hz)});
        CHECK(r.test_hz == hz);
        CHECK(std::abs(r.flat_peak - 1500) < 25);
        CHECK(std::abs(r.deemph_peak - 1500 / std::hypot(1., hz / 300.)) < 5);
        CHECK(r.sinad_db > 45);
        const auto peak = std::min_element(r.spectrum.begin(), r.spectrum.end());
        CHECK(std::abs((peak - r.spectrum.begin() + 1) * 46.875 - hz) < 24);
    }
    Source s;
    const auto r = s.run({1500, 1000, 0, 16000, 0, 0, 150});
    CHECK(r.test_hz == 1000);
    CHECK(std::abs(r.thdn_percent - 10) < 0.2);
    CHECK(std::abs(r.sinad_db - 20.04f) < 0.2f);
    Source other;
    CHECK(other.run({1500, 1234}).test_hz == 0);
    Source fm;
    const auto obw = fm.run({2500, 1000, 0}).obw_hz;
    // At beta=2.5 each fourth sideband carries 0.544% of the power.
    // Both must be included in the 99% span (within one FFT bin).
    CHECK(std::abs(static_cast<int>(obw) - 8000) <= 188);
}

TEST_CASE("Spectrum fills the last bin and discards earlier windows on reset") {
    Spectrum spectrum;
    Measurement reading{};
    reading.status = Status::Valid;
    const auto feed = [&](unsigned count, double amplitude) {
        for (unsigned n = 0; n < count; ++n)
            spectrum.push(16000, 0, amplitude * std::sin(tau * 3750 * n / Analyzer::sample_rate));
    };
    feed(Analyzer::window_samples, 2500);
    spectrum.finish(reading);
    CHECK(reading.spectrum.back() == 6);
    feed(Analyzer::window_samples - 1, 5000);
    spectrum.reset();
    feed(Analyzer::window_samples, 0);
    spectrum.finish(reading);
    CHECK(std::all_of(reading.spectrum.begin(), reading.spectrum.end(), [](uint8_t db) { return db == 80; }));
}

TEST_CASE("Peak hold and over-limit percentages exclude invalid windows and reset on retune") {
    Source s;
    const auto first = s.run({3000});
    CHECK(std::abs(first.over_2500_percent - 37.3f) < 3);
    CHECK(first.over_5000_percent == 0);
    CHECK(s.run({6000}, true).status == Status::Clipping);
    s.analyzer.mark_gap();
    CHECK(s.run({6000}).status == Status::DataLoss);
    const auto next = s.run({1000});
    CHECK(next.valid_windows == 2);
    CHECK(next.hold_positive == first.positive);
    CHECK(next.hold_negative == first.negative);
    CHECK(std::abs(next.over_2500_percent * 2 - first.over_2500_percent) < 0.01);
    s.analyzer.reset();
    const auto reset = s.run({1000});
    CHECK(reset.valid_windows == 1);
    CHECK(reset.hold_positive < 1010);
    CHECK(reset.over_2500_percent == 0);
    CHECK(s.run({6000}).over_5000_percent > 15);
}

TEST_CASE("An isolated gap or phase slip can only yield a clean 50 ms preview") {
    for (bool gap : {true, false}) {
        Analyzer a;
        double phase = 0;
        for (unsigned n = 0; n < Analyzer::sample_rate * 3 / 5; ++n) {
            phase += tau / Analyzer::sample_rate * 1500 * std::sin(tau * 1000 * n / Analyzer::sample_rate);
            if (n == Analyzer::sample_rate * 3 / 10) {
                if (gap)
                    a.mark_gap();
                else
                    phase += tau / 2;
            }
            a.push(6000 * std::cos(phase), 6000 * std::sin(phase));
        }
        const auto& r = a.reading();
        CHECK(r.status == (gap ? Status::DataLoss : Status::NoSignal));
        CHECK(r.preview.available);
        CHECK(std::abs(r.preview.positive - 1500) < 10);
        CHECK(std::abs(r.preview.negative + 1500) < 10);
        CHECK(std::abs(r.preview.rms - 1500 / std::sqrt(2.0)) < 5);
        CHECK(r.valid_windows == 0);
        CHECK(r.positive == 0);
        CHECK(r.hold_positive == 0);
        CHECK_FALSE(r.loudness_valid);
        a.reset();
        CHECK_FALSE(a.reading().preview.available);
    }
    Source s;
    CHECK_FALSE(s.run({1500}, true).preview.available);
    CHECK_FALSE(s.run({1500, 1000, 3000}).preview.available);
    CHECK_FALSE(s.run({0, 0, 0, 0}).preview.available);
    CHECK_FALSE(s.run({1500}).preview.available);
}

TEST_CASE("No input, noise, off-center and clipped carriers do not produce readings") {
    Source s;
    CHECK(s.run({0, 0, 0, 0}).status == Status::NoSignal);
    CHECK(s.run({1000, 1000, 3500}).status == Status::OffCenter);
    CHECK(s.run({1500}, true).status == Status::Clipping);
    uint32_t state = 123;
    auto noise = [&state]() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 20) - 2048;
    };
    for (unsigned n = 0; n < Analyzer::sample_rate; ++n)
        s.analyzer.push(noise(), noise());
    const auto& r = s.analyzer.reading();
    CHECK(r.status == Status::NoSignal);
    CHECK_FALSE(r.preview.available);
    CHECK(r.valid_windows == 0);
    CHECK_FALSE(r.loudness_valid);
    CHECK(r.positive == 0);
    CHECK(r.test_hz == 0);
}

TEST_CASE("Auto squelch is silent on noise and opens on a carrier without requiring a tone") {
    Monitor monitor;
    std::array<complex16_t, Monitor::chunk> iq{};
    std::array<int16_t, Monitor::chunk> pcm{};
    uint32_t state = 742;
    auto noise = [&]() {
        int component = 0;
        for (int j = 0; j < 12; ++j) {
            state = state * 1664525u + 1013904223u;
            component += int(state >> 20) - 2048;
        }
        return int16_t(component);
    };
    unsigned index = 0;
    auto play = [&](bool carrier, bool automatic, unsigned volume) {
        float peak = 0;
        for (unsigned n = 0; n < Monitor::block_samples; n += Monitor::chunk) {
            for (unsigned i = 0; i < Monitor::chunk; ++i) {
                const double t = tau * index++ / 24000;
                const double phase = -1.5 * std::cos(1000 * t);
                iq[i] = carrier ? complex16_t{int16_t(3000 * std::cos(phase)), int16_t(3000 * std::sin(phase))}
                                : complex16_t{noise(), noise()};
                pcm[i] = int16_t(5000 * std::sin(1000 * t));
            }
            const auto buffer = monitor.process(iq.data(), pcm.data(), automatic, volume);
            for (unsigned i = 0; i < buffer.count; ++i) peak = std::max(peak, std::abs(buffer.p[i]));
        }
        return peak;
    };
    for (int i = 0; i < 250; ++i) CHECK(play(false, true, 99) == 0);
    CHECK_FALSE(monitor.carrier());
    CHECK(play(true, true, 99) == 0);
    CHECK_FALSE(monitor.carrier());
    CHECK(play(true, true, 99) == 0);
    CHECK(monitor.carrier());
    CHECK(play(true, true, 99) > 0.01f);
    const auto normal = play(true, true, 89);
    CHECK(normal > 0.01f);
    const auto previous_max = 2 * normal;
    const auto boosted = play(true, true, 99);
    CHECK(std::abs(20 * std::log10(boosted / previous_max) - 6.0f) < 0.01f);
    play(false, true, 99);  // Last carrier block in the delay line.
    CHECK_FALSE(monitor.carrier());
    play(false, true, 99);  // One millisecond release.
    CHECK(play(false, true, 99) == 0);
    CHECK(play(false, false, 89) > 0.01f);
    monitor.reset();
    CHECK(play(false, true, 99) == 0);
}

TEST_CASE("Playback boost preserves ordinary volume levels and limits large peaks symmetrically") {
    for (unsigned n = 0; n <= 89; ++n)
        for (float v : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f})
            CHECK(Monitor::playback(v, n) == v);
    for (unsigned n = 90; n < 100; ++n) {
        CHECK(Monitor::playback(0.1f, n) > Monitor::playback(0.1f, n - 1));
        CHECK(Monitor::playback(1, n) <= 1);
        CHECK(Monitor::playback(-1, n) == -Monitor::playback(1, n));
    }
    CHECK(std::abs(Monitor::playback(0.1f, 99) - 0.2f * std::pow(10.0f, 6.0f / 20)) < 0.00001f);
    CHECK(Monitor::playback(0.1f, 100) == Monitor::playback(0.1f, 99));
    CHECK(Monitor::playback(0.3f, 99) > 0.8f);
    CHECK(Monitor::playback(0.3f, 99) < Monitor::playback(1, 99));
}

TEST_CASE("CEIL counts affected 20 ms frames, CLIP counts individual samples of either sign") {
    AudioWindow a;
    a.push(AudioWindow::ceiling - 0.0001f);
    a.push(-AudioWindow::ceiling);
    a.push(AudioWindow::clip - 0.0001f);
    for (unsigned i = 3; i < 959; ++i) a.push(0);
    CHECK(a.ceilings == 0);
    CHECK(a.clips == 0);
    a.push(AudioWindow::clip);
    CHECK(a.ceilings == 1);
    CHECK(a.clips == 1);
    a.push(-AudioWindow::clip);
    a.push(1.02f);
    for (unsigned i = 2; i < 1920; ++i) a.push(0);
    CHECK(a.ceilings == 2);
    CHECK(a.clips == 3);
    CHECK(a.peak == 1.02f);
}

TEST_CASE("Audio statistics exclude bad measurements and clear with the session") {
    Source s;
    const auto loud = s.run({10000, 400, 0});
    REQUIRE(loud.status == Status::Valid);
    CHECK(loud.ceiling_now);
    CHECK(loud.clip_now);
    CHECK(loud.ceiling_frames == 20);
    CHECK(loud.clip_samples > 20);
    const auto bad = s.run({6000, 1000}, true);
    CHECK_FALSE(bad.ceiling_now);
    CHECK_FALSE(bad.active_audio);
    CHECK(bad.active_windows == 1);
    CHECK(bad.audio_avg_db == loud.audio_rms_db);
    CHECK(bad.audio_hold_db == loud.audio_peak_db);
    CHECK(bad.clip_samples == loud.clip_samples);
    CHECK(bad.ceiling_frames == loud.ceiling_frames);
    const auto quiet = s.run({1000});
    CHECK(quiet.audio_rms_db < quiet.audio_avg_db);
    CHECK(quiet.audio_avg_db < loud.audio_rms_db);
    CHECK(quiet.audio_hold_db == loud.audio_peak_db);
    CHECK_FALSE(quiet.clip_now);
    CHECK_FALSE(quiet.ceiling_now);
    s.analyzer.reset();
    const auto fresh = s.run({1000});
    CHECK(fresh.clip_samples == 0);
    CHECK(fresh.ceiling_frames == 0);
    CHECK(fresh.audio_hold_db == fresh.audio_peak_db);
    CHECK(fresh.audio_avg_db == fresh.audio_rms_db);
    CHECK(fresh.active_windows == 1);
}

TEST_CASE("A silent carrier or CTCSS alone never gives low modulation advice") {
    for (double tone : {0.0, 67.0, 131.8, 254.1}) {
        Source s;
        for (int n = 0; n < 12; ++n) {
            const auto r = s.run({0, 1000, -326, 6000, tone, 310});
            REQUIRE(r.status == Status::Valid);
            CHECK_FALSE(r.active_audio);
            CHECK(r.active_windows == 0);
            CHECK(advice(r, 2500).grade == Grade::Waiting);
        }
    }
}

TEST_CASE("Guidance waits for active audio and honors held peaks, both polarities and both limits") {
    Source s;
    for (unsigned n = 1; n <= 8; ++n) {
        const auto r = s.run({1000, 1000, 24, 8000, 131.8, 270});
        REQUIRE(r.active_windows == n);
        CHECK(advice(r, 2500).grade == (n == 8 ? Grade::Low : Grade::Waiting));
    }
    auto r = s.run({1950});
    CHECK(advice(r, 2500).grade == Grade::Good);
    CHECK(advice(r, 5000).grade == Grade::Low);
    r = s.run({2300});
    CHECK(advice(r, 2500).grade == Grade::Near);
    r = s.run({2700});
    CHECK(advice(r, 2500).grade == Grade::Over);
    r = s.run({1000});
    CHECK(advice(r, 2500).grade == Grade::Over);
    r.negative = -5001;
    CHECK(advice(r, 5000).grade == Grade::Over);
    r.status = Status::Clipping;
    CHECK(advice(r, 5000).grade == Grade::Fault);
    r.status = Status::NoSignal;
    r.preview = {400, -500, 300, true};
    CHECK(advice(r, 2500).grade == Grade::Waiting);
}
}  // namespace
