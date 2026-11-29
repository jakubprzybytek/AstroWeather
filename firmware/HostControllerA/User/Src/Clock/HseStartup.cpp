#include <Clock/HseStartup.hpp>

#include "main.h"

namespace {

uint32_t startupUs = 0U;

// Microseconds on the HAL tick: TIM1 counts at 1 MHz and overflows every
// millisecond into HAL_IncTick() (stm32g0xx_hal_timebase_tim.c). An overflow
// whose interrupt has not run yet leaves UIF set with a small count, so it is
// added here. Wraps after about 71 minutes; only differences are used.
uint32_t nowUs()
{
    for (;;) {
        uint32_t ms = HAL_GetTick();
        const uint32_t count = TIM1->CNT;
        const bool overflowPending = (TIM1->SR & TIM_SR_UIF) != 0U;
        if (ms == HAL_GetTick()) {
            if (overflowPending && count < 500U) {
                ++ms;
            }
            return (ms * 1000U) + count;
        }
    }
}

// MX_GPIO_Init() has not run yet; it sets the pins up again afterwards.
void initLeds()
{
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
    HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);
}

void setLeds(bool on)
{
    const GPIO_PinState state = on ? GPIO_PIN_SET : GPIO_PIN_RESET;
    HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, state);
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, state);
}

} // namespace

extern "C" void HseStartup_Measure(void)
{
    const uint32_t start = nowUs();
    __HAL_RCC_HSE_CONFIG(RCC_HSE_ON);

    bool blinking = false;
    bool lit = false;
    uint32_t nextToggle = start + HseStartup::kLateUs;
    while (__HAL_RCC_GET_FLAG(RCC_FLAG_HSERDY) == 0U) {
        if (static_cast<int32_t>(nowUs() - nextToggle) >= 0) {
            if (!blinking) {
                initLeds();
                blinking = true;
            }
            lit = !lit;
            setLeds(lit);
            nextToggle += HseStartup::kBlinkHalfPeriodUs;
        }
    }
    startupUs = nowUs() - start;
    if (blinking) {
        setLeds(false);
    }
}

namespace HseStartup {

uint32_t microseconds()
{
    return startupUs;
}

} // namespace HseStartup
