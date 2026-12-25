// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "repeater_measurement.hpp"
#include "repeater_levels.hpp"

namespace repeater {

// Streaming, mono, signed I/Q with full scale 32768. No radio, UI or RTOS
// dependency. Retuning requires a reset, but DMA buffer boundaries do not.
class Analyzer {
   public:
    static constexpr unsigned sample_rate = 48'000;
    static constexpr unsigned subaudio_rate = 2'000;
    static constexpr unsigned window_samples = sample_rate * 2 / 5;
    static constexpr float full_scale_hz = 5000.0f;

    Analyzer();
    void reset();
    // True once per finished window, including bad windows.
    bool push(float i, float q, bool clipped = false);
    const Measurement& reading() const { return result_; }
    float deviation() const { return deviation_; }
    float subaudio() const { return subaudio_; }
    bool settling() const { return settling_ != 0; }
    void mark_gap(bool overflow = false) {
        segment_.gap = window_.gap = true;
        window_.overflow |= overflow;
    }

   private:
    struct Biquad {
        float z1{}, z2{};
        float filter(float x, float b0, float b1, float b2, float a1, float a2) {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        float lowpass(float x, float b, float a1, float a2) {
            return filter(x, b, 2 * b, b, a1, a2);
        }
        float highpass(float x, float b, float a1, float a2) {
            return filter(x, b, -2 * b, b, a1, a2);
        }
    };

    struct Filters {
        Biquad dev1{}, dev2{}, dev3{};
        Biquad sub1{}, sub2{}, sub3{};
        Biquad hp1{}, hp2{}, lp1{}, lp2{}, deemph{}, shelf{}, rlb{};
    } filters_{};

    static constexpr unsigned segment_samples = sample_rate / 20;
    static_assert(window_samples % segment_samples == 0);
    struct Interval {
        float positive{}, negative{}, squares{}, frequency_sum{};
        float power{}, magnitude{};
        bool clipped{}, gap{}, slip{};
        bool locked(unsigned count) const {
            return power >= 16 * count && magnitude * magnitude >= 0.92f * power * count && !slip;
        }
    } segment_{};

    struct Window : Interval {
        float sub_energy{};
        AudioWindow audio{};
        std::array<float, 2> weighted_energy{};
        unsigned over_2500{}, over_5000{};
        bool overflow{}, previous_clean{};
        Preview preview{};
        // Fold 12 kHz audio into 10 ms periods for coherent 100 Hz bins.
        std::array<float, 120> flat{}, voice{}, voice_power{};
    } window_{};

    struct Resonator {
        float previous{}, previous2{};
        void push(float sample, float coefficient) {
            const float next = sample + coefficient * previous - previous2;
            previous2 = previous;
            previous = next;
        }
        float power(float coefficient) const {
            return previous * previous + previous2 * previous2 - coefficient * previous * previous2;
        }
    };
    struct Goertzel {
        float coefficient{};
        Resonator full{}, half{};
        float first_power{};
    };
    std::array<Goertzel, 50> tones_{};
    std::array<float, 120> sine_{};
    unsigned samples_{}, settling_{};
    float prev_i_{}, prev_q_{}, carrier_{}, deviation_{}, subaudio_{};
    uint64_t over_2500_{}, over_5000_{};
    float average_audio_power_{};
    // Fifteen contiguous 200 ms blocks form the short-term loudness window.
    std::array<float, 15> history_{};
    unsigned blocks_{}, next_block_{};
    Measurement result_{};

    void finish_segment();
    void finish();
    void measure_ctcss();
    void measure_tone();
    void clear_window();
};

}  // namespace repeater
