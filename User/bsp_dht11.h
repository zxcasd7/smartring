/**
 * @file    bsp_dht11.h
 * @brief   DHT11 温湿度驱动（FreeRTOS 版）
 *
 * 硬件：PE6（板载 4K7 上拉到 3V3，MCU 侧用开漏输出即可）。
 *
 * 与裸机版本的区别（这是移植的重点）：
 *   1) 延时源：裸机用 SysTick 自由计数器；FreeRTOS 下 SysTick 被内核占用，
 *      改用 DWT 的 CYCCNT（bsp_delay.c）。
 *   2) 时序保护：DHT11 的 40bit 数据阶段是微秒级时序，
 *      如果中途被更高优先级任务抢占，位判定就会错位。
 *      所以数据阶段整体放在临界区（taskENTER_CRITICAL）内，
 *      约 4~5ms，期间不会发生任务切换和中断抢占。
 *   3) 起始信号：主机拉低 18~30ms，这段用 vTaskDelay(20)，
 *      不关中断、不占 CPU，让其它任务正常运行。
 *   4) 读取周期：裸机是 delay_ms(2000) 死等；FreeRTOS 下用 vTaskDelay，
 *      等待期间 CPU 完全空闲。
 */

#ifndef __BSP_DHT11_H
#define __BSP_DHT11_H

#include <stdint.h>

/** 最近一次成功读取的温湿度（供 GUI 任务显示） */
typedef struct {
    uint8_t valid;      /* 1 = 已有有效数据，0 = 还没有读到过 */
    uint8_t temp_neg;   /* 1 = 温度为负 */
    uint8_t temp_int;   /* 温度整数部分 */
    uint8_t temp_dec;   /* 温度小数部分 */
    uint8_t humi_int;   /* 湿度整数部分 */
    uint8_t humi_dec;   /* 湿度小数部分 */
} Dht11_Data_t;

/**
 * 初始化 PE6 为开漏输出并释放总线。
 * 注意：DHT11 上电后需要至少 1~2s 才能稳定，调用方应先延时再读取。
 */
void Dht11_Init(void);

/**
 * 读取一次完整数据（40bit）。
 * @param buf 输出 5 字节：buf[0] 湿度整数, buf[1] 湿度小数,
 *            buf[2] 温度整数, buf[3] 温度小数(bit7=负号), buf[4] 校验
 * @return DHT11_OK(0) 成功，其余为错误码（见 bsp.h）
 *
 * 注意：本函数内部会进入临界区约 5ms，调用它的任务优先级不宜过低。
 */
uint8_t Dht11_Read(uint8_t *buf);

/** 采集使能控制（由 DHT11 任务查询） */
void Dht11_SetEnable(uint8_t en);
uint8_t Dht11_GetEnable(void);

/**
 * 保存最近一次成功读取的数据（由 DHT11 任务调用）。
 * 内部用互斥量保护，可与 Dht11_GetLatest() 并发访问。
 */
void Dht11_StoreLatest(const uint8_t *buf);

/**
 * 取出最近一次成功读取的数据（由 GUI 任务调用）。
 * @return 1 = 取到有效数据，0 = 还没有读到过
 */
uint8_t Dht11_GetLatest(Dht11_Data_t *out);

#endif /* __BSP_DHT11_H */
