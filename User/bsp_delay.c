/**
 * @file    bsp_delay.c
 * @brief   基于 DWT CYCCNT 的微秒延时（FreeRTOS 版）
 *
 * DWT（Data Watchpoint and Trace）单元寄存器地址（Cortex-M3 私有外设）：
 *   DEMCR  0xE000EDFC  —— 需置位 TRCENA(bit24) 才能用 DWT
 *   DWT->CTRL    0xE0001000
 *   DWT->CYCCNT  0xE0001004
 *
 * 本工程 CMSIS 版本较老，core_cm3.h 中没有 DWT_Type 定义，
 * 所以这里直接用地址访问，不依赖 CMSIS 头文件。
 */

#include "bsp_delay.h"
#include "stm32f10x.h"

/* ---- DWT 寄存器（自行定义，避免依赖 CMSIS 版本） ---- */
#define DWT_CTRL_REG        (*(volatile uint32_t *)0xE0001000UL)
#define DWT_CYCCNT_REG      (*(volatile uint32_t *)0xE0001004UL)
#define DEMCR_REG           (*(volatile uint32_t *)0xE000EDFCUL)

#define DEMCR_TRCENA_BIT    (1UL << 24)
#define DWT_CYCCNTENA_BIT   (1UL << 0)

/* 每微秒的 CPU 周期数：72MHz -> 72 */
static uint32_t s_cycles_per_us = 72UL;

void BspDelay_Init(void)
{
    uint32_t clk = SystemCoreClock;

    if (clk == 0UL) {
        clk = 72000000UL;                      /* 兜底：按 72MHz */
    }
    s_cycles_per_us = clk / 1000000UL;
    if (s_cycles_per_us == 0UL) {
        s_cycles_per_us = 1UL;
    }

    /* 先使能 DWT 模块的跟踪功能，再启动周期计数器 */
    DEMCR_REG     |= DEMCR_TRCENA_BIT;
    DWT_CYCCNT_REG = 0UL;
    DWT_CTRL_REG  |= DWT_CYCCNTENA_BIT;
}

void BspDelay_us(uint32_t us)
{
    uint32_t start;
    uint32_t need;

    /* 防止 us 过大导致 need 溢出：按 59s 上限截断 */
    if (us > 59000000UL) {
        us = 59000000UL;
    }

    start = DWT_CYCCNT_REG;
    need  = us * s_cycles_per_us;

    /* 无符号减法天然处理 32 位回绕 */
    while ((DWT_CYCCNT_REG - start) < need) {
        /* 忙等 */
    }
}

void BspDelay_ms(uint32_t ms)
{
    while (ms-- != 0UL) {
        BspDelay_us(1000UL);
    }
}
