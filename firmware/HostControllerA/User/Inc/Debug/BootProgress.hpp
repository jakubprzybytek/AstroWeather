#pragma once

// How far the boot got, on LED_1 and LED_2, for a board that hangs before
// the display boot screen and the heartbeat. main.c marks each stage as it
// is reached; the LEDs keep the last one, so a hung board shows where it
// stopped. See Docs/Architecture.md#boot-progress-leds.
//
//   LED_1 LED_2
//   off   off    main() not reached (start-up code, static constructors)
//   off   on     HAL_Init(), the crystal, SystemClock_Config()
//   on    off    peripheral init (MX_*_Init), AstroWeather_Init()
//   on    on     scheduler starting; the tasks have not taken over yet
//
// Once running, LED_1 is the heartbeat and LED_2 the activity pulse. A
// crystal that is late blinks both together (Clock/HseStartup.hpp).

#ifdef __cplusplus
#include <cstdint>
extern "C" {
#else
#include <stdint.h>
#endif

enum BootProgress_Stage {
    BootProgress_NotStarted = 0,
    BootProgress_MainEntered = 1,
    BootProgress_ClockReady = 2,
    BootProgress_SchedulerStarting = 3,
};

// Shows the stage on the LEDs and remembers it. Works before HAL_Init().
void BootProgress_Mark(enum BootProgress_Stage stage);

// From MX_GPIO_Init(), which drives both LEDs low: shows the last stage again.
void BootProgress_Restore(void);

#ifdef __cplusplus
}

namespace BootProgress {

struct Leds {
    bool led1;
    bool led2;
};

// Stage 1 lights LED_2 alone so that every stage differs from the next and
// from the "LED_1 on" a heartbeat can stop in.
constexpr Leds leds(BootProgress_Stage stage)
{
    switch (stage) {
    case BootProgress_MainEntered:
        return {false, true};
    case BootProgress_ClockReady:
        return {true, false};
    case BootProgress_SchedulerStarting:
        return {true, true};
    case BootProgress_NotStarted:
    default:
        return {false, false};
    }
}

} // namespace BootProgress

#endif
