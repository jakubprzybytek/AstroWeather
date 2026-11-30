#pragma once

// Keeps a flood of USB interrupts from hanging the host.
//
// Plugged into a PC that is switched off, the USB peripheral raises its
// interrupt tens of thousands of times a second. The interrupt has priority
// 1, above the HAL tick, the display refresh and every task, so the host
// hangs with both boot LEDs lit (Debug/BootProgress.hpp). The guard counts
// USB interrupts between two HAL ticks (TIM1, priority 3, every 1 ms):
// normal traffic gives at most a few tens, a flood starves the tick. Past
// kMaxPerTick the USB interrupt is switched off; a timer switches it on again
// every kRetryMs, so USB comes back once the PC is on. The first pause and
// the end of a flood are logged by report(), from a task with the stack for
// it: the timer task's is too small. See Docs/Architecture.md#usb-interrupt-flood.

#ifdef __cplusplus
#include <cstdint>

#include "cmsis_os2.h"
extern "C" {
#else
#include <stdint.h>
#endif

// From the USB interrupt handler, before the HAL. Returns 1 when the guard
// has just switched the interrupt off: skip the HAL then.
int UsbFloodGuard_Interrupt(uint32_t istr);

// From HAL_TIM_PeriodElapsedCallback() for TIM1, the HAL tick.
void UsbFloodGuard_Tick(void);

#ifdef __cplusplus
}

namespace UsbFloodGuard {

constexpr uint32_t kMaxPerTick = 200U;
constexpr uint32_t kRetryMs = 1000U;
// How long the device stays off the bus when a flood ends.
constexpr uint32_t kReconnectMs = 20U;

// Before the scheduler starts: creates the retry timer. reportFlag is set on
// reportTo when there is something to log; that task then calls report().
void start(osThreadId_t reportTo, uint32_t reportFlag);

// Logs the start or the end of a flood; at the end, also takes the device
// off the bus for kReconnectMs, so the PC enumerates it again. From the task
// given to start().
void report();

// The counting, without the hardware.
class Detector {
public:
    // True when this interrupt is one too many since the last tick.
    bool interrupt()
    {
        ++sinceTick_;
        return sinceTick_ > kMaxPerTick;
    }

    void tick() { sinceTick_ = 0U; }

private:
    uint32_t sinceTick_ = 0U;
};

} // namespace UsbFloodGuard

#endif
