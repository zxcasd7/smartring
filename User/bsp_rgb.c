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

/* MANUAL 模式下的【记住的】颜色。
 *
 * 默认【白色 = 红+绿+蓝全亮】。原因：野火指南者的蓝灯与 LCD 背光共用 PB1，
 * 屏幕要亮蓝灯就必须常亮，所以"关灯"时仍然会看到蓝色。
 * 若开灯用单色红，视觉上就是 紫红 <-> 蓝 的"换色"；
 * 用白色时是 亮白 <-> 暗蓝，读起来才是"开 / 关"。 */
static volatile uint8_t   s_mem_r = 1U;
static volatile uint8_t   s_mem_g = 1U;
static volatile uint8_t   s_mem_b = 1U;

/* 灯的总开关（K1 切换）。1 = 开，0 = 关。
 * 【开机默认 0 = 灯灭】，按一下 K1 才亮，方便上板确认按键有效。
 * 关灯时 s_mem_* 保持不变，所以再开灯能恢复成关灯前的颜色。 */
static volatile uint8_t   s_power = 0U;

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

/**
 * 写蓝灯引脚。
 *
 * 野火指南者的 PB1 同时是 RGB 蓝灯和 LCD 背光。若这里把 PB1 拉高，
 * 屏幕背光就会被关掉（这是"屏幕不亮"的原因之一）。
 * 所以当 RGB_BLUE_SHARED_WITH_LCD_BK 为 1 时，PB1 完全交给 LCD 背光，
 * 这里什么都不做 —— 代价是蓝灯不可控（会随背光常亮）。
 */
static void rgb_write_blue(uint8_t on)
{
#if (RGB_BLUE_SHARED_WITH_LCD_BK != 0)
    (void)on;    /* PB1 归 LCD 背光，RGB 不再触碰 */
#else
    rgb_write_pin(RGB_B_GPIO_PORT, RGB_B_GPIO_PIN, on);
#endif
}

void Rgb_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RGB_R_RCC, ENABLE);

#if (RGB_BLUE_SHARED_WITH_LCD_BK != 0)
    /* PB1 交给 LCD 背光（见 bsp_ili9341_lcd_emwin.c），这里只配红/绿 */
    gpio.GPIO_Pin = RGB_R_GPIO_PIN | RGB_G_GPIO_PIN;
#else
    gpio.GPIO_Pin = RGB_R_GPIO_PIN | RGB_G_GPIO_PIN | RGB_B_GPIO_PIN;
#endif
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(RGB_R_GPIO_PORT, &gpio);   /* 三个引脚同在 GPIOB */

    Rgb_ShowIndex(RGB_COLOR_NONE);
}

void Rgb_SetColor(uint8_t r, uint8_t g, uint8_t b)
{
    rgb_write_pin(RGB_R_GPIO_PORT, RGB_R_GPIO_PIN, r);
    rgb_write_pin(RGB_G_GPIO_PORT, RGB_G_GPIO_PIN, g);
    rgb_write_blue(b);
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

void Rgb_SetManual(uint8_t r, uint8_t g, uint8_t b)
{
    s_mem_r    = (r != 0U) ? 1U : 0U;
    s_mem_g    = (g != 0U) ? 1U : 0U;
    s_mem_b    = (b != 0U) ? 1U : 0U;
    s_rgb_mode = RGB_MODE_MANUAL;
    s_power    = 1U;          /* 换色隐含"开灯"，否则换了颜色也看不到 */
}

void Rgb_GetManual(uint8_t *r, uint8_t *g, uint8_t *b)
{
    /* 关灯时对外报"全灭"，但 s_mem_* 保持原值，开灯时能恢复 */
    if (r != 0) { *r = (s_power != 0U) ? s_mem_r : 0U; }
    if (g != 0) { *g = (s_power != 0U) ? s_mem_g : 0U; }
    if (b != 0) { *b = (s_power != 0U) ? s_mem_b : 0U; }
}

void Rgb_SetPower(uint8_t on)
{
    s_power = (on != 0U) ? 1U : 0U;

    /* 开机默认是 RGB_MODE_OFF（灯灭）。如果开灯时模式还是 OFF，
     * RGB 任务会一直停在 OFF 分支不读手动颜色，灯就不会亮。
     * 所以这里顺手把模式切到 MANUAL。 */
    if ((s_power != 0U) && (s_rgb_mode == RGB_MODE_OFF)) {
        s_rgb_mode = RGB_MODE_MANUAL;
    }
}

uint8_t Rgb_GetPower(void)
{
    return s_power;
}
