/**
 * @file    GUIConf.c
 * @brief   STemWin 内存配置
 *
 * STM32F103ZE 片上 RAM 只有 64KB，还要给 FreeRTOS 堆（16KB）和各任务栈用，
 * 所以这里给 emWin 分配 8KB。
 *
 * 注意：原厂模板这里是 32KB，并 #include "./sram/bsp_fsmc_sram.h" 打算用外部 SRAM，
 * 但本工程没有外部 SRAM 驱动，所以直接用片上 RAM 的静态数组。
 * 8KB 对"整屏填色 + 点阵文字"这种用法绰绰有余（不创建窗口、不用内存设备）。
 */

#include "GUI.h"

/* 分配给 emWin 的字节数 */
#define GUI_NUMBYTES  ( 1024 * 8 )

/* 静态内存池（8 字节对齐） */
static U32 extMem[GUI_NUMBYTES / 4];

/**
 * @brief 设置 emWin 可用的内存池，GUI_Init() 内部会调用
 */
void GUI_X_Config(void)
{
    GUI_ALLOC_AssignMemory(extMem, GUI_NUMBYTES);
}

/*************************** End of file ****************************/
