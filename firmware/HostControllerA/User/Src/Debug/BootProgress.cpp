#include <Debug/BootProgress.hpp>

#include "main.h"

namespace {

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

extern "C" void BootProgress_Mark(BootProgress_Stage stage)
{
    current = stage;
    show(stage);
}

extern "C" void BootProgress_Restore(void)
{
    show(current);
}
