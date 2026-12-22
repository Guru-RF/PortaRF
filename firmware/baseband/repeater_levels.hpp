// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace repeater {

// Recovered, de-emphasized voice before weighting, playback gain and limiting.
// Use TailChaser Monitor's units and thresholds on our fixed mono reference.
struct AudioWindow {
    static constexpr unsigned frame_samples = 960;  // 20 ms at 48 kHz
    static constexpr float ceiling = 0.89125094f;    // -1 dBFS
    static constexpr float clip = 32000.0f / 32768;
    float power{}, peak{};
    uint32_t ceilings{}, clips{};
    unsigned frame_position{};
    bool hit{};

    void push(float sample) {
        const float amplitude = std::abs(sample);
        power += sample * sample;
        peak = std::max(peak, amplitude);
        clips += amplitude >= clip;
        hit |= amplitude >= ceiling;
        if (++frame_position == frame_samples) {
            ceilings += hit;
            hit = false;
            frame_position = 0;
        }
    }
};

}  // namespace repeater
