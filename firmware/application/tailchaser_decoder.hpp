// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstdint>

namespace tailchaser {

using Callsign = std::array<char, 10>;

struct Frame {
    Callsign sender{}, station{};
    uint32_t talkgroup{};
    uint8_t mode{}, report{}, flags{};
    bool has_talkgroup{}, has_report{};

    // X/F/W describe a station on this repeater's input. A simplex
    // node or a legacy SmartSPOT frame cannot report these warnings.
    bool is_repeater() const { return flags & 0x01; }
    bool input_clipped() const { return is_repeater() && (flags & 0x08); }
    bool input_off_frequency() const { return is_repeater() && (flags & 0x04); }
    bool input_too_wide() const { return is_repeater() && (flags & 0x02); }
};

// Consumes consecutive 2 kHz low-pass discriminator samples in Hz. Only
// returns true (and replaces the caller's frame) after a successful CRC.
class Decoder {
   public:
    bool push(int16_t sample, Frame& frame);
    void reset();
    bool receiving() const;
    // 5, 10, ... 400 Hz. As in Repeater, dB below 5 kHz peak.
    const std::array<uint8_t, 80>& spectrum() const { return levels_; }

   private:
    // Mix to complex baseband, then integrate and decimate by eight.
    struct Decimator {
        std::array<uint32_t, 3> sums{}, delay{};
        void add(int32_t value);
        int16_t output();
    } i_{}, q_{};
    struct Point {
        float i{}, q{};
    };
    struct Filter {
        std::array<int16_t, 128> history{};
        int32_t push(unsigned position, int16_t sample);
    } real_{}, imag_{};

    // Eight possible sampling instants per symbol. Adjacent instants can
    // both lock. The first valid frame retires all of them together.
    struct Lane {
        Point previous{}, rotation{};
        std::array<Point, 16> turns{};
        unsigned next{};
        bool locked{};
        unsigned bits{}, words{};
        uint16_t whitening{}, header{};
        std::array<uint32_t, 12> body{};

        bool symbol(Point value, Frame& frame);
        bool decode(Frame& frame) const;
    };
    std::array<Lane, 8> lanes_{};
    unsigned phase_{}, position_{}, count_{};
    std::array<int16_t, 400> window_{};
    std::array<uint8_t, 80> levels_{};
    void measure_spectrum();
};

}  // namespace tailchaser
