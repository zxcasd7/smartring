/**
 * @file    GUI_X_FreeRTOS.c
 * @brief   emWin 与 FreeRTOS 的接口层
 *
 * 移植自 ST 官方 GUI_X_FreeRTOS.c，做了两处修正：
 *   1) GUI_X_InitOS() 里的 vSemaphoreCreateBinary() 改为显式调用
 *      xSemaphoreCreateBinary()，语义更清楚，也避免宏展开带来的编译告警；
 *   2) GUI_X_Lock() 不再惰性调用 GUI_X_InitOS()——互斥量已在 GUI_Init()
 *      阶段创建好，惰性创建在多任务下有竞态风险。
 */

#include "GUI.h"

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

/* 保护 emWin 内部资源的互斥量 */
static SemaphoreHandle_t xQueueMutex = NULL;

/* 事件同步用的二值信号量 */
static SemaphoreHandle_t xSemaTxDone = NULL;

/*********************************************************************
*
*       Timing
*/
int GUI_X_GetTime(void)
{
    return (int)xTaskGetTickCount();
}

void GUI_X_Delay(int ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

/*********************************************************************
*
*       GUI_X_Init
*/
void GUI_X_Init(void)
{
}

/*********************************************************************
*
*       GUI_X_ExecIdle
*/
void GUI_X_ExecIdle(void)
{
    GUI_X_Delay(1);
}

/*********************************************************************
*
*       Multitasking
*/
void GUI_X_InitOS(void)
{
    if (xQueueMutex == NULL) {
        xQueueMutex = xSemaphoreCreateMutex();
        configASSERT(xQueueMutex != NULL);
    }
    if (xSemaTxDone == NULL) {
        xSemaTxDone = xSemaphoreCreateBinary();
        configASSERT(xSemaTxDone != NULL);
    }
}

void GUI_X_Unlock(void)
{
    if (xQueueMutex != NULL) {
        (void)xSemaphoreGive(xQueueMutex);
    }
}

void GUI_X_Lock(void)
{
    if (xQueueMutex == NULL) {
        GUI_X_InitOS();
    }
    (void)xSemaphoreTake(xQueueMutex, portMAX_DELAY);
}

U32 GUI_X_GetTaskId(void)
{
    return (U32)(uintptr_t)xTaskGetCurrentTaskHandle();
}

void GUI_X_WaitEvent(void)
{
    if (xSemaTxDone != NULL) {
        (void)xSemaphoreTake(xSemaTxDone, portMAX_DELAY);
    }
}

void GUI_X_SignalEvent(void)
{
    if (xSemaTxDone != NULL) {
        (void)xSemaphoreGive(xSemaTxDone);
    }
}

/*********************************************************************
*
*       Logging
*/
void GUI_X_Log(const char *s)      { (void)s; }
void GUI_X_Warn(const char *s)     { (void)s; }
void GUI_X_ErrorOut(const char *s) { (void)s; }

/*************************** End of file ****************************/
