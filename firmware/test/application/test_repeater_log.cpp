// SPDX-License-Identifier: GPL-2.0-or-later
#include "doctest.h"
#include "repeater_log.hpp"

#include <algorithm>
#include <set>
#include <vector>

namespace {
using namespace repeater;

std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> result;
    size_t start = 0;
    while (true) {
        const auto comma = line.find(',', start);
        result.emplace_back(line.substr(start, comma - start));
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return result;
}

LogRecord example() {
    LogRecord report{};
    report.timestamp = {2026, 12, 22, 9, 0, 7};
    report.frequency_hz = 438800000;
    report.session = 4;
    report.report_id = 55;
    report.uptime_ms = 12643;
    report.automatic = true;
    report.volume = 99;
    report.step_hz = 12500;
    report.limit_hz = 2500;
    report.m4_missed = 17;
    auto& r = report.reading;
    r.status = Status::Valid;
    r.valid_windows = 12;
    r.positive = 2200;
    r.negative = -2550;
    r.hold_positive = 2650;
    r.hold_negative = -2600;
    r.over_2500_percent = 0.000123f;
    r.carrier = true;
    r.active_audio = true;
    r.ceiling_now = true;
    r.ceiling_frames = 45;
    r.clip_samples = 2;
    r.ctcss_tenths = 1318;
    r.ctcss_peak = 270;
    r.loudness_valid = true;
    r.lufs = -24.4f;
    r.spectrum.fill(80);
    r.spectrum[0] = 3;
    r.spectrum[1] = 0;
    return report;
}

TEST_CASE("Serial CSV shares all SD columns and adds complete per-report data") {
    const auto header = fields(serial_header());
    REQUIRE(header.size() == 136);
    CHECK(std::set<std::string>(header.begin(), header.end()).size() == header.size());
    const auto sd_header = fields(csv_header);
    REQUIRE(sd_header.size() == 35);
    CHECK(std::equal(sd_header.begin(), sd_header.end(), header.begin()));
    CHECK(header[56] == "spectrum_01_db");
    CHECK(header.back() == "spectrum_80_db");
    auto report = example();
    const auto row = fields(csv_row(report, true));
    REQUIRE(row.size() == header.size());
    const auto sd = fields(csv_row(report, false));
    REQUIRE(sd.size() == sd_header.size());
    for (unsigned n = 0; n < sd.size(); ++n)
        if (n != 15) CHECK(sd[n] == row[n]);
    CHECK(row[0] == "20261222090007");
    CHECK(row[2] == "438800000");
    CHECK(row[7] == "Measuring");
    CHECK(row[11] == "-2550");
    CHECK(row[15] == "0.000123");
    CHECK(row[17] == "-24.4");
    CHECK(row[18].empty());
    CHECK(row[19] == "131.8");
    CHECK(row[20] == "270");
    CHECK(row[34] == "OVER LIMIT");
    CHECK(row[35] == "55");
    CHECK(row[36] == "12643");
    CHECK(row[37] == "1");
    CHECK(row[38] == "Auto");
    CHECK(row[39] == "99");
    CHECK(row[40] == "12500");
    CHECK(row[41] == "1");
    CHECK(row[42] == "1");
    CHECK(row[43] == "0");
    CHECK(row[44] == row[15]);
    CHECK(row[45] == "0.000000");
    CHECK(row[46] == "102.00");
    CHECK(row[47] == "106.00");
    CHECK(row[55] == "17");
    CHECK(row[56] == "-3");
    CHECK(row[57] == "0");
    CHECK(row.back() == "-80");
    report.limit_hz = 5000;
    report.ref_flat = 800;
    report.ref_deemph = 250;
    report.reading.test_hz = 500;
    report.reading.flat_peak = 1600;
    report.reading.deemph_peak = 125;
    const auto wide = fields(csv_row(report, true));
    CHECK(wide[15] == row[45]);
    CHECK(wide[46] == "51.00");
    CHECK(wide[51] == "800.0");
    CHECK(wide[52] == "250.0");
    CHECK(wide[53] == "6.02");
    CHECK(wide[54] == "-6.02");
}

TEST_CASE("Rejected readings keep session values and isolate preview data from valid fields") {
    LogRecord report{};
    report.limit_hz = 2500;
    report.reading.status = Status::NoSignal;
    report.reading.preview = {320, -311, 171, true};
    auto row = fields(csv_row(report, true));
    REQUIRE(row.size() == 136);
    CHECK(row[7] == "No lock");
    CHECK(row[34] == "NO CARRIER");
    CHECK(row[37] == "0");
    for (unsigned i = 10; i <= 30; ++i) CHECK(row[i].empty());
    for (unsigned i = 41; i <= 47; ++i) CHECK(row[i].empty());
    CHECK(row[48] == "320");
    CHECK(row[49] == "-311");
    CHECK(row[50] == "171");
    for (unsigned i = 56; i < row.size(); ++i) CHECK(row[i].empty());
    report.reading.valid_windows = 17;
    report.reading.hold_positive = 1800;
    report.reading.status = Status::DataLoss;
    report.muted = true;
    row = fields(csv_row(report, true));
    CHECK(row[7] == "Sample loss");
    CHECK(row[13] == "1800");
    CHECK(row[38] == "Mute");
    CHECK(row[47] == "72.00");
}

TEST_CASE("USB capture is opt-in and drops old reports without blocking the meter") {
    LogBuffer buffer;
    LogRecord out{};
    auto report = example();
    CHECK_FALSE(buffer.start());
    buffer.set_open(true);
    buffer.publish(report);
    CHECK(buffer.start());
    CHECK_FALSE(buffer.pop(out));
    for (unsigned n = 1; n <= 6; ++n) {
        report.report_id = n;
        buffer.publish(report);
    }
    for (unsigned n = 3; n <= 6; ++n) {
        REQUIRE(buffer.pop(out));
        CHECK(out.report_id == n);
    }
    CHECK_FALSE(buffer.pop(out));
    buffer.publish(report);
    buffer.stop();
    CHECK_FALSE(buffer.streaming());
    CHECK(buffer.start());
    CHECK_FALSE(buffer.pop(out));
    buffer.publish(report);
    buffer.set_open(false);
    CHECK_FALSE(buffer.streaming());
    CHECK_FALSE(buffer.pop(out));
    CHECK_FALSE(buffer.start());
}
}  // namespace
