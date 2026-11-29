#include <Debug/BootProgress.hpp>

#include "main.h"

namespace {

// Retained across a reset, not a power loss (STM32G0B1xx_FLASH.ld).
__attribute__((section(".noinit"))) volatile BootProgress::Record record;

BootProgress::Record previousRecord = {};
bool previousValid = false;
BootProgress_Stage current = BootProgress_NotStarted;

void show(BootProgress_Stage stage)
{
    // Before MX_GPIO_Init() the pins are still analog; setting them up here
    // again later is harmless.
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    GPIO_InitTypeDef init = {};
    init.Mode = GPIO_MODE_OUTPUT_PP;
    init.Pull = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_FREQ_LOW;
    init.Pin = LED_1_Pin;
    HAL_GPIO_Init(LED_1_GPIO_Port, &init);
    init.Pin = LED_2_Pin;
    HAL_GPIO_Init(LED_2_GPIO_Port, &init);

    const BootProgress::Leds leds = BootProgress::leds(stage);
    HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, leds.led1 ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, leds.led2 ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

} // namespace

extern "C" void BootProgress_TakePrevious(void)
{
    previousValid = record.magic == BootProgress::kMagic;
    if (previousValid) {
        previousRecord.magic = record.magic;
        previousRecord.stage = record.stage;
        previousRecord.usbInterrupts = record.usbInterrupts;
        previousRecord.usbFlags = record.usbFlags;
    }
    record.stage = BootProgress_NotStarted;
    record.usbInterrupts = 0U;
    record.usbFlags = 0U;
    record.magic = BootProgress::kMagic;
}

extern "C" void BootProgress_Mark(BootProgress_Stage stage)
{
    current = stage;
    record.stage = stage;
    show(stage);
}

extern "C" void BootProgress_Restore(void)
{
    show(current);
}

extern "C" void BootProgress_UsbInterrupt(uint32_t istr)
{
    const uint32_t count = record.usbInterrupts + 1U;
    record.usbInterrupts = count;
    record.usbFlags = record.usbFlags | (istr & 0xFF80U);
    if ((count & BootProgress::kFloodToggleMask) == 0U) {
        LED_2_GPIO_Port->ODR ^= LED_2_Pin;
    }
}

namespace BootProgress {

bool previous(Record& out)
{
    if (previousValid) {
        out = previousRecord;
    }
    return previousValid;
}

} // namespace BootProgress
