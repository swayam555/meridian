// Injected time source. No library reads a wall clock except through a Clock.
#pragma once
#include "meridian/core/types.hpp"

namespace meridian::core {

class Clock {
  public:
    virtual ~Clock() = default;
    [[nodiscard]] virtual Ts now() const noexcept = 0;
};

// Simulated time, advanced by the owner. Not thread-safe.
class ManualClock final : public Clock {
  public:
    explicit ManualClock(Ts start = 0) noexcept : t_(start) {}
    [[nodiscard]] Ts now() const noexcept override { return t_; }
    void set(Ts t) noexcept { t_ = t; }
    void advance(Ts dt) noexcept { t_ += dt; }

  private:
    Ts t_;
};

}  // namespace meridian::core
