// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui_repeater.hpp"

#include "audio.hpp"
#include "baseband_api.hpp"
#include "file_path.hpp"
#include "rtc_time.hpp"
#include "repeater_guidance.hpp"
#include "repeater_log.hpp"
#include "repeater_serial.hpp"
#include "string_format.hpp"

#include <algorithm>
#include <cmath>

using portapack::receiver_model;

namespace ui {
namespace {
using repeater::Status;

using repeater::number;
using repeater::status_text;

std::string percent_over(float value) {
    return value > 0 && value < 0.01f ? "<0.01%" : number(value, 2) + "%";
}
}  // namespace

void RepeaterPanel::reset() {
    reading = {};
    flat_reference_ = deemph_reference_ = 0;
    need_reference_ = false;
    set_dirty();
}

float RepeaterPanel::over_percent() const {
    return limit == 2500 ? reading.over_2500_percent : reading.over_5000_percent;
}

void RepeaterPanel::capture_reference() {
    show_guide = false;
    show_audio = true;
    need_reference_ = reading.status != Status::Valid || reading.test_hz != 1000;
    if (!need_reference_) {
        flat_reference_ = reading.flat_peak;
        deemph_reference_ = reading.deemph_peak;
    }
    set_dirty();
}

void RepeaterPanel::getAccessibilityText(std::string& result) {
    result = status_text(reading.status);
    if (reading.preview.available) result += " 50ms";
    if (reading.status != Status::Settling)
        result += " " + number(reading.rf_dbfs, 1) + " dBFS";
    if (reading.status == Status::Valid) {
        result += " " + number(reading.positive, 0, true) + "/" + number(reading.negative, 0, true) + " Hz ";
        result += repeater::advice(reading, limit).title;
        if (reading.loudness_valid) result += " " + number(reading.lufs, 1) + " LUFS";
        if (reading.ctcss_tenths) result += " CTCSS " + number(reading.ctcss_tenths / 10.0f, 1);
    }
    result += muted ? " Muted" : automatic && !reading.carrier ? " Squelched"
                                                               : " Listening";
}

void RepeaterDisplay::draw_text(Painter& p, int x, int y, const std::string& str, Color color, int zoom) {
    const Point origin = screen_pos();
    const auto bg = Color::black();
    if (text_index_ >= previous_text_.size()) return;
    auto& old = previous_text_[text_index_++];
    if (!full_ && old.x == x && old.color.v == color.v && old.value == str) return;
    const int width = zoom * 8;
    const int end = x + static_cast<int>(str.size()) * width;
    const int old_end = old.x + static_cast<int>(old.value.size()) * width;
    const Style ink{style().font, bg, color};
    const int first = full_ ? x : std::min(x, old.x);
    const int last = full_ ? end : std::max(end, old_end);
    for (int col = first; col < last; col += width) {
        const char before = col >= old.x && col < old_end ? old.value[(col - old.x) / width] : ' ';
        const char after = col >= x && col < end ? str[(col - x) / width] : ' ';
        if (!full_ && before == after && (after == ' ' || old.color.v == color.v)) continue;
        p.draw_char(origin + Point{col, y}, ink, after, zoom);
    }
    old.x = x;
    old.value = str;
    old.color = color;
}

void RepeaterPanel::paint(Painter& p) {
    const Point origin = screen_pos();
    const auto& r = reading;
    const bool valid = r.status == Status::Valid;
    const bool preview = r.preview.available && !show_audio && !log_error && !valid;
    const auto bg = Color::black();
    const auto label = Color::light_grey();
    const auto value = Color::white();
    const auto accent = Color::cyan();
    // A parent repaint clears the LCD behind us. For ordinary reports,
    // redraw only the changed glyphs and the changed portions of bars.
    const bool full = !painted_ || show_audio != painted_audio_ || show_guide != painted_guide_ || (parent() && parent()->dirty());
    if (full) {
        p.fill_rectangle(screen_rect(), bg);
        peak_widths_.fill(0);
        heights_.fill(0);
    }
    painted_ = true;
    painted_audio_ = show_audio;
    painted_guide_ = show_guide;
    text_index_ = 0;
    full_ = full;
    const auto text = [&](int x, int y, const std::string& str, Color color) {
        draw_text(p, x, y, str, color);
    };
    const auto row = [&](int y, const char* name, const std::string& str, Color color) {
        text(4, y, name, label);
        text(236 - static_cast<int>(str.size()) * 8, y, str, color);
    };
    if (wide) {
        paint_large(p, full);
        return;
    }
    std::string status = log_error ? "SD error" : status_text(r.status);
    if (preview) status += " 50ms";
    text(4, 0, status, valid && !log_error ? Color::green() : Color::orange());
    text(136, 0, r.status != Status::Settling ? number(r.rf_dbfs, 1) + " dBFS" : "", label);
    if (full) p.draw_hline(origin + Point{0, 18}, 240, Color::dark_grey());

    if (!show_audio) {
        text(4, 22, "DEVIATION", accent);
        text(104, 22, preview ? "50ms Hz" : "Peak Hz", preview ? Color::orange() : label);
        text(180, 22, "Hold Hz", label);
        const auto peak = [&](unsigned index, int y, const char* name, float current, float held) {
            const float ratio = std::abs(current) / limit;
            const auto color = ratio > 1 ? Color::red() : Color::green();
            text(4, y, name, label);
            text(104, y, (valid || preview) ? number(current, 0, true) : "--", preview ? Color::orange() : color);
            text(180, y, r.valid_windows ? number(held, 0, true) : "--", std::abs(held) > limit ? Color::red() : value);
            const int width = (valid || preview) ? static_cast<int>(std::min(1.25f, ratio) * 184) : 0;
            // The sign stores the over-limit color even when rounding
            // maps both sides of the limit to the same pixel.
            const int bar = ratio > 1 ? -width : width;
            const int previous = peak_widths_[index];
            if (!full && bar == previous) return;
            if (full || (bar < 0) != (previous < 0)) {
                p.fill_rectangle({origin + Point{4, y + 17}, {230, 4}}, Color::dark_grey());
                if (width) p.fill_rectangle({origin + Point{4, y + 17}, {width, 4}}, color);
            } else {
                const int start = std::min(width, std::abs(previous));
                const int length = std::abs(width - std::abs(previous));
                p.fill_rectangle({origin + Point{4 + start, y + 17}, {length, 4}},
                                 width > start ? color : Color::dark_grey());
            }
            p.draw_vline(origin + Point{188, y + 16}, 6, value);
            peak_widths_[index] = bar;
        };
        peak(0, 42, "Positive", preview ? r.preview.positive : r.positive, r.hold_positive);
        peak(1, 66, "Negative", preview ? r.preview.negative : r.negative, r.hold_negative);
        row(90, "RMS deviation", (valid || preview) ? number(preview ? r.preview.rms : r.rms) + " Hz" : "--", preview ? Color::orange() : value);
        row(107, "Time over limit", r.valid_windows ? percent_over(over_percent()) : "--", over_percent() > 0 ? Color::red() : value);
        row(124, "Speech 400 ms", valid && r.loudness_valid ? number(r.lufs, 1) + " LUFS" : "--", accent);
        row(141, "Speech 3 s", valid && r.short_loudness_valid ? number(r.short_lufs, 1) + " LUFS" : "--", accent);
        row(158, "CTCSS", r.ctcss_tenths ? number(r.ctcss_tenths / 10.0f, 1) + " Hz" : "--", value);
        row(175, "CTCSS deviation", r.ctcss_tenths ? number(r.ctcss_peak) + " Hz" : "--", value);
        row(192, "Carrier offset", valid ? number(r.offset, 0, true) + " Hz" : "--", value);
        row(209, "99% bandwidth", valid ? number(r.obw_hz / 1000.0f, 2) + " kHz" : "--", value);
        return;
    }

    text(4, 22, "AUDIO    0 to -60 dB re 5 kHz", accent);
    if (full)
        for (int y : {40, 70, 100}) p.draw_hline(origin + Point{0, y}, 240, Color::dark_grey());
    for (unsigned n = 0; n < heights_.size(); ++n) {
        const int height = valid ? std::max(0, 60 - r.spectrum[n]) : 0;
        const int previous = heights_[n];
        const int x = 3 * n;
        if (height > previous)
            p.fill_rectangle({origin + Point{x, 100 - height}, {2, height - previous}}, accent);
        if (height < previous) {
            p.fill_rectangle({origin + Point{x, 100 - previous}, {2, previous - height}}, bg);
            for (int line : {30, 60})
                if (height < line && previous >= line) p.draw_hline(origin + Point{x, 100 - line}, 2, Color::dark_grey());
        }
        heights_[n] = height;
    }
    text(0, 102, "0      1k      2k      3k   Hz", label);
    row(120, "Test tone", r.test_hz ? number(r.test_hz) + " Hz" : "--", value);
    row(138, "SINAD", r.test_hz ? (r.sinad_db >= 49.99f ? ">=50 dB" : number(r.sinad_db, 1) + " dB") : "--", value);
    row(156, "THD+N", r.test_hz ? (r.sinad_db >= 49.99f ? "<=0.32 %" : number(r.thdn_percent, 2) + " %") : "--", value);
    if (need_reference_ || !flat_reference_) {
        row(174, "Flat peak", r.test_hz ? number(r.flat_peak) + " Hz" : "--", value);
        row(192, "De-emph peak", r.test_hz ? number(r.deemph_peak) + " Hz" : "--", value);
        text(4, 210, "Apply 1 kHz, press Ref 1k", Color::yellow());
    } else {
        const auto response = [](float measured, float reference) {
            return measured > 0 ? number(20 * std::log10(measured / reference), 1, true) + " dB" : "--";
        };
        row(174, "Flat vs 1 kHz", response(r.flat_peak, flat_reference_), accent);
        row(192, "De-emph vs 1k", response(r.deemph_peak, deemph_reference_), accent);
        text(4, 210, "Ref 1 kHz   " + number(flat_reference_) + " Hz peak", label);
    }
}

void RepeaterPanel::paint_large(Painter& p, bool full) {
    using repeater::Grade;
    const auto& r = reading;
    const bool valid = r.status == Status::Valid;
    const bool preview = r.preview.available && !valid && !show_audio && !log_error;
    const bool history = r.valid_windows != 0;
    const auto origin = screen_pos();
    const auto fg = Color::white();
    const auto dim = Color::light_grey();
    const auto grid = Color::dark_grey();
    const auto cyan = Color::cyan();
    const auto green = Color::green();
    const auto amber = Color::orange();
    const auto red = Color::red();
    const auto text = [&](int x, int y, const std::string& str, Color color) {
        draw_text(p, x, y, str, color);
    };
    const auto right = [&](int y, const std::string& str, Color color) {
        text(312 - static_cast<int>(str.size()) * 8, y, str, color);
    };
    const auto line = [&](int y) {
        if (full) p.draw_hline(origin + Point{8, y}, 304, grid);
    };
    if (show_guide) {
        if (!full) return;
        text(8, 2, "Repeater Analyzer   /   Quick check", cyan);
        line(22);
        text(8, 27, "1  Tune to the repeater output.", fg);
        text(8, 45, "   Set Lim to its allowed deviation.", dim);
        text(8, 66, "2  Reset. Use a known input level.", fg);
        text(8, 84, "   Speak normally, then loudly.", dim);
        text(8, 102, "   Check several seconds of audio.", dim);
        text(8, 124, "3  Check HOLD on both sides.", fg);
        text(8, 143, "   OVER LIMIT    Reduce TX peaks.", red);
        text(8, 162, "   NEAR LIMIT    Keep gain steady.", amber);
        text(8, 181, "   IN RANGE      Check loud voices.", green);
        text(8, 200, "   UNDERUSED     Check input first.", Color::yellow());
        text(8, 221, "If input is correct, adjust TX audio", fg);
        text(8, 239, "in small steps. Reset and retest.", fg);
        line(261);
        text(8, 266, "FM peaks include the CTCSS tone.", cyan);
        text(8, 284, "CEIL   20 ms frames at -1 dBFS or up", dim);
        text(8, 302, "CLIP   Samples at -0.21 dBFS or up", dim);
        text(8, 320, "Both use recovered audio, 5 kHz FS.", dim);
        text(8, 342, "SQ Auto mutes hiss between calls.", fg);
        text(8, 360, "Tap the meter for the volume dial.", fg);
        return;
    }

    const auto advice = repeater::advice(r, limit);
    const auto status = advice.grade == Grade::Over || advice.grade == Grade::Fault ? red
                        : advice.grade == Grade::Good                               ? green
                        : advice.grade == Grade::Near                               ? amber
                        : advice.grade == Grade::Low                                ? Color::yellow()
                                                                                    : cyan;
    if (full || status_color_ != status.v) {
        p.fill_rectangle({origin + Point{0, 2}, {4, 34}}, status);
        status_color_ = status.v;
    }
    text(8, 2, advice.title, status);
    std::string monitor = muted ? "MUTE" : automatic ? (r.carrier ? "RX" : "QUIET")
                                                     : "OPEN";
    if (r.status != Status::Settling) monitor += " " + number(r.rf_dbfs, 1) + " dBFS";
    right(2, monitor, dim);
    text(8, 21, log_error ? "SD error. CSV logging stopped." : advice.action, log_error ? red : fg);
    line(40);

    // Every segment has a fixed position. Unchanged segments cost no LCD writes.
    const auto meter = [&](unsigned id, int x, int y, int count, float fraction, Color color,
                           int marker = -1, Color mark = Color::white()) {
        const int length = static_cast<int>(count * std::clamp(fraction, 0.0f, 1.0f) + 0.5f);
        for (int n = 0; n < count; ++n) {
            const auto ink = n == marker ? mark : n < length ? color
                                                             : grid;
            auto& previous = segments_[id][n];
            if (full || previous != ink.v) {
                p.fill_rectangle({origin + Point{x + n * 8, y}, {7, 8}}, ink);
                previous = ink.v;
            }
        }
    };
    const auto spectrum = [&](int top, int height) {
        const int bottom = top + height;
        for (unsigned n = 0; n < heights_.size(); ++n) {
            const int h = valid ? std::max(0, 60 - r.spectrum[n]) * height / 60 : 0;
            const int old = heights_[n];
            const int x = 4 * n + 1;
            if (h != old) {
                p.fill_rectangle({origin + Point{x, bottom - std::max(h, old)}, {3, std::abs(h - old)}},
                                 h > old ? cyan : Color::black());
                heights_[n] = h;
            }
        }
        if (full) p.draw_hline(origin + Point{0, bottom}, 320, grid);
        text(0, bottom + 2, "0         1k         2k        3k    Hz", dim);
    };
    const auto counters = [&](int y) {
        text(8, y, "CEIL  " + to_string_dec_uint(r.ceiling_frames), r.ceiling_frames ? amber : dim);
        right(y, "CLIP  " + to_string_dec_uint(r.clip_samples), r.clip_samples ? red : dim);
    };
    if (show_audio) {
        text(8, 45, "SPECTRUM", cyan);
        right(45, "0 to -60 dB re 5 kHz", dim);
        spectrum(66, 122);
        const auto row = [&](int y, const char* label, const std::string& reading) {
            text(8, y, label, dim);
            right(y, reading, fg);
        };
        row(212, "Test tone", r.test_hz ? number(r.test_hz) + " Hz" : "--");
        row(231, "SINAD", r.test_hz ? (r.sinad_db >= 49.99f ? ">=50 dB" : number(r.sinad_db, 1) + " dB") : "--");
        row(250, "THD+N", r.test_hz ? (r.sinad_db >= 49.99f ? "<=0.32 %" : number(r.thdn_percent, 2) + " %") : "--");
        line(270);
        if (need_reference_ || !flat_reference_) {
            row(274, "Flat peak", r.test_hz ? number(r.flat_peak) + " Hz" : "--");
            row(293, "De-emphasized peak", r.test_hz ? number(r.deemph_peak) + " Hz" : "--");
            text(8, 313, "Apply 1 kHz, then press Ref 1k.", Color::yellow());
        } else {
            const auto response = [](float measured, float reference) {
                return measured > 0 ? number(20 * std::log10(measured / reference), 1, true) + " dB" : "--";
            };
            row(274, "Flat vs 1 kHz", response(r.flat_peak, flat_reference_));
            row(293, "De-emph vs 1 kHz", response(r.deemph_peak, deemph_reference_));
            text(8, 313, "1 kHz reference   " + number(flat_reference_) + " Hz peak", cyan);
        }
        line(333);
        counters(338);
        text(8, 358, "20 ms frames", dim);
        right(358, "Samples", dim);
        return;
    }

    const float positive = preview ? r.preview.positive : r.positive;
    const float negative = preview ? r.preview.negative : r.negative;
    const auto usage = [&](float peak) {
        const float percent = 100 * peak / limit;
        if (peak > limit && percent < 100.5f) return std::string{">100%"};
        return number(percent) + "%";
    };
    const auto level_color = [&](float peak) {
        if (peak > limit) return red;
        if (peak >= limit * 0.89125094f) return amber;
        return advice.grade == Grade::Low ? Color::yellow() : green;
    };
    const float now = std::max(positive, -negative);
    const float held = std::max(r.hold_positive, -r.hold_negative);
    text(8, 44, "FM DEVIATION", cyan);
    text(128, 44, (preview ? "50ms " : "NOW ") + (valid || preview ? usage(now) : "--"), preview ? amber : valid ? level_color(now)
                                                                                                                 : dim);
    right(44, "HOLD " + (history ? usage(held) : "--"), history ? level_color(held) : dim);
    const auto peak = [&](unsigned id, int y, const char* name, float current, float hold) {
        const auto color = preview ? amber : level_color(std::abs(current));
        text(8, y, name, dim);
        text(48, y, valid || preview ? number(current, 0, true) + " Hz" : "--", valid || preview ? color : dim);
        right(y, history ? "HOLD " + number(hold, 0, true) + " Hz" : "HOLD --", std::abs(hold) > limit ? red : fg);
        // 30 segments to the white limit tick, another eight for overshoot.
        const int marker = history ? std::clamp(static_cast<int>(std::abs(hold) * 30 / limit), 0, 37) : -1;
        meter(id, 8, y + 18, 38, valid || preview ? std::abs(current) * 30 / (limit * 38) : 0,
              color, marker, std::abs(hold) > limit ? red : fg);
        if (full) p.draw_vline(origin + Point{247, y + 16}, 12, fg);
    };
    peak(0, 63, "POS", positive, r.hold_positive);
    peak(1, 94, "NEG", negative, r.hold_negative);
    text(8, 124, "RMS   " + (valid || preview ? number(preview ? r.preview.rms : r.rms) + " Hz" : "--"), preview ? amber : fg);
    right(124, std::string{"OVER  "} + (history ? percent_over(over_percent()) : "--"), over_percent() > 0 ? red : dim);
    text(8, 143, "CTCSS " + (r.ctcss_tenths ? number(r.ctcss_tenths / 10.0f, 1) + " Hz" : "--"), fg);
    right(143, "TONE  " + (r.ctcss_tenths ? number(r.ctcss_peak) + " Hz" : "--"), dim);
    text(8, 162, "OFFS  " + (valid ? number(r.offset, 0, true) + " Hz" : "--"), fg);
    right(162, "BW99  " + (valid ? number(r.obw_hz / 1000, 2) + " kHz" : "--"), dim);
    line(181);

    text(8, 185, "AUDIO dBFS", cyan);
    text(120, 185, "AVG " + (history ? number(r.audio_avg_db, 1) : "--"), dim);
    right(185, "HOLD " + (history ? number(r.audio_hold_db, 1) : "--"), dim);
    const auto audio_level = [&](unsigned id, int y, const char* name, float db, bool available) {
        const bool loudness = id >= 4;
        const auto color = loudness ? cyan : db >= -0.205999f ? red
                                         : db >= -1           ? amber
                                                              : green;
        text(8, y, name, dim);
        meter(id, 64, y + 4, loudness ? 18 : 23, available ? (db + 60) / 60 : 0, color);
        right(y, (available ? number(db, 1) : "--") + (loudness ? " LUFS" : ""), available ? color : dim);
    };
    audio_level(2, 204, "RMS", r.audio_rms_db, valid);
    audio_level(3, 222, "PEAK", r.audio_peak_db, valid);
    counters(241);
    audio_level(4, 261, "400ms", r.lufs, valid && r.loudness_valid);
    audio_level(5, 279, "3 s", r.short_lufs, valid && r.short_loudness_valid);
    line(298);
    text(8, 301, "AUDIO SPECTRUM", cyan);
    right(301, "0 to -60 dB", dim);
    spectrum(319, 40);
}

RepeaterRxView::RepeaterRxView(NavigationView& nav, bool subaudio)
    : subaudio_{subaudio}, frequency_{{0, 0}, nav} {
    add_children({&labels_, &frequency_, &amp_, &lna_, &vga_});
    if (!subaudio_) add_child(&limit_);
    add_children({&step_, &monitor_, &volume_, &channel_});
    if (screen_width >= 320 && screen_height >= 480) {
        channel_.set_parent_rect({0, 39, 320, 4});
        const auto label = Color::light_grey();
        labels_.set_labels({
            {{88, 1}, "MHz", label},
            {{128, 1}, "A", label},
            {{168, 1}, "LNA", label},
            {{240, 1}, "VGA", label},
            {{8, 21}, subaudio_ ? "NFM" : "Lim", label},
            {{88, 21}, "Step", label},
            {{184, 21}, "SQ", label},
            {{256, 21}, "Vol", label},
        });
        frequency_.set_parent_rect({8, 1, 80, 16});
        amp_.set_parent_rect({144, 1, 8, 16});
        lna_.set_parent_rect({200, 1, 16, 16});
        vga_.set_parent_rect({272, 1, 16, 16});
        limit_.set_parent_rect({40, 21, 32, 16});
        step_.set_parent_rect({128, 21, 40, 16});
        monitor_.set_parent_rect({208, 21, 32, 16});
        volume_.set_parent_rect({296, 21, 16, 16});
    }

    // Keep the Fs/4 tuning offset. Our image configures NFM playback itself.
    auto& rx = receiver_model.settings();
    rx.mode = ReceiverModel::Mode::Capture;
    rx.sampling_rate = 3'072'000;
    rx.baseband_bandwidth = 1'750'000;
    step_.set_by_value(settings_.loaded() ? receiver_model.frequency_step() : 12500);
    step_.on_change = [this](size_t, int32_t step) {
        frequency_.set_step(step);
        receiver_model.set_frequency_step(step);
    };
    step_.on_change(step_.selected_index(), step_.selected_index_value());
    monitor_.set_by_value(Auto);
    monitor_.on_change = [this](size_t, int32_t mode) {
        configure_monitor();
        if (mode == Mute)
            audio::output::mute();
        else
            audio::output::unmute();
    };
    volume_.on_change = [this](int32_t v) {
        receiver_model.set_normalized_headphone_volume(v);
        configure_monitor();
    };
    frequency_.updated = [this](rf::Frequency) { restart(); };
    amp_.on_change = [this](int32_t v) {
        receiver_model.set_rf_amp(v);
        restart();
    };
    lna_.on_change = [this](int32_t v) {
        receiver_model.set_lna(v);
        restart();
    };
    vga_.on_change = [this](int32_t v) {
        receiver_model.set_vga(v);
        restart();
    };
}

void RepeaterRxView::start(RepeaterDisplay& display) {
    display_ = &display;
    baseband::run_image(portapack::spi_flash::image_tag_repeater);
    receiver_model.enable();
    audio::set_rate(audio::Rate::Hz_24000);
    // Open squelch can be loud. Limit the initial codec gain without
    // overwriting the user's saved Mayhem volume until they turn the dial.
    constexpr int startup_max = 70;
    if (volume_.value() > startup_max) {
        volume_.set_value(startup_max, false);
        audio::headphone::set_volume(audio::headphone::volume_range().max + volume_t::decibel(startup_max - 99));
    }
    restart();
    audio::output::start();
}

bool RepeaterRxView::on_encoder(EncoderEvent delta) {
    // Editable fields consume their own turns. A button passes them here.
    volume_.focus();
    return volume_.on_encoder(delta);
}

bool RepeaterRxView::on_touch(TouchEvent event) {
    // Children get first refusal. The meter and the Vol label provide
    // a large target for returning the dial to volume after tuning.
    if (event.type == TouchEvent::Type::Start) volume_.focus();
    return true;
}

RepeaterRxView::~RepeaterRxView() {
    audio::output::stop();
    receiver_model.disable();
    baseband::shutdown();
}

void RepeaterRxView::restart() {
    display_->reset();
    ++generation_;
    configure_monitor();
}

void RepeaterRxView::configure_monitor() {
    const auto mode = monitor_.selected_index_value();
    display_->automatic = mode == Auto;
    display_->muted = mode == Mute;
    display_->set_dirty();
    if (generation_) baseband::set_repeater_config(generation_, display_->automatic, volume_.value(), subaudio_);
}

RepeaterView::RepeaterView(NavigationView& nav)
    : RepeaterRxView{nav, false} {
    add_children({&panel_, &page_, &reset_, &log_, &reference_});
    if (screen_width >= 320 && screen_height >= 480) {
        panel_.wide = true;
        panel_.set_parent_rect({0, 44, 320, 380});
        page_.set_parent_rect({0, 424, 64, 40});
        reset_.set_parent_rect({64, 424, 64, 40});
        log_.set_parent_rect({128, 424, 64, 40});
        reference_.set_parent_rect({192, 424, 64, 40});
        add_child(&guide_);
    }

    panel_.limit = limit_hz_ == 5000 ? 5000 : 2500;
    limit_.set_by_value(panel_.limit);
    limit_.on_change = [this](size_t, int32_t limit) {
        limit_hz_ = panel_.limit = limit;
        panel_.set_dirty();
    };
    page_.on_select = [this](Button&) {
        panel_.show_guide = false;
        guide_.set_text("Guide");
        panel_.show_audio = !panel_.show_audio;
        page_.set_text(panel_.show_audio ? "Meter" : "Audio");
        panel_.set_dirty();
    };
    reset_.on_select = [this](Button&) { restart(); };
    log_.on_select = [this](Button&) { toggle_log(); };
    reference_.on_select = [this](Button&) {
        panel_.capture_reference();
        guide_.set_text("Guide");
        page_.set_text("Meter");
    };
    guide_.on_select = [this](Button&) {
        panel_.show_guide = !panel_.show_guide;
        guide_.set_text(panel_.show_guide ? "Back" : "Guide");
        panel_.set_dirty();
    };

    start(panel_);
    repeater::serial_app_open(true);
}

RepeaterView::~RepeaterView() {
    repeater::serial_app_open(false);
}

void RepeaterView::on_reading(const RepeaterReportMessage& message) {
    if (file_ || repeater::serial_logging()) log_reading(message);
}

void RepeaterView::stop_log(bool error) {
    file_.reset();
    log_.set_text("CSV");
    panel_.log_error = error;
    panel_.set_dirty();
}

void RepeaterView::toggle_log() {
    if (file_) {
        stop_log(false);
        return;
    }
    if (ensure_directory(logs_dir).code()) {
        stop_log(true);
        return;
    }
    const auto path = next_filename_matching_pattern(logs_dir / u"RPT_????.CSV");
    file_ = std::make_unique<File>();
    if (path.empty() || file_->create(path) || file_->write_line(repeater::csv_header) || file_->sync()) {
        stop_log(true);
        return;
    }
    panel_.log_error = false;
    panel_.set_dirty();
    log_.set_text("Stop");
}

void RepeaterView::log_reading(const RepeaterReportMessage& message) {
    repeater::LogRecord record{};
    record.timestamp = rtc_time::now();
    record.uptime_ms = chTimeNow();
    record.session = generation_;
    record.report_id = message.report_id;
    record.m4_missed = message.missed;
    record.frequency_hz = receiver_model.target_frequency();
    record.amp = receiver_model.rf_amp();
    record.lna = receiver_model.lna();
    record.vga = receiver_model.vga();
    record.limit_hz = panel_.limit;
    record.step_hz = step_.selected_index_value();
    record.volume = volume_.value();
    record.automatic = panel_.automatic;
    record.muted = panel_.muted;
    record.ref_flat = panel_.flat_reference();
    record.ref_deemph = panel_.deemph_reference();
    record.reading = message.reading;
    repeater::serial_publish(record);
    if (file_ && (file_->write_line(repeater::csv_row(record, false)) || file_->sync()))
        stop_log(true);
}

}  // namespace ui
