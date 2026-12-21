/**
 * @file    bsp_i2c_soft.c
 * @brief   软件模拟 I2C（PB6=SCL，PB7=SDA），供 MPU6050 使用
 *
 * 【为什么用软件 I2C 而不是硬件 I2C1】
 *   野火官方文档明确说明：使用硬件 I2C1 时不能与液晶屏同时使用，
 *   因为 I2C1 的 SDA(PB7) 与 FSMC 的 NADV 是同一个引脚，会互相干扰。
 *   本工程 LCD 一直在跑 FSMC，所以必须用 GPIO 模拟时序。
 *
 * 【为什么用开漏输出】
 *   I2C 要求"线与"，只有开漏 + 上拉才能让从机把总线拉低。
 *   MPU6050 模块自带 4.7K 上拉电阻，所以这里不需要内部上拉。
 *
 * 微秒延时用 bsp_delay.c 的 DWT CYCCNT（SysTick 已被 FreeRTOS 接管）。
 */

#include "bsp_i2c_soft.h"
#include "bsp_delay.h"
#include "stm32f10x.h"

/* ============================================================
 * 引脚定义（野火官方 MPU6050 模块接线）
 * ============================================================ */
#define I2C_SCL_PORT    GPIOB
#define I2C_SCL_PIN_N   6U
#define I2C_SCL_PIN     GPIO_Pin_6

#define I2C_SDA_PORT    GPIOB
#define I2C_SDA_PIN_N   7U
#define I2C_SDA_PIN     GPIO_Pin_7

/* ============================================================
 * 【关键】用"模拟开漏"而不是纯 GPIO_Mode_Out_OD
 *
 * 原因：STM32F1 的 GPIO_Mode_Out_OD 【不带内部上拉】。
 *   很多 MPU6050 模块（尤其便宜的"三轴模块"）板载没有 4.7K 上拉电阻，
 *   这时总线永远被拉到低电平，从机不可能发出 ACK，
 *   表现为：WHO_AM_I 读不出来 -> 屏幕显示 "no sensor"。
 *
 * 所以这里改成"软件模拟开漏"：
 *   释放总线 = 切成【输入 + 内部上拉】(CNF=10, MODE=00)，由内部上拉维持高电平
 *   拉低总线 = 切成【开漏输出】(CNF=11, MODE=01) 且 ODR=0
 *
 * 这样无论模块自带 4.7K 上拉（与内部上拉并联，无害）还是没有上拉，
 * 总线都能正常拉高。同时开漏输出保证从机拉低时不会短路。
 *
 * CRL/CRH 每个引脚占 4 位：低 2 位 MODE（00=输入 01=10MHz），
 * 高 2 位 CNF（10=输入带上拉 11=开漏输出）。PB6/PB7 都在 CRL。
 * ============================================================ */
#define PIN_CFG_OD_10MHZ   0x7UL   /* MODE=01(10MHz), CNF=11(开漏输出) */
#define PIN_CFG_IN_PU      0x8UL   /* MODE=00(输入),  CNF=10(带上拉)   */

/** 释放引脚（让总线回到高电平）：ODR=1 + 输入上拉模式 */
static void i2c_pin_release(GPIO_TypeDef *port, uint8_t pin)
{
    uint32_t shift = (uint32_t)pin * 4U;

    port->BSRR = (uint32_t)(1UL << pin);            /* ODR=1：选中内部上拉 */
    port->CRL  = (port->CRL & ~(0xFUL << shift)) | (PIN_CFG_IN_PU << shift);
}

/** 拉低引脚：ODR=0 + 开漏输出模式 */
static void i2c_pin_drive_low(GPIO_TypeDef *port, uint8_t pin)
{
    uint32_t shift = (uint32_t)pin * 4U;

    port->BSRR = (uint32_t)(1UL << (pin + 16U));    /* ODR=0 */
    port->CRL  = (port->CRL & ~(0xFUL << shift)) | (PIN_CFG_OD_10MHZ << shift);
}

#define SCL_HI()        i2c_pin_release(I2C_SCL_PORT, I2C_SCL_PIN_N)
#define SCL_LO()        i2c_pin_drive_low(I2C_SCL_PORT, I2C_SCL_PIN_N)
#define SDA_HI()        i2c_pin_release(I2C_SDA_PORT, I2C_SDA_PIN_N)
#define SDA_LO()        i2c_pin_drive_low(I2C_SDA_PORT, I2C_SDA_PIN_N)
#define SDA_READ()      ((uint8_t)GPIO_ReadInputDataBit(I2C_SDA_PORT, I2C_SDA_PIN))

/**
 * 位间隔延时。
 *   100kHz 标准模式要求 ≥5us，这里用 3us（约 166kHz）已足够保守，
 *   且总线上有 4.7K 上拉，上升沿较缓，太快会采到错误电平。
 */
#define I2C_BIT_DELAY() BspDelay_us(3U)

/* ============================================================
 * 初始化
 * ============================================================ */
void SoftI2C_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    /* 先用库函数把引脚配成开漏输出（会顺带把 CRL/CRH 其它位清干净），
     * 之后总线电平完全由上面的 i2c_pin_release / i2c_pin_drive_low 控制。 */
    gpio.GPIO_Pin   = I2C_SCL_PIN | I2C_SDA_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_10MHz;
    GPIO_Init(I2C_SCL_PORT, &gpio);

    /* 总线空闲：两条线都释放为高 */
    SCL_HI();
    SDA_HI();
    I2C_BIT_DELAY();
}

/**
 * 读总线上两条线的空闲电平（诊断用）。
 * @param scl 输出 SCL 电平
 * @param sda 输出 SDA 电平
 *
 * 正常情况两条线都应为 1。若为 0，说明：
 *   - 排线短路 / 接错线
 *   - 模块没上电却把总线拉低
 */
void SoftI2C_GetIdleLevels(uint8_t *scl, uint8_t *sda)
{
    SCL_HI();
    SDA_HI();
    I2C_BIT_DELAY();

    if (scl != 0) {
        *scl = (uint8_t)GPIO_ReadInputDataBit(I2C_SCL_PORT, I2C_SCL_PIN);
    }
    if (sda != 0) {
        *sda = (uint8_t)GPIO_ReadInputDataBit(I2C_SDA_PORT, I2C_SDA_PIN);
    }
}

/**
 * 探测某个 7 位地址上有没有从机应答。
 * @return 1 = 有应答，0 = 无应答
 */
uint8_t SoftI2C_ProbeAddr(uint8_t dev_addr)
{
    uint8_t nack;

    SoftI2C_Start();
    nack = SoftI2C_WriteByte((uint8_t)(dev_addr << 1));
    SoftI2C_Stop();

    return (nack == 0U) ? 1U : 0U;
}

/* ============================================================
 * 基础时序
 * ============================================================ */

/** 起始信号：SCL 为高时，SDA 由高变低 */
void SoftI2C_Start(void)
{
    SDA_HI();
    SCL_HI();
    I2C_BIT_DELAY();

    SDA_LO();
    I2C_BIT_DELAY();

    SCL_LO();
    I2C_BIT_DELAY();
}

/** 停止信号：SCL 为高时，SDA 由低变高 */
void SoftI2C_Stop(void)
{
    SCL_LO();
    SDA_LO();
    I2C_BIT_DELAY();

    SCL_HI();
    I2C_BIT_DELAY();

    SDA_HI();
    I2C_BIT_DELAY();
}

/**
 * 写一个字节（MSB 先发），并读从机的应答。
 * @return 0 = 从机应答(ACK)，1 = 从机无应答(NACK)
 */
uint8_t SoftI2C_WriteByte(uint8_t data)
{
    uint8_t i;
    uint8_t nack;

    for (i = 0U; i < 8U; i++) {
        /* SCL 低电平期间准备好数据，芯片在 SCL 上升沿采样 */
        if ((data & 0x80U) != 0U) {
            SDA_HI();
        } else {
            SDA_LO();
        }
        I2C_BIT_DELAY();

        SCL_HI();
        I2C_BIT_DELAY();

        SCL_LO();
        I2C_BIT_DELAY();

        data <<= 1;
    }

    /* 释放 SDA 让从机应答 */
    SDA_HI();
    I2C_BIT_DELAY();

    SCL_HI();
    I2C_BIT_DELAY();
    nack = SDA_READ();     /* 从机拉低 = ACK */
    SCL_LO();
    I2C_BIT_DELAY();

    return nack;
}

/**
 * 读一个字节（MSB 先出）。
 * @param ack 1 = 主机应答(还要继续读)，0 = 主机不应答(本次是最后一个字节)
 */
uint8_t SoftI2C_ReadByte(uint8_t ack)
{
    uint8_t i;
    uint8_t data = 0U;

    /* 释放 SDA，由从机驱动 */
    SDA_HI();

    for (i = 0U; i < 8U; i++) {
        data <<= 1;

        SCL_HI();
        I2C_BIT_DELAY();

        if (SDA_READ() != 0U) {
            data |= 0x01U;
        }

        SCL_LO();
        I2C_BIT_DELAY();
    }

    /* 主机应答：拉低 SDA 表示"继续"，保持高表示"到此为止" */
    if (ack != 0U) {
        SDA_LO();
    } else {
        SDA_HI();
    }
    I2C_BIT_DELAY();

    SCL_HI();
    I2C_BIT_DELAY();

    SCL_LO();
    I2C_BIT_DELAY();

    SDA_HI();
    I2C_BIT_DELAY();

    return data;
}

/* ============================================================
 * 寄存器读写
 * ============================================================ */

/**
 * 写从机寄存器。
 * @param dev_addr 7 位从机地址（不含读写位）
 * @param reg      寄存器地址
 * @param val      要写入的值
 * @return 1 = 成功，0 = 失败（从机无应答）
 */
uint8_t SoftI2C_WriteReg(uint8_t dev_addr, uint8_t reg, uint8_t val)
{
    uint8_t ok = 1U;

    SoftI2C_Start();

    if (SoftI2C_WriteByte((uint8_t)(dev_addr << 1)) != 0U) {
        ok = 0U;                         /* 写地址无应答 */
    } else if (SoftI2C_WriteByte(reg) != 0U) {
        ok = 0U;                         /* 寄存器地址无应答 */
    } else if (SoftI2C_WriteByte(val) != 0U) {
        ok = 0U;                         /* 数据无应答 */
    }

    SoftI2C_Stop();

    return ok;
}

/**
 * 读从机寄存器（连续读 len 个字节）。
 * @param dev_addr 7 位从机地址（不含读写位）
 * @param reg      起始寄存器地址
 * @param buf      输出缓冲
 * @param len      要读的字节数
 * @return 1 = 成功，0 = 失败（从机无应答）
 */
uint8_t SoftI2C_ReadRegs(uint8_t dev_addr, uint8_t reg, uint8_t *buf, uint16_t len)
{
    uint16_t i;
    uint8_t  ok = 1U;

    if ((buf == 0) || (len == 0U)) {
        return 0U;
    }

    /* 先写寄存器地址 */
    SoftI2C_Start();
    if (SoftI2C_WriteByte((uint8_t)(dev_addr << 1)) != 0U) {
        SoftI2C_Stop();
        return 0U;
    }
    if (SoftI2C_WriteByte(reg) != 0U) {
        SoftI2C_Stop();
        return 0U;
    }

    /* 重复起始，转为读方向 */
    SoftI2C_Start();
    if (SoftI2C_WriteByte((uint8_t)((dev_addr << 1) | 0x01U)) != 0U) {
        SoftI2C_Stop();
        return 0U;
    }

    for (i = 0U; i < len; i++) {
        /* 最后一个字节不应答，告诉从机停止发送 */
        buf[i] = SoftI2C_ReadByte((i < (len - 1U)) ? 1U : 0U);
    }

    SoftI2C_Stop();

    return ok;
}
