/**
 * @file    main.c
 * @brief   野火指南者(STM32F103VET6) FreeRTOS 版：蜂鸣器 + RGB 灯 + DHT11 温湿度
 *
 * 由原来的三份裸机代码移植而来：
 *   main_灯蜂鸣器备份.c  -> bsp_beep.c / bsp_rgb.c / bsp_key.c + vBeepTask/vRgbTask/vKeyTask
 *   dht11_usart.c        -> bsp_dht11.c / bsp_usart.c + vDht11Task
 *   main.c(串口命令版)   -> vAppTask 命令分发
 *
 * 初始化顺序（不能乱）：
 *   1) NVIC 优先级分组 = 4（4 位抢占，0 位子优先级）—— FreeRTOS 强制要求
 *   2) DWT 延时初始化（给 DHT11 微秒时序用，替代被 FreeRTOS 占用的 SysTick）
 *   3) 创建命令队列（必须在开 USART 接收中断之前）
 *   4) 外设初始化：USART1 / 蜂鸣器 / RGB / DHT11 / 按键
 *   5) 创建任务 -> vTaskStartScheduler()
 *
 * 串口命令（115200-8-N-1）：
 *   '1' RGB 红灯常亮      '2' RGB 全灭
 *   '3' 蜂鸣器常响        '4' 蜂鸣器停止
 *   '5' 蜂鸣器播 SOS      '6' RGB 循环换色
 *   '7' 开启温湿度采集    '8' 关闭温湿度采集
 *   'h' 打印帮助
 *   K1 切换 SOS，K2 切换 RGB 循环
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "bsp.h"
#include "bsp_delay.h"
#include "bsp_usart.h"
#include "bsp_beep.h"
#include "bsp_rgb.h"
#include "bsp_dht11.h"
#include "bsp_key.h"
#include "app_tasks.h"

int main(void)
{
    /* ---- 1. NVIC 优先级分组 ----
     * FreeRTOS 要求使用 4 位全部作为抢占优先级的分组方式（PRIGROUP = 3），
     * 否则 configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 的换算会出错。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    /* ---- 2. DWT 微秒延时 ----
     * SysTick 已被 FreeRTOS 接管，DHT11 的微秒时序改用 DWT CYCCNT。 */
    BspDelay_Init();

    /* ---- 3. 创建队列与任务 ----
     * 队列要先建好，USART 中断里才能往里投递字节。 */
    App_CreateTasks();

    /* ---- 4. 外设初始化 ---- */
    BspUsart_Init(App_GetRxQueue());
    Beep_Init();
    Rgb_Init();
    Dht11_Init();
    Key_Init();

    /* ---- 5. 启动调度器 ----
     * 正常情况下不会返回；若返回说明堆内存不足（configTOTAL_HEAP_SIZE 太小）。 */
    vTaskStartScheduler();

    for (;;) {
        /* 不应到达这里 */
    }
}

/* ============================================================
 * FreeRTOS 钩子函数
 * ============================================================ */

/** 堆内存分配失败（configUSE_MALLOC_FAILED_HOOK = 1 时必须实现） */
void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    for (;;) {
        /* 停在这里便于调试：说明 configTOTAL_HEAP_SIZE 需要调大 */
    }
}
