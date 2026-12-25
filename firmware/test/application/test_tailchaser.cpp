// SPDX-License-Identifier: GPL-2.0-or-later
#include "doctest.h"
#include "tailchaser_decoder.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace {
using namespace tailchaser;

// Interoperability fixtures for TEST/R. These are turns, not absolute
// phases. Exercise all four interleaver depths, including a zero TG.
constexpr const char* idle =
    "03031330112330120202333320132320131231231021001122003113033332312132323122300123010000112003022222302121";
constexpr const char* group =
    "03031330112330120202310320122103132212131203123332100313013210233330123220213220230333203233131111222311100022311201101232201102";
constexpr const char* station =
    "03031330112330120202311220201231133020001331323223222103301130332130023020111302111220222032111322303203313311212330121013113310230012303013131020123033";
constexpr const char* full =
    "03031330112330120202310020030321131103221130000002322212210130311330100322210102033111301001312022231222113102000112232032120232002112313323223122133210111022030031031101300333";
// TailChaser SUBAUDIO.md, ON0TST, header 0x0C9 (X + P).
constexpr const char* clipped_repeater =
    "03031330112330120202330301303112022303112203122322000303233022311322002020131022122201330133213333320000303120022331232111103111";
constexpr double pi = 3.141592653589793;

double pulse(int n) {
    if (n == 0) return 0.75 + 1 / pi;
    if (std::abs(n) == 64) return -0.25 / std::sqrt(2.0) * (1 - 2 / pi);
    const double t = n / 64.0;
    return (std::sin(0.75 * pi * t) + t * std::cos(1.25 * pi * t)) / (pi * t * (1 - t * t));
}

// Independently pulse-shape the turns at the decoder input rate, mixing
// them with a much stronger CTCSS tone, residual speech and carrier error.
std::vector<int16_t> modulate(const std::string& turns, double tone = 131.8, double offset = 0) {
    std::vector<double> i(64 * (turns.size() + 16)), q(i.size());
    const int steps[]{1, 3, -1, -3};
    int phase = 0;
    for (size_t k = 0; k < turns.size(); ++k) {
        phase += steps[turns[k] - '0'];
        for (int n = -384; n <= 384; ++n) {
            const unsigned p = 64 * k + 384 + n;
            const double v = 120 * pulse(n);
            i[p] += v * std::cos(phase * pi / 4);
            q[p] += v * std::sin(phase * pi / 4);
        }
    }
    std::vector<int16_t> result;
    for (size_t n = 0; n < i.size(); ++n) {
        const double t = n * 2 * pi / 2000;
        const double angle = (280 + offset) * t + 0.63;
        result.push_back(static_cast<int16_t>(i[n] * std::cos(angle) - q[n] * std::sin(angle) +
                                              420 * std::sin(tone * t) + 180 * std::sin(407 * t) + 24));
    }
    return result;
}

unsigned receive(Decoder& rx, Frame& frame, const std::vector<int16_t>& samples) {
    unsigned count = 0;
    for (auto v : samples)
        if (rx.push(v, frame)) ++count;
    return count;
}

void flip(std::string& turns, unsigned bit) {
    turns[bit / 2] ^= 2 >> (bit & 1);
}
}  // namespace

TEST_CASE("TailChaser decodes every body length once and clears absent fields") {
    Decoder rx;
    Frame f;
    rx.reset();
    REQUIRE(receive(rx, f, modulate(full, 254.1, 0.7)) == 1);
    CHECK(std::string(f.sender.data()) == "TEST/R");
    CHECK(std::string(f.station.data()) == "K1ABC-9");
    CHECK(f.mode == 5);
    CHECK(f.has_report);
    CHECK(f.report == 0x5d);
    CHECK(f.has_talkgroup);
    CHECK(f.talkgroup == 0xffffff);
    REQUIRE(receive(rx, f, modulate(station, 67, -0.8)) == 1);
    CHECK(std::string(f.station.data()) == "K1ABC-9");
    CHECK_FALSE(f.has_talkgroup);
    CHECK_FALSE(f.has_report);
    REQUIRE(receive(rx, f, modulate(group)) == 1);
    CHECK(f.has_talkgroup);
    CHECK(f.talkgroup == 0);
    CHECK(!f.station[0]);
    REQUIRE(receive(rx, f, modulate(idle)) == 1);
    CHECK(std::string(f.sender.data()) == "TEST/R");
    CHECK(f.mode == 0);
    CHECK_FALSE(f.has_talkgroup);
    CHECK_FALSE(f.has_report);
    CHECK(!f.station[0]);
    CHECK_FALSE(rx.receiving());
}

TEST_CASE("TailChaser protects repeater input warnings with the frame CRC") {
    Decoder rx;
    Frame f;
    REQUIRE(receive(rx, f, modulate(clipped_repeater)) == 1);
    CHECK(std::string(f.sender.data()) == "ON0TST");
    CHECK(f.mode == 1);
    CHECK(f.talkgroup == 8670);
    CHECK(f.flags == 0x09);
    CHECK(f.is_repeater());
    CHECK(f.input_clipped());
    CHECK_FALSE(f.input_off_frequency());
    CHECK_FALSE(f.input_too_wide());

    // Change P with a valid Golay codeword but leave the original CRC.
    std::string damaged{clipped_repeater};
    for (unsigned n = 0; n < 24; ++n)
        if (0x0018ebu & (1u << (23 - n))) flip(damaged, 40 + n);
    CHECK(receive(rx, f, modulate(damaged)) == 0);
    CHECK(f.flags == 0x09);

    // A subsequent SmartSPOT frame clears the previous sender and flags.
    REQUIRE(receive(rx, f, modulate(full)) == 1);
    CHECK(std::string(f.sender.data()) == "TEST/R");
    CHECK(f.flags == 0);
    CHECK_FALSE(f.is_repeater());
    CHECK_FALSE(f.input_clipped());
}

TEST_CASE("Only a repeater can report input faults") {
    Frame f;
    for (unsigned mask = 0; mask < 16; ++mask) {
        f.flags = mask;
        CHECK(f.is_repeater() == ((mask & 1) != 0));
        CHECK(f.input_clipped() == ((mask & 9) == 9));
        CHECK(f.input_off_frequency() == ((mask & 5) == 5));
        CHECK(f.input_too_wide() == ((mask & 3) == 3));
    }
}

TEST_CASE("TailChaser handles timing, Golay errors and a three-column burst") {
    std::string damaged{full};
    for (unsigned n : {40u, 42u, 45u}) flip(damaged, n);
    for (unsigned n = 64; n < 64 + 36; ++n) flip(damaged, n);
    const auto samples = modulate(damaged);
    for (int delay = 0; delay < 64; ++delay) {
        Decoder rx;
        Frame f;
        for (int n = 0; n < delay; ++n) rx.push(0, f);
        REQUIRE(receive(rx, f, samples) == 1);
        CHECK(std::string(f.sender.data()) == "TEST/R");
        CHECK(f.talkgroup == 0xffffff);
    }
}

TEST_CASE("TailChaser rejects uncorrectable words, bad CRC, unknown versions and sample gaps") {
    Decoder rx;
    Frame f;
    REQUIRE(receive(rx, f, modulate(group)) == 1);
    std::string damaged{idle};
    // Damage four full columns. A single marginal dibit can be recovered
    // by a different symbol timing even after four flips in one word.
    for (unsigned n = 0; n < 4 * 6; ++n) flip(damaged, 64 + n);
    CHECK(receive(rx, f, modulate(damaged)) == 0);
    // XOR a complete valid codeword into a body word. Only CRC can catch it.
    damaged = idle;
    for (unsigned n = 0; n < 24; ++n)
        if (0x0018ebu & (1u << (23 - n))) flip(damaged, 64 + n * 6);
    CHECK(receive(rx, f, modulate(damaged)) == 0);
    damaged = idle;
    for (unsigned n = 0; n < 24; ++n)
        if (0x40063bu & (1u << (23 - n))) flip(damaged, 40 + n);
    CHECK(receive(rx, f, modulate(damaged)) == 0);
    const auto audio = modulate(full);
    for (size_t n = 0; n < audio.size(); ++n) {
        if (n == audio.size() / 2) {
            REQUIRE(rx.receiving());
            rx.reset();
            CHECK_FALSE(rx.receiving());
        }
        REQUIRE_FALSE(rx.push(audio[n], f));
    }
    CHECK(f.has_talkgroup);
    CHECK(f.talkgroup == 0);
    CHECK(receive(rx, f, modulate(idle)) == 1);
}

TEST_CASE("TailChaser separates CTCSS and data-band energy without decoding a steady tone") {
    Decoder rx;
    Frame f;
    rx.reset();
    for (int n = 0; n < 16000; ++n) {
        const double t = 2 * pi * n / 2000;
        REQUIRE_FALSE(rx.push(static_cast<int16_t>(420 * std::sin(131.8 * t) + 120 * std::sin(280 * t)), f));
    }
    CHECK_FALSE(rx.receiving());
    const auto& bins = rx.spectrum();
    CHECK(std::min_element(bins.begin(), bins.end()) - bins.begin() == 25);
    CHECK(bins[55] == 32);
    CHECK(bins[47] > 60);
    rx.reset();
    CHECK(rx.spectrum()[25] == 80);
}
