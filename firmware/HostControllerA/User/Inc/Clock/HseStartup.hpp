#pragma once

// How long the 24 MHz crystal (HSE) took to start at this boot.
//
// HseStartup_Measure() runs in main() before SystemClock_Config(), still on
// the HSI16 the MCU resets to. It turns the HSE on and times it to HSERDY
// on the HAL tick (TIM1, 1 MHz counter), so SystemClock_Config() then finds
// it ready. It waits as long as it takes: the HAL alone gives up after
// HSE_STARTUP_TIMEOUT (100 ms) and Error_Handler() hangs with no sign. From
// kLateUs on, LED_1 and LED_2 blink together at 5 Hz until the crystal is
// ready; a board that never gets past that has a crystal that does not start.
// See Docs/RTC.md#crystal-start-up.

#ifdef __cplusplus
#include <cstddef>
#include <cstdint>
#include <cstdio>
extern "C" {
#else
#include <stdint.h>
#endif

// From main.c, USER CODE Init, once, before SystemClock_Config().
void HseStartup_Measure(void);

#ifdef __cplusplus
}

namespace HseStartup {

// HSE_STARTUP_TIMEOUT in stm32g0xx_hal_conf.h: a start this slow would have
// hung the board before the measurement was added.
constexpr uint32_t kLateUs = 100000U;
constexpr uint32_t kBlinkHalfPeriodUs = 100000U;

// The start-up time measured at this boot, in microseconds.
uint32_t microseconds();

inline bool late(uint32_t us) { return us >= kLateUs; }

// For NumericDisplay::setText() on the boot screen: "H" and the time in ms,
// as precise as three positions allow: "H2.45", "H12.3", "H123", and "H---"
// from 1 s on.
inline void formatDisplay(uint32_t us, char* out, std::size_t size)
{
    const unsigned long ms = us / 1000UL;
    if (us < 10000UL) {
        std::snprintf(out, size, "H%lu.%02lu", ms, (us % 1000UL) / 10UL);
    } else if (us < 100000UL) {
        std::snprintf(out, size, "H%lu.%lu", ms, (us % 1000UL) / 100UL);
    } else if (us < 1000000UL) {
        std::snprintf(out, size, "H%lu", ms);
    } else {
        std::snprintf(out, size, "H---");
    }
}

// For the log and the console: "2.450 ms".
inline void formatText(uint32_t us, char* out, std::size_t size)
{
    std::snprintf(out, size, "%lu.%03lu ms", static_cast<unsigned long>(us / 1000UL),
                  static_cast<unsigned long>(us % 1000UL));
}

} // namespace HseStartup

#endif
