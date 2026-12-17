/**
 * @file    bsp_rgb.h
 * @brief   RGB 三色灯驱动（FreeRTOS 版）
 *
 * 硬件：PB5=红 / PB0=绿 / PB1=蓝，共阳，低电平点亮。
 *
 * 三种工作模式（由 Rgb_SetMode 切换，由 RGB 任务负责执行）：
 *   RGB_MODE_OFF     全灭
 *   RGB_MODE_STATIC  固定显示某一颜色（0~6，见 Rgb_ShowIndex）
 *   RGB_MODE_CYCLE   每 RGB_CYCLE_MS(500ms) 自动轮换 7 种颜色
 *
 * 与裸机版本的区别：
 *   裸机用 TIM2 中断产生 500ms 节拍来换色；
 *   FreeRTOS 版直接用 vTaskDelay(500)，省掉了 TIM2 和它的中断，
 *   也避免了 TIM2 中断与调度器抢占优先级冲突的问题。
 */

#ifndef __BSP_RGB_H
#define __BSP_RGB_H

#include <stdint.h>

typedef enum {
    RGB_MODE_OFF = 0,
    RGB_MODE_STATIC = 1,
    RGB_MODE_CYCLE = 2
} RgbMode_t;

/* 颜色索引：0~6 为 7 种颜色，7 表示全灭 */
#define RGB_COLOR_RED      0U
#define RGB_COLOR_GREEN    1U
#define RGB_COLOR_BLUE     2U
#define RGB_COLOR_YELLOW   3U
#define RGB_COLOR_CYAN     4U
#define RGB_COLOR_MAGENTA  5U
#define RGB_COLOR_WHITE    6U
#define RGB_COLOR_NONE     7U
#define RGB_COLOR_COUNT    7U

/** 初始化 PB5/PB0/PB1 为推挽输出，默认全灭 */
void Rgb_Init(void);

/** 直接设置三色电平：1=点亮该色，0=熄灭 */
void Rgb_SetColor(uint8_t r, uint8_t g, uint8_t b);

/** 按颜色索引显示（0~6），idx >= 7 时全灭 */
void Rgb_ShowIndex(uint8_t idx);

/** 设置工作模式 */
void Rgb_SetMode(RgbMode_t mode);
RgbMode_t Rgb_GetMode(void);

/** 设置 STATIC 模式下显示的颜色索引 */
void Rgb_SetStaticIndex(uint8_t idx);
uint8_t Rgb_GetStaticIndex(void);

#endif /* __BSP_RGB_H */
