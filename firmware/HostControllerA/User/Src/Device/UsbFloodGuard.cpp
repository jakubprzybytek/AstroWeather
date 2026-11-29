#include <Device/UsbFloodGuard.hpp>

#include <Debug/BootProgress.hpp>
#include <Debug/LogService.hpp>

#include "FreeRTOS.h"
#include "main.h"
#include "timers.h"

namespace {

UsbFloodGuard::Detector detector;
volatile uint32_t flagsSinceTick = 0U;
volatile uint32_t floodFlags = 0U; // USB_ISTR flags of the floods, ORed
volatile bool paused = false;

// Timer task only.
bool reported = false;
uint32_t retries = 0U;
bool pausedSinceLastCheck = false;

StaticTimer_t timerBuffer;

void resume()
{
    // Writing 0 clears the clear-only ISTR flags; CTR clears per endpoint.
    USB_DRD_FS->ISTR = 0U;
    NVIC_ClearPendingIRQ(USB_UCPD1_2_IRQn);
    paused = false;
    NVIC_EnableIRQ(USB_UCPD1_2_IRQn);
}

void onTimer(TimerHandle_t)
{
    if (paused) {
        pausedSinceLastCheck = true;
        if (!reported) {
            char flags[48];
            BootProgress::formatUsbFlags(floodFlags, flags, sizeof(flags));
            LogService::instance().logf(LogService::Level::Warn,
                                        "USB interrupt flood (%s): USB paused, retrying every %lu ms",
                                        flags, static_cast<unsigned long>(UsbFloodGuard::kRetryMs));
            reported = true;
        }
        ++retries;
        resume();
        return;
    }
    if (reported && !pausedSinceLastCheck) {
        char flags[48];
        BootProgress::formatUsbFlags(floodFlags, flags, sizeof(flags));
        LogService::instance().logf(LogService::Level::Info, "USB interrupt flood over after %lu retries (%s)",
                                    static_cast<unsigned long>(retries), flags);
        reported = false;
        retries = 0U;
        floodFlags = 0U;
    }
    pausedSinceLastCheck = false;
}

} // namespace

extern "C" int UsbFloodGuard_Interrupt(uint32_t istr)
{
    flagsSinceTick = flagsSinceTick | (istr & 0xFF80U);
    if (!detector.interrupt()) {
        return 0;
    }
    floodFlags = floodFlags | flagsSinceTick;
    paused = true;
    NVIC_DisableIRQ(USB_UCPD1_2_IRQn);
    return 1;
}

extern "C" void UsbFloodGuard_Tick(void)
{
    detector.tick();
    flagsSinceTick = 0U;
}

namespace UsbFloodGuard {

void start()
{
    TimerHandle_t timer = xTimerCreateStatic("UsbFlood", pdMS_TO_TICKS(kRetryMs), pdTRUE, nullptr,
                                             &onTimer, &timerBuffer);
    if (timer != nullptr) {
        (void)xTimerStart(timer, 0);
    }
}

} // namespace UsbFloodGuard
