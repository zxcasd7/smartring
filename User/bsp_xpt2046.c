/**
 * @file    bsp_xpt2046.c
 * @brief   XPT2046 电阻触摸屏驱动实现（软件模拟 SPI）
 *
 * 时序完全照搬野火官方 bsp_xpt2046_lcd.c（指南者例程，已验证可用）。
 *
 * 【最关键的一条：CS 必须【永久拉低】，不能每次读完拉高】
 *   官方驱动的 XPT2046_Init() 里只有一句 XPT2046_CS_DISABLE()（= 拉低），
 *   之后 XPT2046_ReadAdc() 全程不再碰 CS，芯片一直处于选中 + 供电状态。
 *
 *   原因：XPT2046 的 PENIRQ 在芯片掉电 / 未选中（CS 为高）时是被禁用的，
 *   引脚会一直保持高电平。上一版驱动每次读完就把 CS 拉高，
 *   于是 PENIRQ 永远不会拉低 —— 表现为"完全检测不到手指"。
 *   只要让 CS 常低，芯片持续供电，PENIRQ 才能正常反映触摸状态。
 *
 * 【读数方式】官方只读 12 位：写完 8 位控制字后先打一个时钟（BUSY 周期），
 *   之后每个 CLK 低电平期间从 MISO 取一位，MSB 先出，12 位正好 0~4095。
 *
 * 微秒延时用 bsp_delay.c 的 DWT CYCCNT（SysTick 已被 FreeRTOS 接管，不能用）。
 */

#include "bsp_xpt2046.h"
#include "bsp.h"
#include "bsp_delay.h"
#include "stm32f10x.h"

/* ============================================================
 * 引脚定义（野火指南者官方原理图）
 * ============================================================ */
#define XPT_CS_PORT      GPIOD
#define XPT_CS_PIN       GPIO_Pin_13

#define XPT_CLK_PORT     GPIOE
#define XPT_CLK_PIN      GPIO_Pin_0

#define XPT_MOSI_PORT    GPIOE
#define XPT_MOSI_PIN     GPIO_Pin_2

#define XPT_MISO_PORT    GPIOE
#define XPT_MISO_PIN     GPIO_Pin_3

#define XPT_PEN_PORT     GPIOE
#define XPT_PEN_PIN      GPIO_Pin_4

/* PENIRQ 有效电平：低 = 有触摸 */
#define XPT_PEN_ACTIVE   0

/* 直接操作 BSRR，比 GPIO_SetBits/GPIO_ResetBits 少一次函数调用 */
#define XPT_HI(port, pin)   ((port)->BSRR = (uint32_t)(pin))
#define XPT_LO(port, pin)   ((port)->BSRR = (uint32_t)(pin) << 16)

#define XPT_CS_HI()      XPT_HI(XPT_CS_PORT,   XPT_CS_PIN)
#define XPT_CS_LO()      XPT_LO(XPT_CS_PORT,   XPT_CS_PIN)
#define XPT_CLK_HI()     XPT_HI(XPT_CLK_PORT,  XPT_CLK_PIN)
#define XPT_CLK_LO()     XPT_LO(XPT_CLK_PORT,  XPT_CLK_PIN)
#define XPT_MOSI_HI()    XPT_HI(XPT_MOSI_PORT, XPT_MOSI_PIN)
#define XPT_MOSI_LO()    XPT_LO(XPT_MOSI_PORT, XPT_MOSI_PIN)
#define XPT_MISO()       ((uint8_t)GPIO_ReadInputDataBit(XPT_MISO_PORT, XPT_MISO_PIN))

/* 滤波采样次数（去掉最大最小后求平均，实际参与平均的是 N-2 次） */
#define XPT_FILTER_N     5U

/* ============================================================
 * 初始化
 * ============================================================ */
void XPT2046_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD | RCC_APB2Periph_GPIOE, ENABLE);

    /* 输出脚：CLK / MOSI */
    gpio.GPIO_Pin   = XPT_CLK_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_10MHz;
    GPIO_Init(XPT_CLK_PORT, &gpio);

    gpio.GPIO_Pin   = XPT_MOSI_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_10MHz;
    GPIO_Init(XPT_MOSI_PORT, &gpio);

    /* 输出脚：CS */
    gpio.GPIO_Pin   = XPT_CS_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_10MHz;
    GPIO_Init(XPT_CS_PORT, &gpio);

    /* 输入脚：MISO / PENIRQ，都用上拉 */
    gpio.GPIO_Pin  = XPT_MISO_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(XPT_MISO_PORT, &gpio);

    gpio.GPIO_Pin  = XPT_PEN_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(XPT_PEN_PORT, &gpio);

    /* 空闲电平：CLK 低、MOSI 低 */
    XPT_CLK_LO();
    XPT_MOSI_LO();

    /* 【重点】CS 永久拉低，芯片持续选中 + 供电，PENIRQ 才能工作 */
    XPT_CS_LO();
    BspDelay_us(1000U);

    /* 立刻打两次转换，把芯片从掉电模式唤醒（控制字 PD1:PD0 = 00 = 保持供电） */
    (void)XPT2046_ReadAdc(XPT2046_CMD_READ_Y);
    (void)XPT2046_ReadAdc(XPT2046_CMD_READ_X);
    BspDelay_us(1000U);
}

/* ============================================================
 * 触摸检测
 * ============================================================ */

/**
 * 读触摸压力（Z 轴）。
 *
 * 原理：XPT2046 用 Z1/Z2 两个通道配合算出接触电阻。
 *   Z = Z1 + 4095 - Z2
 * 手指按得越实，Z 越大；完全没有手指时 Z 接近 0。
 *
 * 用途：作为 PENIRQ 的【后备判据】。有些板子/排线 PENIRQ 不可靠
 * （恒高或恒低），这时靠压力值仍然能判断有没有手指。
 *
 * @return 压力值（0 ~ 4095+），0 表示没有触摸
 */
uint16_t XPT2046_ReadPressure(void)
{
    int32_t z1 = (int32_t)XPT2046_ReadAdc(XPT2046_CMD_READ_Z1);
    int32_t z2 = (int32_t)XPT2046_ReadAdc(XPT2046_CMD_READ_Z2);
    int32_t z  = z1 + 4095 - z2;

    if (z < 0) {
        z = 0;
    }
    if (z > 8191) {
        z = 8191;
    }
    return (uint16_t)z;
}

uint8_t XPT2046_IsTouched(void)
{
    uint8_t level = (uint8_t)GPIO_ReadInputDataBit(XPT_PEN_PORT, XPT_PEN_PIN);

    return (level == XPT_PEN_ACTIVE) ? 1U : 0U;
}

/**
 * 更稳的触摸判定：PENIRQ 与压力值【任一】成立即认为有手指。
 *
 * 为什么要两个判据：
 *   - PENIRQ 是硬件给出的，响应快，但它在每次 ADC 转换期间会被芯片禁用，
 *     而且排线接触不良时可能恒为高电平。
 *   - 压力值是软件读出来的，不受 PENIRQ 禁用影响，但每次要多花约 100us。
 *
 * 触摸任务用它做"按下/抬起"判定，两者互补，基本不会漏检。
 */
uint8_t XPT2046_IsTouchedRobust(void)
{
    if (XPT2046_IsTouched() != 0U) {
        return 1U;
    }

    /* PENIRQ 说没手指，再用压力值复核一次 */
    if (XPT2046_ReadPressure() >= XPT_PRESSURE_MIN) {
        return 1U;
    }

    return 0U;
}

/* ============================================================
 * 软件 SPI 底层（照搬官方时序）
 * ============================================================ */

/** 送出 8 位控制字（MSB 先发），芯片在 CLK 上升沿锁存 */
static void xpt_write_cmd(uint8_t cmd)
{
    uint8_t i;

    XPT_MOSI_LO();
    XPT_CLK_LO();

    for (i = 0U; i < 8U; i++) {
        if (((cmd >> (7U - i)) & 0x01U) != 0U) {
            XPT_MOSI_HI();
        } else {
            XPT_MOSI_LO();
        }
        BspDelay_us(2U);

        XPT_CLK_HI();          /* 上升沿：XPT2046 采样 DIN */
        BspDelay_us(2U);

        XPT_CLK_LO();
    }
}

/** 读回 12 位转换结果（MSB 先出，0~4095）
 *
 * 【关键】函数结尾必须把 CLK 拉回低电平！
 *   XPT2046 的 PENIRQ 在一次转换【开始】时会被芯片禁用（拉高），
 *   要等这次转换周期【完整结束】——即第 12 个时钟的下降沿——才重新评估触摸。
 *   如果读完最后一位就把 CLK 停在高电平，转换周期没有收尾，
 *   PENIRQ 会一直被禁用，下一次轮询必然读到"未触摸"，
 *   于是每次都被误判成"手指抬起"，表现为【怎么点都换不了屏】。
 *   野火官方 XPT2046_ReadCMD() 结尾那句 XPT2046_CLK_LO() 就是干这个的。
 */
static uint16_t xpt_read_data(void)
{
    uint16_t value = 0U;
    uint8_t  i;

    XPT_MOSI_LO();
    XPT_CLK_HI();              /* BUSY 周期：空打一个时钟 */
    BspDelay_us(2U);
    XPT_CLK_LO();
    BspDelay_us(2U);

    for (i = 0U; i < 12U; i++) {
        XPT_CLK_HI();          /* 上升沿后 DOUT 上的数据已稳定 */
        BspDelay_us(2U);

        value |= (uint16_t)((uint16_t)XPT_MISO() << (11U - i));

        XPT_CLK_LO();          /* 下降沿：芯片移出下一位 */
        BspDelay_us(2U);
    }

    /* 【必须】把 CLK 收回到空闲低电平，结束本次转换周期，
     * 让芯片重新使能 PENIRQ。少了这一句触摸就彻底失灵。 */
    XPT_CLK_LO();
    BspDelay_us(2U);

    return value;
}

/* ============================================================
 * 读 ADC
 * ============================================================ */
uint16_t XPT2046_ReadAdc(uint8_t cmd)
{
    /* 注意：这里【不碰 CS】——CS 在 Init 里已经永久拉低 */
    xpt_write_cmd(cmd);
    return xpt_read_data();
}

uint16_t XPT2046_ReadAdcFilter(uint8_t cmd)
{
    uint16_t sample[XPT_FILTER_N];
    uint16_t max = 0U;
    uint16_t min = 0x0FFFU;
    uint32_t sum = 0UL;
    uint8_t  i;

    for (i = 0U; i < XPT_FILTER_N; i++) {
        sample[i] = XPT2046_ReadAdc(cmd);
        sum += sample[i];
        if (sample[i] > max) { max = sample[i]; }
        if (sample[i] < min) { min = sample[i]; }
    }

    /* 去掉一个最大、一个最小，其余求平均 */
    sum -= max;
    sum -= min;

    return (uint16_t)(sum / (XPT_FILTER_N - 2U));
}

void XPT2046_ReadScreenRaw(uint16_t *sx, uint16_t *sy)
{
    if (sx != 0) {
        *sx = XPT2046_ReadAdcFilter(XPT2046_CMD_READ_Y);   /* 屏幕水平方向 */
    }
    if (sy != 0) {
        *sy = XPT2046_ReadAdcFilter(XPT2046_CMD_READ_X);   /* 屏幕垂直方向 */
    }
}
