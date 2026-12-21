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
 *   'b' 蜂鸣器响/停
 *   'n' 下一页            'p' 上一页（与手指点按等效，触摸不可用时的后备手段）
 *   'x' 触摸自检          'g' 计步自检（打印 MPU6050 三轴与合加速度）
 *   'r' 步数清零
 *   'h' 打印帮助
 *   K1 RGB 灯开/关（不换色、不动屏幕），K2 蜂鸣器响/停
 *   K2 蜂鸣器响/停
 *   手指点一下屏幕 —— 在第 1 屏(温湿度+步数)与第 2 屏(李政辉 249051191046)之间切换
 *   摇一下板子 —— 步数 +1（MPU6050 加速度计，SCL=PB6 / SDA=PB7）
 *   （屏幕换色功能已取消，背景固定单色）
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
#include "bsp_xpt2046.h"
#include "app_tasks.h"
#include "lcd/bsp_ili9341_lcd_emwin.h"

/** 打印 4 位十六进制（自检用，不依赖 printf） */
static void print_hex16(uint16_t v)
{
    static const char digit[] = "0123456789ABCDEF";
    uint8_t i;

    BspUsart_PrintString("0x");
    for (i = 0U; i < 4U; i++) {
        BspUsart_SendByte((uint8_t)digit[(v >> (12U - (uint8_t)(i * 4U))) & 0x0FU]);
    }
    BspUsart_PrintLine("");
}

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

    /* ---- 4. 串口初始化（后面的自检要靠它输出诊断信息） ---- */
    BspUsart_Init(App_GetRxQueue());

    /* ---- 5. LCD 初始化 + 硬件自检 ----
     *
     * 必须在 GUI_Init() 之前完成，原因有两个：
     *   a) STemWin 的 LCD_X_Config() 要读 lcdid 来选颜色转换方式，
     *      如果这里不先初始化，LCD_X_Config() 读到的 lcdid 是 0；
     *   b) 先绕过 STemWin 直接刷一屏纯色，可以立刻判断
     *      "屏幕不亮"是硬件/驱动问题，还是 STemWin 配置问题：
     *        这里能看到红色  -> 硬件正常，问题在 STemWin 侧
     *        这里依然全黑    -> 背光引脚 / FSMC 接线 / 屏幕本身的问题
     */
    ILI9341_Init();

    BspUsart_PrintLine("");
    BspUsart_PrintLine("======== LCD self test ========");
    BspUsart_PrintString("LCD ID  = ");
    print_hex16(lcdid);
    BspUsart_PrintString("expect  = 0x9341 (ILI9341) or 0x7789 (ST7789V)");
    BspUsart_PrintLine("");

    if (lcdid == 0x9341U) {
        BspUsart_PrintLine("-> ILI9341 detected");
    } else if (lcdid == 0x7789U) {
        BspUsart_PrintLine("-> ST7789V detected");
    } else {
        BspUsart_PrintLine("-> WARNING: ID not recognised, FSMC read may have failed");
    }

    /* 直接刷一屏红色（不经过 STemWin） */
    ILI9341_FillScreen(ILI9341_COLOR_RED);
    BspUsart_PrintLine("screen filled RED (no STemWin)");
    BspUsart_PrintLine("================================");
    BspUsart_PrintLine("");

    /* ---- 6. 其余外设初始化 ---- */
    Beep_Init();
    Rgb_Init();
    Dht11_Init();
    Key_Init();
    XPT2046_Init();

    BspUsart_PrintString("TOUCH PENIRQ idle level = ");
    BspUsart_PrintU32((uint32_t)GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_4));
    BspUsart_PrintLine(" (expect 1 = no touch)");

    /* ---- 7. 启动调度器 ----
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
    BspUsart_PrintRaw("\r\n[FATAL] malloc failed: increase configTOTAL_HEAP_SIZE\r\n");
    taskDISABLE_INTERRUPTS();
    for (;;) {
        /* 停在这里便于调试：说明 configTOTAL_HEAP_SIZE 需要调大 */
    }
}

/** 栈溢出（configCHECK_FOR_STACK_OVERFLOW = 2 时必须实现） */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;

    BspUsart_PrintRaw("\r\n[FATAL] stack overflow in task: ");
    BspUsart_PrintRaw(pcTaskName);
    BspUsart_PrintRaw("\r\n");
    taskDISABLE_INTERRUPTS();
    for (;;) {
        /* 停在这里：把该任务的栈（gui_task.h / app_tasks.h 里的 TASK_STACK_*）调大 */
    }
}
