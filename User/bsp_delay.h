/**
 * @file    bsp_delay.h
 * @brief   微秒/毫秒延时（FreeRTOS 版）
 *
 * 重要说明 —— 为什么不能用原来的 SysTick 方案：
 *   裸机工程里 delay_us() 和 250us 节拍都是靠 SysTick 实现的。
 *   FreeRTOS 启动后 SysTick 被内核接管（xPortSysTickHandler 提供 1ms 节拍），
 *   任何用户代码再改写 SysTick->LOAD/CTRL 都会破坏 FreeRTOS 的时基，
 *   导致任务延时错乱甚至卡死。
 *
 *   因此本文件改用 Cortex-M3 内核自带的 DWT 数据观察点单元的
 *   CYCCNT 周期计数器（32 位自由运行，HCLK=72MHz 时 1us = 72 个周期）。
 *   它不占用任何外设，也不受 FreeRTOS 调度影响，可在任务/中断中安全使用。
 *
 * 使用限制：
 *   - 阻塞式忙等，调用期间不会让出 CPU。毫秒级延时请优先用 vTaskDelay()。
 *   - 单次最长约 59 秒（2^32 / 72MHz），超出请分次调用。
 */

#ifndef __BSP_DELAY_H
#define __BSP_DELAY_H

#include <stdint.h>

/** 初始化 DWT 周期计数器（必须在任何 delay 调用之前执行一次） */
void BspDelay_Init(void);

/** 微秒级阻塞延时 */
void BspDelay_us(uint32_t us);

/** 毫秒级阻塞延时（忙等，不让出 CPU；任务中建议用 vTaskDelay） */
void BspDelay_ms(uint32_t ms);

#endif /* __BSP_DELAY_H */
