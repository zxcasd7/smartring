/**
 * @file    bsp_xpt2046.h
 * @brief   XPT2046 电阻触摸屏驱动（软件模拟 SPI，FreeRTOS 版）
 *
 * 硬件（野火指南者 STM32F103VET6 官方原理图）：
 *   XPT2046_PENIRQ -> PE4   触摸检测，低电平 = 有手指按下（不使用中断，轮询）
 *   XPT2046_CS      -> PD13  片选
 *   XPT2046_CLK     -> PE0   DCLK
 *   XPT2046_MOSI    -> PE2   DIN（MCU -> 触摸芯片）
 *   XPT2046_MISO    -> PE3   DOUT（触摸芯片 -> MCU）
 *
 * 与现有外设无冲突：
 *   LCD 走 FSMC，占用 PD0/1/4/5/7~11/14/15 与 PE1、PE7~PE15；
 *   DHT11 = PE6；K1 = PA0；K2 = PC13。
 *   本驱动用到的 PE0/PE2/PE3/PE4/PD13 全部空闲。
 *
 * 【CS 必须永久拉低】
 *   XPT2046 的 PENIRQ 在芯片掉电 / 未选中（CS 为高）时会被禁用，
 *   引脚恒为高电平。所以本驱动在 XPT2046_Init() 里把 CS 拉低后【就不再碰它】，
 *   与野火官方 bsp_xpt2046_lcd.c 的做法一致。
 *   如果改成"每次读完拉高 CS"，PENIRQ 永远不动作，表现为完全检测不到触摸。
 *
 * 【为什么不用中断】
 *   本工程只做"左右滑动切换屏幕"，轮询 15ms 一次已经足够，
 *   而且省掉了 EXTI + FreeRTOS 中断优先级的一堆麻烦。
 *
 * 【为什么用软件 SPI】
 *   指南者的触摸芯片没有接到硬件 SPI 外设上，官方例程也是软件模拟时序。
 */

#ifndef __BSP_XPT2046_H
#define __BSP_XPT2046_H

#include <stdint.h>

/* ============================================================
 * XPT2046 控制字（8 位）
 *   bit7    S   = 1 起始位
 *   bit6-4  A2A1A0   通道选择
 *   bit3    MODE     0 = 12 位分辨率
 *   bit2-1  PD1PD0   00 = 转换之间保持供电（PENIRQ 才能正常工作）
 * ============================================================ */
#define XPT2046_CMD_READ_Y   0x90U   /* 通道 Y+ -> 对应【屏幕水平方向】 */
#define XPT2046_CMD_READ_X   0xD0U   /* 通道 X+ -> 对应【屏幕垂直方向】 */
#define XPT2046_CMD_READ_Z1  0xB0U   /* 通道 Z1 -> 压力检测用 */
#define XPT2046_CMD_READ_Z2  0xC0U   /* 通道 Z2 -> 压力检测用 */

/**
 * 判定"有手指"的最小压力值。
 *
 * Z = Z1 + 4095 - Z2。没有手指时 Z 接近 0；手指按上去通常 > 400。
 * 取 200 是为了兼顾"轻触"和"不误判" —— 阈值太低会被噪声触发，
 * 太高会导致用力按才认。
 */
#define XPT_PRESSURE_MIN     200U

/**
 * 初始化触摸引脚：CLK / MOSI / CS 推挽输出，MISO / PENIRQ 上拉输入。
 * 内部会把 CS 永久拉低，并打两次转换把芯片从掉电模式唤醒。
 * 必须在调度器启动前调用（和其余外设一样）。
 */
void XPT2046_Init(void);

/**
 * 是否有手指按在屏幕上（只看 PENIRQ 引脚，最快）。
 * @return 1 = 按下，0 = 未按下
 */
uint8_t XPT2046_IsTouched(void);

/**
 * 读触摸压力 Z = Z1 + 4095 - Z2。
 * 手指按得越实值越大，完全没有手指时接近 0。
 * @return 压力值，0 表示没有触摸
 */
uint16_t XPT2046_ReadPressure(void);

/**
 * 更稳的触摸判定：PENIRQ 与压力值【任一】成立即认为有手指。
 *
 * PENIRQ 在每次 ADC 转换期间会被芯片禁用，排线接触不良时还可能恒高；
 * 压力值是软件读出来的，不受这些影响。两者互补，触摸任务用这个。
 *
 * @return 1 = 按下，0 = 未按下
 */
uint8_t XPT2046_IsTouchedRobust(void);

/**
 * 读一次原始 ADC（12 位，0~4095），不带滤波。
 * @param cmd XPT2046_CMD_READ_X 或 XPT2046_CMD_READ_Y
 */
uint16_t XPT2046_ReadAdc(uint8_t cmd);

/**
 * 读一次原始 ADC 并做去极值平均滤波（采样 5 次，去掉最大最小后求平均）。
 */
uint16_t XPT2046_ReadAdcFilter(uint8_t cmd);

/**
 * 读取"屏幕坐标系"下的两个原始 ADC 值（已按指南者接线做好轴映射，
 * 但【没有做校准】，所以数值不是像素，只是与屏幕位置单调对应的 0~4095）。
 *
 * 轴映射依据野火官方 STemWin 适配文件 GUI_X_Touch_Analog.c：
 *   屏幕 X（水平） <- XPT2046_CMD_READ_Y (0x90)
 *   屏幕 Y（垂直） <- XPT2046_CMD_READ_X (0xD0)
 *
 * @param sx 输出：屏幕水平方向的 ADC 值
 * @param sy 输出：屏幕垂直方向的 ADC 值
 */
void XPT2046_ReadScreenRaw(uint16_t *sx, uint16_t *sy);

#endif /* __BSP_XPT2046_H */
