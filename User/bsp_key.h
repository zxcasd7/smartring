/**
 * @file    bsp_key.h
 * @brief   按键驱动（FreeRTOS 版）
 *
 * 硬件：K1 = PA0，K2 = PC13。
 *
 * 与裸机版本的区别：
 *   裸机版用 1ms 主循环 + 计数器做 20ms 消抖，K2 还额外用了 EXTI13 中断。
 *   FreeRTOS 版把扫描放到独立任务里，每 10ms 调一次 Key_Scan()，
 *   连续 KEY_DEBOUNCE_CNT(2) 次读数一致才认定状态改变（=20ms 消抖）。
 *   不再需要 EXTI 中断 —— 任务延时本身就足够精确，还省掉了
 *   EXTI 与 FreeRTOS 优先级配置的麻烦。
 */

#ifndef __BSP_KEY_H
#define __BSP_KEY_H

#include <stdint.h>

/* Key_Scan() 的返回值（可按位或）
 *
 * 每个按键提供三种事件：
 *   PRESS   —— 按下沿（消抖后确认按下的那一刻）
 *   RELEASE —— 抬起沿
 *   LONG    —— 长按（按住达到 KEY_LONG_MS 时触发一次，按住期间不再重复触发）
 */
#define KEY_NONE        0x00U
#define KEY1_PRESS      0x01U   /* K1 按下沿 */
#define KEY1_RELEASE    0x02U   /* K1 抬起沿 */
#define KEY1_LONG       0x04U   /* K1 长按 */
#define KEY2_PRESS      0x08U   /* K2 按下沿 */
#define KEY2_RELEASE    0x10U   /* K2 抬起沿 */
#define KEY2_LONG       0x20U   /* K2 长按 */

/** 判定为长按需要按住多久（ms）。必须大于普通单击的按下时长 */
#define KEY_LONG_MS     800U

/** 初始化 K1/K2 为输入（按 bsp.h 的有效电平配置上拉/下拉） */
void Key_Init(void);

/**
 * 按键扫描，需每 KEY_SCAN_MS(10ms) 调用一次。
 * @return 上表中的事件位（可同时返回多个事件，例如两个键同时按下）
 */
uint8_t Key_Scan(void);

/**
 * 读某个按键当前是否处于"按住"状态（已消抖）。
 * @param key 1 = K1，2 = K2
 * @return 1 = 按住，0 = 松开
 */
uint8_t Key_IsHeld(uint8_t key);

/**
 * 读取两个按键的原始引脚电平（不做消抖、不做有效电平换算）。
 * @return bit0 = K1 原始电平，bit1 = K2 原始电平
 *
 * 用途：诊断按键是否真的被检测到。串口打印这个值就能一眼看出
 * 有效电平配错（按下时读数不变）还是根本没人去扫（读数会变）。
 */
uint8_t Key_GetRawLevels(void);

#endif /* __BSP_KEY_H */
