// SPDX-License-Identifier: GPL-2.0-or-later
#include "audio_dma.hpp"
#include "audio_output.hpp"
#include "baseband_thread.hpp"
#include "dsp_decimate.hpp"
#include "dsp_demodulate.hpp"
#include "dsp_iir_config.hpp"
#include "event_m4.hpp"
#include "portapack_shared_memory.hpp"
#include "repeater_message.hpp"
#include "repeater_channel.hpp"
#include "repeater_input.hpp"
#include "repeater_monitor.hpp"
#include "repeater_spectrum.hpp"

#include <algorithm>

namespace {

class RepeaterProcessor final : public BasebandProcessor {
   public:
    RepeaterProcessor() {
        // Match Receive > Audio's 16K0 NFM chain for the speaker.
        front_.configure(taps_16k0_decim_0.taps);
        decimator_.configure(taps_16k0_decim_1.taps);
        monitor_filter_.configure(taps_16k0_channel.taps, 2);
        demod_.configure(24'000, 5000);
        audio_output_.configure(false);
        // Keep the measurement path at 48 kHz with its own channel filter.
        meter_filter_.configure(repeater::channel_taps, 1);
        thread_.start();
    }

    void on_message(const Message* message) override {
        if (message->id == Message::ID::RepeaterConfigure) {
            const auto& config = *static_cast<const RepeaterConfigureMessage*>(message);
            squelch_ = config.squelch;
            volume_ = config.volume;
            stream_subaudio_ = config.subaudio;
            requested_ = config.generation;
        } else if (message->id == Message::ID::UpdateSpectrum) {
            // Like SpectrumCollector, work on the event thread. Bound each
            // batch so controls and shutdown are serviced even under load.
            for (unsigned n = 0; n < 8; ++n) {
                auto* block = input_.front();
                if (!block) return;
                if (block->generation == requested_) analyze(*block);
                input_.pop();
            }
            if (input_.front()) EventDispatcher::events_flag(EVT_MASK_SPECTRUM);
        }
    }

    void execute(const buffer_c8_t& buffer) override {
        const auto requested = requested_;
        if (requested == 0) return;
        const uint16_t missed = shared_memory.m4_buffer_missed;
        const buffer_c16_t work{scratch_.data(), scratch_.size()};
        const auto coarse = front_.execute(buffer, work);
        const auto baseband = decimator_.execute(coarse, work);
        const auto channel = monitor_filter_.execute(baseband, {monitor_.data(), monitor_.size()});
        feed_channel_stats(channel);
        if (monitor_generation_ != requested) {
            monitor_generation_ = requested;
            speaker_.reset();
        }
        const auto pcm = demod_.execute(channel, buffer_s16_t{pcm_.data(), pcm_.size()});
        audio_output_.write(speaker_.process(channel.p, pcm.p, squelch_, volume_));
        carrier_ = speaker_.carrier();

        // Never run an FFT, a measurement window or report formatting in
        // the time-critical audio thread. Signal once per group of four.
        input_.push(baseband.p, requested, missed, repeater::adc_clipped(buffer.p, buffer.count));
        if (++batch_ == 4) {
            batch_ = 0;
            EventDispatcher::events_flag(EVT_MASK_SPECTRUM);
        }
    }

   private:
    void restart_subaudio() {
        subaudio_.generation = generation_;
        ++subaudio_.sequence;
        decimation_ = sub_count_ = 0;
    }

    void analyze(repeater::MeterInput::Block& block) {
        if (generation_ != block.generation) {
            generation_ = block.generation;
            analyzer_.reset();
            spectrum_.reset();
            restart_subaudio();
        } else if (block.overflow || block.dma_missed != last_missed_) {
            analyzer_.mark_gap(block.overflow);
            restart_subaudio();
        }
        last_missed_ = block.dma_missed;
        const buffer_c16_t work{block.samples.data(), block.samples.size(), repeater::Analyzer::sample_rate};
        const auto iq = meter_filter_.execute(work, work);
        for (size_t n = 0; n < iq.count; ++n) {
            const float i = iq.p[n].real();
            const float q = iq.p[n].imag();
            const bool active = !analyzer_.settling();
            const bool ready = analyzer_.push(i, q, block.clipped);
            if (stream_subaudio_ && ++decimation_ == repeater::Analyzer::sample_rate / repeater::Analyzer::subaudio_rate) {
                decimation_ = 0;
                subaudio_.samples[sub_count_++] = static_cast<int16_t>(std::clamp(analyzer_.subaudio(), -8191.0f, 8191.0f));
                if (sub_count_ == subaudio_.samples.size()) {
                    sub_count_ = 0;
                    ++subaudio_.sequence;
                    shared_memory.application_queue.push(subaudio_);
                }
            }
            if (active) spectrum_.push(i, q, analyzer_.deviation());
            if (ready) {
                // Number every completed window before either queue can drop it.
                RepeaterReportMessage message{generation_, ++report_id_, block.dma_missed, analyzer_.reading()};
                message.reading.carrier = carrier_;
                spectrum_.finish(message.reading);
                shared_memory.application_queue.push(message);
            }
        }
    }

    static constexpr unsigned sample_rate = 3'072'000;
    volatile uint32_t requested_{};
    volatile bool squelch_{true}, carrier_{};
    volatile uint8_t volume_{};
    uint32_t monitor_generation_{};
    repeater::Monitor speaker_{};
    unsigned batch_{};
    uint32_t generation_{};
    uint32_t report_id_{};
    uint16_t last_missed_{};
    bool stream_subaudio_{};
    unsigned sub_count_{}, decimation_{};
    TailChaserSamplesMessage subaudio_{};
    alignas(4) std::array<complex16_t, 256> scratch_{};
    dsp::decimate::FIRC8xR16x24FS4Decim8 front_{};
    dsp::decimate::FIRC16xR16x32Decim8 decimator_{};
    static_assert(sample_rate / decltype(front_)::decimation_factor / decltype(decimator_)::decimation_factor == repeater::Analyzer::sample_rate);
    static_assert(256 / decltype(decimator_)::decimation_factor == repeater::MeterInput::block_samples);
    dsp::decimate::FIRAndDecimateComplex monitor_filter_{}, meter_filter_{};
    alignas(4) std::array<complex16_t, repeater::Monitor::chunk> monitor_{};
    alignas(4) std::array<int16_t, repeater::Monitor::chunk> pcm_{};
    dsp::demodulate::FM demod_{};
    AudioOutput audio_output_{};
    repeater::MeterInput input_{};
    repeater::Analyzer analyzer_{};
    repeater::Spectrum spectrum_{};
    BasebandThread thread_{sample_rate, this, baseband::Direction::Receive, false};
};

}  // namespace

int main() {
    audio::dma::init_audio_out();
    EventDispatcher dispatcher{std::make_unique<RepeaterProcessor>()};
    dispatcher.run();
    return 0;
}
