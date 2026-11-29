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
//
// The stage and a count of USB interrupts are also kept in retained RAM
// (.noinit), so the boot after a reset can log how far the one before got
// and whether USB interrupts were flooding it. Every 4096th USB interrupt
// toggles LED_2: a flood flickers it, normal traffic does not.

#ifdef __cplusplus
#include <cstddef>
#include <cstdint>
#include <cstdio>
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

// First thing in main(): keeps the record the previous boot left in retained
// RAM for BootProgress::previous() and starts a new one.
void BootProgress_TakePrevious(void);

// Shows the stage on the LEDs and records it. Works before HAL_Init().
void BootProgress_Mark(enum BootProgress_Stage stage);

// From MX_GPIO_Init(), which drives both LEDs low: shows the last stage again.
void BootProgress_Restore(void);

// From the USB interrupt handler, before the HAL: counts the interrupt and
// records its USB_ISTR flags.
void BootProgress_UsbInterrupt(uint32_t istr);

#ifdef __cplusplus
}

namespace BootProgress {

constexpr uint32_t kMagic = 0x424F4F54U; // "BOOT"
constexpr uint32_t kFloodToggleMask = 0x0FFFU;

struct Record {
    uint32_t magic;
    uint32_t stage;
    uint32_t usbInterrupts;
    uint32_t usbFlags; // USB_ISTR bits seen, ORed
};

// What the previous boot left; false after a power loss (nothing retained).
bool previous(Record& out);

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

inline const char* stageName(uint32_t stage)
{
    switch (stage) {
    case BootProgress_NotStarted:
        return "before main";
    case BootProgress_MainEntered:
        return "main entered";
    case BootProgress_ClockReady:
        return "clock ready";
    case BootProgress_SchedulerStarting:
        return "scheduler started";
    default:
        return "unknown";
    }
}

// The USB_ISTR interrupt flags by name, "RESET SUSP"; "none" for none.
inline void formatUsbFlags(uint32_t flags, char* out, std::size_t size)
{
    struct Flag {
        uint32_t bit;
        const char* name;
    };
    static constexpr Flag kFlags[] = {
        {0x8000U, "CTR"},  {0x4000U, "PMAOVR"}, {0x2000U, "ERR"}, {0x1000U, "WKUP"},
        {0x0800U, "SUSP"}, {0x0400U, "RESET"},  {0x0200U, "SOF"}, {0x0100U, "ESOF"},
        {0x0080U, "L1REQ"},
    };
    std::size_t used = 0U;
    if (size > 0U) {
        out[0] = '\0';
    }
    for (const Flag& flag : kFlags) {
        if ((flags & flag.bit) == 0U) {
            continue;
        }
        const int n = std::snprintf(out + used, size - used, "%s%s", used == 0U ? "" : " ", flag.name);
        if (n < 0 || static_cast<std::size_t>(n) >= size - used) {
            out[used] = 0; // drop the name cut short
            return;
        }
        used += static_cast<std::size_t>(n);
    }
    if (used == 0U) {
        std::snprintf(out, size, "none");
    }
}

} // namespace BootProgress

#endif
