/**
 * @file    bsp_rgb.c
 * @brief   RGB 三色灯驱动实现（FreeRTOS 版）
 */

#include "bsp_rgb.h"
#include "bsp.h"
#include "stm32f10x.h"

/* 颜色表：r/g/b = 1 表示该色点亮 */
typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} RgbColor_t;

static const RgbColor_t s_rgb_table[RGB_COLOR_COUNT] = {
    { 1U, 0U, 0U },   /* 0 红 */
    { 0U, 1U, 0U },   /* 1 绿 */
    { 0U, 0U, 1U },   /* 2 蓝 */
    { 1U, 1U, 0U },   /* 3 黄 */
    { 0U, 1U, 1U },   /* 4 青 */
    { 1U, 0U, 1U },   /* 5 品红 */
    { 1U, 1U, 1U }    /* 6 白 */
};

static volatile RgbMode_t s_rgb_mode     = RGB_MODE_OFF;
static volatile uint8_t   s_static_index = RGB_COLOR_RED;

/** 写单个引脚：on=1 点亮，on=0 熄灭（共阳：低电平点亮） */
static void rgb_write_pin(GPIO_TypeDef *port, uint16_t pin, uint8_t on)
{
    uint8_t level = (on != 0U) ? RGB_ON_LEVEL : RGB_OFF_LEVEL;

    if (level != 0U) {
        GPIO_SetBits(port, pin);
    } else {
        GPIO_ResetBits(port, pin);
    }
}

void Rgb_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RGB_R_RCC, ENABLE);

    gpio.GPIO_Pin   = RGB_R_GPIO_PIN | RGB_G_GPIO_PIN | RGB_B_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(RGB_R_GPIO_PORT, &gpio);   /* 三个引脚同在 GPIOB */

    Rgb_ShowIndex(RGB_COLOR_NONE);
}

void Rgb_SetColor(uint8_t r, uint8_t g, uint8_t b)
{
    rgb_write_pin(RGB_R_GPIO_PORT, RGB_R_GPIO_PIN, r);
    rgb_write_pin(RGB_G_GPIO_PORT, RGB_G_GPIO_PIN, g);
    rgb_write_pin(RGB_B_GPIO_PORT, RGB_B_GPIO_PIN, b);
}

void Rgb_ShowIndex(uint8_t idx)
{
    uint8_t r = 0U, g = 0U, b = 0U;

    if (idx < RGB_COLOR_COUNT) {
        r = s_rgb_table[idx].r;
        g = s_rgb_table[idx].g;
        b = s_rgb_table[idx].b;
    }
    Rgb_SetColor(r, g, b);
}

void Rgb_SetMode(RgbMode_t mode)
{
    s_rgb_mode = mode;
}

RgbMode_t Rgb_GetMode(void)
{
    return s_rgb_mode;
}

void Rgb_SetStaticIndex(uint8_t idx)
{
    s_static_index = idx;
}

uint8_t Rgb_GetStaticIndex(void)
{
    return s_static_index;
}
