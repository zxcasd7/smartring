/**
 * @file    bsp_key.c
 * @brief   按键驱动实现（FreeRTOS 版，软件消抖）
 */

#include "bsp_key.h"
#include "bsp.h"
#include "stm32f10x.h"

typedef struct {
    uint8_t raw_last;   /* 上一次原始读数 */
    uint8_t stable;     /* 消抖后的稳定值 */
    uint8_t cnt;        /* 连续一致计数 */
    uint8_t prev;       /* 上一次稳定值，用于检测按下沿 */
} KeyState_t;

static KeyState_t s_k1;
static KeyState_t s_k2;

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

    s_k1.raw_last = 0U;
    s_k1.stable   = 0U;
    s_k1.cnt      = 0U;
    s_k1.prev     = 0U;
    s_k2 = s_k1;
}

static uint8_t key_read(GPIO_TypeDef *port, uint16_t pin, uint8_t active)
{
    uint8_t raw = (uint8_t)GPIO_ReadInputDataBit(port, pin);

    /* 统一成 "1 = 按下" 的语义 */
    return (raw == active) ? 1U : 0U;
}

/**
 * 单个按键的消抖处理。
 * @return 1 = 检测到一次"按下"（按下沿），0 = 无
 */
static uint8_t key_filter(KeyState_t *ks, uint8_t pressed)
{
    uint8_t click = 0U;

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

    /* 按下沿：当前稳定为按下，且上一次不是按下 */
    if ((ks->stable == 1U) && (ks->prev != 1U)) {
        click = 1U;
    }
    ks->prev = ks->stable;

    return click;
}

uint8_t Key_Scan(void)
{
    uint8_t result = KEY_NONE;
    uint8_t pressed;

    pressed = key_read(K1_GPIO_PORT, K1_GPIO_PIN, (uint8_t)K1_ACTIVE_LEVEL);
    if (key_filter(&s_k1, pressed) != 0U) {
        result |= KEY1_PRESS;
    }

    pressed = key_read(K2_GPIO_PORT, K2_GPIO_PIN, (uint8_t)K2_ACTIVE_LEVEL);
    if (key_filter(&s_k2, pressed) != 0U) {
        result |= KEY2_PRESS;
    }

    return result;
}
