/**
 * @file    gui_task.h
 * @brief   屏幕显示任务：两屏点按切换
 *
 * 【绘制方式】直接写 ILI9341 的 GRAM，【不经过 STemWin】。
 *   STemWin 5.32 库与 5.44 头文件版本不一致，其绘制链路在本板上从未被验证
 *   可用（表现为"屏幕亮但一个字都不显示"）。直接写 GRAM 的路径已被 main()
 *   里的自检刷屏验证过可用，所以屏幕文字走这条路。
 *
 * 屏幕内容（共 2 屏，用手指【点按】屏幕切换）：
 *   第 1 屏：温湿度两行（Temp / Humi），【恒定显示】，没有任何开关；
 *            下面一行步数（Step），摇一下板子记一步
 *   第 2 屏："李政辉 / 249051191046"（点阵来自 gui_text_data.h）
 *   两屏底部都有页码指示块 + "tap to switch" 提示。
 *
 * 状态所有权：
 *   页码 s_page 由【命令任务】持有（app_tasks.c），本任务只负责画。
 *   温湿度文字【恒定显示】，没有开关 —— 任何按键或命令都不能隐藏它。
 *
 * 重绘分两级：
 *   GUI_EVT_REDRAW  —— 整屏重绘（换页）
 *   GUI_EVT_SENSOR  —— 只重绘温湿度区域（DHT11 每 2s 上报一次）
 *   温湿度区域单独重绘，是为了避免每 2 秒整屏清屏导致闪烁。
 *
 * 按键 / 触摸分工（由命令任务 app_tasks.c 决定，本任务只负责画）：
 *   K1          —— RGB 灯换色（不碰屏幕）
 *   K2          —— 蜂鸣器响 / 停（不动屏幕）
 *   手指点按屏幕   —— 在第 1 屏与第 2 屏之间切换
 */

#ifndef __GUI_TASK_H
#define __GUI_TASK_H

#include "FreeRTOS.h"
#include "task.h"
#include <stdint.h>

/* 任务优先级与栈
 * 栈给到 1024 字(4KB)：屏幕重绘会用到较大的局部缓冲（字符串拼装），
 * 原先 512 字会溢出并踩坏相邻任务（表现为"屏幕亮但 K1 无反应"）。 */
#define TASK_PRIO_GUI        1U      /* 最低：整屏重绘耗时较长，不应抢占实时任务 */
#define TASK_STACK_GUI       1024U

/* 通知事件位 */
#define GUI_EVT_REDRAW       0x01UL  /* 整屏重绘 */
#define GUI_EVT_SENSOR       0x02UL  /* 只重绘温湿度区域 */
#define GUI_EVT_STEP         0x04UL  /* 只重绘步数区域 */

/* 页码 */
#define GUI_PAGE_SENSOR      0U      /* 第 1 屏：温湿度 + 步数 */
#define GUI_PAGE_NAME        1U      /* 第 2 屏：李政辉 249051191046 */
#define GUI_PAGE_COUNT       2U

/**
 * 创建 GUI 任务。
 * 必须在调度器启动前调用；内部保存任务句柄，
 * 这样即使 K1 在 GUI 任务首次运行前就被按下，通知也不会丢。
 */
void Gui_CreateTask(void);

/** 获取 GUI 任务句柄（供命令任务打印栈水位诊断用） */
TaskHandle_t Gui_GetHandle(void);

/** 设置当前页（越界自动取模），不触发重绘；调用方随后要调 Gui_NotifyRedraw() */
void Gui_SetPage(uint8_t page);
uint8_t Gui_GetPage(void);

/** 换页：dir = +1 下一页，-1 上一页；页码循环 */
void Gui_SwitchPage(int8_t dir);

/** 通知 GUI 任务整屏重绘 */
void Gui_NotifyRedraw(void);

/** 通知 GUI 任务：温湿度有新数据，只重绘温湿度区域 */
void Gui_NotifySensorUpdate(void);

/** 通知 GUI 任务：步数变了，只重绘步数区域 */
void Gui_NotifyStepUpdate(void);

/** 设置 / 读取累计步数（由步数任务写入，GUI 任务只读） */
void     Gui_SetStepCount(uint32_t count);
uint32_t Gui_GetStepCount(void);

/** 设置 / 读取 MPU6050 是否可用（不可用时步数行显示 "no sensor"） */
void    Gui_SetSensorOk(uint8_t ok);
uint8_t Gui_GetSensorOk(void);

#endif /* __GUI_TASK_H */
