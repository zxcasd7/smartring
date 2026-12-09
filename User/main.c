/*
 * STM32F103VET6 RGB / seven-color LED example
 * PWM pins: PA0 -> R, PA1 -> G, PA2 -> B (TIM2 CH1/CH2/CH3)
 * Assumes SystemCoreClock = 72 MHz (standard STM32F103 setup).
 *
 * Hardware:
 *   Common-cathode RGB LED: common pin to GND, each color pin via 220 ohm to PA0/PA1/PA2.
 *   Common-anode RGB LED:   common pin to 3.3V, set COMMON_ANODE to 1 below.
 */

#include "stm32f10x.h"

/* Set to 1 if using a common-anode RGB LED */
#define COMMON_ANODE        0

#define PWM_FREQ_HZ         1000UL
#define PWM_ARR             999UL
#define TIM2_CLK_HZ         72000000UL
#define PWM_PSC             ((TIM2_CLK_HZ / ((PWM_ARR + 1UL) * PWM_FREQ_HZ)) - 1UL)

/* Delay implementation: use the Cortex-M3 DWT cycle counter when available,
   otherwise fall back to a simple busy-loop delay. */
#if defined(CoreDebug) && defined(DWT) && \
    defined(CoreDebug_DEMCR_TRCENA_Msk) && defined(DWT_CTRL_CYCCNTENA_Msk)
#define USE_DWT_DELAY   1
#else
#define USE_DWT_DELAY   0
#endif

#if USE_DWT_DELAY
static void Delay_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static void Delay_ms(uint32_t ms)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = ms * (SystemCoreClock / 1000UL);
    while ((DWT->CYCCNT - start) < ticks)
    {
        /* wait */
    }
}
#else
static void Delay_Init(void)
{
}

static void Delay_ms(uint32_t ms)
{
    volatile uint32_t count = ms * (SystemCoreClock / 6000UL);
    while (count > 0U)
    {
        count--;
    }
}
#endif

static void TIM2_PWM_Init(void)
{
    /* Enable GPIOA, AFIO and TIM2 clocks */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_AFIOEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;

    /* PA0/PA1/PA2: alternate-function push-pull, 50 MHz
       CNF=10, MODE=11 -> 0xB for each pin */
    GPIOA->CRL &= ~((0xFUL << 0) | (0xFUL << 4) | (0xFUL << 8));
    GPIOA->CRL |=  ((0xBUL << 0) | (0xBUL << 4) | (0xBUL << 8));

    /* Time base: 72 MHz / 72 / 1000 = 1 kHz PWM */
    TIM2->CR1 = 0;
    TIM2->PSC = (uint16_t)PWM_PSC;
    TIM2->ARR = (uint16_t)PWM_ARR;

    /* CH1/CH2/CH3 = PWM mode 1, output compare preload enabled */
    TIM2->CCMR1 = 0;
    TIM2->CCMR2 = 0;
    TIM2->CCMR1 |= (6UL << 4) | (1UL << 7);   /* CH1: OC1M=PWM1, OC1PE=1 */
    TIM2->CCMR1 |= (6UL << 12) | (1UL << 15); /* CH2: OC2M=PWM1, OC2PE=1 */
    TIM2->CCMR2 |= (6UL << 4) | (1UL << 7);   /* CH3: OC3M=PWM1, OC3PE=1 */

    TIM2->CCER = TIM_CCER_CC1E | TIM_CCER_CC2E | TIM_CCER_CC3E;

    TIM2->CCR1 = 0;
    TIM2->CCR2 = 0;
    TIM2->CCR3 = 0;

    TIM2->EGR = TIM_EGR_UG;                   /* load PSC/ARR immediately */
    TIM2->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;   /* auto-reload preload + start */
}

static void Set_RGB(uint8_t r, uint8_t g, uint8_t b)
{
#if COMMON_ANODE
    r = (uint8_t)(255U - r);
    g = (uint8_t)(255U - g);
    b = (uint8_t)(255U - b);
#endif

    TIM2->CCR1 = (uint16_t)((uint32_t)r * (PWM_ARR + 1UL) / 255UL); /* PA0 Red   */
    TIM2->CCR2 = (uint16_t)((uint32_t)g * (PWM_ARR + 1UL) / 255UL); /* PA1 Green */
    TIM2->CCR3 = (uint16_t)((uint32_t)b * (PWM_ARR + 1UL) / 255UL); /* PA2 Blue  */
}

/* Hue cycle: red -> yellow -> green -> cyan -> blue -> magenta -> red */
static void Wheel(uint8_t pos, uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint16_t p = pos;
    uint16_t q;

    if (p < 85U)
    {
        *r = (uint8_t)(255U - p * 3U);
        *g = (uint8_t)(p * 3U);
        *b = 0;
    }
    else if (p < 170U)
    {
        q = p - 85U;
        *r = 0;
        *g = (uint8_t)(255U - q * 3U);
        *b = (uint8_t)(q * 3U);
    }
    else
    {
        q = p - 170U;
        *r = (uint8_t)(q * 3U);
        *g = 0;
        *b = (uint8_t)(255U - q * 3U);
    }
}

int main(void)
{
    uint8_t pos = 0;
    uint8_t r, g, b;

    Delay_Init();
    TIM2_PWM_Init();

    while (1)
    {
        Wheel(pos++, &r, &g, &b);
        Set_RGB(r, g, b);
        Delay_ms(20);   /* 256 * 20 ms = about 5.1 s per full color cycle */
    }
}
