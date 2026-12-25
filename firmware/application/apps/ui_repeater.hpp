// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "app_settings.hpp"
#include "event_m0.hpp"
#include "radio_state.hpp"
#include "repeater_message.hpp"
#include "ui_channel.hpp"
#include "ui_freq_field.hpp"
#include "ui_navigation.hpp"

namespace ui {

// The analyzer and data receiver share the same tuning and monitor path.
// Both update the LCD incrementally to keep redraw noise out of the speaker.
class RepeaterDisplay : public Widget {
   public:
    RepeaterDisplay() : Widget{{0, 40, 240, 228}} {}
    void on_show() override { painted_ = false; }
    virtual void reset() = 0;
    repeater::Measurement reading{};
    bool wide{}, automatic{true}, muted{};

   protected:
    bool painted_{};
    void draw_text(Painter& p, int x, int y, const std::string& str, Color color, int zoom = 1);
    size_t text_index_{};
    bool full_{};
    // Retain just the visible values. There is no LCD framebuffer.
    struct TextRun {
        std::string value{};
        int x{};
        Color color{};
    };
    std::array<TextRun, 48> previous_text_{};
};

class RepeaterPanel : public RepeaterDisplay {
   public:
    void paint(Painter& painter) override;
    void getAccessibilityText(std::string& result) override;
    void reset() override;
    void capture_reference();
    float flat_reference() const { return need_reference_ ? 0 : flat_reference_; }
    float deemph_reference() const { return need_reference_ ? 0 : deemph_reference_; }
    float over_percent() const;
    uint32_t limit{2500};
    bool show_audio{}, show_guide{}, log_error{};

   private:
    void paint_large(Painter& p, bool full);
    std::array<std::array<uint16_t, 38>, 6> segments_{};
    uint16_t status_color_{};
    std::array<int, 2> peak_widths_{};
    std::array<uint8_t, 80> heights_{};
    bool painted_audio_{}, painted_guide_{};
    float flat_reference_{}, deemph_reference_{};
    bool need_reference_{};
};

class RepeaterRxView : public View {
   public:
    RepeaterRxView(const RepeaterRxView&) = delete;
    RepeaterRxView& operator=(const RepeaterRxView&) = delete;
    ~RepeaterRxView();
    void focus() override { volume_.focus(); }
    bool on_encoder(EncoderEvent delta) override;
    bool on_touch(TouchEvent event) override;

   protected:
    RepeaterRxView(NavigationView& nav, bool subaudio);
    void start(RepeaterDisplay& display);
    void restart();
    virtual void on_reading(const RepeaterReportMessage&) {}

    const bool subaudio_;
    uint32_t generation_{};
    uint32_t limit_hz_{2500};
    RxRadioState radio_{438'800'000, 1'750'000, 3'072'000, ReceiverModel::Mode::Capture};
    // Both views follow the same repeater when switching between them.
    app_settings::SettingsManager settings_{"rx_repeater", app_settings::Mode::RX, {{"limit_hz"sv, &limit_hz_}}};
    RxFrequencyField frequency_;
    RFAmpField amp_{{14 * 8, 0}};
    LNAGainField lna_{{20 * 8, 0}};
    VGAGainField vga_{{27 * 8, 0}};
    Labels labels_{
        {{12 * 8, 0}, "A", Color::light_grey()},
        {{17 * 8, 0}, "LNA", Color::light_grey()},
        {{24 * 8, 0}, "VGA", Color::light_grey()},
        {{0, 18}, subaudio_ ? "NFM" : "Lim", Color::light_grey()},
        {{9 * 8, 18}, "Step", Color::light_grey()},
        {{25 * 8, 18}, "Vol", Color::light_grey()},
    };
    OptionsField limit_{{4 * 8, 18}, 4, {{"2.5k", 2500}, {"5.0k", 5000}}};
    OptionsField step_{{14 * 8, 18}, 5, {{"12.5k", 12500}, {"25k", 25000}, {"6.25k", 6250}, {"5k", 5000}, {"1k", 1000}}};
    enum MonitorMode { Open,
                       Auto,
                       Mute };
    OptionsField monitor_{{20 * 8, 18}, 4, {{"Open", Open}, {"Auto", Auto}, {"Mute", Mute}}};
    AudioVolumeField volume_{{28 * 8, 18}};
    Channel channel_{{0, 35, 240, 4}};

   private:
    void configure_monitor();
    RepeaterDisplay* display_{};
    MessageHandlerRegistration on_report_{
        Message::ID::RepeaterReport, [this](const Message* m) {
            const auto& report = *static_cast<const RepeaterReportMessage*>(m);
            if (report.generation != generation_) return;
            display_->reading = report.reading;
            display_->set_dirty();
            on_reading(report);
        }};
    MessageHandlerRegistration on_frequency_{
        Message::ID::FreqChangeCommand, [this](const Message* m) {
            frequency_.set_value(static_cast<const FreqChangeCommandMessage*>(m)->freq);
        }};
};

class RepeaterView : public RepeaterRxView {
   public:
    explicit RepeaterView(NavigationView& nav);
    ~RepeaterView();
    std::string title() const override { return "Repeater"; }

   private:
    void on_reading(const RepeaterReportMessage& message) override;
    void toggle_log();
    void stop_log(bool error);
    void log_reading(const RepeaterReportMessage& message);
    RepeaterPanel panel_{};
    std::unique_ptr<File> file_{};
    Button page_{{0, 268, 60, 32}, "Audio"};
    Button reset_{{60, 268, 60, 32}, "Reset"};
    Button log_{{120, 268, 60, 32}, "CSV"};
    Button reference_{{180, 268, 60, 32}, "Ref 1k"};
    Button guide_{{256, 424, 64, 40}, "Guide"};
};

}  // namespace ui
