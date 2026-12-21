/**
 * @file    bsp_mpu6050.c
 * @brief   MPU6050 六轴传感器驱动 + 摇动计步检测
 *
 * 只用加速度计做"摇一摇记一步"，陀螺仪不参与（省事且够用）。
 *
 * 【摇动检测原理】
 *   静止时加速度计测到的是重力（1g ≈ 16384 LSB，±2g 量程下）。
 *   无论板子怎么倾斜，重力的【合加速度大小】都是 1g 左右不变；
 *   但一摇动，合加速度就会明显偏离 1g（可能更大也可能更小）。
 *
 *   所以判定方法：
 *     1) 算三轴合加速度 mag = sqrt(ax² + ay² + az²)
 *     2) 看 |mag - 16384| 是否超过阈值
 *     3) 超过阈值 -> 记一步，并进入冷却期（防止一次摇动被记成很多步）
 *
 *   这个方法的优点：不需要关心板子的朝向和倾斜角度，任意方向摇都有效。
 *
 * 【为什么不用陀螺仪】
 *   陀螺仪测的是角速度，摇动时确实有读数，但对零漂敏感，
 *   而加速度计只需要判断"有没有明显冲击"，更简单可靠。
 */

#include "bsp_mpu6050.h"
#include "bsp_i2c_soft.h"
#include "bsp_delay.h"
#include "stm32f10x.h"

/* ============================================================
 * 寄存器定义（MPU-60X0 手册）
 * ============================================================ */
#define MPU_REG_SMPLRT_DIV      0x19U   /* 采样率分频 */
#define MPU_REG_CONFIG          0x1AU   /* 数字低通滤波 */
#define MPU_REG_GYRO_CONFIG     0x1BU   /* 陀螺仪量程 */
#define MPU_REG_ACCEL_CONFIG    0x1CU   /* 加速度计量程 */
#define MPU_REG_ACCEL_XOUT_H    0x3BU   /* 加速度计数据起始（6 字节） */
#define MPU_REG_PWR_MGMT_1      0x6BU   /* 电源管理 1 */
#define MPU_REG_WHO_AM_I        0x75U   /* 器件 ID */

/* 器件 ID 的期望值 */
#define MPU_WHO_AM_I_VALUE      0x68U

/* ±2g 量程下 1g 对应的原始值：2g/32768 */
#define MPU_ACCEL_ONE_G         16384

/* ============================================================
 * 运行时器件地址
 *
 * 【为什么不能写死 0x68】
 *   AD0 引脚决定器件地址：AD0 接地 / 悬空（内部下拉）= 0x68，
 *   AD0 接 3.3V = 0x69。很多模块把 AD0 接到 VCC 或悬空时电平不确定，
 *   写死 0x68 就会出现"接线没错但读不到"的症状。
 *   所以初始化时两个地址都试一遍。
 * ============================================================ */
static uint8_t s_dev_addr = 0x68U;

/** 上一次初始化时读到的 WHO_AM_I（诊断用，0 表示没读到） */
static uint8_t s_who_am_i = 0U;

/** 上一次初始化失败的原因（0=成功，见 Mpu6050_Init 的注释） */
static uint8_t s_fail_reason = 0U;

/**
 * 判断 WHO_AM_I 是否属于"能用的六轴/三轴加速度计"。
 *
 * 【为什么放宽】
 *   只有原厂 MPU6050 才返回 0x68。市面上大量模块用的是兼容芯片：
 *     MPU6500 / MPU6502 -> 0x70
 *     MPU9250 / MPU9255 -> 0x71 / 0x73
 *     部分国产克隆      -> 0x72 / 0x98
 *   这些芯片的寄存器布局与 MPU6050 高度兼容，加速度计部分完全可用。
 *   原来严格判 == 0x68，会把这类模块全部误判成"no sensor"。
 */
static uint8_t mpu_who_is_usable(uint8_t who)
{
    switch (who) {
        case 0x68U:   /* MPU6050 原厂 */
        case 0x69U:   /* 极少数变体 */
        case 0x70U:   /* MPU6500 / MPU6502 */
        case 0x71U:   /* MPU9250 */
        case 0x72U:   /* 克隆 */
        case 0x73U:   /* MPU9255 */
        case 0x98U:   /* 国产克隆 */
            return 1U;
        default:
            return 0U;
    }
}

uint8_t Mpu6050_GetWhoAmI(void)
{
    return s_who_am_i;
}

uint8_t Mpu6050_GetFailReason(void)
{
    return s_fail_reason;
}

uint8_t Mpu6050_GetDevAddr(void)
{
    return s_dev_addr;
}

/* ============================================================
 * 初始化
 * ============================================================ */
uint8_t Mpu6050_Init(void)
{
    static const uint8_t addr_list[2] = { 0x68U, 0x69U };
    uint8_t i;
    uint8_t who = 0U;
    uint8_t scl = 0U, sda = 0U;

    s_who_am_i    = 0U;
    s_fail_reason = 0U;

    SoftI2C_Init();

    /* 模块上电后内部复位需要一点时间，太早读 WHO_AM_I 必然失败。
     * 原来没有这段延时，是"no sensor"的常见原因之一。 */
    BspDelay_ms(100U);

    /* 先看总线空闲电平：两条线都应为 1 */
    SoftI2C_GetIdleLevels(&scl, &sda);
    if ((scl == 0U) || (sda == 0U)) {
        s_fail_reason = 1U;         /* 总线被拉死：短路 / 接错线 / 模块没上电 */
        return 0U;
    }

    /* 扫描 0x68 / 0x69 两个地址 */
    for (i = 0U; i < 2U; i++) {
        if (SoftI2C_ProbeAddr(addr_list[i]) != 0U) {
            s_dev_addr = addr_list[i];

            if (SoftI2C_ReadRegs(s_dev_addr, MPU_REG_WHO_AM_I, &who, 1U) != 0U) {
                s_who_am_i = who;

                if (mpu_who_is_usable(who) != 0U) {
                    break;          /* 找到了 */
                }
                /* 地址有应答但 ID 不认识：记录下来，继续试下一个地址 */
            }
        }
    }

    if (s_who_am_i == 0U) {
        s_fail_reason = 2U;         /* 两个地址都没有器件应答 */
        return 0U;
    }

    if (mpu_who_is_usable(s_who_am_i) == 0U) {
        s_fail_reason = 3U;         /* 有应答但不是加速度计 */
        return 0U;
    }

    /* 解除休眠，时钟源选 PLL（比内部 RC 稳） */
    if (SoftI2C_WriteReg(s_dev_addr, MPU_REG_PWR_MGMT_1, 0x01U) == 0U) {
        s_fail_reason = 4U;
        return 0U;
    }

    /* 采样率 = 1kHz / (1 + 4) = 200Hz，足够捕捉摇动 */
    (void)SoftI2C_WriteReg(s_dev_addr, MPU_REG_SMPLRT_DIV, 0x04U);

    /* 数字低通 44Hz：滤掉高频噪声，避免误触发 */
    (void)SoftI2C_WriteReg(s_dev_addr, MPU_REG_CONFIG, 0x03U);

    /* 加速度计量程 ±2g（灵敏度 16384 LSB/g），摇动检测用这个最合适 */
    (void)SoftI2C_WriteReg(s_dev_addr, MPU_REG_ACCEL_CONFIG, 0x00U);

    /* 陀螺仪量程 ±250°/s，本次不读陀螺仪，仅保持默认 */
    (void)SoftI2C_WriteReg(s_dev_addr, MPU_REG_GYRO_CONFIG, 0x00U);

    /* 上电后传感器需要一点时间稳定 */
    BspDelay_ms(30U);

    /* 读一次加速度确认数据通路真的通了。
     * 有的模块能读 ID 但数据寄存器读不出来（虚焊 / 排线松动）。 */
    {
        int16_t ax = 0, ay = 0, az = 0;

        if (Mpu6050_ReadAccel(&ax, &ay, &az) == 0U) {
            s_fail_reason = 5U;
            return 0U;
        }
    }

    return 1U;
}

/* ============================================================
 * 读原始数据
 * ============================================================ */
uint8_t Mpu6050_ReadAccel(int16_t *ax, int16_t *ay, int16_t *az)
{
    uint8_t buf[6];

    if (SoftI2C_ReadRegs(s_dev_addr, MPU_REG_ACCEL_XOUT_H, buf, 6U) == 0U) {
        return 0U;
    }

    /* 高字节在前，16 位有符号 */
    if (ax != 0) {
        *ax = (int16_t)((uint16_t)((uint16_t)buf[0] << 8) | (uint16_t)buf[1]);
    }
    if (ay != 0) {
        *ay = (int16_t)((uint16_t)((uint16_t)buf[2] << 8) | (uint16_t)buf[3]);
    }
    if (az != 0) {
        *az = (int16_t)((uint16_t)((uint16_t)buf[4] << 8) | (uint16_t)buf[5]);
    }

    return 1U;
}

/* ============================================================
 * 合加速度
 * ============================================================ */

/**
 * 整数平方根（牛顿迭代法）。
 *
 * MPU6050 三轴读数范围 ±32768，平方后最大约 1.07e9，三个轴相加可能溢出 int32，
 * 所以这里用 uint32 累加，最大 3.2e9，不会溢出。
 */
static uint32_t isqrt32(uint32_t n)
{
    uint32_t res = 0U;
    uint32_t bit = 1UL << 30;
    uint32_t tmp;

    while (bit > n) {
        bit >>= 2;
    }

    while (bit != 0U) {
        tmp = res + bit;
        res >>= 1;
        if (n >= tmp) {
            n  -= tmp;
            res += bit;
        }
        bit >>= 2;
    }

    return res;
}

/**
 * 读三轴合加速度大小（约 16384 = 1g）。
 * @return 合加速度，读取失败返回 0
 */
uint32_t Mpu6050_ReadMagnitude(void)
{
    int16_t  ax = 0, ay = 0, az = 0;
    uint32_t sum;

    if (Mpu6050_ReadAccel(&ax, &ay, &az) == 0U) {
        return 0U;
    }

    /* 先转成 int32 再平方，避免 int16 相乘时溢出 */
    sum = (uint32_t)((int32_t)ax * (int32_t)ax) +
          (uint32_t)((int32_t)ay * (int32_t)ay) +
          (uint32_t)((int32_t)az * (int32_t)az);

    return isqrt32(sum);
}

/* ============================================================
 * 摇动检测
 * ============================================================ */
void Mpu6050_ShakeInit(Mpu6050_Shake_t *s)
{
    if (s == 0) {
        return;
    }

    s->armed         = 0U;
    s->cooldown_left = 0U;
    s->last_mag      = (uint32_t)MPU_ACCEL_ONE_G;
}

/**
 * 摇动检测状态机。
 *
 * 逻辑：
 *   - 合加速度偏离 1g 超过阈值 -> 判定"正在摇"
 *   - 从"不摇"到"正在摇"的这一刻 -> 记一步，然后进入冷却期
 *   - 冷却期内不再判定，避免一次摇晃被记成多步
 *
 * @param s   状态结构体（调用者持有）
 * @param mag 当前合加速度（Mpu6050_ReadMagnitude 的返回值）
 * @return 1 = 本次调用检测到一次新的摇动（应记一步），0 = 没有
 */
uint8_t Mpu6050_ShakeDetect(Mpu6050_Shake_t *s, uint32_t mag)
{
    uint32_t diff;
    uint8_t  shaking;

    if (s == 0) {
        return 0U;
    }

    s->last_mag = mag;

    /* 冷却期内什么都不判 */
    if (s->cooldown_left != 0U) {
        s->cooldown_left--;
        return 0U;
    }

    /* |mag - 1g|，注意 mag 是无符号，可能比 1g 小 */
    if (mag > (uint32_t)MPU_ACCEL_ONE_G) {
        diff = mag - (uint32_t)MPU_ACCEL_ONE_G;
    } else {
        diff = (uint32_t)MPU_ACCEL_ONE_G - mag;
    }

    shaking = (diff >= MPU6050_SHAKE_THRESHOLD) ? 1U : 0U;

    if (shaking != 0U) {
        if (s->armed == 0U) {
            /* 上升沿：一次新的摇动 */
            s->armed         = 1U;
            s->cooldown_left = (uint16_t)(MPU6050_SHAKE_COOLDOWN_MS /
                                          MPU6050_SHAKE_SCAN_MS);
            return 1U;
        }
    } else {
        /* 回到静止，允许下一次触发 */
        s->armed = 0U;
    }

    return 0U;
}
