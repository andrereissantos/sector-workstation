#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <cstddef>

namespace sector {

// Lock-free single-producer single-consumer (SPSC) ring buffer backed by juce::AbstractFifo.
// Safe to push from a control/MIDI/UI thread and pop from the real-time audio thread with zero locks or allocations.
template <typename T, int Capacity>
class LockFreeFifo {
public:
    LockFreeFifo() noexcept : fifo_(Capacity) {}

    void reset() noexcept {
        fifo_.reset();
    }

    bool push(const T& item) noexcept {
        const auto scope = fifo_.write(1);
        if (scope.blockSize1 > 0) {
            buffer_[static_cast<size_t>(scope.startIndex1)] = item;
            return true;
        }
        return false;
    }

    bool pop(T& outItem) noexcept {
        const auto scope = fifo_.read(1);
        if (scope.blockSize1 > 0) {
            outItem = buffer_[static_cast<size_t>(scope.startIndex1)];
            return true;
        }
        return false;
    }

    int getNumReady() const noexcept {
        return fifo_.getNumReady();
    }

private:
    juce::AbstractFifo fifo_;
    std::array<T, static_cast<size_t>(Capacity)> buffer_{};
};

} // namespace sector
