// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstdint>

namespace repeater {

enum class Status : uint8_t { Settling,
                              NoSignal,
                              Clipping,
                              OffCenter,
                              DataLoss,
                              Valid,
                              MeterBusy };

// A display-only reading from a clean 50 ms interval of a rejected window.
// Logged only in the dedicated preview fields, never in valid measurements.
struct Preview {
    float positive{}, negative{}, rms{};
    bool available{};
};

// One 400 ms window. All deviation values, including the CTCSS amplitude,
// are in Hz. Zero tone frequency means there was no confident match.
struct Measurement {
    Status status{Status::Settling};
    Preview preview{};
    bool carrier{};
    float positive{};
    float negative{};
    float rms{};
    float offset{};
    float rf_dbfs{};
    float lufs{};
    float short_lufs{};
    bool loudness_valid{}, short_loudness_valid{};
    uint16_t ctcss_tenths{};
    float ctcss_peak{};
    uint16_t test_hz{};
    float flat_peak{};
    float deemph_peak{};
    float sinad_db{};
    float thdn_percent{};
    uint16_t obw_hz{};
    // 46.875 Hz per bin, dB below 5 kHz peak. Bin zero is omitted.
    std::array<uint8_t, 80> spectrum{};

    // Mono voice levels in dBFS, relative to 5 kHz before voice filtering.
    float audio_rms_db{}, audio_peak_db{}, audio_avg_db{}, audio_hold_db{};
    uint32_t ceiling_frames{}, clip_samples{};
    bool ceiling_now{}, clip_now{}, active_audio{};
    uint32_t active_windows{};

    // Session totals include only valid windows, even if a UI update is lost.
    float hold_positive{};
    float hold_negative{};
    float over_2500_percent{};
    float over_5000_percent{};
    uint32_t valid_windows{};
};

}  // namespace repeater
