/**
 * @file    FreeRTOSConfig.h
 * @brief   野火指南者(STM32F103VET6) FreeRTOS V9.0.0 配置文件
 *
 * 说明：
 *   - 系统时钟 72MHz（SYSCLK_FREQ_72MHz），FreeRTOS 节拍 1ms
 *   - 内存管理使用 heap_4.c（支持内存碎片合并），堆大小 12KB
 *   - NVIC 优先级分组固定为 4（4 位抢占优先级，0 位子优先级）
 *   - 所有会调用 FreeRTOS "FromISR" API 的中断，其抢占优先级数值必须
 *     >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY（本工程 = 5），
 *     否则会触发 configASSERT。
 *
 * 关键移植点（与裸机工程最大的区别）：
 *   SysTick 已被 FreeRTOS 接管（原裸机代码用它做 250us 时基 / 1us 延时）。
 *   因此：
 *     1) 原来的 systick_tick_init() / systick_us_init() 必须删除；
 *     2) 周期延时改用 vTaskDelay() / vTaskDelayUntil()；
 *     3) 微秒级延时改用 DWT 的 CYCCNT（见 bsp_delay.c）；
 *     4) SysTick_Handler 交给 FreeRTOS 的 xPortSysTickHandler。
 */

#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#include <stdint.h>

/*-----------------------------------------------------------
 * 调度器与时钟
 *----------------------------------------------------------*/
#define configUSE_PREEMPTION                    1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION 0
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configCPU_CLOCK_HZ                      ( ( unsigned long ) 72000000UL )
#define configTICK_RATE_HZ                      ( ( TickType_t ) 1000 )

/*-----------------------------------------------------------
 * 任务与堆
 *----------------------------------------------------------*/
#define configMAX_PRIORITIES                    ( 6 )
#define configMINIMAL_STACK_SIZE                ( ( unsigned short ) 128 )
#define configTOTAL_HEAP_SIZE                   ( ( size_t ) ( 24 * 1024 ) )
#define configMAX_TASK_NAME_LEN                 ( 16 )
#define configUSE_16_BIT_TICKS                  0
#define configIDLE_SHOULD_YIELD                 1
#define configUSE_TASK_NOTIFICATIONS            1
#define configUSE_MUTEXES                       1
#define configUSE_COUNTING_SEMAPHORES           1
#define configQUEUE_REGISTRY_SIZE               0
/* 打开栈溢出检查：GUI 任务跑 emWin，栈用量大，静默溢出会踩坏相邻任务
 * （实测中"屏幕亮但 K1 无反应"就是这么来的），必须能被发现。 */
#define configCHECK_FOR_STACK_OVERFLOW          2
#define configUSE_MALLOC_FAILED_HOOK            1
#define configUSE_TRACE_FACILITY                0
#define configUSE_TIMERS                        0

/* 协程：本工程不用 */
#define configUSE_CO_ROUTINES                   0
#define configMAX_CO_ROUTINE_PRIORITIES         ( 2 )

/*-----------------------------------------------------------
 * 可选 API
 *----------------------------------------------------------*/
#define INCLUDE_vTaskPrioritySet                1
#define INCLUDE_uxTaskPriorityGet               1
#define INCLUDE_vTaskDelete                     1
#define INCLUDE_vTaskCleanUpResources           0
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_vTaskDelayUntil                 1
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_xTaskGetSchedulerState          1
#define INCLUDE_xTaskGetIdleTaskHandle          0
#define INCLUDE_uxTaskGetStackHighWaterMark     1

/*-----------------------------------------------------------
 * 中断优先级（Cortex-M3，4 位抢占优先级）
 *
 *   configKERNEL_INTERRUPT_PRIORITY      = 最低优先级（255 = 0xFF）
 *   configMAX_SYSCALL_INTERRUPT_PRIORITY = 191 (0xB0)，即优先级 11
 *
 *   对应 ST 库 0~15 的写法：
 *     configLIBRARY_KERNEL_INTERRUPT_PRIORITY      = 15（最低）
 *     configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5
 *
 *   凡是 ISR 里调用 xQueueSendFromISR / vTaskNotifyGiveFromISR 等 API 的，
 *   其 NVIC 抢占优先级必须 >= 5（本工程 USART1 用 6）。
 *----------------------------------------------------------*/
#define configKERNEL_INTERRUPT_PRIORITY                 255
#define configMAX_SYSCALL_INTERRUPT_PRIORITY            191
#define configLIBRARY_KERNEL_INTERRUPT_PRIORITY         15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY    5

/*-----------------------------------------------------------
 * 断言：出错时关中断并死循环，方便调试定位
 *----------------------------------------------------------*/
#define configASSERT( x )                                       \
    do {                                                        \
        if( ( x ) == 0 ) {                                      \
            taskDISABLE_INTERRUPTS();                           \
            for( ;; );                                          \
        }                                                       \
    } while( 0 )

/*-----------------------------------------------------------
 * 把 FreeRTOS 的三个内核异常处理函数映射到启动文件里的弱符号名，
 * 这样无需改动 startup_stm32f10x_hd.s。
 *
 * 注意：User/stm32f10x_it.c 中原有的 SVC_Handler / PendSV_Handler /
 *       SysTick_Handler 空实现必须删除，否则链接时报重复定义。
 *----------------------------------------------------------*/
#define vPortSVCHandler     SVC_Handler
#define xPortPendSVHandler  PendSV_Handler
#define xPortSysTickHandler SysTick_Handler

#endif /* FREERTOS_CONFIG_H */
