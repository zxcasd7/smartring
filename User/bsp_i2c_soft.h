/**
 * @file    bsp_i2c_soft.h
 * @brief   软件模拟 I2C（PB6=SCL，PB7=SDA），供 MPU6050 使用
 *
 * 引脚（野火官方 MPU6050 模块与指南者开发板的接线）：
 *   VCC -> 3.3V 或 5V
 *   GND -> GND
 *   SCL -> PB6
 *   SDA -> PB7
 *   AD0 -> 悬空或接地（接地时器件地址 0x68）
 *   INT -> 悬空（本次不用中断）
 *
 * 【为什么不用硬件 I2C1】
 *   野火官方文档明确说明：硬件 I2C1 的 SDA(PB7) 与 FSMC 的 NADV 是同一引脚，
 *   与液晶屏同时使用会互相干扰。本工程 LCD 一直在跑 FSMC，所以用 GPIO 模拟时序。
 *
 * 【引脚冲突检查】
 *   本工程已占用：PB0/PB1/PB5（RGB）、PB1（LCD 背光）、PA0/PC13（按键）、
 *   PA8（蜂鸣器）、PA9/PA10（串口）、PE6（DHT11）、PD+PE（FSMC 液晶）、
 *   PE0/PE2/PE3/PE4/PD13（触摸屏）。
 *   PB6/PB7 完全空闲，无冲突。
 */

#ifndef __BSP_I2C_SOFT_H
#define __BSP_I2C_SOFT_H

#include <stdint.h>

/** 初始化 PB6/PB7 为开漏输出，总线空闲为高 */
void SoftI2C_Init(void);

/** 起始信号 */
void SoftI2C_Start(void);

/** 停止信号 */
void SoftI2C_Stop(void);

/**
 * 写一个字节并读从机应答。
 * @return 0 = 从机应答(ACK)，1 = 从机无应答(NACK)
 */
uint8_t SoftI2C_WriteByte(uint8_t data);

/**
 * 读一个字节。
 * @param ack 1 = 主机应答（还要继续读），0 = 主机不应答（本次是最后一个字节）
 */
uint8_t SoftI2C_ReadByte(uint8_t ack);

/**
 * 写从机寄存器。
 * @param dev_addr 7 位从机地址（不含读写位）
 * @return 1 = 成功，0 = 失败（从机无应答）
 */
uint8_t SoftI2C_WriteReg(uint8_t dev_addr, uint8_t reg, uint8_t val);

/**
 * 读从机寄存器（连续读）。
 * @param dev_addr 7 位从机地址（不含读写位）
 * @param len      要读的字节数
 * @return 1 = 成功，0 = 失败（从机无应答）
 */
uint8_t SoftI2C_ReadRegs(uint8_t dev_addr, uint8_t reg, uint8_t *buf, uint16_t len);

/**
 * 读总线上两条线的空闲电平（诊断用）。
 * 正常两条线都应为 1；为 0 说明排线短路 / 接错线 / 模块把总线拉死。
 */
void SoftI2C_GetIdleLevels(uint8_t *scl, uint8_t *sda);

/**
 * 探测某个 7 位地址上有没有从机应答。
 * @return 1 = 有应答，0 = 无应答
 */
uint8_t SoftI2C_ProbeAddr(uint8_t dev_addr);

#endif /* __BSP_I2C_SOFT_H */
