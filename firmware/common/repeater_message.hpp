// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "message.hpp"
#include "repeater_measurement.hpp"

// Echo a token so a queued report from the previous tuning cannot be
// displayed or logged under the newly selected frequency.
struct RepeaterConfigureMessage : Message {
    RepeaterConfigureMessage(uint32_t generation, bool squelch, uint8_t volume, bool subaudio = false)
        : Message{ID::RepeaterConfigure}, generation{generation}, squelch{squelch}, volume{volume}, subaudio{subaudio} {}
    uint32_t generation;
    bool squelch;
    uint8_t volume;
    bool subaudio;
};

// 64 ms of discriminator output in Hz, before speaker filtering or squelch.
// The sequence also skips a number if the baseband stream was interrupted.
struct TailChaserSamplesMessage : Message {
    TailChaserSamplesMessage() : Message{ID::TailChaserSamples} {}
    uint32_t generation{};
    uint32_t sequence{};
    std::array<int16_t, 128> samples{};
};

struct RepeaterReportMessage : Message {
    RepeaterReportMessage(uint32_t generation, uint32_t report_id, uint16_t missed, const repeater::Measurement& reading)
        : Message{ID::RepeaterReport}, generation{generation}, report_id{report_id}, missed{missed}, reading{reading} {}
    uint32_t generation;
    uint32_t report_id;
    uint16_t missed;
    repeater::Measurement reading;
};
