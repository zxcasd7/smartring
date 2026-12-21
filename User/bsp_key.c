/**
 * @file    bsp_key.c
 * @brief   按键驱动实现（FreeRTOS 版，软件消抖）
 */

#include "bsp_key.h"
#include "bsp.h"
#include "stm32f10x.h"

typedef struct {
    uint8_t  raw_last;     /* 上一次原始读数 */
    uint8_t  stable;       /* 消抖后的稳定值：1=按住 0=松开 */
    uint8_t  cnt;          /* 连续一致计数 */
    uint8_t  prev;         /* 上一次稳定值，用于检测边沿 */
    uint16_t hold_ticks;   /* 已按住多久（单位：扫描次数） */
    uint8_t  long_fired;   /* 本次按住期间是否已经触发过长按 */
} KeyState_t;

static KeyState_t s_k1;
static KeyState_t s_k2;

/** 长按阈值换算成扫描次数（KEY_LONG_MS / KEY_SCAN_MS） */
#define KEY_LONG_TICKS  ((uint16_t)(KEY_LONG_MS / KEY_SCAN_MS))

void Key_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(KEY_RCC, ENABLE);

    /* 按下为高 -> 配置下拉；按下为低 -> 配置上拉 */
    gpio.GPIO_Pin  = K1_GPIO_PIN;
    gpio.GPIO_Mode = (K1_ACTIVE_LEVEL != 0) ? GPIO_Mode_IPD : GPIO_Mode_IPU;
    GPIO_Init(K1_GPIO_PORT, &gpio);

    gpio.GPIO_Pin  = K2_GPIO_PIN;
    gpio.GPIO_Mode = (K2_ACTIVE_LEVEL != 0) ? GPIO_Mode_IPD : GPIO_Mode_IPU;
    GPIO_Init(K2_GPIO_PORT, &gpio);

    s_k1.raw_last    = 0U;
    s_k1.stable      = 0U;
    s_k1.cnt         = 0U;
    s_k1.prev        = 0U;
    s_k1.hold_ticks  = 0U;
    s_k1.long_fired  = 0U;
    s_k2 = s_k1;
}

static uint8_t key_read(GPIO_TypeDef *port, uint16_t pin, uint8_t active)
{
    uint8_t raw = (uint8_t)GPIO_ReadInputDataBit(port, pin);

    /* 统一成 "1 = 按下" 的语义 */
    return (raw == active) ? 1U : 0U;
}

/**
 * 单个按键的消抖 + 边沿 / 长按检测。
 *
 * @param ks     按键状态
 * @param pressed 当前读数（1=按下）
 * @return 事件位：PRESS / RELEASE / LONG（用 bit 传出，见 key_filter 调用处）
 */
static uint8_t key_filter(KeyState_t *ks, uint8_t pressed)
{
    uint8_t events = 0U;

    /* ---- 消抖 ---- */
    if (pressed == ks->raw_last) {
        if (ks->cnt < KEY_DEBOUNCE_CNT) {
            ks->cnt++;
        }
    } else {
        ks->raw_last = pressed;
        ks->cnt      = 0U;
    }

    if (ks->cnt >= KEY_DEBOUNCE_CNT) {
        ks->stable = pressed;
    }

    /* ---- 按下沿 ---- */
    if ((ks->stable == 1U) && (ks->prev != 1U)) {
        events    |= 0x01U;      /* PRESS */
        ks->hold_ticks = 0U;
        ks->long_fired = 0U;
    }

    /* ---- 抬起沿 ---- */
    if ((ks->stable == 0U) && (ks->prev == 1U)) {
        events        |= 0x02U;  /* RELEASE */
        ks->hold_ticks = 0U;
    }

    /* ---- 长按：按住满 KEY_LONG_MS 触发一次，之后不再重复 ---- */
    if (ks->stable == 1U) {
        if (ks->hold_ticks < 0xFFFFU) {
            ks->hold_ticks++;
        }
        if ((ks->hold_ticks >= KEY_LONG_TICKS) && (ks->long_fired == 0U)) {
            ks->long_fired = 1U;
            events       |= 0x04U;   /* LONG */
        }
    }

    ks->prev = ks->stable;

    return events;
}

uint8_t Key_Scan(void)
{
    uint8_t result = KEY_NONE;
    uint8_t pressed;
    uint8_t ev;

    pressed = key_read(K1_GPIO_PORT, K1_GPIO_PIN, (uint8_t)K1_ACTIVE_LEVEL);
    ev = key_filter(&s_k1, pressed);
    if ((ev & 0x01U) != 0U) { result |= KEY1_PRESS;   }
    if ((ev & 0x02U) != 0U) { result |= KEY1_RELEASE; }
    if ((ev & 0x04U) != 0U) { result |= KEY1_LONG;    }

    pressed = key_read(K2_GPIO_PORT, K2_GPIO_PIN, (uint8_t)K2_ACTIVE_LEVEL);
    ev = key_filter(&s_k2, pressed);
    if ((ev & 0x01U) != 0U) { result |= KEY2_PRESS;   }
    if ((ev & 0x02U) != 0U) { result |= KEY2_RELEASE; }
    if ((ev & 0x04U) != 0U) { result |= KEY2_LONG;    }

    return result;
}

uint8_t Key_IsHeld(uint8_t key)
{
    if (key == 1U) {
        return s_k1.stable;
    }
    if (key == 2U) {
        return s_k2.stable;
    }
    return 0U;
}

uint8_t Key_GetRawLevels(void)
{
    uint8_t raw = 0U;

    if (GPIO_ReadInputDataBit(K1_GPIO_PORT, K1_GPIO_PIN) != RESET) {
        raw |= 0x01U;
    }
    if (GPIO_ReadInputDataBit(K2_GPIO_PORT, K2_GPIO_PIN) != RESET) {
        raw |= 0x02U;
    }

    return raw;
}
