/**
 * @file    bsp_mpu6050.h
 * @brief   MPU6050 六轴传感器驱动 + 摇动计步检测
 *
 * 硬件（野火官方 MPU6050 模块，用杜邦线接指南者开发板）：
 *   VCC -> 3.3V 或 5V
 *   GND -> GND
 *   SCL -> PB6
 *   SDA -> PB7
 *   AD0 -> 接地（器件地址 0x68）或悬空
 *   INT -> 悬空（本次不用中断）
 *
 * 走软件 I2C（见 bsp_i2c_soft.h 的说明：硬件 I2C1 的 SDA 与 FSMC 冲突）。
 *
 * 【用法】
 *   上电时 Mpu6050_Init()，成功返回 1。
 *   然后每 MPU6050_SHAKE_SCAN_MS 毫秒调一次：
 *       mag = Mpu6050_ReadMagnitude();
 *       if (Mpu6050_ShakeDetect(&shake, mag)) { 步数++; }
 */

#ifndef __BSP_MPU6050_H
#define __BSP_MPU6050_H

#include <stdint.h>

/** 器件 7 位地址（AD0 接地时为 0x68，AD0 接 3.3V 时为 0x69） */
#define MPU6050_ADDR            0x68U

/* ============================================================
 * 摇动检测参数
 * ============================================================ */

/**
 * 判定"正在摇"的阈值：合加速度偏离 1g 超过这个值就算。
 *
 * 1g = 16384 LSB（±2g 量程）。
 *   4096 = 0.25g  —— 很轻的晃动就触发，可能误判
 *   8192 = 0.5g   —— 默认值，正常用手摇一下就能过
 *   12288 = 0.75g —— 要用力摇
 *
 * 觉得太灵敏/太迟钝就改这个数。
 */
#define MPU6050_SHAKE_THRESHOLD     8192UL

/** 摇动检测的采样周期（ms）。20ms = 50Hz，足够捕捉一次摇晃 */
#define MPU6050_SHAKE_SCAN_MS       20U

/**
 * 一次摇动后的冷却时间（ms）。
 * 一次摇晃的动作通常持续 200~400ms，不加冷却会被记成很多步。
 */
#define MPU6050_SHAKE_COOLDOWN_MS   450U

/** 摇动检测状态（调用者持有，不要放在栈上反复重建） */
typedef struct {
    uint8_t  armed;           /* 是否已经触发过、还没回到静止 */
    uint16_t cooldown_left;   /* 冷却剩余次数 */
    uint32_t last_mag;        /* 上一次的合加速度（诊断用） */
} Mpu6050_Shake_t;

/* ============================================================
 * 接口
 * ============================================================ */

/**
 * 初始化 MPU6050（内部会先初始化软件 I2C）。
 *
 * 内部流程：软件 I2C 初始化 -> 上电等 100ms -> 检查总线空闲电平 ->
 * 扫描 0x68 / 0x69 两个地址 -> 读 WHO_AM_I 并判断芯片类型 ->
 * 配置量程与滤波 -> 读一次加速度验证数据通路。
 *
 * @return 1 = 成功，0 = 失败（没接线 / 地址不对 / 模块坏了）
 */
uint8_t Mpu6050_Init(void);

/** 上一次初始化读到的 WHO_AM_I（0 = 没读到） */
uint8_t Mpu6050_GetWhoAmI(void);

/**
 * 上一次初始化失败的原因：
 *   0 = 成功
 *   1 = 总线被拉死（SCL/SDA 空闲电平为 0：短路 / 接错线 / 模块没上电）
 *   2 = 0x68 与 0x69 两个地址都没有器件应答（没接线 / 引脚不对）
 *   3 = 有应答但 WHO_AM_I 不是加速度计（地址冲突，接了别的器件）
 *   4 = 写 PWR_MGMT_1 失败（模块虚焊）
 *   5 = 能读 ID 但读不到加速度数据（排线松动 / 数据通路异常）
 */
uint8_t Mpu6050_GetFailReason(void);

/** 实际探测到的器件 7 位地址（0x68 或 0x69） */
uint8_t Mpu6050_GetDevAddr(void);

/**
 * 读三轴加速度原始值（±2g 量程下 16384 = 1g）。
 * @return 1 = 成功，0 = 读取失败
 */
uint8_t Mpu6050_ReadAccel(int16_t *ax, int16_t *ay, int16_t *az);

/**
 * 读三轴合加速度大小。
 * 静止时约为 16384（1g），摇动时明显偏离这个值。
 * @return 合加速度，读取失败返回 0
 */
uint32_t Mpu6050_ReadMagnitude(void);

/** 复位摇动检测状态（上电或清零步数时调用） */
void Mpu6050_ShakeInit(Mpu6050_Shake_t *s);

/**
 * 摇动检测状态机，每个采样周期调用一次。
 * @param s   状态结构体（调用者持有）
 * @param mag 当前合加速度（Mpu6050_ReadMagnitude 的返回值）
 * @return 1 = 本次检测到一次新的摇动（应记一步），0 = 没有
 */
uint8_t Mpu6050_ShakeDetect(Mpu6050_Shake_t *s, uint32_t mag);

#endif /* __BSP_MPU6050_H */
