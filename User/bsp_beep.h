/**
 * @file    bsp_beep.h
 * @brief   蜂鸣器驱动（FreeRTOS 版）
 *
 * 硬件：PA8 -> 有源蜂鸣器。持续高电平即响，不要用方波驱动
 *       （有源蜂鸣器内部自带振荡器，快速通断反而让它不响/声音很弱）。
 *
 * 三种工作模式（由 Beep_SetMode 切换，由蜂鸣器任务负责执行）：
 *   BEEP_MODE_OFF  常闭
 *   BEEP_MODE_ON   常响
 *   BEEP_MODE_SOS  循环播放 SOS 莫尔斯码（··· --- ···）
 *
 * 与裸机版本的区别：
 *   裸机是在 250us 主循环里逐拍翻转 GPIO 并用计数器计时；
 *   FreeRTOS 版把时序表交给蜂鸣器任务，用 vTaskDelay / xTaskNotifyWait
 *   精确计时，CPU 在等待期间可以运行其它任务。
 */

#ifndef __BSP_BEEP_H
#define __BSP_BEEP_H

#include <stdint.h>

typedef enum {
    BEEP_MODE_OFF = 0,
    BEEP_MODE_ON  = 1,
    BEEP_MODE_SOS = 2
} BeepMode_t;

/** 初始化 PA8 为推挽输出，默认关闭 */
void Beep_Init(void);

/** 立即写电平（不推荐在任务外直接调用） */
void Beep_On(void);
void Beep_Off(void);

/** 设置工作模式（蜂鸣器任务会在下一个循环读取并生效） */
void Beep_SetMode(BeepMode_t mode);

/** 读取当前工作模式 */
BeepMode_t Beep_GetMode(void);

#endif /* __BSP_BEEP_H */
