// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "dsp_fir_taps.hpp"

#include <cstring>

namespace repeater {

// Scan four ADC components per word. Flipping the sign bit maps the two
// rails to 0x00 and 0xff. A subtraction borrows into the high bit for a
// zero byte. Applying the same test to the complement finds 0xff.
inline bool adc_clipped(const complex8_t* samples, size_t count) {
    static_assert(sizeof(complex8_t) == 2);
    constexpr uint32_t high_bits = 0x80808080u;
    constexpr auto has_zero = [](uint32_t x) {
        return (x - 0x01010101u) & ~x & high_bits;
    };
    for (; count >= 2; samples += 2, count -= 2) {
        uint32_t word;
        std::memcpy(&word, samples, sizeof(word));
        word ^= high_bits;
        if (has_zero(word) | has_zero(~word)) return true;
    }
    return count && (samples->real() == -128 || samples->real() == 127 ||
                     samples->imag() == -128 || samples->imag() == 127);
}

// 48 kHz, symmetric Q16 FIR for FIRAndDecimateComplex. The normal NFM
// channel filter has enough passband ripple to distort wide test tones.
// Least-squares fit to 1/(H_decim0 * H_decim1) over 0-9500 Hz, and zero
// over 12500-24000 Hz (10 Hz grid, stopband weight 0.5 before squaring).
// H are the real zero-phase responses of the two 16K0 decimation stages.
constexpr std::array<int16_t, 64> channel_taps{{
    10,
    3,
    -24,
    -14,
    43,
    40,
    -64,
    -87,
    79,
    163,
    -72,
    -268,
    27,
    398,
    79,
    -542,
    -270,
    674,
    571,
    -758,
    -1004,
    741,
    1599,
    -549,
    -2401,
    48,
    3535,
    1065,
    -5415,
    -3826,
    11381,
    27653,
    27653,
    11381,
    -3826,
    -5415,
    1065,
    3535,
    48,
    -2401,
    -549,
    1599,
    741,
    -1004,
    -758,
    571,
    674,
    -270,
    -542,
    79,
    398,
    27,
    -268,
    -72,
    163,
    79,
    -87,
    -64,
    40,
    43,
    -14,
    -24,
    3,
    10,
}};

}  // namespace repeater
