// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ui_repeater.hpp"
#include "tailchaser_decoder.hpp"

namespace ui {

class TailChaserPanel : public RepeaterDisplay {
   public:
    void reset() override;
    void clear_text();
    void samples(const TailChaserSamplesMessage& block);
    void paint(Painter& painter) override;
    void getAccessibilityText(std::string& result) override;

   private:
    std::string tone() const;
    std::string status() const;
    void spectrum(Painter& painter, int top, int height, bool subaudio);

    tailchaser::Decoder decoder_{};
    tailchaser::Frame last_{};
    uint32_t sequence_{}, frames_{};
    std::array<uint8_t, 80> sub_heights_{}, audio_heights_{};
};

class TailChaserView : public RepeaterRxView {
   public:
    explicit TailChaserView(NavigationView& nav);
    std::string title() const override { return "TailChaser"; }

   private:
    TailChaserPanel panel_{};
    Button clear_{{0, 268, 240, 32}, "Clear decoded text"};
    MessageHandlerRegistration on_samples_{
        Message::ID::TailChaserSamples, [this](const Message* m) {
            const auto& block = *static_cast<const TailChaserSamplesMessage*>(m);
            if (block.generation == generation_) panel_.samples(block);
        }};
};

}  // namespace ui
