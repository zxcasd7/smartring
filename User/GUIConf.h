/**
 * @file    GUIConf.h
 * @brief   STemWin 通用配置（FreeRTOS + 野火指南者）
 *
 * 与原厂模板的差别：
 *   1) GUI_OS 直接置 1：本工程使用 FreeRTOS，且由 GUI_X_FreeRTOS.c 提供
 *      加锁接口，允许多个任务调用 emWin API。
 *   2) GUI_SUPPORT_TOUCH 置 0：本工程只用 K1/K2 按键，不用电阻触摸屏，
 *      这样就不需要 XPT2046(SPI) 驱动，也去掉了 LCDConf 里的触摸校准。
 *   3) GUI_WINSUPPORT / GUI_SUPPORT_MEMDEV / GUI_SUPPORT_MOUSE 全部关闭：
 *      本工程只做整屏填色和文字点阵绘制，不用窗口管理器和内存设备，
 *      既省 RAM，也避免依赖高级特性（库与头文件版本不一致时这些最容易出问题）。
 *   4) GUI_USE_ARGB 置 0：配套的库是 STemWin 5.32，而头文件是 5.44，
 *      ARGB 是 5.40 之后才有的特性，关掉可以保证颜色宏含义与旧库一致。
 */

#ifndef GUICONF_H
#define GUICONF_H

/*********************************************************************
*
*       Multi layer/display support
*/
#define GUI_NUM_LAYERS            1

/*********************************************************************
*
*       Multi tasking support
*/
#define GUI_OS                    (1)   /* 使用 FreeRTOS，多任务安全 */

/*********************************************************************
*
*       Configuration of touch support
*/
#define GUI_SUPPORT_TOUCH         (0)   /* 不用触摸屏 */

/*********************************************************************
*
*       Default font
*/
#define GUI_DEFAULT_FONT          &GUI_Font6x8

/*********************************************************************
*
*         Configuration of available packages
*/
#define GUI_SUPPORT_MOUSE         (0)
#define GUI_WINSUPPORT            (0)   /* 不用窗口管理器 */
#define GUI_SUPPORT_MEMDEV        (0)   /* 不用内存设备 */
#define GUI_SUPPORT_DEVICES       (1)   /* 必须为 1：FlexColor 驱动需要 */

/*********************************************************************
*
*         ARGB support
*/
#define GUI_USE_ARGB              (0)

#endif  /* GUICONF_H */
