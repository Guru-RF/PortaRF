// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "dsp_iir_config.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace repeater {

// Speaker path only. Keep the 24 kHz NFM receiver filters and classify the
// envelope of each 8 ms block before playing it. The meter never sees this
// delay, gate, gain or soft knee.
class Monitor {
   public:
    static constexpr unsigned block_samples = 192;
    static constexpr unsigned chunk = 16;

    void reset() {
        position_ = fade_ = 0;
        power_ = magnitude_ = start_ = last_ = 0;
        open_ = candidate_ = playing_ = false;
        delay_.fill(0);
        hpf_ = IIRBiquadFilter{audio_24k_hpf_300hz_config};
        deemph_ = IIRBiquadFilter{audio_24k_deemph_300_6_config};
    }

    bool carrier() const { return open_; }

    static float playback(float v, unsigned volume) {
        // Keep the original 1x to 2x ramp and add another 6 dB at 99.
        if (volume <= 89) return v;
        constexpr float extra_gain = 1.9952623f;  // 10^(6/20)
        const float ramp = 0.1f * (std::min(volume, 99u) - 89);
        v *= (1.0f + ramp) * (1.0f + (extra_gain - 1.0f) * ramp);
        const float excess = std::abs(v) - 0.8f;
        if (excess <= 0) return v;
        const float limited = 0.8f + excess / (1.0f + 5.0f * excess);
        return v < 0 ? -limited : limited;
    }

    buffer_f32_t process(const complex16_t* iq, const int16_t* pcm, bool automatic, unsigned volume) {
        const buffer_f32_t audio{out_.data(), chunk, 24'000};
        for (unsigned n = 0; n < chunk; ++n) out_[n] = pcm[n] * (1.0f / 32768);
        hpf_.execute_in_place(audio);
        deemph_.execute_in_place(audio);
        for (unsigned n = 0; n < chunk; ++n) {
            const float i = iq[n].real(), q = iq[n].imag();
            const float power = i * i + q * q;
            power_ += power;
            magnitude_ += std::sqrt(power);
            const float delayed = delay_[position_];
            delay_[position_] = out_[n];
            const bool pass = !automatic || open_;
            if (pass != playing_) {
                playing_ = pass;
                fade_ = 24;
                start_ = last_;
            }
            float sample = pass ? playback(delayed, volume) : 0;
            if (fade_) {
                --fade_;
                sample += (start_ - sample) * (fade_ / 24.0f);
            }
            out_[n] = last_ = sample;
            if (++position_ == block_samples) {
                // For complex Gaussian noise this ratio tends to pi/4.
                // FM carriers have a nearly constant envelope (ratio 1).
                const bool stable = power_ >= 16 * block_samples &&
                                    magnitude_ * magnitude_ >= (open_ ? 0.875f : 0.91f) * block_samples * power_;
                open_ = stable && (candidate_ || open_);
                candidate_ = stable;
                position_ = 0;
                power_ = magnitude_ = 0;
            }
        }
        return audio;
    }

   private:
    IIRBiquadFilter hpf_{audio_24k_hpf_300hz_config};
    IIRBiquadFilter deemph_{audio_24k_deemph_300_6_config};
    std::array<float, block_samples> delay_{};
    std::array<float, chunk> out_{};
    unsigned position_{}, fade_{};
    float power_{}, magnitude_{}, start_{}, last_{};
    bool open_{}, candidate_{}, playing_{};
};

}  // namespace repeater
