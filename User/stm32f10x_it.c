/**
  ******************************************************************************
  * @file    stm32f10x_it.c
  * @brief   中断服务程序（FreeRTOS 版）
  *
  * 与裸机版的关键区别：
  *   SVC_Handler / PendSV_Handler / SysTick_Handler 这三个异常已交给 FreeRTOS
  *   （FreeRTOSConfig.h 中把 vPortSVCHandler / xPortPendSVHandler /
  *    xPortSysTickHandler 映射成了这三个名字）。
  *   因此本文件里【绝对不能】再定义这三个函数，否则链接时报重复定义错误。
  *
  *   裸机版 main.c 里的 SysTick_Handler（250us 节拍）也必须删除，
  *   否则会与 FreeRTOS 的 xPortSysTickHandler 冲突。
  *
  * 外设中断：
  *   USART1_IRQHandler 定义在 bsp_usart.c（接收字节 -> 队列）
  ******************************************************************************
  */

#include "stm32f10x_it.h"
#include "bsp_usart.h"

/* Private functions ---------------------------------------------------------*/

/******************************************************************************/
/*            Cortex-M3 Processor Exceptions Handlers                         */
/******************************************************************************/

/**
  * @brief  This function handles NMI exception.
  */
void NMI_Handler(void)
{
}

/**
  * @brief  This function handles Hard Fault exception.
  *
  * 原来这里是静默死循环，出问题时完全看不出发生了什么。
  * 现在先用无锁串口打印一条提示再停住 —— 串口助手上一眼就能看到崩了。
  */
void HardFault_Handler(void)
{
  BspUsart_PrintRaw("\r\n[FATAL] HardFault\r\n");
  while (1)
  {
  }
}

/**
  * @brief  This function handles Memory Manage exception.
  */
void MemManage_Handler(void)
{
  BspUsart_PrintRaw("\r\n[FATAL] MemManage fault\r\n");
  while (1)
  {
  }
}

/**
  * @brief  This function handles Bus Fault exception.
  */
void BusFault_Handler(void)
{
  BspUsart_PrintRaw("\r\n[FATAL] BusFault\r\n");
  while (1)
  {
  }
}

/**
  * @brief  This function handles Usage Fault exception.
  */
void UsageFault_Handler(void)
{
  BspUsart_PrintRaw("\r\n[FATAL] UsageFault\r\n");
  while (1)
  {
  }
}

/**
  * @brief  This function handles Debug Monitor exception.
  */
void DebugMon_Handler(void)
{
}

/* 注意：SVC_Handler / PendSV_Handler / SysTick_Handler 已由 FreeRTOS 接管，
 *       本文件不再定义（见文件头说明）。 */

/******************************************************************************/
/*                 STM32F10x Peripherals Interrupt Handlers                   */
/******************************************************************************/
/* USART1_IRQHandler 见 bsp_usart.c */
