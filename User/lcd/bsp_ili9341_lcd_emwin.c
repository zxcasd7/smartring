/**
 * @file    bsp_ili9341_lcd_emwin.c
 * @brief   野火指南者 ILI9341 液晶屏驱动实现（FSMC 8080 接口）
 *
 * 初始化顺序：
 *   1) FSMC 引脚复用配置（GPIOD / GPIOE）
 *   2) FSMC NORSRAM1 时序配置（读写分开，读时序放宽以保证可靠）
 *   3) 硬件复位（PE1）
 *   4) ILI9341 寄存器初始化序列（野火官方序列）
 *   5) 打开背光（PD12 低电平点亮）
 *
 * 注意：
 *   本文件只负责把屏幕"点亮"并提供 FSMC 访问地址，
 *   具体的绘图由 STemWin 的 FlexColor 驱动接管。
 */

#include "bsp_ili9341_lcd_emwin.h"
#include "bsp.h"
#include "bsp_delay.h"
#include "lcd_font_data.h"
#include <stddef.h>      /* NULL */

/* 屏幕 ID，供 LCDConf_FlexColor.c 使用 */
uint16_t lcdid = 0U;

/* 是否已完成初始化（防止 main() 与 STemWin 各初始化一次） */
static uint8_t s_inited = 0U;

/* ============================================================
 * 引脚定义
 * ============================================================ */
/* 控制线 */
#define LCD_CS_PORT     GPIOD
#define LCD_CS_PIN      GPIO_Pin_7      /* FSMC_NE1 */
#define LCD_DC_PORT     GPIOD
#define LCD_DC_PIN      GPIO_Pin_11     /* FSMC_A16 */
#define LCD_WR_PORT     GPIOD
#define LCD_WR_PIN      GPIO_Pin_5      /* FSMC_NWE */
#define LCD_RD_PORT     GPIOD
#define LCD_RD_PIN      GPIO_Pin_4      /* FSMC_NOE */

/* 复位（普通 GPIO）；背光引脚定义在 bsp.h 的 LCD_BK1_* / LCD_BK2_* */
#define LCD_RST_PORT    GPIOE
#define LCD_RST_PIN     GPIO_Pin_1

/* ============================================================
 * 底层读写
 * ============================================================ */
static void ILI9341_Write_Cmd(uint16_t usCmd)
{
    macFSMC_ILI9341_REG = usCmd;
}

static void ILI9341_Write_Data(uint16_t usData)
{
    macFSMC_ILI9341_RAM = usData;
}

static uint16_t ILI9341_Read_Data(void)
{
    return macFSMC_ILI9341_RAM;
}

/* ============================================================
 * FSMC 引脚配置
 * ============================================================ */
static void ILI9341_GPIO_Config(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD | RCC_APB2Periph_GPIOE, ENABLE);

    /* ---- GPIOD：FSMC 复用引脚 ----
     * D0=PD14 D1=PD15 D2=PD0 D3=PD1 D13=PD8 D14=PD9 D15=PD10
     * NOE=PD4 NWE=PD5 NE1=PD7 A16=PD11 */
    gpio.GPIO_Pin   = GPIO_Pin_0  | GPIO_Pin_1  | GPIO_Pin_4  | GPIO_Pin_5  |
                      GPIO_Pin_7  | GPIO_Pin_8  | GPIO_Pin_9  | GPIO_Pin_10 |
                      GPIO_Pin_11 | GPIO_Pin_14 | GPIO_Pin_15;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOD, &gpio);

    /* ---- GPIOE：D4~D12 = PE7~PE15 ---- */
    gpio.GPIO_Pin   = GPIO_Pin_7  | GPIO_Pin_8  | GPIO_Pin_9  | GPIO_Pin_10 |
                      GPIO_Pin_11 | GPIO_Pin_12 | GPIO_Pin_13 | GPIO_Pin_14 |
                      GPIO_Pin_15;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOE, &gpio);

    /* ---- 复位引脚 PE1：推挽输出 ---- */
    gpio.GPIO_Pin   = LCD_RST_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LCD_RST_PORT, &gpio);

    /* ---- 背光引脚 ----
     * 指南者实际背光脚是 PB1（与 RGB 蓝灯共脚），部分资料写 PD12。
     * 这里两个都配成推挽输出，先熄灭，等屏幕配置完成再点亮。 */
    RCC_APB2PeriphClockCmd(LCD_BK1_RCC | LCD_BK2_RCC, ENABLE);

    gpio.GPIO_Pin   = LCD_BK1_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LCD_BK1_GPIO_PORT, &gpio);

    gpio.GPIO_Pin   = LCD_BK2_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LCD_BK2_GPIO_PORT, &gpio);

    ILI9341_BackLight(0U);      /* 先熄灭，避免初始化过程中闪白屏 */
}

/* ============================================================
 * FSMC 时序配置
 *
 * 严格照搬野火官方参数（指南者例程验证可用）：
 *   读写共用一套时序，扩展模式关闭，存储器类型 NOR，访问模式 B
 *     ADDSET = 1   地址建立 2 HCLK
 *     ADDHLD = 0   模式 B 下必须为 0
 *     DATAST = 4   数据建立 5 HCLK
 *     BUSTURN = 0
 *
 * 之前这里用了扩展模式 + 读 DATAST=12 / 写 DATAST=3，
 * 与官方不一致，写时序偏快，是屏幕点不亮的可能原因之一。
 * ============================================================ */
static void ILI9341_FSMC_Config(void)
{
    FSMC_NORSRAMInitTypeDef        fsmc;
    FSMC_NORSRAMTimingInitTypeDef  readWriteTiming;

    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_FSMC, ENABLE);

    readWriteTiming.FSMC_AddressSetupTime      = 0x01U;
    readWriteTiming.FSMC_AddressHoldTime       = 0x00U;
    readWriteTiming.FSMC_DataSetupTime         = 0x04U;
    readWriteTiming.FSMC_BusTurnAroundDuration = 0x00U;
    readWriteTiming.FSMC_CLKDivision           = 0x00U;
    readWriteTiming.FSMC_DataLatency           = 0x00U;
    readWriteTiming.FSMC_AccessMode            = FSMC_AccessMode_B;

    fsmc.FSMC_Bank               = FSMC_Bank1_NORSRAM1;     /* NE1 片选 */
    fsmc.FSMC_DataAddressMux     = FSMC_DataAddressMux_Disable;
    fsmc.FSMC_MemoryType         = FSMC_MemoryType_NOR;
    fsmc.FSMC_MemoryDataWidth    = FSMC_MemoryDataWidth_16b;  /* 16 位 RGB565 */
    fsmc.FSMC_BurstAccessMode    = FSMC_BurstAccessMode_Disable;
    fsmc.FSMC_AsynchronousWait   = FSMC_AsynchronousWait_Disable;
    fsmc.FSMC_WaitSignalPolarity = FSMC_WaitSignalPolarity_Low;
    fsmc.FSMC_WrapMode           = FSMC_WrapMode_Disable;
    fsmc.FSMC_WaitSignalActive   = FSMC_WaitSignalActive_BeforeWaitState;
    fsmc.FSMC_WriteOperation     = FSMC_WriteOperation_Enable;
    fsmc.FSMC_WaitSignal         = FSMC_WaitSignal_Disable;
    fsmc.FSMC_ExtendedMode       = FSMC_ExtendedMode_Disable;  /* 读写共用一套时序 */
    fsmc.FSMC_WriteBurst         = FSMC_WriteBurst_Disable;
    fsmc.FSMC_ReadWriteTimingStruct = &readWriteTiming;
    fsmc.FSMC_WriteTimingStruct     = &readWriteTiming;

    FSMC_NORSRAMInit(&fsmc);
    FSMC_NORSRAMCmd(FSMC_Bank1_NORSRAM1, ENABLE);
}

/* ============================================================
 * 复位与背光
 * ============================================================ */
static void ILI9341_Rst(void)
{
    GPIO_ResetBits(LCD_RST_PORT, LCD_RST_PIN);   /* 低电平复位 */
    BspDelay_us(20000UL);
    GPIO_SetBits(LCD_RST_PORT, LCD_RST_PIN);
    BspDelay_us(20000UL);
}

/**
 * 背光控制。
 * 指南者实际背光脚是 PB1（与 RGB 蓝灯共脚），同时驱动 PD12 作为兼容。
 * 两个脚都按同一极性输出，保证无论哪个是真背光脚都能点亮。
 */
void ILI9341_BackLight(uint8_t on)
{
    uint8_t level = (on != 0U) ? LCD_BK_ON_LEVEL : (uint8_t)(LCD_BK_ON_LEVEL ^ 1U);

    if (level != 0U) {
        GPIO_SetBits(LCD_BK1_GPIO_PORT, LCD_BK1_GPIO_PIN);
        GPIO_SetBits(LCD_BK2_GPIO_PORT, LCD_BK2_GPIO_PIN);
    } else {
        GPIO_ResetBits(LCD_BK1_GPIO_PORT, LCD_BK1_GPIO_PIN);
        GPIO_ResetBits(LCD_BK2_GPIO_PORT, LCD_BK2_GPIO_PIN);
    }
}

/* ============================================================
 * 读取屏幕 ID
 * ============================================================ */
uint16_t ILI9341_ReadID(void)
{
    uint16_t id;

    ILI9341_Write_Cmd(0xD3U);
    (void)ILI9341_Read_Data();          /* 第一个读出的是无效数据 */
    id  = ILI9341_Read_Data();
    id  = (uint16_t)(id << 8);
    id |= ILI9341_Read_Data();

    return id;
}

/* ============================================================
 * ILI9341 寄存器初始化序列（野火官方序列）
 * ============================================================ */
static void ILI9341_REG_Config(void)
{
    /* Power control B (CFh) */
    ILI9341_Write_Cmd(0xCFU);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x81U);
    ILI9341_Write_Data(0x30U);

    /* Power on sequence control (EDh) */
    ILI9341_Write_Cmd(0xEDU);
    ILI9341_Write_Data(0x64U);
    ILI9341_Write_Data(0x03U);
    ILI9341_Write_Data(0x12U);
    ILI9341_Write_Data(0x81U);

    /* Driver timing control A (E8h) */
    ILI9341_Write_Cmd(0xE8U);
    ILI9341_Write_Data(0x85U);
    ILI9341_Write_Data(0x10U);
    ILI9341_Write_Data(0x78U);

    /* Power control A (CBh) */
    ILI9341_Write_Cmd(0xCBU);
    ILI9341_Write_Data(0x39U);
    ILI9341_Write_Data(0x2CU);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x34U);
    ILI9341_Write_Data(0x02U);

    /* Pump ratio control (F7h) */
    ILI9341_Write_Cmd(0xF7U);
    ILI9341_Write_Data(0x20U);

    /* Driver timing control B (EAh) */
    ILI9341_Write_Cmd(0xEAU);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x00U);

    /* Frame Rate Control (B1h) */
    ILI9341_Write_Cmd(0xB1U);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x1BU);

    /* Display Function Control (B6h) */
    ILI9341_Write_Cmd(0xB6U);
    ILI9341_Write_Data(0x0AU);
    ILI9341_Write_Data(0xA2U);

    /* Power Control 1 (C0h) */
    ILI9341_Write_Cmd(0xC0U);
    ILI9341_Write_Data(0x35U);

    /* Power Control 2 (C1h) */
    ILI9341_Write_Cmd(0xC1U);
    ILI9341_Write_Data(0x11U);

    /* VCOM Control 1 (C5h) */
    ILI9341_Write_Cmd(0xC5U);
    ILI9341_Write_Data(0x45U);
    ILI9341_Write_Data(0x45U);

    /* VCOM Control 2 (C7h) */
    ILI9341_Write_Cmd(0xC7U);
    ILI9341_Write_Data(0xA2U);

    /* Enable 3G (F2h) */
    ILI9341_Write_Cmd(0xF2U);
    ILI9341_Write_Data(0x00U);

    /* Gamma Set (26h) */
    ILI9341_Write_Cmd(0x26U);
    ILI9341_Write_Data(0x01U);

    /* Positive Gamma Correction (E0h) */
    ILI9341_Write_Cmd(0xE0U);
    ILI9341_Write_Data(0x0FU);
    ILI9341_Write_Data(0x26U);
    ILI9341_Write_Data(0x24U);
    ILI9341_Write_Data(0x0BU);
    ILI9341_Write_Data(0x0EU);
    ILI9341_Write_Data(0x09U);
    ILI9341_Write_Data(0x54U);
    ILI9341_Write_Data(0xA8U);
    ILI9341_Write_Data(0x46U);
    ILI9341_Write_Data(0x0CU);
    ILI9341_Write_Data(0x17U);
    ILI9341_Write_Data(0x09U);
    ILI9341_Write_Data(0x0FU);
    ILI9341_Write_Data(0x07U);
    ILI9341_Write_Data(0x00U);

    /* Negative Gamma Correction (E1h) */
    ILI9341_Write_Cmd(0xE1U);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x19U);
    ILI9341_Write_Data(0x1BU);
    ILI9341_Write_Data(0x04U);
    ILI9341_Write_Data(0x10U);
    ILI9341_Write_Data(0x07U);
    ILI9341_Write_Data(0x2AU);
    ILI9341_Write_Data(0x47U);
    ILI9341_Write_Data(0x39U);
    ILI9341_Write_Data(0x03U);
    ILI9341_Write_Data(0x06U);
    ILI9341_Write_Data(0x06U);
    ILI9341_Write_Data(0x30U);
    ILI9341_Write_Data(0x38U);
    ILI9341_Write_Data(0x0FU);

    /* Memory Access Control (36h)：竖屏 */
    ILI9341_Write_Cmd(0x36U);
    ILI9341_Write_Data(0xC8U);

    /* Column Address Set (2Ah)：0 ~ 239 */
    ILI9341_Write_Cmd(0x2AU);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0xEFU);

    /* Page Address Set (2Bh)：0 ~ 319 */
    ILI9341_Write_Cmd(0x2BU);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x00U);
    ILI9341_Write_Data(0x01U);
    ILI9341_Write_Data(0x3FU);

    /* Pixel Format Set (3Ah)：16 bit/pixel */
    ILI9341_Write_Cmd(0x3AU);
    ILI9341_Write_Data(0x55U);

    /* Sleep Out (11h) */
    ILI9341_Write_Cmd(0x11U);
    BspDelay_us(200000UL);            /* 等待 200ms 让屏幕退出睡眠 */

    /* Display ON (29h) */
    ILI9341_Write_Cmd(0x29U);
}

/* ============================================================
 * 初始化入口
 * ============================================================ */
void ILI9341_Init(void)
{
    if (s_inited != 0U) {
        return;                     /* 已初始化过（main() 和 STemWin 都会调） */
    }

    ILI9341_GPIO_Config();
    ILI9341_FSMC_Config();
    ILI9341_Rst();

    lcdid = ILI9341_ReadID();

    ILI9341_REG_Config();

    /* 屏幕配置完成后点亮背光 */
    ILI9341_BackLight(1U);

    s_inited = 1U;
}

uint8_t ILI9341_IsInited(void)
{
    return s_inited;
}

/* ============================================================
 * 硬件自检：绕过 STemWin 直接刷屏
 *
 * 用途：判断"屏幕不亮"是硬件/驱动问题，还是 STemWin 配置问题。
 *   - 这里能显示纯色  -> FSMC、时序、背光、寄存器序列都正常，问题在 STemWin 侧
 *   - 这里也不亮      -> 背光引脚 / FSMC 接线 / 屏幕本身的问题
 * ============================================================ */

/** 设置 GRAM 写入窗口（列/行地址），之后连续写数据即可顺序填充 */
static void ILI9341_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    ILI9341_Write_Cmd(0x2AU);            /* Column Address Set */
    ILI9341_Write_Data((uint16_t)(x0 >> 8));
    ILI9341_Write_Data((uint16_t)(x0 & 0xFFU));
    ILI9341_Write_Data((uint16_t)(x1 >> 8));
    ILI9341_Write_Data((uint16_t)(x1 & 0xFFU));

    ILI9341_Write_Cmd(0x2BU);            /* Page Address Set */
    ILI9341_Write_Data((uint16_t)(y0 >> 8));
    ILI9341_Write_Data((uint16_t)(y0 & 0xFFU));
    ILI9341_Write_Data((uint16_t)(y1 >> 8));
    ILI9341_Write_Data((uint16_t)(y1 & 0xFFU));

    ILI9341_Write_Cmd(0x2CU);            /* Memory Write */
}

void ILI9341_FillScreen(uint16_t rgb565)
{
    uint32_t i;
    uint32_t total = (uint32_t)macILI9341_Default_Max_Width *
                     (uint32_t)macILI9341_Default_Max_Heigth;

    ILI9341_SetWindow(0U, 0U,
                      (uint16_t)(macILI9341_Default_Max_Width - 1U),
                      (uint16_t)(macILI9341_Default_Max_Heigth - 1U));

    for (i = 0UL; i < total; i++) {
        macFSMC_ILI9341_RAM = rgb565;
    }
}

/* ============================================================
 * 直接写 GRAM 的绘图（不经过 STemWin）
 * ============================================================ */

void ILI9341_FillRect(int x0, int y0, int x1, int y1, uint16_t rgb565)
{
    int      w, h;
    uint32_t total;

    /* 裁剪到屏幕范围 */
    if (x0 < 0) { x0 = 0; }
    if (y0 < 0) { y0 = 0; }
    if (x1 > (int)macILI9341_Default_Max_Width - 1)  { x1 = (int)macILI9341_Default_Max_Width - 1; }
    if (y1 > (int)macILI9341_Default_Max_Heigth - 1) { y1 = (int)macILI9341_Default_Max_Heigth - 1; }

    if ((x1 < x0) || (y1 < y0)) {
        return;                           /* 完全在屏幕外 */
    }

    w = x1 - x0 + 1;
    h = y1 - y0 + 1;
    total = (uint32_t)w * (uint32_t)h;

    ILI9341_SetWindow((uint16_t)x0, (uint16_t)y0, (uint16_t)x1, (uint16_t)y1);

    while (total-- != 0UL) {
        macFSMC_ILI9341_RAM = rgb565;
    }
}

int ILI9341_TextWidth(const char *s)
{
    int w = 0;

    if (s == NULL) {
        return 0;
    }

    while (*s != '\0') {
        uint8_t c = (uint8_t)*s++;

        if ((c >= LCD_FONT_FIRST) && (c <= LCD_FONT_LAST)) {
            w += (int)g_lcd_font_adv[c - LCD_FONT_FIRST];
        }
    }

    return w;
}

void ILI9341_DrawText(int x, int y, const char *s, uint16_t fg, uint16_t bg)
{
    int     cx = x;
    uint8_t c;
    int     idx;
    int     gw;
    int     row, col;
    uint32_t bits;

    if (s == NULL) {
        return;
    }

    while (*s != '\0') {
        c = (uint8_t)*s++;

        if ((c < LCD_FONT_FIRST) || (c > LCD_FONT_LAST)) {
            continue;                     /* 字库外的字符跳过 */
        }

        idx = (int)(c - LCD_FONT_FIRST);
        gw  = (int)g_lcd_font_adv[idx];

        /* 整个字符都在屏幕右边之外 -> 后面的字符也都在外面，直接结束 */
        if (cx >= (int)macILI9341_Default_Max_Width) {
            break;
        }
        /* 整个字符都在屏幕左边之外 -> 跳过，但继续画后面的 */
        if ((cx + gw) <= 0) {
            cx += gw;
            continue;
        }

        /* 逐行逐列写：字体是 1bit，这里不用窗口加速，
         * 一个字符最多 14x27 = 378 次写操作，够快。 */
        for (row = 0; row < (int)LCD_FONT_H; row++) {
            int py = y + row;

            if ((py < 0) || (py >= (int)macILI9341_Default_Max_Heigth)) {
                continue;
            }

            bits = g_lcd_font_rows[idx][row];

            for (col = 0; col < gw; col++) {
                int px = cx + col;

                if ((px < 0) || (px >= (int)macILI9341_Default_Max_Width)) {
                    continue;
                }

                ILI9341_SetWindow((uint16_t)px, (uint16_t)py,
                                  (uint16_t)px, (uint16_t)py);

                macFSMC_ILI9341_RAM = ((bits & (1UL << col)) != 0UL) ? fg : bg;
            }
        }

        cx += gw;
    }
}

void ILI9341_DrawTextCentered(int y, const char *s, uint16_t fg, uint16_t bg)
{
    int w = ILI9341_TextWidth(s);

    ILI9341_DrawText(((int)macILI9341_Default_Max_Width - w) / 2, y, s, fg, bg);
}
