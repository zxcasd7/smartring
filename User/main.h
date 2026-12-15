/**
 * @file    main.h
 * @brief   STM32F103VET6（野火指南者）寄存器定义 + 用户配置
 *
 * 功能：串口 char 命令控制 —— 输入 '1' 红灯亮、'2' 红灯灭、'3' 蜂鸣器响、
 *       '4' 蜂鸣器停；其余字符不响应。SysTick 提供精准 500ms 节拍时基。
 *
 * 硬件连接（野火指南者，改板子时改第 2 节宏即可）：
 *   USART1_TX -> PA9, USART1_RX -> PA10（板载 USB 转串口，接 USB 线即可）
 *   RGB 红灯  -> PB5（共阳，低电平点亮）
 *   蜂鸣器    -> PA8（板载有源蜂鸣器，高电平响，持续高电平即响，不要方波）
 *
 * 用法：Keil 新建 STM32F103VET6 工程，把 main.c + main.h 加入，
 *       使用 IDE 自带启动文件即可，无需标准库/HAL。
 */
#ifndef __MAIN_H
#define __MAIN_H

#include <stdint.h>

/* ============================================================
 * 1. 寄存器定义（STM32F103xE）
 * ============================================================ */
#define PERIPH_BASE         0x40000000UL
#define APB2PERIPH_BASE     (PERIPH_BASE  + 0x00010000UL)
#define AHBPERIPH_BASE      (PERIPH_BASE  + 0x00020000UL)

#define RCC_BASE            (AHBPERIPH_BASE  + 0x00001000UL)  /* 0x40021000 */
#define GPIOA_BASE          (APB2PERIPH_BASE + 0x00000800UL)  /* 0x40010800 */
#define GPIOB_BASE          (APB2PERIPH_BASE + 0x00000C00UL)  /* 0x40010C00 */
#define USART1_BASE         (APB2PERIPH_BASE + 0x00003800UL)  /* 0x40013800 */
#define NVIC_BASE           0xE000E100UL
#define SYSTICK_BASE        0xE000E010UL

typedef struct {
    volatile uint32_t CR;
    volatile uint32_t CFGR;
    volatile uint32_t CIR;
    volatile uint32_t APB2RSTR;
    volatile uint32_t APB1RSTR;
    volatile uint32_t AHBENR;
    volatile uint32_t APB2ENR;
    volatile uint32_t APB1ENR;
    volatile uint32_t BDCR;
    volatile uint32_t CSR;
} RCC_TypeDef;
#define RCC  ((RCC_TypeDef *)RCC_BASE)

typedef struct {
    volatile uint32_t CRL;   /* pin0~7  */
    volatile uint32_t CRH;   /* pin8~15 */
    volatile uint32_t IDR;
    volatile uint32_t ODR;
    volatile uint32_t BSRR;
    volatile uint32_t BRR;
    volatile uint32_t LCKR;
} GPIO_TypeDef;
#define GPIOA  ((GPIO_TypeDef *)GPIOA_BASE)
#define GPIOB  ((GPIO_TypeDef *)GPIOB_BASE)

/** USART1 寄存器（偏移按 F1 系列） */
typedef struct {
    volatile uint32_t SR;    /* 0x00 状态寄存器 */
    volatile uint32_t DR;    /* 0x04 数据寄存器 */
    volatile uint32_t BRR;   /* 0x08 波特率寄存器 */
    volatile uint32_t CR1;   /* 0x0C 控制寄存器1 */
    volatile uint32_t CR2;   /* 0x10 控制寄存器2 */
    volatile uint32_t CR3;   /* 0x14 控制寄存器3 */
    volatile uint32_t GTPR;  /* 0x18 */
} USART_TypeDef;
#define USART1  ((USART_TypeDef *)USART1_BASE)

/** NVIC：ISER 中断使能，USART1 中断号 37 -> ISER[1] bit5 */
typedef struct {
    volatile uint32_t ISER[2];        /* 0xE000E100 */
} NVIC_TypeDef;
#define NVIC  ((NVIC_TypeDef *)NVIC_BASE)

/** SysTick：系统定时器（中断方式产生精准节拍） */
typedef struct {
    volatile uint32_t CTRL;   /* 0x00 控制状态寄存器 */
    volatile uint32_t LOAD;   /* 0x04 重装载寄存器 */
    volatile uint32_t VAL;    /* 0x08 当前值寄存器 */
    volatile uint32_t CALIB;  /* 0x0C 校准寄存器 */
} SysTick_TypeDef;
#define SysTick  ((SysTick_TypeDef *)SYSTICK_BASE)

/* 系统时钟由 Keil 工程的 system_stm32f10x.c 提供（通常 72MHz） */
extern uint32_t SystemCoreClock;

/* ============================================================
 * 2. 用户配置区（按你的板子修改这里）
 * ============================================================ */
/* 串口波特率：固定 115200，串口助手也要设成 115200-8-N-1。
 * BRR 由 main.c 按当前系统时钟自动计算。 */
#define ECHO_BAUD           115200UL

/* USART1 -> GPIOA */
#define ECHO_TX_PIN         9U          /* PA9  = USART1_TX */
#define ECHO_RX_PIN         10U         /* PA10 = USART1_RX */
/* USART1 中断：IRQ37 -> ISER[1] 的 bit5 */
#define ECHO_USART_IRQ_INDEX 1U
#define ECHO_USART_IRQ_BIT   5U

/* RGB 红灯：PB5，共阳低电平点亮 */
#define LED_R_PORT          GPIOB
#define LED_R_PIN           5U
#define LED_ON              0U          /* 共阳低电平亮；共阴改为 1 */
#define LED_OFF             (1U - LED_ON)

/* 蜂鸣器：PA8，野火指南者板载"有源蜂鸣器"，高电平响。
 * 有源蜂鸣器内置振荡电路，给持续高电平即响；不要用方波/PWM 驱动
 * （快速通断反而使其不响或声音很弱）。官方资料：PA8 置高 -> 响。 */
#define BEEP_PORT           GPIOA
#define BEEP_PIN            8U
#define BEEP_ON             1U          /* PA8 高电平 -> 有源蜂鸣器响 */
#define BEEP_OFF            (1U - BEEP_ON)

/* ===== SysTick 精准节拍 ===== */
/* SysTick 中断周期 250us，2000 个节拍 = 精准 500ms。
 * 只作系统精准时基，不驱动蜂鸣器（有源蜂鸣器用直流电平，见上）。
 * 重载值由 main.c 按 SystemCoreClock 自动算（72MHz 时 LOAD=17999）。 */
#define TICK_US             250U        /* SysTick 中断周期：250us */
#define TICKS_PER_500MS     2000U       /* 500ms 对应的节拍数 */

/* 串口命令字符 */
#define CMD_LED_ON          '1'
#define CMD_LED_OFF         '2'
#define CMD_BEEP_ON         '3'
#define CMD_BEEP_OFF        '4'

#endif /* __MAIN_H */
