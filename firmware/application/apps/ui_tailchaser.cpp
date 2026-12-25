// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui_tailchaser.hpp"

#include "repeater_log.hpp"
#include "string_format.hpp"

#include <algorithm>

namespace ui {
namespace {

const char* mode_name(uint8_t mode) {
    constexpr static const char* names[]{"Idle", "SvxLink", "D-STAR", "DMR", "YSF", "EchoLink", "AllStar", "Other"};
    return names[mode & 7];
}

std::string report_text(const tailchaser::Frame& f) {
    if (!f.has_report) return "--";
    const unsigned r = f.report >> 4, s = f.report & 15;
    std::string text;
    if (r && r <= 5) text = "R" + to_string_dec_uint(r) + " ";
    text += "S" + to_string_dec_uint(std::min(9u, s));
    if (s > 9) text += "+" + to_string_dec_uint((s - 9) * 10) + " dB";
    return text;
}

}  // namespace

TailChaserView::TailChaserView(NavigationView& nav)
    : RepeaterRxView{nav, true} {
    add_children({&panel_, &clear_});
    if (screen_width >= 320 && screen_height >= 480) {
        panel_.wide = true;
        panel_.set_parent_rect({0, 44, 320, 380});
        clear_.set_parent_rect({0, 424, 320, 40});
    }
    clear_.on_select = [this](Button&) { panel_.clear_text(); };
    start(panel_);
}

void TailChaserPanel::reset() {
    decoder_.reset();
    sequence_ = 0;
    reading = {};
    clear_text();
}

void TailChaserPanel::clear_text() {
    last_ = {};
    frames_ = 0;
    set_dirty();
}

void TailChaserPanel::samples(const TailChaserSamplesMessage& block) {
    const bool receiving = decoder_.receiving();
    if (sequence_ && block.sequence != sequence_ + 1) decoder_.reset();
    sequence_ = block.sequence;
    for (auto sample : block.samples) {
        if (decoder_.push(sample, last_)) {
            ++frames_;
            set_dirty();
        }
    }
    // Refresh the spectra with the regular 400 ms reports. Only changes
    // of sync or decoded text need an immediate additional LCD update.
    if (receiving != decoder_.receiving()) set_dirty();
}

std::string TailChaserPanel::tone() const {
    if (!reading.carrier || reading.status != repeater::Status::Valid) return "--";
    if (!reading.ctcss_tenths) return "None";
    return repeater::number(reading.ctcss_tenths / 10.0f, 1) + " Hz";
}

std::string TailChaserPanel::status() const {
    if (reading.status == repeater::Status::Settling) return "Tuning";
    if (reading.status == repeater::Status::Clipping) return "Clipping";
    if (reading.status == repeater::Status::OffCenter) return "Off center";
    if (!reading.carrier) return "No carrier";
    if (reading.status != repeater::Status::Valid) return repeater::status_text(reading.status);
    return "Carrier";
}

void TailChaserPanel::getAccessibilityText(std::string& result) {
    result = status() + ", output CTCSS " + tone();
    if (reading.carrier && decoder_.receiving()) result += ", receiving data";
    if (!frames_) return;
    result += last_.is_repeater() ? ", last decoded repeater " : ", last decoded node ";
    result += last_.sender.data();
    result += " ";
    result += mode_name(last_.mode);
    if (last_.has_talkgroup) result += ", talkgroup " + to_string_dec_uint(last_.talkgroup);
    if (last_.station[0]) result += ", station " + std::string{last_.station.data()};
    if (last_.has_report) result += ", " + report_text(last_);
    if (last_.input_clipped()) result += ", repeater input clipped";
    if (last_.input_off_frequency()) result += ", input station off frequency";
    if (last_.input_too_wide()) result += ", input station deviation too wide";
}

void TailChaserPanel::spectrum(Painter& p, int top, int height, bool subaudio) {
    const auto origin = screen_pos();
    const int stride = wide ? 4 : 3;
    const auto& levels = subaudio ? decoder_.spectrum() : reading.spectrum;
    auto& previous = subaudio ? sub_heights_ : audio_heights_;
    const bool signal = reading.carrier && (subaudio || reading.status == repeater::Status::Valid);
    const auto band = Color::RGB(0x302010);
    if (full_) {
        previous.fill(0);
        if (subaudio) p.fill_rectangle({origin + Point{51 * stride, top}, {9 * stride, height}}, band);
        p.draw_hline(origin + Point{0, top + height}, 80 * stride, Color::dark_grey());
    }
    for (int n = 0; n < 80; ++n) {
        const int h = signal ? height * std::max(0, 65 - levels[n]) / 65 : 0;
        const int old = previous[n];
        if (old == h) continue;
        const bool data = subaudio && n >= 51 && n < 60;
        const auto color = data ? Color::orange() : subaudio ? Color::cyan()
                                                             : Color::green();
        const auto bg = data ? band : Color::black();
        const Point start{n * stride, top + height - std::max(old, h)};
        p.fill_rectangle({origin + start, {stride - 1, std::abs(h - old)}}, h > old ? color : bg);
        previous[n] = h;
    }
}

void TailChaserPanel::paint(Painter& p) {
    full_ = !painted_ || (parent() && parent()->dirty());
    if (full_) p.fill_rectangle(screen_rect(), Color::black());
    painted_ = true;
    text_index_ = 0;
    const auto accent = Color::cyan();
    const auto amber = Color::orange();
    const auto dim = Color::light_grey();
    const auto fg = Color::white();
    const auto green = Color::green();
    const int left = wide ? 8 : 4;
    const auto text = [&](int x, int y, const std::string& value, Color color, int zoom = 1) {
        draw_text(p, x, y, value, color, zoom);
    };
    const auto right = [&](int y, const std::string& value, Color color) {
        text((wide ? 312 : 236) - 8 * static_cast<int>(value.size()), y, value, color);
    };
    const bool valid = reading.carrier && reading.status == repeater::Status::Valid;
    text(left, wide ? 8 : 0, "OUTPUT CTCSS", dim);
    text(wide ? 176 : 164, 0, tone(), valid && reading.ctcss_tenths ? green : dim, wide ? 2 : 1);
    text(left, wide ? 33 : 17, status(), valid ? green : amber);
    const bool receiving = reading.carrier && decoder_.receiving();
    right(wide ? 33 : 17, receiving ? "Receiving data" : "Listening", receiving ? amber : dim);

    text(left, wide ? 57 : 36, "SUBAUDIO", accent);
    right(wide ? 57 : 36, "Data 260-300 Hz", amber);
    spectrum(p, wide ? 76 : 53, wide ? 62 : 34, true);
    const int scale = wide ? 141 : 89;
    text(left, scale, "0", dim);
    text(wide ? 68 : 48, scale, "100", dim);
    text(wide ? 148 : 108, scale, "200", dim);
    text(wide ? 228 : 168, scale, "300", amber);
    right(scale, wide ? "400 Hz" : "400", dim);

    text(left, wide ? 163 : 106, "AUDIO", green);
    right(wide ? 163 : 106, "0 - 3.75 kHz", dim);
    spectrum(p, wide ? 182 : 123, wide ? 40 : 20, false);

    const int title_y = wide ? 228 : 146;
    text(left, title_y, "LAST DECODED", accent);
    right(title_y, frames_ ? "#" + to_string_dec_uint(frames_) : "Waiting", frames_ ? green : dim);
    const std::string sender = frames_ ? last_.sender.data() : "--";
    const std::string station = last_.station[0] ? last_.station.data() : "--";
    const std::string mode = frames_ ? mode_name(last_.mode) : "--";
    const std::string tg = last_.has_talkgroup ? to_string_dec_uint(last_.talkgroup) : "--";
    if (wide) {
        text(8, 246, !frames_ ? "Sender" : last_.is_repeater() ? "Repeater"
                                                               : "Hotspot / node",
             dim);
        text(184, 246, "Mode", dim);
        text(8, 262, sender, fg, 2);
        text(184, 262, mode, fg, 2);
        text(8, 295, "Station", dim);
        text(184, 295, "Report", dim);
        text(8, 311, station, fg, 2);
        text(184, 319, report_text(last_), fg);
        text(8, 344, "Talkgroup", dim);
        text(184, 344, tg, fg);
    } else {
        text(4, 162, !frames_ ? "Sender" : last_.is_repeater() ? "Repeater"
                                                               : "Node",
             dim);
        text(76, 162, sender, fg);
        right(162, mode, fg);
        text(4, 178, "Station", dim);
        text(68, 178, station, fg);
        right(178, report_text(last_), fg);
        text(4, 194, "Talkgroup", dim);
        right(194, tg, fg);
    }

    // Keep these with the last verified frame, separate from the live
    // output carrier status and the local ADC clipping indication above.
    std::string warnings;
    if (last_.input_clipped()) warnings += "  CLIP";
    if (last_.input_off_frequency()) warnings += "  OFF FREQ";
    if (last_.input_too_wide()) warnings += "  WIDE";
    text(left, wide ? 362 : 210, warnings.empty() ? "" : "INPUT" + warnings, Color::red());
}

}  // namespace ui
