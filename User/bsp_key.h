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

/* Key_Scan() 的返回值（可按位或） */
#define KEY_NONE    0x00U
#define KEY1_PRESS  0x01U   /* K1 单击 */
#define KEY2_PRESS  0x02U   /* K2 单击 */

/** 初始化 K1/K2 为输入（按 bsp.h 的有效电平配置上拉/下拉） */
void Key_Init(void);

/**
 * 按键扫描，需每 KEY_SCAN_MS(10ms) 调用一次。
 * @return KEY1_PRESS / KEY2_PRESS / KEY_NONE（可同时返回两个键）
 */
uint8_t Key_Scan(void);

#endif /* __BSP_KEY_H */
