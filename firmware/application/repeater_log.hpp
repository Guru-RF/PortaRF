// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "repeater_measurement.hpp"
#include "lpc43xx_cpp.hpp"

#include <array>
#include <string>

namespace repeater {

// Snapshot all fields on the UI thread, including the receiver settings.
// The USB shell must never read a view that may have been closed or retuned.
struct LogRecord {
    Measurement reading{};
    lpc43xx::rtc::RTC timestamp{};
    uint64_t frequency_hz{};
    uint32_t session{}, report_id{}, uptime_ms{}, step_hz{}, limit_hz{};
    uint16_t m4_missed{};
    uint8_t amp{}, lna{}, vga{}, volume{};
    bool automatic{}, muted{};
    float ref_flat{}, ref_deemph{};
};

const char* status_text(Status status);
std::string number(float value, unsigned digits = 0, bool sign = false);
extern const char csv_header[];
std::string serial_header();
std::string csv_row(const LogRecord& record, bool extended);

// Single subscriber. Callers hold the scheduler lock only for fixed-sized
// copies. Never wait for the host, allocate or format text under the lock.
class LogBuffer {
   public:
    void set_open(bool open) {
        open_ = open;
        stop();
    }

    bool start() {
        if (!open_ || streaming_) return false;
        streaming_ = true;
        return true;
    }

    void stop() {
        streaming_ = false;
        first_ = count_ = 0;
    }

    bool streaming() const { return streaming_; }

    void publish(const LogRecord& report) {
        if (!streaming_) return;
        // Keep the most recent windows. A report_id gap exposes any loss.
        if (count_ == queue_.size()) {
            first_ = (first_ + 1) % queue_.size();
            --count_;
        }
        queue_[(first_ + count_) % queue_.size()] = report;
        ++count_;
    }

    bool pop(LogRecord& report) {
        if (!count_) return false;
        report = queue_[first_];
        first_ = (first_ + 1) % queue_.size();
        --count_;
        return true;
    }

   private:
    std::array<LogRecord, 4> queue_{};
    unsigned first_{}, count_{};
    bool open_{}, streaming_{};
};

}  // namespace repeater
