#include <Debug/BootProgress.hpp>

#include "main.h"

#include <cstddef>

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
        previousRecord.haltCode = record.haltCode;
        previousRecord.haltAddress = record.haltAddress;
        for (std::size_t i = 0U; i < sizeof(record.haltTask); ++i) {
            previousRecord.haltTask[i] = record.haltTask[i];
        }
    }
    record.stage = BootProgress_NotStarted;
    record.haltCode = 0U;
    record.haltAddress = 0U;
    record.haltTask[0] = '\0';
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

namespace {

// A busy wait: no tick runs once interrupts are off. About 13 cycles a pass
// at -O0 (a 1.5 s pause at 4 cycles a pass measured about 5 s on the board,
// 2026-11-30); the rhythm only needs to be roughly right.
void spinMs(uint32_t ms)
{
    const uint32_t passes = (SystemCoreClock / 13000U) * ms;
    for (volatile uint32_t i = 0U; i < passes; i = i + 1U) {
    }
}

void setBoth(bool on)
{
    if (on) {
        LED_1_GPIO_Port->BSRR = LED_1_Pin;
        LED_2_GPIO_Port->BSRR = LED_2_Pin;
    } else {
        LED_1_GPIO_Port->BRR = LED_1_Pin;
        LED_2_GPIO_Port->BRR = LED_2_Pin;
    }
}

} // namespace

extern "C" void BootProgress_HaltAt(BootProgress_HaltCode code, uint32_t address)
{
    __disable_irq();
    record.haltCode = code;
    record.haltAddress = address;
    show(BootProgress_NotStarted); // sets the pins up, both off
    for (;;) {
        for (uint32_t i = 0U; i < static_cast<uint32_t>(code); ++i) {
            setBoth(true);
            spinMs(200U);
            setBoth(false);
            spinMs(200U);
        }
        spinMs(1500U);
    }
}

extern "C" void BootProgress_Halt(BootProgress_HaltCode code)
{
    BootProgress_HaltAt(code, reinterpret_cast<uint32_t>(__builtin_return_address(0)));
}

extern "C" void BootProgress_AssertFailed(void)
{
    BootProgress_HaltAt(BootProgress_HaltAssert, reinterpret_cast<uint32_t>(__builtin_return_address(0)));
}

extern "C" void BootProgress_StackOverflow(const char* taskName)
{
    __disable_irq();
    std::size_t i = 0U;
    for (; taskName != nullptr && i + 1U < sizeof(record.haltTask) && taskName[i] != '\0'; ++i) {
        record.haltTask[i] = taskName[i];
    }
    record.haltTask[i] = '\0';
    BootProgress_HaltAt(BootProgress_HaltStackOverflow, 0U);
}

// The exception frame is on the process stack (a task) or the main stack
// (an interrupt), as bit 2 of EXC_RETURN in LR says; the stacked PC is its
// seventh word. Naked, so nothing is pushed before LR and SP are read.
extern "C" __attribute__((naked, noreturn)) void BootProgress_HardFault(void)
{
    __asm volatile(
        "movs r0, #4\n"
        "mov  r1, lr\n"
        "tst  r0, r1\n"
        "beq  1f\n"
        "mrs  r0, psp\n"
        "b    2f\n"
        "1:\n"
        "mrs  r0, msp\n"
        "2:\n"
        "ldr  r1, [r0, #24]\n"
        "movs r0, #1\n"
        "ldr  r2, =BootProgress_HaltAt\n"
        "bx   r2\n"
        ".ltorg\n");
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
