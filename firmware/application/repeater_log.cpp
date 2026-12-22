// SPDX-License-Identifier: GPL-2.0-or-later
#include "repeater_log.hpp"

#include "repeater_guidance.hpp"
#include "string_format.hpp"

#include <algorithm>
#include <cmath>

namespace repeater {

const char* status_text(Status status) {
    switch (status) {
        case Status::Valid:
            return "Measuring";
        case Status::Clipping:
            return "Clipping";
        case Status::OffCenter:
            return "Off center";
        case Status::NoSignal:
            return "No lock";
        case Status::MeterBusy:
            return "Meter busy";
        case Status::DataLoss:
            return "Sample loss";
        default:
            return "Settling";
    }
}

// Fixed decimal point on the M0, including the sign of negative fractions.
std::string number(float value, unsigned digits, bool sign) {
    const unsigned scale = digits == 6 ? 1000000 : digits == 2 ? 100 : digits == 1 ? 10 : 1;
    const auto magnitude = static_cast<uint32_t>(std::abs(value) * scale + 0.5f);
    std::string result = value < 0 && magnitude ? "-" : sign ? "+"
                                                             : "";
    result += to_string_dec_uint(magnitude / scale);
    if (digits) result += "." + to_string_dec_uint(magnitude % scale, digits, '0');
    return result;
}

const char csv_header[] =
    "timestamp,session,frequency_hz,amp,lna_db,vga_db,limit_hz,status,rf_dbfs,valid_windows,"
    "peak_pos_hz,peak_neg_hz,rms_hz,hold_pos_hz,hold_neg_hz,over_percent,offset_hz,"
    "mono_lufs_m,mono_lufs_s,ctcss_hz,ctcss_peak_hz,obw99_hz,test_hz,flat_peak_hz,deemph_peak_hz,sinad_db,thdn_percent,"
    "audio_rms_dbfs,audio_peak_dbfs,audio_avg_dbfs,audio_hold_dbfs,ceil_frames,clip_samples,active_windows,assessment";

std::string serial_header() {
    std::string header{csv_header};
    header.reserve(2048);
    header += ",report_id,uptime_ms,carrier,squelch,volume,step_hz,active_audio,ceil_now,clip_now,"
              "over_2500_percent,over_5000_percent,now_percent,hold_percent,"
              "preview_pos_hz,preview_neg_hz,preview_rms_hz,ref_flat_hz,ref_deemph_hz,"
              "flat_response_db,deemph_response_db,m4_missed";
    for (unsigned n = 1; n <= Measurement{}.spectrum.size(); ++n)
        header += ",spectrum_" + to_string_dec_uint(n, 2, '0') + "_db";
    return header;
}

std::string csv_row(const LogRecord& record, bool extended) {
    const auto& r = record.reading;
    const bool valid = r.status == Status::Valid;
    std::string line = to_string_timestamp(record.timestamp);
    line.reserve(extended ? 768 : 300);
    const auto add = [&](const std::string& field) {
        line += ',';
        line += field;
    };
    add(to_string_dec_uint(record.session));
    add(to_string_dec_uint(record.frequency_hz));
    add(to_string_dec_uint(record.amp));
    add(to_string_dec_uint(record.lna));
    add(to_string_dec_uint(record.vga));
    add(to_string_dec_uint(record.limit_hz));
    add(status_text(r.status));
    add(number(r.rf_dbfs, 1));
    add(to_string_dec_uint(r.valid_windows));
    add(valid ? number(r.positive) : "");
    add(valid ? number(r.negative) : "");
    add(valid ? number(r.rms) : "");
    add(r.valid_windows ? number(r.hold_positive) : "");
    add(r.valid_windows ? number(r.hold_negative) : "");
    add(r.valid_windows ? number(record.limit_hz == 2500 ? r.over_2500_percent : r.over_5000_percent, extended ? 6 : 2) : "");
    add(valid ? number(r.offset) : "");
    add(r.loudness_valid ? number(r.lufs, 1) : "");
    add(r.short_loudness_valid ? number(r.short_lufs, 1) : "");
    add(r.ctcss_tenths ? number(r.ctcss_tenths / 10.0f, 1) : "");
    add(r.ctcss_tenths ? number(r.ctcss_peak) : "");
    add(valid ? number(r.obw_hz) : "");
    add(r.test_hz ? number(r.test_hz) : "");
    add(r.test_hz ? number(r.flat_peak) : "");
    add(r.test_hz ? number(r.deemph_peak) : "");
    add(r.test_hz ? number(r.sinad_db, 1) : "");
    add(r.test_hz ? number(r.thdn_percent, 2) : "");
    add(valid ? number(r.audio_rms_db, 1) : "");
    add(valid ? number(r.audio_peak_db, 1) : "");
    add(r.valid_windows ? number(r.audio_avg_db, 1) : "");
    add(r.valid_windows ? number(r.audio_hold_db, 1) : "");
    add(to_string_dec_uint(r.ceiling_frames));
    add(to_string_dec_uint(r.clip_samples));
    add(to_string_dec_uint(r.active_windows));
    add(repeater::advice(r, record.limit_hz).title);
    if (!extended) return line;

    add(to_string_dec_uint(record.report_id));
    add(to_string_dec_uint(record.uptime_ms));
    add(r.carrier ? "1" : "0");
    add(record.muted ? "Mute" : record.automatic ? "Auto" : "Open");
    add(to_string_dec_uint(record.volume));
    add(to_string_dec_uint(record.step_hz));
    const auto flag = [&](bool value) { add(valid ? (value ? "1" : "0") : ""); };
    flag(r.active_audio);
    flag(r.ceiling_now);
    flag(r.clip_now);
    add(r.valid_windows ? number(r.over_2500_percent, 6) : "");
    add(r.valid_windows ? number(r.over_5000_percent, 6) : "");
    add(valid ? number(100 * std::max(r.positive, -r.negative) / record.limit_hz, 2) : "");
    add(r.valid_windows ? number(100 * std::max(r.hold_positive, -r.hold_negative) / record.limit_hz, 2) : "");
    add(r.preview.available ? number(r.preview.positive) : "");
    add(r.preview.available ? number(r.preview.negative) : "");
    add(r.preview.available ? number(r.preview.rms) : "");
    add(record.ref_flat > 0 ? number(record.ref_flat, 1) : "");
    add(record.ref_deemph > 0 ? number(record.ref_deemph, 1) : "");
    const auto response = [&](float measured, float reference) {
        add(valid && r.test_hz && measured > 0 && reference > 0 ? number(20 * std::log10(measured / reference), 2) : "");
    };
    response(r.flat_peak, record.ref_flat);
    response(r.deemph_peak, record.ref_deemph);
    add(to_string_dec_uint(record.m4_missed));
    for (auto bin : r.spectrum) {
        line += ',';
        if (valid) line += to_string_dec_int(-static_cast<int>(bin));
    }
    return line;
}

}  // namespace repeater
