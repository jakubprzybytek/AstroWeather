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

// Where the firmware halts for good: each blinks its own code on the LEDs.
enum BootProgress_HaltCode {
    BootProgress_HaltHardFault = 1,
    BootProgress_HaltErrorHandler = 2,
    BootProgress_HaltAssert = 3,
    BootProgress_HaltStackOverflow = 4,
};

// Never returns: records the code and the address in retained RAM, then with
// interrupts off blinks both LEDs the code's number of times (200 ms on,
// 200 ms off) and leaves them off 1.5 s, forever. Works in any context,
// before HAL_Init() too. The address is the code that halted: the faulting
// instruction for a hard fault, the caller otherwise.
void BootProgress_HaltAt(enum BootProgress_HaltCode code, uint32_t address) __attribute__((noreturn));

// The same, with the caller's address.
void BootProgress_Halt(enum BootProgress_HaltCode code) __attribute__((noreturn));

// HardFault_Handler(): reads the faulting PC from the exception frame.
void BootProgress_HardFault(void) __attribute__((noreturn));

// configASSERT() in FreeRTOSConfig.h, with the asserting code's address.
void BootProgress_AssertFailed(void) __attribute__((noreturn));

// vApplicationStackOverflowHook(), with the task's name.
void BootProgress_StackOverflow(const char* taskName) __attribute__((noreturn));

// From the USB interrupt handler, before the HAL: counts the interrupt and
// records its USB_ISTR flags.
void BootProgress_UsbInterrupt(uint32_t istr);

#ifdef __cplusplus
}

namespace BootProgress {

// Changed with the Record layout, so an older layout reads as no record.
constexpr uint32_t kMagic = 0x424F4F32U; // "BOO2"
constexpr uint32_t kFloodToggleMask = 0x0FFFU;

struct Record {
    uint32_t magic;
    uint32_t stage;
    uint32_t usbInterrupts;
    uint32_t usbFlags; // USB_ISTR bits seen, ORed
    uint32_t haltCode; // BootProgress_HaltCode, 0 if it did not halt
    uint32_t haltAddress;
    char haltTask[12]; // stack overflow: the task's name
};

inline const char* haltName(uint32_t code)
{
    switch (code) {
    case BootProgress_HaltHardFault:
        return "hard fault";
    case BootProgress_HaltErrorHandler:
        return "Error_Handler";
    case BootProgress_HaltAssert:
        return "assert";
    case BootProgress_HaltStackOverflow:
        return "stack overflow";
    default:
        return "unknown halt";
    }
}

// ", HALTED: hard fault at 0x08012345" or ", HALTED: stack overflow in
// 'Name'"; empty if the boot did not halt.
inline void formatHalt(const Record& record, char* out, std::size_t size)
{
    if (record.haltCode == 0U) {
        std::snprintf(out, size, "%s", "");
    } else if (record.haltCode == BootProgress_HaltStackOverflow) {
        char task[sizeof(record.haltTask) + 1U] = {};
        for (std::size_t i = 0U; i < sizeof(record.haltTask) && record.haltTask[i] != '\0'; ++i) {
            task[i] = record.haltTask[i];
        }
        std::snprintf(out, size, ", HALTED: stack overflow in '%s'", task);
    } else {
        std::snprintf(out, size, ", HALTED: %s at 0x%08lX", haltName(record.haltCode),
                      static_cast<unsigned long>(record.haltAddress));
    }
}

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
