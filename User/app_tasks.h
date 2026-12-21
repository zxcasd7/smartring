/**
 * @file    app_tasks.h
 * @brief   FreeRTOS 任务层：蜂鸣器 / RGB 灯 / DHT11 / 按键 / 命令分发
 *
 * 任务划分（对应原来的三份裸机代码）：
 *
 *   vBeepTask   蜂鸣器任务   —— 负责常响 / SOS 莫尔斯码时序
 *   vRgbTask    RGB 灯任务   —— 负责 500ms 轮换颜色 / 固定颜色
 *   vDht11Task  温湿度任务   —— 每 2s 读一次 DHT11 并串口打印
 *   vKeyTask    按键任务     —— 每 10ms 扫描 K1/K2，把按键事件投递到命令队列
 *   vTouchTask  触摸任务     —— 每 10ms 轮询 XPT2046，识别【点按】并投递换页命令
 *   vStepTask   计步任务     —— 每 20ms 读 MPU6050 加速度，识别摇动并累计步数
 *   vAppTask    命令任务     —— 消费命令队列，统一分发到蜂鸣器/RGB/DHT11/屏幕
 *
 * 任务间通信：
 *   命令队列 xCmdQueue  ：串口 ISR + 按键任务 -> 命令任务（uint8_t 命令码）
 *   任务通知            ：命令任务 -> 蜂鸣器任务 / RGB 任务（唤醒并切换模式）
 *   互斥锁              ：保护串口打印（bsp_usart.c 内部）
 *
 * 优先级（configMAX_PRIORITIES = 6，数值越大优先级越高）：
 *   vDht11Task  = 5  最高：它的数据阶段在临界区内，且读取周期固定
 *   vBeepTask   = 4  时序敏感：SOS 播放不能被长时间抢占
 *   vAppTask    = 3  命令分发
 *   vRgbTask    = 2  500ms 换色，实时性要求低
 *   vKeyTask    = 2  10ms 扫描
 *   vTouchTask  = 2  10ms 轮询
 *   vStepTask   = 2  20ms 采样；软件 I2C 读取较慢，不宜给太高优先级
 */

#ifndef __APP_TASKS_H
#define __APP_TASKS_H

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

/* 任务优先级 */
#define TASK_PRIO_DHT11     5U
#define TASK_PRIO_BEEP      4U
#define TASK_PRIO_APP       3U
#define TASK_PRIO_RGB       2U
#define TASK_PRIO_KEY       2U
#define TASK_PRIO_TOUCH     2U
#define TASK_PRIO_STEP      2U

/* 任务栈（单位：字，1 字 = 4 字节） */
#define TASK_STACK_BEEP     192U
#define TASK_STACK_RGB      192U
#define TASK_STACK_DHT11    256U
#define TASK_STACK_KEY      192U
#define TASK_STACK_TOUCH    192U
#define TASK_STACK_STEP     256U
#define TASK_STACK_APP      256U
/* 命令队列长度 */
#define CMD_QUEUE_LEN       16U

/* 栈水位诊断打印周期（ms） */
#define STACK_REPORT_MS     5000U

/* ============================================================
 * 触摸【点按】判定（XPT2046，12 位 ADC 原始值 0~4095）
 *
 * 判定为一次"点按"需要同时满足：
 *   1) 按下时长在 [TOUCH_TAP_MIN_MS, TOUCH_TAP_MAX_MS] 之间
 *   2) 按下期间手指最大偏移 |dx|、|dy| 都不超过 TOUCH_TAP_ADC_MAX
 *      （屏幕 240px 对应 0~4095，约 17 ADC/px，500 ≈ 30px 容差，
 *        手指点按时轻微抖动不会超）
 *   3) 距离上一次生效的点按超过 TOUCH_TAP_GAP_MS，防连击
 *
 * 【滑动已取消】原先用 |dx| >= 600 判定左右滑动，实际很难触发，
 * 现改为"手指点一下屏幕就换到下一屏"。只有 2 屏且页码循环，
 * 所以不需要区分方向。
 * ============================================================ */
#define TOUCH_SCAN_MS           10U     /* 触摸轮询周期 */
#define TOUCH_TAP_ADC_MAX       500     /* 点按允许的最大手指偏移（ADC 原始值） */
#define TOUCH_TAP_MIN_MS        20U     /* 按下太短（抖动）不算点按 */
#define TOUCH_TAP_MAX_MS        1000U   /* 按住太久（长按）不算点按 */
#define TOUCH_TAP_GAP_MS        200U    /* 两次点按的最小间隔，防连击 */

/**
 * 抬起防抖：连续这么多次都读到"未触摸"才认定手指真的抬起。
 *
 * 电阻屏抖动、XPT2046 在 ADC 转换期间会禁用 PENIRQ，
 * 都可能造成单次误读"未触摸"。若不做防抖，一次误读就会把
 * 按下时长截断成 10~20ms，被判成 "too short"，永远换不了屏。
 */
#define TOUCH_RELEASE_CNT       3U

/* ============================================================
 * 命令码（串口字符 / 按键事件共用同一套编码）
 * ============================================================ */
#define CMD_LED_RED         '1'    /* RGB 固定红灯 */
#define CMD_LED_OFF         '2'    /* RGB 全灭 */
#define CMD_BEEP_ON         '3'    /* 蜂鸣器常响 */
#define CMD_BEEP_OFF        '4'    /* 蜂鸣器停止 */
#define CMD_BEEP_SOS        '5'    /* 蜂鸣器播 SOS */
#define CMD_LED_CYCLE       '6'    /* RGB 开始循环换色 */
#define CMD_DHT_ON          '7'    /* 开启温湿度采集 */
#define CMD_DHT_OFF         '8'    /* 关闭温湿度采集 */
#define CMD_HELP            'h'    /* 打印帮助 */
#define CMD_SCREEN_BEEP     'b'    /* 蜂鸣器响/停（等同 K2） */
#define CMD_PAGE_NEXT_CHAR  'n'    /* 下一页（触摸不可用时的后备） */
#define CMD_PAGE_PREV_CHAR  'p'    /* 上一页（触摸不可用时的后备） */
#define CMD_TOUCH_DEBUG     'x'    /* 触摸自检：打印 PENIRQ 电平 + 原始 ADC */
#define CMD_STEP_CLEAR      'r'    /* 步数清零 */
#define CMD_STEP_DEBUG      'g'    /* 计步自检：打印三轴加速度与合加速度 */

/* 按键 / 触摸事件码（0x80 以上，避免和 ASCII 字符冲突） */
#define CMD_KEY1            0xA1U  /* K1：RGB 灯开/关（唯一功能，不换色、不动屏幕） */
#define CMD_KEY2            0xA2U  /* K2：蜂鸣器响/停（不动屏幕） */
#define CMD_TAP_PAGE        0xA3U  /* 手指点按屏幕 -> 换到下一屏 */

/** 创建队列并启动所有任务（调用后由 main 启动调度器） */
void App_CreateTasks(void);

/** 命令队列句柄（供 bsp_usart 的 ISR 使用） */
QueueHandle_t App_GetRxQueue(void);

#endif /* __APP_TASKS_H */
