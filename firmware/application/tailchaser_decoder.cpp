// SPDX-License-Identifier: GPL-2.0-or-later
#include "tailchaser_decoder.hpp"

#include <algorithm>
#include <cmath>

namespace tailchaser {
namespace {

// One 5 Hz cycle at 2 kHz. A 56-bin stride also gives the 280 Hz mixer.
// Generate in flash at compile time. No trig in the sample loop on the M0.
constexpr auto make_sine() {
    std::array<int16_t, 400> result{};
    constexpr double c = 0.9998766324816606, s = 0.015707317311820675;
    double x = 1, y = 0;
    for (auto& sample : result) {
        sample = static_cast<int16_t>(y * 256 + (y < 0 ? -0.5 : 0.5));
        const double next = x * c - y * s;
        y = y * c + x * s;
        x = next;
    }
    return result;
}
constexpr auto sine = make_sine();

constexpr uint16_t check_bits(uint16_t word) {
    uint32_t remainder = word << 11;
    for (int bit = 11; bit >= 0; --bit)
        if (remainder & (0x800u << bit)) remainder ^= 0xc75u << bit;
    return (remainder << 1) | __builtin_parity((word << 11) | remainder);
}

constexpr auto make_checks() {
    std::array<uint16_t, 12> checks{};
    for (unsigned i = 0; i < checks.size(); ++i) checks[i] = check_bits(1u << i);
    return checks;
}
constexpr auto checks = make_checks();

// Extended Golay (24,12). Try at most three data bit errors. The residual
// syndrome tells us exactly how many check bits must also be wrong.
bool correct(uint32_t encoded, uint16_t& word) {
    word = encoded >> 12;
    const unsigned syndrome = (encoded & 0xfff) ^ check_bits(word);
    if (__builtin_popcount(syndrome) <= 3) return true;
    for (unsigned i = 0; i < 12; ++i) {
        const unsigned one = syndrome ^ checks[i];
        if (__builtin_popcount(one) <= 2) {
            word ^= 1u << i;
            return true;
        }
        for (unsigned j = 0; j < i; ++j) {
            const unsigned two = one ^ checks[j];
            if (__builtin_popcount(two) <= 1) {
                word ^= (1u << i) | (1u << j);
                return true;
            }
            for (unsigned k = 0; k < j; ++k)
                if (two == checks[k]) {
                    word ^= (1u << i) | (1u << j) | (1u << k);
                    return true;
                }
        }
    }
    return false;
}

uint16_t crc_byte(uint16_t crc, uint8_t byte) {
    crc ^= byte << 8;
    for (int n = 0; n < 8; ++n)
        crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0);
    return crc;
}

Callsign callsign(const uint8_t* bytes) {
    constexpr char alphabet[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-?";
    uint64_t value = 0;
    for (unsigned i = 0; i < 6; ++i) value = (value << 8) | bytes[i];
    Callsign call{};
    for (int i = 8; i >= 0; --i) {
        call[i] = alphabet[value % 40];
        value /= 40;
    }
    for (int i = 8; i >= 0 && call[i] == ' '; --i) call[i] = 0;
    return call;
}

constexpr unsigned tg_flag = 0x40, report_flag = 0x20, station_flag = 0x10;
unsigned body_bytes(unsigned header) {
    return 8 + ((header & tg_flag) ? 3 : 0) + ((header & report_flag) ? 1 : 0) + ((header & station_flag) ? 6 : 0);
}

}  // namespace

bool Decoder::Lane::decode(Frame& frame) const {
    // All v0 body lengths occupy an even number of 12-bit words.
    uint8_t data[18];
    for (unsigned n = 0; n < words; n += 2) {
        uint16_t a, b;
        if (!correct(body[n], a) || !correct(body[n + 1], b)) return false;
        const auto offset = 3 * n / 2;
        data[offset] = a >> 4;
        data[offset + 1] = (a << 4) | (b >> 8);
        data[offset + 2] = b;
    }
    const unsigned size = body_bytes(header) - 2;
    uint16_t crc = crc_byte(crc_byte(0xffff, header >> 8), header);
    for (unsigned i = 0; i < size; ++i) crc = crc_byte(crc, data[i]);
    if (crc != ((data[size] << 8) | data[size + 1])) return false;

    frame = {};
    frame.sender = callsign(data);
    frame.mode = (header >> 7) & 7;
    frame.flags = header & 0x0f;
    frame.has_talkgroup = header & tg_flag;
    frame.has_report = header & report_flag;
    unsigned p = 6;
    if (frame.has_talkgroup) {
        frame.talkgroup = (data[p] << 16) | (data[p + 1] << 8) | data[p + 2];
        p += 3;
    }
    if (frame.has_report) frame.report = data[p++];
    if (header & station_flag) frame.station = callsign(data + p);
    return true;
}

bool Decoder::Lane::symbol(Point value, Frame& frame) {
    // Differential QPSK is independent of the starting carrier phase.
    Point turn{value.i * previous.i + value.q * previous.q,
               value.q * previous.i - value.i * previous.q};
    previous = value;
    if (!locked) {
        const float power = turn.i * turn.i + turn.q * turn.q;
        if (power > 1) {
            const float scale = 1 / std::sqrt(power);
            turn.i *= scale;
            turn.q *= scale;
        } else {
            turn = {};
        }
        turns[next] = turn;
        next = (next + 1) & 15;
        Point correlation{};
        uint32_t sync = 0x7c5bc622;
        for (unsigned n = 0; n < 16; ++n, sync <<= 2) {
            const auto t = turns[(next + n) & 15];
            // Multiply by the conjugate of the expected turn, scaled by sqrt(2).
            correlation.i += (sync & 0x40000000 ? -t.i : t.i) + (sync & 0x80000000 ? -t.q : t.q);
            correlation.q += (sync & 0x40000000 ? -t.q : t.q) - (sync & 0x80000000 ? -t.i : t.i);
        }
        const float re = correlation.i, im = correlation.q;
        // At least 82% coherent, with at most 30 degrees of residual turn.
        if (re > 0 && re * re > 3 * im * im && re * re + im * im > 0.82f * 0.82f * 512) {
            rotation = correlation;
            whitening = 0x1ff;
            header = bits = words = 0;
            body.fill(0);
            locked = true;
        }
        return false;
    }

    const float re = turn.i * rotation.i + turn.q * rotation.q;
    const float im = turn.q * rotation.i - turn.i * rotation.q;
    const unsigned dibit = (im < 0 ? 2 : 0) | (re < 0 ? 1 : 0);
    for (unsigned mask : {2u, 1u}) {
        const unsigned bit = ((dibit & mask) != 0) ^ (whitening & 1);
        whitening = (whitening >> 1) | (((whitening ^ (whitening >> 5)) & 1) << 8);
        // The header goes straight into one word. Subsequent bits fill
        // successive columns of the interleaved body.
        auto& word = body[words ? bits % words : 0];
        word = (word << 1) | bit;
        ++bits;
    }
    if (!words && bits == 24) {
        if (!correct(body[0], header) || (header >> 10) != 0) {
            locked = false;
            return false;
        }
        words = (body_bytes(header) * 8 + 11) / 12;
        body[0] = bits = 0;
    } else if (words && bits == words * 24) {
        locked = false;
        return decode(frame);
    }
    return false;
}

void Decoder::Decimator::add(int32_t value) {
    // Modulo arithmetic is deliberate. The three combs cancel the wrapping
    // integrators. Maximum gain is 8^3 on the bounded Q8 mixer output.
    sums[0] += value;
    sums[1] += sums[0];
    sums[2] += sums[1];
}

int16_t Decoder::Decimator::output() {
    uint32_t value = sums[2];
    for (auto& previous : delay) {
        const uint32_t difference = value - previous;
        previous = value;
        value = difference;
    }
    return static_cast<int32_t>(value) / (512 * 64);
}

int32_t Decoder::Filter::push(unsigned position, int16_t sample) {
    // Symmetric root raised cosine, roll-off 1/4, 8 samples/symbol, Q10.
    // Index zero is the centre tap. Six symbols extend on each side.
    constexpr static int16_t taps[]{
        1094, 1061, 966, 819, 637, 438, 244, 71, -66, -158, -203, -206, -174, -120, -56, 5,
        54, 85, 96, 89, 67, 37, 6, -20, -38, -46, -44, -33, -19, -3, 10, 19,
        22, 19, 13, 5, -3, -9, -12, -11, -8, -3, 3, 7, 10, 9, 7, 3, -2};
    history[position] = sample;
    const unsigned centre = position - 48;
    int32_t sum = history[centre & 127] * taps[0];
    for (unsigned n = 1; n <= 48; ++n)
        sum += (history[(centre - n) & 127] + history[(centre + n) & 127]) * taps[n];
    return sum;
}

bool Decoder::push(int16_t sample, Frame& frame) {
    const int x = std::clamp<int>(sample, -8191, 8191);
    const int cosine = sine[(phase_ + 100) % 400];
    i_.add(x * cosine);
    q_.add(-x * sine[phase_]);
    phase_ += 56;
    if (phase_ >= 400) phase_ -= 400;
    window_[count_] = x * (256 - sine[(count_ + 100) % 400]) / 512;
    if (++count_ == 400) {
        measure_spectrum();
        count_ = 0;
    }
    if (count_ & 7) return false;

    // Scale each matched-filter output to approximately Hz peak.
    const float re = real_.push(position_, i_.output()) / 16384.0f;
    const float im = imag_.push(position_, q_.output()) / 16384.0f;
    auto& lane = lanes_[position_ & 7];
    position_ = (position_ + 1) & 127;
    if (!lane.symbol({re, im}, frame)) return false;
    for (auto& other : lanes_) other.locked = false;
    return true;
}

void Decoder::measure_spectrum() {
    // 200 ms Hann window. Only calculate the 80 bins in the subaudio view.
    for (unsigned bin = 1; bin <= levels_.size(); ++bin) {
        int32_t re = 0, im = 0;
        unsigned index = 0;
        for (int16_t sample : window_) {
            re += sample * sine[index < 300 ? index + 100 : index - 300];
            im += sample * sine[index];
            index += bin;
            if (index >= 400) index -= 400;
        }
        constexpr float scale = 1.0f / (256 * 100 * 5000);
        const float i = re * scale, q = im * scale;
        const float below = -10.0f * std::log10(std::max(i * i + q * q, 1e-8f));
        levels_[bin - 1] = static_cast<uint8_t>(std::max(0.0f, below) + 0.5f);
    }
}

bool Decoder::receiving() const {
    for (const auto& lane : lanes_)
        if (lane.locked) return true;
    return false;
}

void Decoder::reset() {
    for (auto& lane : lanes_) lane = {};
    phase_ = position_ = count_ = 0;
    i_ = q_ = {};
    real_ = imag_ = {};
    levels_.fill(80);
}

}  // namespace tailchaser
