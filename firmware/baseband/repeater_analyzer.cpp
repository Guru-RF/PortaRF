// SPDX-License-Identifier: GPL-2.0-or-later
#include "repeater_analyzer.hpp"

#include <algorithm>
#include <cmath>

namespace repeater {
namespace {
constexpr float tau = 6.28318530718f;
// Same 50 subaudible frequencies as tone_key.cpp, in tenths of a Hz.
constexpr std::array<uint16_t, 50> ctcss{{670, 693, 719, 744, 770, 797, 825, 854, 885, 915,
                                          948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
                                          1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679,
                                          1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995,
                                          2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541}};
constexpr unsigned sub_rate = Analyzer::subaudio_rate;
constexpr unsigned sub_decimation = Analyzer::sample_rate / sub_rate;
constexpr unsigned sub_count = Analyzer::window_samples / sub_decimation;

float db(float power) {
    return 10.0f * std::log10(std::max(power, 1e-12f));
}
}  // namespace

Analyzer::Analyzer() {
    for (unsigned n = 0; n < tones_.size(); ++n)
        tones_[n].coefficient = 2 * std::cos(tau * ctcss[n] / (10 * sub_rate));
    for (unsigned n = 0; n < sine_.size(); ++n)
        sine_[n] = std::sin(tau * n / sine_.size());
    reset();
}

void Analyzer::clear_window() {
    samples_ = 0;
    segment_ = {};
    window_ = {};
    for (auto& tone : tones_)
        tone.full = tone.half = {};
}

void Analyzer::reset() {
    filters_ = {};
    clear_window();
    prev_i_ = prev_q_ = carrier_ = deviation_ = subaudio_ = 0;
    settling_ = sample_rate / 5;
    blocks_ = next_block_ = 0;
    over_2500_ = over_5000_ = 0;
    average_audio_power_ = 0;
    result_ = {};
    result_.audio_hold_db = -120;
}

bool Analyzer::push(float i, float q, bool clipped) {
    const float power = i * i + q * q;
    const float cross = q * prev_i_ - i * prev_q_;
    const float dot = i * prev_i_ + q * prev_q_;
    prev_i_ = i;
    prev_q_ = q;
    const float hz = (dot == 0 && cross == 0) ? 0 : std::atan2(cross, dot) * (sample_rate / tau);

    // Remove only the slow carrier drift. Keep the unfiltered window mean
    // separately for frequency error. The 5 Hz servo preserves CTCSS.
    carrier_ += 0.0006542843f * (hz - carrier_);
    auto& f = filters_;
    // Sixth-order Butterworth at 4 kHz. Suppress discriminator noise
    // before measuring peaks, without voice filtering the subaudible path.
    float d = f.dev1.lowpass(hz - carrier_, 0.0451712565f, -1.16796637f, 0.348651394f);
    d = f.dev2.lowpass(d, 0.0494899563f, -1.27963243f, 0.477592250f);
    deviation_ = f.dev3.lowpass(d, 0.0593117879f, -1.53358970f, 0.770836849f);

    // Sixth-order Butterworth at 350 Hz before reducing to 2 kHz.
    float sub = f.sub1.lowpass(deviation_, 0.000502432554f, -1.91326189f, 0.915271623f);
    sub = f.sub2.lowpass(sub, 0.000508201377f, -1.93522955f, 0.937262360f);
    sub = f.sub3.lowpass(sub, 0.000518513064f, -1.97449643f, 0.976570487f);
    subaudio_ = sub;

    // Fixed 300-3400 Hz voice path, fourth-order Butterworth at each edge.
    float voice = f.hp1.highpass(deviation_, 0.964626232f, -1.92850849f, 0.929996442f);
    voice = f.hp2.highpass(voice, 0.984818525f, -1.96887750f, 0.970396602f);
    voice = f.lp1.lowpass(voice, 0.0348472135f, -1.29149203f, 0.430880880f);
    voice = f.lp2.lowpass(voice, 0.0418178839f, -1.54983593f, 0.717107465f);
    // Mayhem's 300 Hz, 6 dB/octave de-emphasis followed by the two
    // ITU-R BS.1770 K-weighting sections at 48 kHz. No AGC or limiter.
    const float audio = f.deemph.filter(voice / full_scale_hz, 0.01925927f, 0.01925927f, 0, -0.96148145f, 0);
    const float shelf = f.shelf.filter(audio, 1.53512486f, -2.69169619f, 1.19839281f, -1.69065929f, 0.732480774f);
    const float weighted = f.rlb.highpass(shelf, 1.0f, -1.99004745f, 0.990072250f);

    if (settling_) {
        --settling_;
        return false;
    }

    auto& w = window_;
    auto& seg = segment_;
    seg.power += power;
    seg.magnitude += std::sqrt(power);
    seg.frequency_sum += hz;
    seg.clipped |= clipped || std::abs(i) >= 32767 || std::abs(q) >= 32767;
    seg.slip |= power == 0 || std::abs(hz) > 10500;
    seg.positive = std::max(seg.positive, deviation_);
    seg.negative = std::min(seg.negative, deviation_);
    seg.squares += deviation_ * deviation_;
    w.over_2500 += std::abs(deviation_) > 2500;
    w.over_5000 += std::abs(deviation_) > 5000;
    w.audio.push(audio);
    w.weighted_energy[samples_ >= window_samples / 2] += weighted * weighted;

    if (samples_ % sub_decimation == 0) {
        w.sub_energy += sub * sub;
        for (auto& t : tones_) {
            if (samples_ == window_samples / 2) {
                t.first_power = t.half.power(t.coefficient);
                t.half = {};
            }
            t.full.push(sub, t.coefficient);
            t.half.push(sub, t.coefficient);
        }
    }
    if (samples_ % 4 == 0) {
        const auto n = (samples_ / 4) % w.flat.size();
        w.flat[n] += deviation_;
        w.voice[n] += voice;
        w.voice_power[n] += voice * voice;
    }

    if (++samples_ % segment_samples == 0) finish_segment();
    if (samples_ != window_samples) return false;
    finish();
    clear_window();
    return true;
}

void Analyzer::finish_segment() {
    auto& w = window_;
    const auto& s = segment_;
    w.power += s.power;
    w.magnitude += s.magnitude;
    w.frequency_sum += s.frequency_sum;
    w.squares += s.squares;
    w.positive = std::max(w.positive, s.positive);
    w.negative = std::min(w.negative, s.negative);
    w.clipped |= s.clipped;
    w.slip |= s.slip;

    // Require a second consecutive clean slice so a carrier transition or
    // filter transient immediately after a dropout cannot supply the preview.
    const bool clean = !s.gap && !s.clipped && s.locked(segment_samples) &&
                       std::abs(s.frequency_sum / segment_samples) <= 2500;
    if (clean && w.previous_clean)
        w.preview = {s.positive, s.negative, std::sqrt(s.squares / segment_samples), true};
    w.previous_clean = clean;
    segment_ = {};
}

void Analyzer::finish() {
    auto& w = window_;
    auto& r = result_;
    const float power = w.power / window_samples;
    const float offset = w.frequency_sum / window_samples;
    r.rf_dbfs = db(power / (32768.0f * 32768.0f));
    r.ctcss_tenths = r.test_hz = 0;
    r.loudness_valid = r.short_loudness_valid = false;
    r.ceiling_now = r.clip_now = r.active_audio = false;
    r.audio_rms_db = r.audio_peak_db = -120;
    r.ctcss_peak = r.flat_peak = r.deemph_peak = r.sinad_db = r.thdn_percent = 0;
    r.positive = r.negative = r.rms = r.offset = r.lufs = r.short_lufs = 0;
    // Reject noise (high envelope variance), fades and phase discontinuities.
    // These are validity heuristics, not an S-meter calibration.
    if (w.gap)
        r.status = w.overflow ? Status::MeterBusy : Status::DataLoss;
    else if (w.clipped)
        r.status = Status::Clipping;
    else if (!w.locked(window_samples))
        r.status = Status::NoSignal;
    else if (std::abs(offset) > 2500)
        r.status = Status::OffCenter;
    else
        r.status = Status::Valid;
    r.preview = {};
    if (r.status != Status::Valid) {
        if (r.status != Status::OffCenter) r.preview = w.preview;
        blocks_ = next_block_ = 0;
        // Let the filters settle again on the next carrier acquisition.
        settling_ = sample_rate / 5;
        return;
    }

    r.offset = offset;
    r.positive = w.positive;
    r.negative = w.negative;
    r.rms = std::sqrt(w.squares / window_samples);
    r.hold_positive = std::max(r.hold_positive, r.positive);
    r.hold_negative = std::min(r.hold_negative, r.negative);
    ++r.valid_windows;
    const auto& a = w.audio;
    const float mean_power = a.power / window_samples;
    average_audio_power_ += (mean_power - average_audio_power_) / r.valid_windows;
    r.audio_rms_db = db(mean_power);
    r.audio_avg_db = db(average_audio_power_);
    r.audio_peak_db = db(a.peak * a.peak);
    r.audio_hold_db = std::max(r.audio_hold_db, r.audio_peak_db);
    r.ceiling_now = a.ceilings != 0;
    r.clip_now = a.clips != 0;
    r.ceiling_frames += a.ceilings;
    if (r.clip_samples < UINT32_MAX - a.clips)
        r.clip_samples += a.clips;
    else
        r.clip_samples = UINT32_MAX;
    over_2500_ += w.over_2500;
    over_5000_ += w.over_5000;
    const float percent = 100.0f / (static_cast<float>(r.valid_windows) * window_samples);
    r.over_2500_percent = over_2500_ * percent;
    r.over_5000_percent = over_5000_ * percent;

    const float energy = (w.weighted_energy[0] + w.weighted_energy[1]) / window_samples;
    r.loudness_valid = energy > 1e-10f;
    if (r.loudness_valid) r.lufs = -0.691f + db(energy);
    for (float block : w.weighted_energy) {
        history_[next_block_] = block;
        next_block_ = (next_block_ + 1) % history_.size();
        if (blocks_ < history_.size()) ++blocks_;
    }
    if (blocks_ == history_.size()) {
        float sum = 0;
        for (float block : history_) sum += block;
        const float mean_energy = sum / (3 * sample_rate);
        r.short_loudness_valid = mean_energy > 1e-10f;
        if (r.short_loudness_valid) r.short_lufs = -0.691f + db(mean_energy);
    }
    measure_ctcss();
    measure_tone();
    // Require voice-band energy and modulation beyond the detected sub-tone.
    // This is a level check, not speech recognition.
    r.active_audio = r.audio_rms_db > -55 && r.rms * r.rms > 75 * 75 + 0.5f * r.ctcss_peak * r.ctcss_peak;
    if (r.active_audio) ++r.active_windows;
}

void Analyzer::measure_ctcss() {
    float best = 0;
    float second = 0;
    unsigned match = 0;
    for (unsigned n = 0; n < tones_.size(); ++n) {
        const auto& t = tones_[n];
        const float power = t.full.power(t.coefficient);
        if (power > best) {
            second = best;
            best = power;
            match = n;
        } else {
            second = std::max(second, power);
        }
    }
    const float amplitude = 2 * std::sqrt(best) / sub_count;
    // A coherent tone has twice the sum of its two half-window powers.
    // Check this instead of assuming that it dominates all audio below
    // 350 Hz. This rejects off-grid hum even when low speech is present.
    const auto& t = tones_[match];
    const float halves = t.first_power + t.half.power(t.coefficient);
    if (amplitude < 45 || best < 4 * second || best < 1.8f * halves ||
        amplitude * amplitude < 0.02f * window_.sub_energy / sub_count)
        return;

    result_.ctcss_tenths = ctcss[match];
    // Correct the small roll-off near the top of the CTCSS band.
    const float ratio = ctcss[match] / 3500.0f;
    const float cube = ratio * ratio * ratio;
    result_.ctcss_peak = amplitude * std::sqrt(1 + cube * cube * cube * cube);
}

void Analyzer::measure_tone() {
    // All candidate tones complete an integral number of cycles in 10 ms.
    // Project the whole window, not just its loudest spectrum frame.
    constexpr unsigned count = window_samples / 4;
    float total = 0;
    for (float power : window_.voice_power) total += power / count;
    if (total < 2500) return;

    for (unsigned bin : {3u, 5u, 10u, 15u, 20u, 25u, 30u}) {
        float re = 0, im = 0, flat_re = 0, flat_im = 0;
        unsigned phase = 0;
        for (unsigned n = 0; n < sine_.size(); ++n) {
            const float s = sine_[phase];
            const float c = sine_[(phase + 30) % sine_.size()];
            re += window_.voice[n] * c;
            im += window_.voice[n] * s;
            flat_re += window_.flat[n] * c;
            flat_im += window_.flat[n] * s;
            phase = (phase + bin) % sine_.size();
        }
        const float fundamental = (re * re + im * im) * (2.0f / (count * count));
        if (fundamental < 0.90f * total) continue;
        auto& r = result_;
        r.test_hz = 100 * bin;
        r.flat_peak = 2 * std::sqrt(flat_re * flat_re + flat_im * flat_im) / count;
        // Exact magnitude of the digital one-pole de-emphasis at the test tone.
        const float ratio = std::tan(tau * r.test_hz / (2 * sample_rate)) / 0.01963748f;
        r.deemph_peak = r.flat_peak / std::sqrt(1 + ratio * ratio);
        // Limit the displayed dynamic range to 50 dB to avoid claiming
        // precision below the floating point residual and receiver noise.
        const float residual = std::max(total - fundamental, total * 1e-5f);
        r.sinad_db = db(total / residual);
        r.thdn_percent = 100 * std::sqrt(residual / fundamental);
        return;
    }
}

}  // namespace repeater
