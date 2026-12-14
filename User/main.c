/**
 * @file    main.c
 * @brief   STM32F103VET6(?????):K1 ??? SOS,K2 ?????
 *
 * ??????????? main.h ?“?????”?
 * ??(????????,????):
 *   - K1:?????????? SOS(··· --- ···),??????
 *   - K2:??????????(?????????????),??????
 *   - ??:???????
 *
 * ??:250us ????????/SOS,???;
 *       K1 ???,K2(RGB ???)????? EXTI13;
 *       ???? TIM2 ????:?????????????,??????????
 * ????? 2kHz ????,??/?????????
 *
 * ??:Keil ?? STM32F103VET6 ??,? main.c ? main.h ????,
 *       ?? IDE ????????,?????/HAL?
 */

#include "main.h"

/* ????????:ISR ?? 1,????????(? volatile ?????) */
static volatile uint8_t g_rgb_exti_flag = 0U;
/* RGB ???:?????,???????/?? */
static volatile uint8_t g_led_en = 0U;
/* TIM2 ????:TIM2 ?????? 1,?????????
 * (???????????,??? ISR ??? GPIO) */
static volatile uint8_t g_color_tick = 0U;

/* ============================================================
 * ??????
 * ============================================================ */

/** ????:SysTick ?? COUNTFLAG,??????
 *  SystemCoreClock ???? system_stm32f10x.c ??,??? 72MHz? */
static void delay_us(uint32_t us)
{
    uint32_t clk = SystemCoreClock;
    if (clk == 0U) {
        clk = 8000000UL;                          /* ??????? 8MHz ?? */
    }
    SysTick->LOAD = (clk / 1000000UL) - 1UL;      /* 1us */
    SysTick->VAL  = 0UL;
    SysTick->CTRL = 0x00000005UL;                 /* ?? + AHB ?? + ??? */
    while (us--) {
        while ((SysTick->CTRL & (1UL << 16)) == 0UL) {
        }
    }
    SysTick->CTRL = 0UL;
}

/** ?? GPIO ???/???? */
static void gpio_input_init(uint32_t base, uint8_t pin, uint8_t pull_up)
{
    GPIO_TypeDef *gpio = (GPIO_TypeDef *)base;
    volatile uint32_t *cr = (pin < 8U) ? &gpio->CRL : &gpio->CRH;
    uint32_t shift = (uint32_t)(pin & 0x07U) * 4UL;

    *cr &= ~(0xFUL << shift);
    *cr |=  (0x8UL << shift);                     /* CNF=10(?/??), MODE=00(??) */
    if (pull_up != 0U) {
        gpio->BSRR = (1UL << pin);                /* ?? */
    } else {
        gpio->BRR  = (1UL << pin);                /* ?? */
    }
}

/** ?? GPIO ?????,50MHz */
static void gpio_output_init(uint32_t base, uint8_t pin)
{
    GPIO_TypeDef *gpio = (GPIO_TypeDef *)base;
    volatile uint32_t *cr = (pin < 8U) ? &gpio->CRL : &gpio->CRH;
    uint32_t shift = (uint32_t)(pin & 0x07U) * 4UL;

    *cr &= ~(0xFUL << shift);
    *cr |=  (0x3UL << shift);                     /* CNF=00(??), MODE=11(50MHz) */
}

static void gpio_write(uint32_t base, uint8_t pin, uint8_t level)
{
    GPIO_TypeDef *gpio = (GPIO_TypeDef *)base;
    if (level != 0U) {
        gpio->BSRR = (1UL << pin);
    } else {
        gpio->BRR  = (1UL << pin);
    }
}

static uint8_t gpio_read(uint32_t base, uint8_t pin)
{
    GPIO_TypeDef *gpio = (GPIO_TypeDef *)base;
    return (uint8_t)((gpio->IDR >> pin) & 1UL);
}

/* ============================================================
 * ???? EXTI13(K2=PC13)???
 * ============================================================ */
static void exti_rgb_init(void)
{
    /* 1) ? AFIO ??(AFIOEN = APB2ENR bit0),EXTI ??????? */
    RCC->APB2ENR |= (1UL << 0);

    /* 2) ? EXTI13 ??? GPIOC(EXTICR[3] ? [7:4] ? = 0b0010) */
    AFIO->EXTICR[RGB_EXTICR_INDEX] &= ~(0xFUL << RGB_EXTICR_SHIFT);
    AFIO->EXTICR[RGB_EXTICR_INDEX] |=  ((uint32_t)RGB_EXTI_PORT_SRC << RGB_EXTICR_SHIFT);

    /* 3) ?????:K2 ???? -> ?????;????? */
    EXTI->FTSR &= ~(1UL << RGB_EXTI_LINE);
#if (RGB_EXTI_TRIGGER_RISING != 0U)
    EXTI->RTSR |=  (1UL << RGB_EXTI_LINE);
#else
    EXTI->RTSR &= ~(1UL << RGB_EXTI_LINE);
    EXTI->FTSR |=  (1UL << RGB_EXTI_LINE);
#endif

    /* 4) ?????,??? EXTI13 ??(? 1 ??) */
    EXTI->PR |= (1UL << RGB_EXTI_LINE);
    EXTI->IMR |= (1UL << RGB_EXTI_LINE);

    /* 5) NVIC ?????(ISER[1] bit8 = IRQ40 EXTI15_10) */
    NVIC->ISER[RGB_EXTI_IRQ_INDEX] |= (1UL << RGB_EXTI_IRQ_BIT);
}

/* ============================================================
 * ??? TIM2 ????(RGB ???????)
 * ============================================================ */
static void tim2_rgb_init(void)
{
    uint32_t clk = SystemCoreClock;
    if (clk == 0U) {
        clk = 72000000UL;                         /* ?????? 72MHz ?? */
    }
    /* TIM2 ?? APB1:?? 72MHz ? APB1=36MHz,?????=APB1×2=72MHz,
     * ???? SystemCoreClock,??????? TIM2 ????? */

    /* 1) ? TIM2 ??(RCC->APB1ENR bit0) */
    RCC->APB1ENR |= (1UL << TIM2EN_BIT);

    /* 2) ???????,???? */
    TIM2->CR1  = 0UL;
    TIM2->DIER = 0UL;
    TIM2->SR   = 0UL;

    /* ???? 1kHz:PSC = TIM clk/1000 - 1;
     * ARR = ????(ms) - 1,?? LED_CYCLE_MS ??????????? */
    TIM2->PSC = (uint16_t)(clk / 1000UL - 1UL);
    TIM2->ARR = (uint16_t)(LED_CYCLE_MS - 1UL);
    TIM2->CNT = 0UL;

    /* 3) ??????(DIER bit0 = UIE),????????;
     *    ? K2 ??????,?????,????“??????”? */
    TIM2->DIER |= (1UL << 0);
    NVIC->ISER[RGB_TIM_IRQ_INDEX] |= (1UL << RGB_TIM_IRQ_BIT);
}

/** ??/?? TIM2 ???(CR1 bit0 = CEN) */
static void tim2_rgb_start(uint8_t on)
{
    if (on != 0U) {
        TIM2->CNT = 0UL;
        TIM2->CR1 |= (1UL << 0);
    } else {
        TIM2->CR1 &= ~(1UL << 0);
    }
}

/** TIM2 ????????:??????,GPIO ???????? */
void TIM2_IRQHandler(void)
{
    if ((TIM2->SR & (1UL << 0)) != 0U) {
        TIM2->SR &= ~(1UL << 0);                  /* ? 0 ? UIF */
        g_color_tick = 1U;
    }
}

/** EXTI15_10 ??????:PC13 ??????,????????????
 *  ?? ISR ????????????,?? SysTick ???? */
void EXTI15_10_IRQHandler(void)
{
    if ((EXTI->PR & (1UL << RGB_EXTI_LINE)) != 0U) {
        EXTI->PR = (1UL << RGB_EXTI_LINE);        /* ? 1 ??? */
        /* ???????,????????????;
         * ????????????????? */
        NVIC->ICER[RGB_EXTI_IRQ_INDEX] |= (1UL << RGB_EXTI_IRQ_BIT);
        g_rgb_exti_flag = 1U;                     /* ????? */
    }
}

/** K2 ?????????:????????????? EXTI13 */
static void rgb_exti_debounce_reenable(void)
{
    delay_us(20000U);                             /* ???? 20ms */
    while (gpio_read(K2_PORT_BASE, K2_PIN) == K2_ACTIVE) {
        delay_us(1000U);                          /* ???? */
    }
    delay_us(20000U);                             /* ???? 20ms */
    EXTI->PR = (1UL << RGB_EXTI_LINE);            /* ??????????? */
    NVIC->ISER[RGB_EXTI_IRQ_INDEX] |= (1UL << RGB_EXTI_IRQ_BIT);  /* ???? */
}

/* ============================================================
 * ???????(? 1ms ????)—— ? K1 ??
 * ============================================================ */
typedef struct {
    uint8_t raw_last;     /* ??????? */
    uint8_t stable;       /* ??????? */
    uint8_t cnt;          /* ???? */
    uint8_t prev;         /* ???????,?????? */
} KeyState;

/** ?? 1 ???????????(??????????) */
static uint8_t key_update(KeyState *ks, uint32_t base, uint8_t pin, uint8_t active)
{
    uint8_t raw = gpio_read(base, pin);
    uint8_t click = 0U;

    if (raw == ks->raw_last) {
        if (ks->cnt < KEY_DEBOUNCE_MS) {
            ks->cnt++;
        }
    } else {
        ks->raw_last = raw;
        ks->cnt = 0U;
    }

    if (ks->cnt >= KEY_DEBOUNCE_MS) {
        ks->stable = raw;
    }

    /* ???:?“???”??“??” */
    if ((ks->stable == active) && (ks->prev != active)) {
        click = 1U;
    }
    ks->prev = ks->stable;
    return click;
}

/* ============================================================
 * ?????
 * ============================================================ */
typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} RgbColor;

/* ???????????(??)?? */
static const RgbColor RGB_TABLE[7] = {
    {1U, 0U, 0U},
    {0U, 1U, 0U},
    {0U, 0U, 1U},
    {1U, 1U, 0U},
    {0U, 1U, 1U},
    {1U, 0U, 1U},
    {1U, 1U, 1U}
};

/** idx: 0~6 = ????;>=7 = ?? */
static void rgb_display(uint8_t idx)
{
    uint8_t r = 0U, g = 0U, b = 0U;

    if (idx < 7U) {
        r = RGB_TABLE[idx].r;
        g = RGB_TABLE[idx].g;
        b = RGB_TABLE[idx].b;
    }

    gpio_write(RGB_R_PORT_BASE, RGB_R_PIN, (r != 0U) ? LED_ON : LED_OFF);
    gpio_write(RGB_G_PORT_BASE, RGB_G_PIN, (g != 0U) ? LED_ON : LED_OFF);
    gpio_write(RGB_B_PORT_BASE, RGB_B_PIN, (b != 0U) ? LED_ON : LED_OFF);
}

/* ============================================================
 * SOS ??:{??, ????}  —— ··· --- ···
 * ============================================================ */
typedef struct {
    uint8_t  level;       /* 1=?, 0=? */
    uint16_t ms;          /* ???? */
} SosStep;

static const SosStep SOS_SEQ[] = {
    /* S: ??? */
    {1U, SOS_DOT_MS},        {0U, SOS_GAP_MS},
    {1U, SOS_DOT_MS},        {0U, SOS_GAP_MS},
    {1U, SOS_DOT_MS},        {0U, SOS_LETTER_GAP_MS},
    /* O: ??? */
    {1U, SOS_DASH_MS},       {0U, SOS_GAP_MS},
    {1U, SOS_DASH_MS},       {0U, SOS_GAP_MS},
    {1U, SOS_DASH_MS},       {0U, SOS_LETTER_GAP_MS},
    /* S: ???,?????????? */
    {1U, SOS_DOT_MS},        {0U, SOS_GAP_MS},
    {1U, SOS_DOT_MS},        {0U, SOS_GAP_MS},
    {1U, SOS_DOT_MS},        {0U, SOS_REPEAT_GAP_MS}
};
#define SOS_LEN   (sizeof(SOS_SEQ) / sizeof(SOS_SEQ[0]))

/* ============================================================
 * ???
 * ============================================================ */
int main(void)
{
    KeyState k1 = {0U, 0U, 0U, 0U};

    uint8_t  beep_en   = 0U;   /* K1 ????? */
    uint8_t  color_idx = 0U;   /* ???? 0~6 */
    uint8_t  beep_phase = 0U;  /* ?????? */
    uint8_t  sos_idx   = 0U;   /* ?? SOS ?? */
    uint16_t sos_ms    = 0U;   /* ?? SOS ?????? */
    uint32_t tick      = 0U;   /* 250us ???? */

    /* ?? GPIOA / GPIOB / GPIOC ??(APB2ENR ? bit2/3/4) */
    RCC->APB2ENR |= (1UL << 2) | (1UL << 3) | (1UL << 4);

    /* K1 ??:???? -> ??? */
    gpio_input_init(K1_PORT_BASE, K1_PIN, (K1_ACTIVE == 0U) ? 1U : 0U);

    /* K2 ??(PC13)????????,?? EXTI ??? */
    gpio_input_init(K2_PORT_BASE, K2_PIN, (K2_ACTIVE == 0U) ? 1U : 0U);

    /* ???????????? */
    gpio_output_init(RGB_R_PORT_BASE, RGB_R_PIN);
    gpio_output_init(RGB_G_PORT_BASE, RGB_G_PIN);
    gpio_output_init(RGB_B_PORT_BASE, RGB_B_PIN);
    gpio_output_init(BEEP_PORT_BASE,  BEEP_PIN);

    /* ??? K2 ?????(RGB ???) */
    exti_rgb_init();

    /* ??? TIM2 ????(RGB ?????),??????? */
    tim2_rgb_init();

    /* ????:??????? */
    rgb_display(7U);
    gpio_write(BEEP_PORT_BASE, BEEP_PIN, BEEP_OFF);

    for (;;) {
        /* ---- ? 1ms ????:?? / ????? / SOS ?? ---- */
        if ((tick & 3UL) == 0UL) {
            /* K1(??):??? SOS ?/? */
            if (key_update(&k1, K1_PORT_BASE, K1_PIN, K1_ACTIVE) != 0U) {
                beep_en = (uint8_t)(beep_en ^ 1U);
                sos_idx = 0U;
                sos_ms  = 0U;
            }

            /* K2(????):?? EXTI13 ?? -> ??????? */
            if (g_rgb_exti_flag != 0U) {
                g_rgb_exti_flag = 0U;             /* ???,??????? */
                g_led_en = (uint8_t)(g_led_en ^ 1U);
                color_idx = 0U;
                if (g_led_en != 0U) {
                    rgb_display(0U);              /* ??:?????? */
                    tim2_rgb_start(1U);           /* ?? TIM2,?????? */
                } else {
                    tim2_rgb_start(0U);           /* ??:?? */
                    rgb_display(7U);              /* ?? */
                }
                rgb_exti_debounce_reenable();     /* ?? + ?????? */
            }

            /* ?????:? TIM2 ??????(?????????)?
             * ???????????????????? */
            if (g_color_tick != 0U) {
                g_color_tick = 0U;
                if (g_led_en != 0U) {
                    color_idx = (uint8_t)((color_idx + 1U) % 7U);
                    rgb_display(color_idx);
                }
            }

            /* SOS ???? */
            if (beep_en != 0U) {
                sos_ms++;
                if (sos_ms >= SOS_SEQ[sos_idx].ms) {
                    sos_ms = 0U;
                    sos_idx++;
                    if (sos_idx >= (uint8_t)SOS_LEN) {
                        sos_idx = 0U;
                    }
                }
            } else {
                sos_idx = 0U;
                sos_ms  = 0U;
            }
        }

        /* ---- ? 250us:??????? ----
         * ?? SOS“?”?????????? 2kHz ??,
         * ??/????????;??????????? */
        if ((beep_en != 0U) && (SOS_SEQ[sos_idx].level != 0U)) {
            beep_phase = (uint8_t)(beep_phase ^ 1U);
            gpio_write(BEEP_PORT_BASE, BEEP_PIN,
                       (beep_phase != 0U) ? BEEP_ON : BEEP_OFF);
        } else {
            gpio_write(BEEP_PORT_BASE, BEEP_PIN, BEEP_OFF);
        }

        tick++;
        delay_us(250U);                           /* 250us ???? */
    }
}
