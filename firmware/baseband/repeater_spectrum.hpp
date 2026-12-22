// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "dsp_fft.hpp"
#include "repeater_analyzer.hpp"

namespace repeater {

// Spread FFTs and dB conversion over multiple DMA buffers. A sample buffer
// covers just 32 samples at 48 kHz, so avoid running two stages in one call.
class Spectrum {
   public:
    Spectrum() {
        for (unsigned n = 0; n < size; ++n) {
            hann_[n] = 0.5f - 0.5f * std::cos(2 * pi * n / size);
            unsigned reversed = 0;
            for (unsigned bit = 0; bit < 8; ++bit)
                reversed = (reversed << 1) | ((n >> bit) & 1);
            index_[n] = reversed;
        }
    }

    void reset() {
        position_ = 0;
        snapshot_ = 0;
        rf_power_.fill(0);
        audio_power_.fill(0);
    }

    void push(float i, float q, float deviation) {
        const auto n = position_;
        if (n < size) {
            rf_[index_[n]] = {i * hann_[n], q * hann_[n]};
        } else if (n < 2 * size && n % 32 == 0) {
            const unsigned stage = (n - size) / 32;
            fft_c_preswapped(rf_, stage, stage + 1);
        } else if (n == 2 * size) {
            for (unsigned k = 0; k < size; ++k)
                rf_power_[k] += std::norm(rf_[k ^ 128]);
        }

        // The deviation path has already been low-passed at 4 kHz.
        if (n < 4 * size && n % 4 == 0) {
            audio_[index_[n / 4]] = {deviation * hann_[n / 4], 0};
        } else if (n >= 4 * size && n < 5 * size && n % 32 == 0) {
            const unsigned stage = (n - 4 * size) / 32;
            fft_c_preswapped(audio_, stage, stage + 1);
        } else if (n == 5 * size) {
            for (unsigned k = 0; k < audio_power_.size(); ++k)
                audio_power_[k] += std::norm(audio_[k + 1]);
        }
        if (snapshot_ == snapshots - 1 && n >= 5 * size && n % 4 == 0) {
            // Eight bins per DMA buffer. Leave the last sample free for
            // the measurement report and test-tone calculation.
            const unsigned k = (n - 5 * size) / 4;
            constexpr float reference = Analyzer::full_scale_hz * (size / 4);
            const float relative = audio_power_[k] / (snapshots * reference * reference);
            const float below = -10.0f * std::log10(std::max(relative, 1e-8f));
            levels_[k] = static_cast<uint8_t>(std::max(0.0f, below) + 0.5f);
        }
        if (++position_ == snapshot_samples) {
            position_ = 0;
            ++snapshot_;
        }
    }

    void finish(Measurement& r) {
        if (r.status == Status::Valid) {
            // Equal 0.5% tails, using channel power before FM demodulation.
            float total = 0;
            for (float power : rf_power_) total += power;
            unsigned low = 0, high = size - 1;
            float tail = total * 0.005f;
            while (low < high && rf_power_[low] < tail) tail -= rf_power_[low++];
            tail = total * 0.005f;
            while (high > low && rf_power_[high] < tail) tail -= rf_power_[high--];
            r.obw_hz = (Analyzer::sample_rate * (high - low + 1) + size / 2) / size;

            r.spectrum = levels_;
        }
        reset();
    }

   private:
    static constexpr unsigned size = 256;
    static constexpr unsigned snapshots = 12;
    static constexpr unsigned snapshot_samples = Analyzer::window_samples / snapshots;
    static_assert(snapshot_samples == 5 * size + 4 * 80);
    unsigned position_{}, snapshot_{};
    std::array<float, size> hann_{}, rf_power_{};
    std::array<uint8_t, size> index_{};
    std::array<std::complex<float>, size> rf_{}, audio_{};
    std::array<float, 80> audio_power_{};
    std::array<uint8_t, 80> levels_{};
};

}  // namespace repeater
