// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "message.hpp"
#include "repeater_measurement.hpp"

// Echo a token so a queued report from the previous tuning cannot be
// displayed or logged under the newly selected frequency.
struct RepeaterConfigureMessage : Message {
    RepeaterConfigureMessage(uint32_t generation, bool squelch, uint8_t volume)
        : Message{ID::RepeaterConfigure}, generation{generation}, squelch{squelch}, volume{volume} {}
    uint32_t generation;
    bool squelch;
    uint8_t volume;
};

struct RepeaterReportMessage : Message {
    RepeaterReportMessage(uint32_t generation, uint32_t report_id, uint16_t missed, const repeater::Measurement& reading)
        : Message{ID::RepeaterReport}, generation{generation}, report_id{report_id}, missed{missed}, reading{reading} {}
    uint32_t generation;
    uint32_t report_id;
    uint16_t missed;
    repeater::Measurement reading;
};
