// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ch.h"
#include "hal.h"

namespace repeater {
struct LogRecord;

void serial_app_open(bool open);
bool serial_logging();
void serial_publish(const LogRecord& record);
void serial_command(BaseSequentialStream* chp, int argc, char* argv[]);
}  // namespace repeater
