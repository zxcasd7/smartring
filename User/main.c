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
 * ??:250us ??????????/SOS/???/??,?????????
 * ????? 2kHz ????,??/?????????
 *
 * ??:Keil ?? STM32F103VET6 ??,? main.c ? main.h ????,
 *       ?? IDE ????????,?????/HAL?
 */

#include "main.h"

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
 * ???????(? 1ms ????)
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
    KeyState k2 = {0U, 0U, 0U, 0U};

    uint8_t  beep_en   = 0U;   /* K1 ????? */
    uint8_t  led_en    = 0U;   /* K2 ????? */
    uint8_t  color_idx = 0U;   /* ???? 0~6 */
    uint8_t  beep_phase = 0U;  /* ?????? */
    uint8_t  sos_idx   = 0U;   /* ?? SOS ?? */
    uint16_t ms_count  = 0U;   /* 1ms ???? */
    uint16_t sos_ms    = 0U;   /* ?? SOS ?????? */
    uint16_t led_ms    = 0U;   /* ????????? */
    uint32_t tick      = 0U;   /* 250us ???? */

    /* ?? GPIOA / GPIOB / GPIOC ??(APB2ENR ? bit2/3/4) */
    RCC->APB2ENR |= (1UL << 2) | (1UL << 3) | (1UL << 4);

    /* ??:???? -> ??? */
    gpio_input_init(K1_PORT_BASE, K1_PIN, (K1_ACTIVE == 0U) ? 1U : 0U);
    gpio_input_init(K2_PORT_BASE, K2_PIN, (K2_ACTIVE == 0U) ? 1U : 0U);

    /* ???????????? */
    gpio_output_init(RGB_R_PORT_BASE, RGB_R_PIN);
    gpio_output_init(RGB_G_PORT_BASE, RGB_G_PIN);
    gpio_output_init(RGB_B_PORT_BASE, RGB_B_PIN);
    gpio_output_init(BEEP_PORT_BASE,  BEEP_PIN);

    /* ????:??????? */
    rgb_display(7U);
    gpio_write(BEEP_PORT_BASE, BEEP_PIN, BEEP_OFF);

    for (;;) {
        /* ---- ? 1ms ????:?? / ????? / SOS ?? ---- */
        if ((tick & 3UL) == 0UL) {
            /* K1:??? SOS ?/? */
            if (key_update(&k1, K1_PORT_BASE, K1_PIN, K1_ACTIVE) != 0U) {
                beep_en = (uint8_t)(beep_en ^ 1U);
                sos_idx = 0U;
                sos_ms  = 0U;
            }

            /* K2:??????/? */
            if (key_update(&k2, K2_PORT_BASE, K2_PIN, K2_ACTIVE) != 0U) {
                led_en = (uint8_t)(led_en ^ 1U);
                color_idx = 0U;
                led_ms = 0U;
            }

            /* ???:??????????,????? */
            if (led_en != 0U) {
                led_ms++;
                if (led_ms >= LED_CYCLE_MS) {
                    led_ms = 0U;
                    color_idx = (uint8_t)((color_idx + 1U) % 7U);
                }
                rgb_display(color_idx);
            } else {
                rgb_display(7U);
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
