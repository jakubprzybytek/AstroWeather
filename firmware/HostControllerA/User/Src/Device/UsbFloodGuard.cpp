#include <Device/UsbFloodGuard.hpp>

#include <Debug/BootProgress.hpp>
#include <Debug/LogService.hpp>

#include "FreeRTOS.h"
#include "main.h"
#include "timers.h"

extern PCD_HandleTypeDef hpcd_USB_DRD_FS;

namespace {

UsbFloodGuard::Detector detector;
volatile uint32_t flagsSinceTick = 0U;
volatile uint32_t floodFlags = 0U; // USB_ISTR flags of the floods, ORed
volatile bool paused = false;

// Timer task only.
UsbFloodGuard::Backoff backoff;
bool reported = false;
uint32_t retries = 0U;
bool pausedSinceLastCheck = false;

// Handed from the timer task to the reporting task (critical section).
bool startPending = false;
uint32_t startFlags = 0U;
bool overPending = false;
uint32_t overRetries = 0U;
uint32_t overFlags = 0U;

osThreadId_t reporter = nullptr;
uint32_t reporterFlag = 0U;

StaticTimer_t timerBuffer;

void resume()
{
    // Clears only the noise of the flood: a 0 clears a flag, a 1 leaves it.
    // A bus reset, suspend or wake-up that came during the pause stays
    // pending for the HAL; clearing the reset lost the PC's enumeration
    // (2026-11-30: DADDR stayed 0 and the PC gave up on the device).
    USB_DRD_FS->ISTR = ~(USB_ISTR_ERR | USB_ISTR_PMAOVR | USB_ISTR_SOF | USB_ISTR_ESOF);
    NVIC_ClearPendingIRQ(USB_UCPD1_2_IRQn);
    paused = false;
    NVIC_EnableIRQ(USB_UCPD1_2_IRQn);
}

void notifyReporter()
{
    if (reporter != nullptr) {
        (void)osThreadFlagsSet(reporter, reporterFlag);
    }
}

// Runs in the FreeRTOS timer task, whose 1 KB stack is too small for
// LogService::logf(): it only hands over what to log (the first flood build
// overflowed it, 2026-11-30).
void onTimer(TimerHandle_t)
{
    if (paused) {
        pausedSinceLastCheck = true;
        if (!reported) {
            taskENTER_CRITICAL();
            startPending = true;
            startFlags = floodFlags;
            taskEXIT_CRITICAL();
            reported = true;
            notifyReporter();
        }
        if (backoff.second()) {
            ++retries;
            resume();
        }
        return;
    }
    if (reported && !pausedSinceLastCheck) {
        taskENTER_CRITICAL();
        overPending = true;
        overRetries = retries;
        overFlags = floodFlags;
        taskEXIT_CRITICAL();
        reported = false;
        retries = 0U;
        floodFlags = 0U;
        backoff.reset();
        notifyReporter();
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

void start(osThreadId_t reportTo, uint32_t reportFlag)
{
    reporter = reportTo;
    reporterFlag = reportFlag;
    TimerHandle_t timer = xTimerCreateStatic("UsbFlood", pdMS_TO_TICKS(kRetryMs), pdTRUE, nullptr,
                                             &onTimer, &timerBuffer);
    if (timer != nullptr) {
        (void)xTimerStart(timer, 0);
    }
}

void report()
{
    taskENTER_CRITICAL();
    const bool start = startPending;
    const uint32_t sFlags = startFlags;
    const bool over = overPending;
    const uint32_t oRetries = overRetries;
    const uint32_t oFlags = overFlags;
    startPending = false;
    overPending = false;
    taskEXIT_CRITICAL();

    char flags[48];
    if (start) {
        BootProgress::formatUsbFlags(sFlags, flags, sizeof(flags));
        LogService::instance().logf(LogService::Level::Warn,
                                    "USB interrupt flood (%s): USB paused, retrying after up to %lu s", flags,
                                    static_cast<unsigned long>(kMaxRetryPeriods * kRetryMs / 1000U));
    }
    if (over) {
        BootProgress::formatUsbFlags(oFlags, flags, sizeof(flags));
        LogService::instance().logf(LogService::Level::Info,
                                    "USB interrupt flood over after %lu retries (%s): reconnecting",
                                    static_cast<unsigned long>(oRetries), flags);
        // Off the bus and back, so the PC enumerates the device afresh even
        // if its reset came while USB was paused.
        (void)HAL_PCD_DevDisconnect(&hpcd_USB_DRD_FS);
        osDelay(kReconnectMs);
        (void)HAL_PCD_DevConnect(&hpcd_USB_DRD_FS);
    }
}

} // namespace UsbFloodGuard
