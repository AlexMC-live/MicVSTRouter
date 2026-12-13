#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

namespace mvr
{

// Телеметрия уровней сигнала (аудиопоток -> GUI)
struct MeterTelemetry
{
    float inputPeak  = 0.0f;
    float outputPeak = 0.0f;
    bool clipped     = false;
};

// Lock-free очередь «один пишет, один читает» (SPSC) поверх juce::AbstractFifo.
// Память выделяется один раз, push/pop не блокируются и не аллоцируют.
template <typename T, int Capacity>
class LockFreeQueue
{
public:
    LockFreeQueue() : fifo(Capacity) {}

    bool push(const T& item) noexcept
    {
        auto scope = fifo.write(1);
        if (scope.blockSize1 > 0)
        {
            buffer[static_cast<size_t>(scope.startIndex1)] = item;
            return true;
        }
        return false;
    }

    bool pop(T& item) noexcept
    {
        auto scope = fifo.read(1);
        if (scope.blockSize1 > 0)
        {
            item = buffer[static_cast<size_t>(scope.startIndex1)];
            return true;
        }
        return false;
    }

private:
    juce::AbstractFifo fifo;
    std::array<T, static_cast<size_t>(Capacity)> buffer {};
};

} // namespace mvr
