/**
 * @file    bsp_ili9341_lcd_emwin.h
 * @brief   野火指南者 3.2 寸 ILI9341 液晶屏驱动（FSMC 8080 接口，STemWin 专用）
 *
 * 硬件连接（野火指南者 STM32F103VET6，官方原理图）：
 *   控制线：
 *     FSMC_NE1 (片选 CS)  -> PD7
 *     FSMC_A16 (数据/命令 DC) -> PD11
 *     FSMC_NWE (写使能 WR) -> PD5
 *     FSMC_NOE (读使能 RD) -> PD4
 *     LCD_RST  (复位)     -> PE1   （低电平复位）
 *     LCD_BK   (背光)     -> PD12  （低电平点亮）
 *   数据线（16 位 RGB565）：
 *     D0 =PD14  D1 =PD15  D2 =PD0   D3 =PD1
 *     D4 =PE7   D5 =PE8   D6 =PE9   D7 =PE10
 *     D8 =PE11  D9 =PE12  D10=PE13  D11=PE14
 *     D12=PE15  D13=PD8   D14=PD9   D15=PD10
 *
 * 地址映射原理：
 *   FSMC Bank1 NORSRAM1 基地址 = 0x60000000。
 *   DC 脚接在 FSMC_A16 上，16 位数据宽度下 A16 对应字节偏移 2^17 = 0x20000，
 *   所以：
 *     写命令 -> 访问 0x60000000（A16=0，DC=低）
 *     写数据 -> 访问 0x60020000（A16=1，DC=高）
 *   这两个地址就是 STemWin 的 LCDConf_FlexColor.c 里用到的
 *   macFSMC_ILI9341_REG / macFSMC_ILI9341_RAM。
 */

#ifndef __BSP_ILI9341_LCD_EMWIN_H
#define __BSP_ILI9341_LCD_EMWIN_H

#include "stm32f10x.h"

/* ============================================================
 * FSMC 地址（供 STemWin 的 LCDConf 使用）
 * ============================================================ */
#define macFSMC_ILI9341_REG     (*(volatile uint16_t *)0x60000000UL)  /* A16=0 写命令 */
#define macFSMC_ILI9341_RAM     (*(volatile uint16_t *)0x60020000UL)  /* A16=1 写数据 */

/* ============================================================
 * 屏幕物理尺寸（竖屏 240x320）
 * ============================================================ */
#define macILI9341_Default_Max_Width    240U
#define macILI9341_Default_Max_Heigth   320U

/* ============================================================
 * 屏幕 ID
 * ============================================================ */
#define LCDID_ILI9341     0x9341U
#define LCDID_ST7789V     0x7789U

/** 屏幕 ID（ILI9341_Init 内部读取，供 LCDConf 判断控制器型号） */
extern uint16_t lcdid;

/**
 * 初始化 LCD：FSMC 引脚 -> FSMC 时序 -> 硬件复位 -> 寄存器配置 -> 打开背光。
 *
 * 【必须先于 GUI_Init() 调用】STemWin 的 LCD_X_Config() 会读 lcdid 来决定
 * 颜色转换方式（ILI9341 用 GUICC_565，ST7789V 用 GUICC_M565）。
 * 如果等到 LCD_X_DisplayDriver(LCD_X_INITCONTROLLER) 才初始化，
 * 那时 lcdid 还是 0，LCD_X_Config() 只能走默认分支。
 *
 * 本函数可重复调用：第二次及以后直接返回，不会重复初始化。
 */
void ILI9341_Init(void);

/** 是否已经初始化过 */
uint8_t ILI9341_IsInited(void);

/** 读取屏幕 ID（0xD3 指令） */
uint16_t ILI9341_ReadID(void);

/** 背光控制：1 = 点亮，0 = 熄灭 */
void ILI9341_BackLight(uint8_t on);

/**
 * 不依赖 STemWin 的整屏填充（用于硬件自检）。
 * 直接通过 FSMC 写 GRAM，绕过 emWin，可以用来判断
 * "屏幕不亮"到底是硬件/驱动问题，还是 STemWin 配置问题。
 *
 * @param rgb565 RGB565 颜色值，例如 0xF800 = 红, 0x07E0 = 绿, 0x001F = 蓝
 */
void ILI9341_FillScreen(uint16_t rgb565);

/** RGB565 颜色宏（自检用） */
#define ILI9341_COLOR_RED     0xF800U
#define ILI9341_COLOR_GREEN   0x07E0U
#define ILI9341_COLOR_BLUE    0x001FU
#define ILI9341_COLOR_WHITE   0xFFFFU
#define ILI9341_COLOR_BLACK   0x0000U
#define ILI9341_COLOR_YELLOW  0xFFE0U

/* ============================================================
 * 直接写 GRAM 的绘图接口（不经过 STemWin）
 *
 * 屏幕文字走这条路，而不是 STemWin 的 GUI_DispStringAt()：
 *   - STemWin 5.32 库与 5.44 头文件版本不一致，其绘制链路在本板上
 *     从未被验证可用（表现为"屏幕亮但一个字都不显示"）；
 *   - 直接写 GRAM 的路径已经被 main() 的自检刷屏验证过可用。
 * 字库见 lcd_font_data.h（Consolas Bold 26px，ASCII 32~126）。
 * ============================================================ */

/** 填充矩形（坐标自动裁剪到屏幕范围内） */
void ILI9341_FillRect(int x0, int y0, int x1, int y1, uint16_t rgb565);

/** 计算字符串的像素宽度（不含换行），用于居中 */
int ILI9341_TextWidth(const char *s);

/**
 * 在 (x, y) 处画一行文字（左上角对齐）。
 * 坐标越界的部分会被自动裁剪。
 *
 * @param fg    文字颜色（RGB565）
 * @param bg    背景颜色（RGB565）
 */
void ILI9341_DrawText(int x, int y, const char *s, uint16_t fg, uint16_t bg);

/** 在指定 y 处画一行水平居中的文字 */
void ILI9341_DrawTextCentered(int y, const char *s, uint16_t fg, uint16_t bg);

#endif /* __BSP_ILI9341_LCD_EMWIN_H */
