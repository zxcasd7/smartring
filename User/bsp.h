/**
 * @file    bsp.h
 * @brief   板级配置：野火指南者(STM32F103VET6) 引脚定义与外设选择
 *
 * 硬件连接（沿用之前裸机工程的接线，未做任何改动）：
 *   USART1_TX -> PA9    USART1_RX -> PA10   （板载 CH340G USB 转串口）
 *   RGB 红灯  -> PB5
 *   RGB 绿灯  -> PB0
 *   RGB 蓝灯  -> PB1    （共阳，低电平点亮）
 *   蜂鸣器    -> PA8    （板载有源蜂鸣器，高电平响，持续高电平即响）
 *   DHT11     -> PE6    （板载 4K7 上拉，MCU 用开漏输出）
 *   K1        -> PA0    （按键，按下为高电平）
 *   K2        -> PC13   （按键，按下为高电平）
 *
 * 时钟：SYSCLK = 72MHz，APB1 = 36MHz（定时器时钟 72MHz），APB2 = 72MHz。
 */

#ifndef __BSP_H
#define __BSP_H

#include "stm32f10x.h"

/* ============================================================
 * 1. RGB 三色灯（共阳，低电平点亮）
 * ============================================================ */
#define RGB_R_GPIO_PORT     GPIOB
#define RGB_R_GPIO_PIN      GPIO_Pin_5
#define RGB_R_RCC           RCC_APB2Periph_GPIOB

#define RGB_G_GPIO_PORT     GPIOB
#define RGB_G_GPIO_PIN      GPIO_Pin_0

#define RGB_B_GPIO_PORT     GPIOB
#define RGB_B_GPIO_PIN      GPIO_Pin_1

/* 共阳：0 = 点亮，1 = 熄灭。共阴板子把这里改成 1 / 0 即可 */
#define RGB_ON_LEVEL        0
#define RGB_OFF_LEVEL       1

/* RGB 循环换色周期（ms），原裸机用 TIM2 做 500ms，这里改用 vTaskDelay */
#define RGB_CYCLE_MS        500U

/* ============================================================
 * 2. 蜂鸣器（PA8，有源蜂鸣器）
 * ============================================================ */
#define BEEP_GPIO_PORT      GPIOA
#define BEEP_GPIO_PIN       GPIO_Pin_8
#define BEEP_RCC            RCC_APB2Periph_GPIOA

/* 有源蜂鸣器：PA8 持续高电平即响，不要用方波驱动 */
#define BEEP_ON_LEVEL       1
#define BEEP_OFF_LEVEL      0

/* SOS 莫尔斯码时序（ms）：点=150，划=450 */
#define SOS_DOT_MS          150U
#define SOS_DASH_MS         450U
#define SOS_GAP_MS          150U
#define SOS_LETTER_GAP_MS   450U
#define SOS_REPEAT_GAP_MS   1500U

/* ============================================================
 * 3. DHT11（PE6，开漏 + 外部上拉）
 * ============================================================ */
#define DHT11_GPIO_PORT     GPIOE
#define DHT11_GPIO_PIN      GPIO_Pin_6
#define DHT11_RCC           RCC_APB2Periph_GPIOE

/* DHT11 两次读取间隔至少 2s */
#define DHT11_PERIOD_MS     2000U
/* 上电后等待传感器稳定 */
#define DHT11_STARTUP_MS    2000U

/* DHT11 读取返回码 */
#define DHT11_OK            0U
#define DHT11_ERR_NO_LOW    1U   /* 等不到应答低电平（传感器没接/没上电） */
#define DHT11_ERR_NO_HIGH   2U   /* 等不到应答高电平 */
#define DHT11_ERR_NO_START  3U   /* 等不到数据位起始低电平 */
#define DHT11_ERR_BIT       4U   /* 数据位超时 */
#define DHT11_ERR_CHECKSUM  5U   /* 校验和错误 */

/* ============================================================
 * 4. 按键（K1=PA0，K2=PC13）
 * ============================================================ */
#define K1_GPIO_PORT        GPIOA
#define K1_GPIO_PIN         GPIO_Pin_0
#define K2_GPIO_PORT        GPIOC
#define K2_GPIO_PIN         GPIO_Pin_13
#define KEY_RCC             ( RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOC )

/* 1 = 按下为高电平；0 = 按下为低电平 */
#define K1_ACTIVE_LEVEL     1
#define K2_ACTIVE_LEVEL     1

/* 消抖：按键任务每 10ms 扫描一次，连续 2 次一致才确认（=20ms） */
#define KEY_SCAN_MS         10U
#define KEY_DEBOUNCE_CNT    2U

/* ============================================================
 * 5. USART1（PA9/PA10，115200-8-N-1）
 * ============================================================ */
#define DEBUG_USART         USART1
#define DEBUG_USART_RCC     RCC_APB2Periph_USART1
#define DEBUG_USART_IRQn    USART1_IRQn
#define DEBUG_TX_GPIO_PORT  GPIOA
#define DEBUG_TX_GPIO_PIN   GPIO_Pin_9
#define DEBUG_RX_GPIO_PORT  GPIOA
#define DEBUG_RX_GPIO_PIN   GPIO_Pin_10
#define DEBUG_GPIO_RCC      RCC_APB2Periph_GPIOA

#define DEBUG_BAUD          115200UL

/* USART1 中断抢占优先级：必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5) */
#define DEBUG_USART_PRIO    6U

#endif /* __BSP_H */
