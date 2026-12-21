/**
 * @file    bsp_usart.h
 * @brief   USART1 驱动（FreeRTOS 版）：中断接收 + 队列，发送带互斥锁
 *
 * 与裸机版本的区别：
 *   1) 接收：ISR 里不再直接置全局标志，而是把字节投递到 FreeRTOS 队列，
 *      由命令任务 xQueueReceive() 取走 —— 不会丢命令，也不占用主循环。
 *   2) 发送：多个任务（命令任务、DHT11 任务）都要打印，
 *      用互斥锁保护整条字符串输出，避免字符交错。
 *
 * 波特率 115200-8-N-1，PA9=TX / PA10=RX。
 */

#ifndef __BSP_USART_H
#define __BSP_USART_H

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

/**
 * 初始化 USART1 并使能接收中断。
 * @param rx_queue 接收字节队列（由 App 层创建后传入，ISR 会往里投递字节）
 */
void BspUsart_Init(QueueHandle_t rx_queue);

/** 发送 1 个字节（不带锁，内部使用；跨任务输出请用 BspUsart_Print*） */
void BspUsart_SendByte(uint8_t ch);

/** 加锁输出字符串（推荐在任务里使用） */
void BspUsart_PrintString(const char *s);

/** 加锁输出无符号整数 */
void BspUsart_PrintU32(uint32_t v);

/** 加锁输出有符号整数（负数带 '-' 号），用于打印传感器原始读数 */
void BspUsart_PrintS32(int32_t v);

/** 加锁输出一行（自动追加 \r\n） */
void BspUsart_PrintLine(const char *s);

/**
 * 无锁输出字符串。
 * 仅供故障处理函数（HardFault / 栈溢出钩子）使用：
 * 那些场景下任务可能已经损坏，再去拿互斥锁会死锁。
 */
void BspUsart_PrintRaw(const char *s);

#endif /* __BSP_USART_H */
