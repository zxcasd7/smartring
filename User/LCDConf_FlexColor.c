/**
 * @file    LCDConf_FlexColor.c
 * @brief   STemWin 显示驱动配置（野火指南者 ILI9341 / FSMC）
 *
 * 移植自 ST 官方 LCDConf_FlexColor 模板 + 野火修改版，与原厂文件相比的改动：
 *   1) 头文件改为 "lcd/bsp_ili9341_lcd_emwin.h"（驱动放在 User/lcd/ 下）；
 *   2) 去掉 GUI_TOUCH_SetOrientation / GUI_TOUCH_Calibrate：
 *      本工程不使用触摸屏（GUIConf.h 中 GUI_SUPPORT_TOUCH = 0）。
 *
 * 驱动模型：
 *   GUIDRV_FlexColor + GUICC_565（16 位 RGB565）
 *   控制器函数 GUIDRV_FLEXCOLOR_F66709（ILI9341 兼容）
 *   访问方式 M16C0B16：16 位数据总线，命令/数据靠地址线 A16 区分
 */

#include "GUI.h"
#include "GUIDRV_FlexColor.h"
#include "lcd/bsp_ili9341_lcd_emwin.h"
#include "bsp_usart.h"

/*********************************************************************
*
*       Layer configuration
*/
#define XSIZE_PHYS  macILI9341_Default_Max_Width    /* 240 */
#define YSIZE_PHYS  macILI9341_Default_Max_Heigth   /* 320 */

/*********************************************************************
*
*       Configuration checking
*/
#ifndef   VXSIZE_PHYS
  #define VXSIZE_PHYS XSIZE_PHYS
#endif
#ifndef   VYSIZE_PHYS
  #define VYSIZE_PHYS YSIZE_PHYS
#endif
#ifndef   XSIZE_PHYS
  #error Physical X size of display is not defined!
#endif
#ifndef   YSIZE_PHYS
  #error Physical Y size of display is not defined!
#endif
#ifndef   GUICC_565
  #error Color conversion not defined!
#endif
#ifndef   GUIDRV_FLEXCOLOR
  #error No display driver defined!
#endif

/*********************************************************************
*
*       Local functions —— FSMC 访问回调
*/
static void LcdWriteReg(U16 Data)
{
    macFSMC_ILI9341_REG = Data;        /* A16=0 -> 写命令 */
}

static void LcdWriteData(U16 Data)
{
    macFSMC_ILI9341_RAM = Data;        /* A16=1 -> 写数据 */
}

static void LcdWriteDataMultiple(U16 *pData, int NumItems)
{
    while (NumItems--) {
        macFSMC_ILI9341_RAM = *pData++;
    }
}

static void LcdReadDataMultiple(U16 *pData, int NumItems)
{
    while (NumItems--) {
        *pData++ = macFSMC_ILI9341_RAM;
    }
}

/*********************************************************************
*
*       Public functions
*/
/**
 * @brief 配置显示驱动，GUI_Init() 内部调用
 */
void LCD_X_Config(void)
{
    GUI_DEVICE       *pDevice;
    CONFIG_FLEXCOLOR  Config  = {0};
    GUI_PORT_API      PortAPI = {0};

    /* 根据屏幕 ID 选择颜色转换方式。
     *
     * 注意：lcdid 必须已经在 main() 里通过 ILI9341_Init() 读出来。
     * 如果等到 LCD_X_DisplayDriver(LCD_X_INITCONTROLLER) 才初始化，
     * 这里读到的 lcdid 会是 0，只能走默认分支 —— ST7789V 屏就会用错转换方式。 */
    if (lcdid == LCDID_ILI9341) {
        pDevice = GUI_DEVICE_CreateAndLink(GUIDRV_FLEXCOLOR, GUICC_565, 0, 0);
    } else if (lcdid == LCDID_ST7789V) {
        pDevice = GUI_DEVICE_CreateAndLink(GUIDRV_FLEXCOLOR, GUICC_M565, 0, 0);
    } else {
        pDevice = GUI_DEVICE_CreateAndLink(GUIDRV_FLEXCOLOR, GUICC_565, 0, 0);
    }

    /* 显示尺寸 */
    LCD_SetSizeEx (0, XSIZE_PHYS,  YSIZE_PHYS);
    LCD_SetVSizeEx(0, VXSIZE_PHYS, VYSIZE_PHYS);

    /* 方向：野火指南者竖屏配置 */
    Config.FirstCOM      = 0;
    Config.FirstSEG      = 0;
    Config.Orientation   = GUI_MIRROR_Y | GUI_MIRROR_X;
    Config.NumDummyReads = 2;   /* 读数据时第二个才是有效值 */

    GUIDRV_FlexColor_Config(pDevice, &Config);

    /* 端口访问函数 */
    PortAPI.pfWrite16_A0  = LcdWriteReg;
    PortAPI.pfWrite16_A1  = LcdWriteData;
    PortAPI.pfWriteM16_A1 = LcdWriteDataMultiple;
    PortAPI.pfReadM16_A1  = LcdReadDataMultiple;

    GUIDRV_FlexColor_SetFunc(pDevice, &PortAPI,
                             GUIDRV_FLEXCOLOR_F66709,      /* ILI9341 兼容控制器 */
                             GUIDRV_FLEXCOLOR_M16C0B16);   /* 16 位总线 */
}

/**
 * @brief 显示驱动回调
 */
int LCD_X_DisplayDriver(unsigned LayerIndex, unsigned Cmd, void *pData)
{
    int r;

    (void)LayerIndex;
    (void)pData;

    switch (Cmd) {
    case LCD_X_INITCONTROLLER:
        /* 屏幕已经在 main() 里初始化过了（ILI9341_Init 内部有幂等保护，
         * 这里重复调用不会重新初始化），这里只需要确保背光是亮的。 */
        ILI9341_Init();
        ILI9341_BackLight(1U);
        return 0;

    default:
        r = -1;
    }
    return r;
}

/*************************** End of file ****************************/
