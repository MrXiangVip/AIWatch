#pragma once
#include <limits>
#include <cstdint>

namespace aiwatch {
// Hardware-independent boundary, implemented by the platform display.
class DisplayControl {
public:
    static constexpr unsigned int WaitForever = std::numeric_limits<unsigned int>::max();
    virtual ~DisplayControl() = default;
    virtual bool lock(unsigned int timeout_ms) = 0;
    virtual void unlock() = 0;
    virtual void notifyActivity() = 0;
    virtual void setDimmed(bool dimmed) = 0;
    virtual bool isDimmed() const = 0;
    // Optional diagnostics; measured from input dequeue through handler completion.
    virtual void recordInputDuration(std::uint32_t) {}
};
} // namespace aiwatch
