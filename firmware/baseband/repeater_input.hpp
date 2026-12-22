// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "dsp_types.hpp"

#include <algorithm>
#include <array>
#include <atomic>

namespace repeater {

// Single producer (high-priority NFM audio) and single consumer (M4 event
// thread). A full queue must never stall playback or hide a gap in the IQ.
class MeterInput {
   public:
    static constexpr unsigned block_samples = 32;
    static constexpr unsigned capacity = 128;  // 85 ms at 48 kHz
    struct Block {
        std::array<complex16_t, block_samples> samples{};
        uint32_t generation{};
        uint16_t dma_missed{};
        bool clipped{}, overflow{};
    };

    bool push(const complex16_t* samples, uint32_t generation, uint16_t missed, bool clipped) {
        const auto w = write_.load(std::memory_order_relaxed);
        if (w - read_.load(std::memory_order_acquire) == capacity) {
            overflow_ = true;
            return false;
        }
        auto& b = blocks_[w % capacity];
        std::copy_n(samples, block_samples, b.samples.begin());
        b.generation = generation;
        b.dma_missed = missed;
        b.clipped = clipped;
        b.overflow = overflow_;
        overflow_ = false;
        write_.store(w + 1, std::memory_order_release);
        return true;
    }

    Block* front() {
        const auto r = read_.load(std::memory_order_relaxed);
        if (r == write_.load(std::memory_order_acquire)) return nullptr;
        return &blocks_[r % capacity];
    }

    // Only the consumer may release the current block, after its last read.
    void pop() {
        read_.store(read_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
    }

   private:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::array<Block, capacity> blocks_{};
    std::atomic<uint32_t> read_{0}, write_{0};
    bool overflow_{};
};

}  // namespace repeater
