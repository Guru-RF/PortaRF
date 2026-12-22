// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "repeater_measurement.hpp"

#include <algorithm>

namespace repeater {

enum class Grade { Waiting, Low, Good, Near, Over, Fault };

struct Advice {
    Grade grade;
    const char* title;
    const char* action;
};

// A speech check is meaningful only after some actual modulation. A single
// peak over the limit must veto advice to raise gain until the user resets.
inline Advice advice(const Measurement& r, float limit) {
    switch (r.status) {
        case Status::Settling:
            return {Grade::Waiting, "SETTLING", "Wait for a steady signal."};
        case Status::NoSignal:
            return r.carrier ? Advice{Grade::Waiting, "NO LOCK", "Check tuning and signal quality."}
                             : Advice{Grade::Waiting, "NO CARRIER", "Waiting for a transmission."};
        case Status::Clipping:
            return {Grade::Fault, "RX CLIPPING", "Lower LNA or VGA on this receiver."};
        case Status::OffCenter:
            return {Grade::Fault, "OFF CENTER", "Check tuning and reference first."};
        case Status::DataLoss:
            return {Grade::Fault, "SAMPLE LOSS", "Discard this reading and retest."};
        case Status::MeterBusy:
            return {Grade::Fault, "METER BUSY", "Wait for a complete reading."};
        case Status::Valid:
            break;
    }
    const float peak = std::max(r.positive, -r.negative);
    const float hold = std::max(r.hold_positive, -r.hold_negative);
    if (peak > limit)
        return {Grade::Over, "OVER LIMIT", "Lower transmit audio. Reset and test."};
    if (r.clip_now)
        return {Grade::Fault, "AUDIO CLIP RISK", "Check the audio feed for overload."};
    if (hold > limit)
        return {Grade::Over, "OVER LIMIT HELD", "A peak went over. Check the limiter."};
    if (!r.active_audio)
        return {Grade::Waiting, "CARRIER ONLY", "Speak normally or apply a test tone."};
    if (hold >= 0.89125094f * limit)
        return {Grade::Near, "NEAR LIMIT", "Little headroom. Keep gain steady."};
    if (r.active_windows < 8)
        return {Grade::Waiting, "CHECKING LEVEL", "Keep talking for a few seconds."};
    if (hold < 0.60f * limit)
        return {Grade::Low, "UNDERUSED", "Check input before raising audio."};
    return {Grade::Good, "IN RANGE", "Good peak level. Check loud voices."};
}

}  // namespace repeater
