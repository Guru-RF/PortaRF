// SPDX-License-Identifier: GPL-2.0-or-later
#include "repeater_serial.hpp"

#include "chprintf.h"
#include "portapack.hpp"
#include "repeater_log.hpp"
#include "usb_serial_device_to_host.h"

#include <cstring>

namespace repeater {
namespace {
LogBuffer buffer;

bool send_line(std::string line) {
    line += "\r\n";
    size_t sent = 0;
    const auto start = chTimeNow();
    while (sent < line.size()) {
        if (!portapack::usb_serial.serial_connected() || chTimeNow() - start > MS2ST(1500))
            return false;
        const auto written = try_write_usb_chunk(
            reinterpret_cast<const uint8_t*>(line.data() + sent), line.size() - sent);
        if (!written) chThdSleepMilliseconds(1);
        sent += written;
    }
    return true;
}
}  // namespace

void serial_app_open(bool open) {
    chSysLock();
    buffer.set_open(open);
    chSysUnlock();
}

bool serial_logging() {
    chSysLock();
    const bool active = buffer.streaming();
    chSysUnlock();
    return active;
}

void serial_publish(const LogRecord& record) {
    chSysLock();
    buffer.publish(record);
    chSysUnlock();
}

// Remain inside the USB shell command, so other shell responses cannot
// interleave with a row. The UI and both baseband threads never wait on USB.
void serial_command(BaseSequentialStream* chp, int argc, char* argv[]) {
    if (chp != reinterpret_cast<BaseSequentialStream*>(&SUSBD1)) {
        chprintf(chp, "error USB only\r\n");
        return;
    }
    const bool once = argc == 1 && std::strcmp(argv[0], "once") == 0;
    if (argc && !once) {
        chprintf(chp, "usage: rptlog [once]\r\n");
        return;
    }
    chSysLock();
    const bool started = buffer.start();
    chSysUnlock();
    if (!started) {
        chprintf(chp, "error Open Receive > Repeater first\r\n");
        return;
    }

    bool connected = send_line(serial_header());
    while (connected && portapack::usb_serial.serial_connected()) {
        const auto key = chIQGetTimeout(&SUSBD1.iqueue, MS2ST(25));
        if (key == 'q' || key == 'Q' || key == 3 || key == '\r') break;
        LogRecord record;
        chSysLock();
        const bool active = buffer.streaming();
        const bool available = buffer.pop(record);
        chSysUnlock();
        if (!active) break;
        if (!available) continue;
        connected = send_line(csv_row(record, true));
        if (once) break;
    }
    chSysLock();
    buffer.stop();
    chSysUnlock();
    if (connected && portapack::usb_serial.serial_connected()) chprintf(chp, "ok\r\n");
}

}  // namespace repeater
