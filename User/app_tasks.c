/**
 * @file    app_tasks.c
 * @brief   FreeRTOS 任务实现：蜂鸣器 / RGB / DHT11 / 按键 / 命令分发
 *
 * 设计要点：
 *   1) 蜂鸣器和 RGB 任务采用"状态 + 通知"模式：
 *      命令任务改完模式后调用 xTaskNotify(..., eIncrement) 唤醒它们，
 *      任务醒来先读一次模式再决定动作 —— 这样即使连续发多条命令也不会漏。
 *      注意必须用 eIncrement 而不是 eNoAction：eNoAction 不改变通知计数值，
 *      若通知到达时任务恰好不在阻塞态，这次通知会被静默丢弃。
 *   2) SOS 播放过程中用 xTaskNotifyWait() 代替 vTaskDelay()：
 *      既能按毫秒精确延时，又能在收到新命令时立刻中断当前序列。
 *   3) DHT11 任务每 2s 读一次，等待期间 CPU 完全空闲（原来裸机是死等）。
 */

#include "app_tasks.h"
#include "bsp.h"
#include "bsp_beep.h"
#include "bsp_rgb.h"
#include "bsp_dht11.h"
#include "bsp_key.h"
#include "bsp_xpt2046.h"
#include "bsp_i2c_soft.h"
#include "bsp_mpu6050.h"
#include "bsp_usart.h"
#include "bsp_delay.h"
#include "gui_task.h"
#include "stm32f10x.h"

/* ============================================================
 * 任务句柄与队列
 * ============================================================ */
static TaskHandle_t  s_beep_handle  = NULL;
static TaskHandle_t  s_rgb_handle   = NULL;
static TaskHandle_t  s_dht11_handle = NULL;
static TaskHandle_t  s_key_handle   = NULL;
static TaskHandle_t  s_touch_handle = NULL;
static TaskHandle_t  s_step_handle  = NULL;
static TaskHandle_t  s_app_handle   = NULL;

/* 步数状态。只有步数任务和命令任务（清零时）会改它，GUI 任务只读。 */
static uint32_t          s_step_count = 0UL;
static Mpu6050_Shake_t   s_shake;
static uint8_t           s_step_sensor_ok = 0U;

/* 命令队列：串口 ISR / 按键任务 -> 命令任务 */
static QueueHandle_t s_cmd_queue = NULL;

/* ============================================================
 * SOS 莫尔斯码时序表
 * ============================================================ */
typedef struct {
    uint8_t  level;   /* 1 = 响，0 = 停 */
    uint16_t ms;      /* 持续时间 */
} SosStep_t;

static const SosStep_t s_sos_seq[] = {
    /* S：· · · */
    { 1U, SOS_DOT_MS  }, { 0U, SOS_GAP_MS },
    { 1U, SOS_DOT_MS  }, { 0U, SOS_GAP_MS },
    { 1U, SOS_DOT_MS  }, { 0U, SOS_LETTER_GAP_MS },
    /* O：— — — */
    { 1U, SOS_DASH_MS }, { 0U, SOS_GAP_MS },
    { 1U, SOS_DASH_MS }, { 0U, SOS_GAP_MS },
    { 1U, SOS_DASH_MS }, { 0U, SOS_LETTER_GAP_MS },
    /* S：· · · */
    { 1U, SOS_DOT_MS  }, { 0U, SOS_GAP_MS },
    { 1U, SOS_DOT_MS  }, { 0U, SOS_GAP_MS },
    { 1U, SOS_DOT_MS  }, { 0U, SOS_REPEAT_GAP_MS }
};

#define SOS_SEQ_LEN  ( sizeof( s_sos_seq ) / sizeof( s_sos_seq[0] ) )

/* ============================================================
 * 蜂鸣器任务
 * ============================================================ */
static void vBeepTask(void *pvParameters)
{
    BeepMode_t mode;
    uint32_t   notify;
    uint32_t   i;

    (void)pvParameters;

    for (;;) {
        mode = Beep_GetMode();

        if (mode == BEEP_MODE_ON) {
            Beep_On();
            /* 一直阻塞，直到命令任务发来新通知（模式可能已改为 OFF/SOS） */
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        } else if (mode == BEEP_MODE_OFF) {
            Beep_Off();
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        } else {
            /* SOS：逐步播放，每一步都用"可被打断的延时" */
            for (i = 0U; i < SOS_SEQ_LEN; i++) {
                if (Beep_GetMode() != BEEP_MODE_SOS) {
                    break;                       /* 模式已被改，立即停止 */
                }
                if (s_sos_seq[i].level != 0U) {
                    Beep_On();
                } else {
                    Beep_Off();
                }

                /* 延时 ms 毫秒；期间若收到命令通知则提前返回 */
                if (xTaskNotifyWait(0U, 0xFFFFFFFFUL, &notify,
                                    pdMS_TO_TICKS(s_sos_seq[i].ms)) == pdTRUE) {
                    Beep_Off();
                    break;                       /* 回到外层重新读模式 */
                }
            }
            Beep_Off();
        }
    }
}

/* ============================================================
 * RGB 灯任务
 * ============================================================ */
static void vRgbTask(void *pvParameters)
{
    RgbMode_t mode;
    uint8_t   idx = 0U;
    uint32_t  notify;

    (void)pvParameters;

    for (;;) {
        mode = Rgb_GetMode();

        if (mode == RGB_MODE_OFF) {
            Rgb_ShowIndex(RGB_COLOR_NONE);
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        } else if (mode == RGB_MODE_MANUAL) {
            /* 手动模式：颜色由 K1 通过 Rgb_SetManual 决定，这里只负责保持 */
            uint8_t r, g, b;

            Rgb_GetManual(&r, &g, &b);
            Rgb_SetColor(r, g, b);
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        } else if (mode == RGB_MODE_STATIC) {
            Rgb_ShowIndex(Rgb_GetStaticIndex());
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        } else {
            /* 循环换色：每 500ms 换下一种颜色 */
            Rgb_ShowIndex(idx);
            idx = (uint8_t)((idx + 1U) % RGB_COLOR_COUNT);

            /* 等 500ms；收到命令通知则立即响应新模式 */
            (void)xTaskNotifyWait(0U, 0xFFFFFFFFUL, &notify,
                                  pdMS_TO_TICKS(RGB_CYCLE_MS));
        }
    }
}

/* ============================================================
 * DHT11 温湿度任务
 * ============================================================ */
static void vDht11Task(void *pvParameters)
{
    uint8_t buf[5];
    uint8_t err;
    uint8_t temp_dec;
    uint8_t negative;

    (void)pvParameters;

    /* 上电后先等传感器稳定（手册要求至少 1~2s） */
    vTaskDelay(pdMS_TO_TICKS(DHT11_STARTUP_MS));

    for (;;) {
        if (Dht11_GetEnable() != 0U) {
            err = Dht11_Read(buf);

            if (err == DHT11_OK) {
                temp_dec = (uint8_t)(buf[3] & 0x7FU);
                negative = (uint8_t)((buf[3] & 0x80U) ? 1U : 0U);

                /* 存入共享区并通知 GUI 任务刷新屏幕上的温湿度 */
                Dht11_StoreLatest(buf);
                Gui_NotifySensorUpdate();

                BspUsart_PrintString("DHT11  Temp: ");
                if (negative != 0U) {
                    BspUsart_PrintString("-");
                }
                BspUsart_PrintU32((uint32_t)buf[2]);
                BspUsart_PrintString(".");
                BspUsart_PrintU32((uint32_t)temp_dec);
                BspUsart_PrintString(" C   Humi: ");
                BspUsart_PrintU32((uint32_t)buf[0]);
                BspUsart_PrintString(".");
                BspUsart_PrintU32((uint32_t)buf[1]);
                BspUsart_PrintLine(" %RH   [OK]");
            } else {
                BspUsart_PrintString("DHT11 read error code: ");
                BspUsart_PrintU32((uint32_t)err);
                BspUsart_PrintLine("");
            }
        }

        /* 两次读取间隔至少 2s；等待期间 CPU 让给其它任务 */
        vTaskDelay(pdMS_TO_TICKS(DHT11_PERIOD_MS));
    }
}

/* ============================================================
 * 按键任务
 *
 * K1 —— 只做一件事：灯的开 / 关。按下沿立即发 CMD_KEY1，响应最跟手。
 *       （原先"短按换色 / 长按开关"的分工已取消，换色功能整体移除。）
 * K2 —— 按下沿立即发 CMD_KEY2（蜂鸣器响/停）。
 * ============================================================ */
static void vKeyTask(void *pvParameters)
{
    uint8_t  keys;
    uint8_t  cmd;
    uint8_t  raw;
    uint8_t  raw_last = 0xFFU;    /* 强制第一次也打印一次初始电平 */
    uint32_t k1_last_tick = 0UL;
    uint8_t  k1_armed = 0U;       /* 首次按下前不设间隔保护 */

    (void)pvParameters;

    for (;;) {
        /* 诊断：原始引脚电平一变就打印。
         * 按下 K1 应该看到 "K1 raw 0 -> 1"；如果按了没输出，
         * 说明有效电平配反了（把 bsp.h 里 K1_ACTIVE_LEVEL 改成 0）。 */
        raw = Key_GetRawLevels();
        if (raw != raw_last) {
            BspUsart_PrintString("[KEY] raw K1=");
            BspUsart_PrintU32((uint32_t)(raw & 0x01U));
            BspUsart_PrintString(" K2=");
            BspUsart_PrintU32((uint32_t)((raw >> 1) & 0x01U));
            BspUsart_PrintLine("");
            raw_last = raw;
        }

        keys = Key_Scan();

        /* ---- K1：按下沿立即响应，切换灯的开关 ----
         * 加 250ms 最小间隔：按键抖动若在 20ms 消抖窗口外重复触发，
         * 灯会快速开/关闪烁，肉眼会误以为"在换色"。 */
        if ((keys & KEY1_PRESS) != 0U) {
            uint32_t now = xTaskGetTickCount();

            if ((k1_armed == 0U) ||
                ((now - k1_last_tick) >= pdMS_TO_TICKS(250U))) {

                k1_last_tick = now;
                k1_armed      = 1U;

                cmd = CMD_KEY1;
                (void)xQueueSend(s_cmd_queue, &cmd, 0U);
            }
        }

        /* ---- K2：按下沿立即响应 ---- */
        if ((keys & KEY2_PRESS) != 0U) {
            cmd = CMD_KEY2;
            (void)xQueueSend(s_cmd_queue, &cmd, 0U);
        }

        vTaskDelay(pdMS_TO_TICKS(KEY_SCAN_MS));
    }
}

/* ============================================================
 * 触摸任务（XPT2046 电阻屏，轮询，不用中断）
 *
 * 【点按切换屏幕】——原先的"左右滑动"已取消，改为手指点一下屏幕就换页。
 *
 * 判定流程：
 *   1) PENIRQ 变低      -> 记录按下时的屏幕 X/Y ADC 值和时刻
 *   2) 手指移动期间     -> 记录相对起点的最大偏移 max_dx / max_dy
 *   3) PENIRQ 变高      -> 手指抬起，结算：
 *                          按下时长在 [TOUCH_TAP_MIN_MS, TOUCH_TAP_MAX_MS]
 *                          且 max_dx / max_dy 都不超过 TOUCH_TAP_ADC_MAX
 *                          -> 判定为一次点按，投递 CMD_TAP_PAGE
 *
 * 为什么只看 ADC 原始值、不做校准：
 *   点按判定只需要"手指有没有明显移动"，用原始 ADC 比较就够了，
 *   省掉整套五点校准。
 * ============================================================ */
static int32_t iabs32(int32_t v)
{
    return (v < 0) ? -v : v;
}

/**
 * 触摸自检（串口 'x'）：连续打印 20 次 PENIRQ 电平、原始 ADC 与压力值。
 *
 * 用法：上电后【不要碰屏幕】发一次 'x'，再【按住屏幕】发一次 'x'，对比两组数据。
 *   - PENIRQ 始终为 1 且 z 始终为 0  -> 触摸排线没接 / 引脚不对 / 屏不带触摸
 *   - 按住时 PENIRQ 变 0 但 ADC 不变 -> SPI 时序或 MISO 有问题
 *   - 按住时 PENIRQ 仍为 1 但 z 明显变大 -> PENIRQ 不可靠，靠压力值判触摸
 *   - 按住时 ADC 与 z 都明显变化 -> 驱动正常，问题在判定阈值
 */
static void touch_debug_dump(void)
{
    uint8_t i;

    BspUsart_PrintLine("[TOUCH] ---- dump 20 samples ----");
    BspUsart_PrintLine("  (pen=1 表示无手指；z 是压力值，按住时应明显大于 0)");
    for (i = 0U; i < 20U; i++) {
        uint16_t sx = 0U, sy = 0U;
        uint16_t z;

        XPT2046_ReadScreenRaw(&sx, &sy);
        z = XPT2046_ReadPressure();

        BspUsart_PrintString("  pen=");
        BspUsart_PrintU32((uint32_t)GPIO_ReadInputDataBit(GPIOE, GPIO_Pin_4));
        BspUsart_PrintString("  sx=");
        BspUsart_PrintU32((uint32_t)sx);
        BspUsart_PrintString("  sy=");
        BspUsart_PrintU32((uint32_t)sy);
        BspUsart_PrintString("  z=");
        BspUsart_PrintU32((uint32_t)z);
        BspUsart_PrintString((z >= XPT_PRESSURE_MIN) ? "  <-- TOUCH" : "");
        BspUsart_PrintLine("");

        vTaskDelay(pdMS_TO_TICKS(50U));
    }
    BspUsart_PrintLine("[TOUCH] ---- dump end ----");
}

static void vTouchTask(void *pvParameters)
{
    uint8_t  tracking  = 0U;
    uint8_t  rel_cnt   = 0U;   /* 连续读到"未触摸"的次数（抬起防抖） */
    uint16_t start_x   = 0U, start_y = 0U;
    int32_t  max_dx    = 0,  max_dy  = 0;
    uint32_t start_tick = 0UL;
    uint32_t last_tap_tick = 0UL;
    uint8_t  tap_valid = 0U;   /* 首次点按前不设防抖间隔 */
    uint8_t  cmd;

    (void)pvParameters;

    BspUsart_PrintLine("[TOUCH] task running, TAP the screen to switch page");
    BspUsart_PrintLine("[TOUCH] send 'x' for touch self-test dump");

    for (;;) {
        if (XPT2046_IsTouchedRobust() != 0U) {
            uint16_t x, y;

            rel_cnt = 0U;   /* 还在按着，清掉抬起计数 */

            XPT2046_ReadScreenRaw(&x, &y);

            if (tracking == 0U) {
                tracking   = 1U;
                start_x    = x;
                start_y    = y;
                max_dx     = 0;
                max_dy     = 0;
                start_tick = xTaskGetTickCount();

                BspUsart_PrintString("[TOUCH] press  sx=");
                BspUsart_PrintU32((uint32_t)x);
                BspUsart_PrintString(" sy=");
                BspUsart_PrintU32((uint32_t)y);
                BspUsart_PrintString(" z=");
                BspUsart_PrintU32((uint32_t)XPT2046_ReadPressure());
                BspUsart_PrintLine("");
            } else {
                /* 记录按下期间手指相对起点的最大偏移 */
                int32_t dx = iabs32((int32_t)x - (int32_t)start_x);
                int32_t dy = iabs32((int32_t)y - (int32_t)start_y);

                if (dx > max_dx) { max_dx = dx; }
                if (dy > max_dy) { max_dy = dy; }
            }

        } else if (tracking != 0U) {
            /* 读到"未触摸"：要连续 TOUCH_RELEASE_CNT 次才认定手指真的抬起。
             * 电阻屏抖动、PENIRQ 在转换期间被禁用，都可能造成单次误读。 */
            rel_cnt++;

            if (rel_cnt < TOUCH_RELEASE_CNT) {
                vTaskDelay(pdMS_TO_TICKS(TOUCH_SCAN_MS));
                continue;
            }

            {
                /* 手指抬起：结算这次触摸 */
                uint32_t held = xTaskGetTickCount() - start_tick;

                tracking = 0U;
                rel_cnt  = 0U;

                /* 诊断输出：一眼就能看出这次点按为什么被判有效 / 无效 */
                BspUsart_PrintString("[TOUCH] release start=");
                BspUsart_PrintU32((uint32_t)start_x);
                BspUsart_PrintString(",");
                BspUsart_PrintU32((uint32_t)start_y);
                BspUsart_PrintString(" maxdx=");
                BspUsart_PrintU32((uint32_t)max_dx);
                BspUsart_PrintString(" maxdy=");
                BspUsart_PrintU32((uint32_t)max_dy);
                BspUsart_PrintString(" held=");
                BspUsart_PrintU32(held * portTICK_PERIOD_MS);
                BspUsart_PrintLine(" ms");

                if ((held >= pdMS_TO_TICKS(TOUCH_TAP_MIN_MS)) &&
                    (held <= pdMS_TO_TICKS(TOUCH_TAP_MAX_MS)) &&
                    (max_dx <= TOUCH_TAP_ADC_MAX) &&
                    (max_dy <= TOUCH_TAP_ADC_MAX)) {

                    uint32_t now = xTaskGetTickCount();

                    /* 防连击：两次点按间隔太短则忽略后一次 */
                    if ((tap_valid == 0U) ||
                        ((now - last_tap_tick) >= pdMS_TO_TICKS(TOUCH_TAP_GAP_MS))) {

                        last_tap_tick = now;
                        tap_valid     = 1U;

                        BspUsart_PrintLine("[TOUCH] >>> TAP, switch to next page");
                        cmd = CMD_TAP_PAGE;
                        (void)xQueueSend(s_cmd_queue, &cmd, 0U);
                    } else {
                        BspUsart_PrintLine("[TOUCH] tap ignored (too soon after last tap)");
                    }
                } else {
                    BspUsart_PrintLine("[TOUCH] not a tap (moved too far / held too long / too short)");
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(TOUCH_SCAN_MS));
    }
}

/* ============================================================
 * 计步任务（MPU6050 加速度计，摇一下板子记一步）
 *
 * 采样周期 20ms（50Hz）。软件 I2C 一次读 6 字节约 0.4ms，
 * 所以这个任务会占用一点 CPU，但优先级只有 2，不会抢占实时任务。
 *
 * MPU6050 没接 / 初始化失败时，任务直接退出（不再空转），
 * 屏幕上的步数行会显示 "no sensor"。
 * ============================================================ */

/**
 * 计步自检（串口 'g'）：打印 20 次三轴加速度与合加速度。
 *
 * 用法：把板子【平放不动】发一次 'g'，再【摇一摇】发一次 'g'，对比两组数据。
 *   - 平放时 mag 稳定在 16384 左右 -> 传感器正常
 *   - 平放时 mag 为 0 或乱跳       -> I2C 没通 / 模块坏了
 *   - 摇动时 mag 明显偏离 16384     -> 正常，可据此调阈值
 */
static void step_debug_dump(void)
{
    uint8_t i;

    BspUsart_PrintLine("[STEP] ---- dump 20 samples ----");
    BspUsart_PrintLine("  (mag is about 16384 = 1g at rest; it deviates when shaking)");

    if (s_step_sensor_ok == 0U) {
        BspUsart_PrintLine("[STEP] !! sensor not initialised, nothing to dump");
        return;
    }

    for (i = 0U; i < 20U; i++) {
        int16_t  ax = 0, ay = 0, az = 0;
        uint32_t mag;

        if (Mpu6050_ReadAccel(&ax, &ay, &az) == 0U) {
            BspUsart_PrintLine("  read FAILED (I2C no response)");
            break;
        }
        mag = Mpu6050_ReadMagnitude();

        BspUsart_PrintString("  ax=");
        BspUsart_PrintS32((int32_t)ax);
        BspUsart_PrintString(" ay=");
        BspUsart_PrintS32((int32_t)ay);
        BspUsart_PrintString(" az=");
        BspUsart_PrintS32((int32_t)az);
        BspUsart_PrintString(" mag=");
        BspUsart_PrintU32(mag);

        /* 标出这次采样是否达到摇动阈值 */
        {
            uint32_t diff = (mag > 16384UL) ? (mag - 16384UL) : (16384UL - mag);
            BspUsart_PrintString((diff >= MPU6050_SHAKE_THRESHOLD) ? "  <-- SHAKE" : "");
        }
        BspUsart_PrintLine("");

        vTaskDelay(pdMS_TO_TICKS(30U));
    }

    BspUsart_PrintLine("[STEP] ---- dump end ----");
}

/** 步数清零（串口 'r'） */
static void step_clear(void)
{
    s_step_count = 0UL;
    Mpu6050_ShakeInit(&s_shake);
    Gui_SetStepCount(0UL);
    Gui_NotifyStepUpdate();
    BspUsart_PrintLine("[STEP] count cleared");
}

static void vStepTask(void *pvParameters)
{
    (void)pvParameters;

    BspUsart_PrintLine("[STEP] task running, MPU6050 init...");

    if (Mpu6050_Init() == 0U) {
        /* 初始化失败：屏幕显示 "no sensor"，任务直接退出不再空转。
         * 用户看到这行提示就知道是硬件没接，而不是程序没跑。 */
        s_step_sensor_ok = 0U;
        Gui_SetSensorOk(0U);
        Gui_NotifyStepUpdate();

        BspUsart_PrintLine("[STEP] !! MPU6050 NOT FOUND");
        BspUsart_PrintString("[STEP]    fail reason = ");
        BspUsart_PrintU32((uint32_t)Mpu6050_GetFailReason());
        BspUsart_PrintLine("");
        BspUsart_PrintLine("[STEP]    wiring: SCL->PB6  SDA->PB7  VCC->3.3V  GND->GND");

        switch (Mpu6050_GetFailReason()) {
            case 1U:
                BspUsart_PrintLine("[STEP]    -> bus stuck low: wire shorted / wrong pin / module not powered");
                break;
            case 2U:
                BspUsart_PrintLine("[STEP]    -> no ACK on 0x68 or 0x69: not wired / wrong pins / no pull-up");
                break;
            case 3U:
                BspUsart_PrintString("[STEP]    -> WHO_AM_I=0x");
                BspUsart_PrintU32((uint32_t)Mpu6050_GetWhoAmI());
                BspUsart_PrintLine(" is not an accelerometer");
                break;
            case 4U:
                BspUsart_PrintLine("[STEP]    -> cannot write PWR_MGMT_1: module has cold solder");
                break;
            case 5U:
                BspUsart_PrintLine("[STEP]    -> ID ok but accel data unreadable: loose cable");
                break;
            default:
                break;
        }
        BspUsart_PrintLine("[STEP]    task stopped");

        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }

    s_step_sensor_ok = 1U;
    Gui_SetSensorOk(1U);
    Gui_SetStepCount(0UL);
    Gui_NotifyStepUpdate();
    Mpu6050_ShakeInit(&s_shake);

    BspUsart_PrintString("[STEP] MPU6050 OK  addr=0x");
    BspUsart_PrintU32((uint32_t)Mpu6050_GetDevAddr());
    BspUsart_PrintString("  WHO_AM_I=0x");
    BspUsart_PrintU32((uint32_t)Mpu6050_GetWhoAmI());
    BspUsart_PrintLine("");
    BspUsart_PrintLine("[STEP] shake the board to count a step");

    for (;;) {
        uint32_t mag = Mpu6050_ReadMagnitude();

        if (mag != 0UL) {
            if (Mpu6050_ShakeDetect(&s_shake, mag) != 0U) {
                s_step_count++;
                Gui_SetStepCount(s_step_count);
                Gui_NotifyStepUpdate();

                BspUsart_PrintString("[STEP] shake! count=");
                BspUsart_PrintU32(s_step_count);
                BspUsart_PrintString(" mag=");
                BspUsart_PrintU32(mag);
                BspUsart_PrintLine("");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(MPU6050_SHAKE_SCAN_MS));
    }
}

/* ============================================================
 * 命令分发任务
 * ============================================================ */
static void print_help(void)
{
    BspUsart_PrintLine("");
    BspUsart_PrintLine("======== FreeRTOS Demo (STM32F103VET6) ========");
    BspUsart_PrintLine("  1 : RGB red on          2 : RGB off");
    BspUsart_PrintLine("  3 : beep on             4 : beep off");
    BspUsart_PrintLine("  5 : beep SOS            6 : RGB color cycle");
    BspUsart_PrintLine("  7 : DHT11 sampling on   8 : DHT11 sampling off");
    BspUsart_PrintLine("  b : beep on/off");
    BspUsart_PrintLine("  n : next page             p : prev page");
    BspUsart_PrintLine("  x : touch self-test dump (PENIRQ + raw ADC)");
    BspUsart_PrintLine("  g : step self-test dump (MPU6050 accel + magnitude)");
    BspUsart_PrintLine("  r : reset step count");
    BspUsart_PrintLine("  K1 : RGB on/off");
    BspUsart_PrintLine("  K2 : beep on/off");
    BspUsart_PrintLine("  TAP the screen: switch page 1 <-> page 2");
    BspUsart_PrintLine("  SHAKE the board : step count + 1");
    BspUsart_PrintLine("================================================");
}

/* 屏幕文字开关已彻底移除：温湿度恒定显示，任何按键/命令都不能隐藏它。 */

/**
 * K1：RGB 灯开 / 关（唯一功能，不换色、不动屏幕）
 *
 * 开灯 = 白（三色全亮）；关灯 = 全灭。
 * 【注意】野火指南者的蓝灯与 LCD 背光共用 PB1，屏幕要亮蓝灯就关不掉，
 * 所以"关灯"时仍会看到一点蓝色 —— 那是背光电流，不是灯没关。
 */
static void rgb_toggle_power(void)
{
    uint8_t now_on = Rgb_GetPower();

    if (now_on != 0U) {
        Rgb_SetPower(0U);
        BspUsart_PrintLine("[K1] RGB OFF");
    } else {
        Rgb_SetPower(1U);
        BspUsart_PrintLine("[K1] RGB ON");
    }

    xTaskNotify(s_rgb_handle, 0U, eIncrement);
}

/** K2：蜂鸣器响/停（只管蜂鸣器，不动屏幕） */
static void toggle_beep(void)
{
    if (Beep_GetMode() != BEEP_MODE_OFF) {
        Beep_SetMode(BEEP_MODE_OFF);
        xTaskNotify(s_beep_handle, 0U, eIncrement);
        BspUsart_PrintLine("[K2] beep OFF");
    } else {
        Beep_SetMode(BEEP_MODE_ON);
        xTaskNotify(s_beep_handle, 0U, eIncrement);
        BspUsart_PrintLine("[K2] beep ON");
    }
}

/** 换页：dir = +1 下一页，-1 上一页（页码循环） */
static void switch_page(int8_t dir)
{
    Gui_SwitchPage(dir);
    Gui_NotifyRedraw();

    BspUsart_PrintString("[PAGE] now page ");
    BspUsart_PrintU32((uint32_t)(Gui_GetPage() + 1U));
    BspUsart_PrintLine(Gui_GetPage() == GUI_PAGE_NAME ? " (name / ID)" : " (temp / humi)");
}

/** 打印各任务栈的剩余水位（单位：字）。诊断用。
 *  GUI 任务跑 emWin，用量最大；这里如果看到很小的值，说明栈给少了。 */
static void report_stack_usage(void)
{
    TaskHandle_t h;

    BspUsart_PrintString("[STK] free words  BEEP=");
    BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(s_beep_handle));
    BspUsart_PrintString(" RGB=");
    BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(s_rgb_handle));
    BspUsart_PrintString(" DHT11=");
    BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(s_dht11_handle));
    BspUsart_PrintString(" KEY=");
    BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(s_key_handle));
    BspUsart_PrintString(" TOUCH=");
    BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(s_touch_handle));
    BspUsart_PrintString(" STEP=");
    BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(s_step_handle));
    BspUsart_PrintString(" APP=");
    BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(s_app_handle));

    h = Gui_GetHandle();
    if (h != NULL) {
        BspUsart_PrintString(" GUI=");
        BspUsart_PrintU32((uint32_t)uxTaskGetStackHighWaterMark(h));
    }
    BspUsart_PrintLine("");
}

static void vAppTask(void *pvParameters)
{
    uint8_t cmd;

    (void)pvParameters;

    vTaskDelay(pdMS_TO_TICKS(100U));   /* 等串口稳定 */
    print_help();

    for (;;) {
        /* 阻塞等待命令：串口收到的字符 或 按键事件。
         * 带超时：超时用来周期性打印栈水位诊断。 */
        if (xQueueReceive(s_cmd_queue, &cmd, pdMS_TO_TICKS(STACK_REPORT_MS)) != pdTRUE) {
            report_stack_usage();
            continue;
        }

        switch (cmd) {
            case CMD_LED_RED:
                Rgb_SetStaticIndex(RGB_COLOR_RED);
                Rgb_SetMode(RGB_MODE_STATIC);
                xTaskNotify(s_rgb_handle, 0U, eIncrement);
                BspUsart_PrintLine("RGB red on");
                break;

            case CMD_LED_OFF:
                Rgb_SetMode(RGB_MODE_OFF);
                xTaskNotify(s_rgb_handle, 0U, eIncrement);
                BspUsart_PrintLine("RGB off");
                break;

            case CMD_BEEP_ON:
                Beep_SetMode(BEEP_MODE_ON);
                xTaskNotify(s_beep_handle, 0U, eIncrement);
                BspUsart_PrintLine("beep on");
                break;

            case CMD_BEEP_OFF:
                Beep_SetMode(BEEP_MODE_OFF);
                xTaskNotify(s_beep_handle, 0U, eIncrement);
                BspUsart_PrintLine("beep off");
                break;

            case CMD_BEEP_SOS:
                Beep_SetMode(BEEP_MODE_SOS);
                xTaskNotify(s_beep_handle, 0U, eIncrement);
                BspUsart_PrintLine("beep SOS");
                break;

            case CMD_LED_CYCLE:
                Rgb_SetMode(RGB_MODE_CYCLE);
                xTaskNotify(s_rgb_handle, 0U, eIncrement);
                BspUsart_PrintLine("RGB cycle");
                break;

            case CMD_DHT_ON:
                Dht11_SetEnable(1U);
                BspUsart_PrintLine("DHT11 sampling on");
                break;

            case CMD_DHT_OFF:
                Dht11_SetEnable(0U);
                BspUsart_PrintLine("DHT11 sampling off");
                break;

            case CMD_KEY1:
                rgb_toggle_power();
                break;

            case CMD_KEY2:
                toggle_beep();
                break;

            case CMD_SCREEN_BEEP:
                toggle_beep();
                break;

            case CMD_TAP_PAGE:
                switch_page(+1);
                break;

            case CMD_PAGE_NEXT_CHAR:
                switch_page(+1);
                break;

            case CMD_PAGE_PREV_CHAR:
                switch_page(-1);
                break;

            case CMD_TOUCH_DEBUG:
                touch_debug_dump();
                break;

            case CMD_STEP_CLEAR:
                step_clear();
                break;

            case CMD_STEP_DEBUG:
                step_debug_dump();
                break;

            case CMD_HELP:
                print_help();
                break;

            default:
                /* 其它字符不响应 */
                break;
        }
    }
}

/* ============================================================
 * 创建队列与任务
 * ============================================================ */
QueueHandle_t App_GetRxQueue(void)
{
    return s_cmd_queue;
}

void App_CreateTasks(void)
{
    /* 命令队列必须在使能 USART 接收中断之前创建 */
    s_cmd_queue = xQueueCreate(CMD_QUEUE_LEN, sizeof(uint8_t));
    configASSERT(s_cmd_queue != NULL);

    xTaskCreate(vBeepTask,  "BEEP",  TASK_STACK_BEEP,  NULL, TASK_PRIO_BEEP,  &s_beep_handle);
    xTaskCreate(vRgbTask,   "RGB",   TASK_STACK_RGB,   NULL, TASK_PRIO_RGB,   &s_rgb_handle);
    xTaskCreate(vDht11Task, "DHT11", TASK_STACK_DHT11, NULL, TASK_PRIO_DHT11, &s_dht11_handle);
    xTaskCreate(vKeyTask,   "KEY",   TASK_STACK_KEY,   NULL, TASK_PRIO_KEY,   &s_key_handle);
    xTaskCreate(vTouchTask, "TOUCH", TASK_STACK_TOUCH, NULL, TASK_PRIO_TOUCH, &s_touch_handle);
    xTaskCreate(vStepTask,  "STEP",  TASK_STACK_STEP,  NULL, TASK_PRIO_STEP,  &s_step_handle);
    xTaskCreate(vAppTask,   "APP",   TASK_STACK_APP,   NULL, TASK_PRIO_APP,   &s_app_handle);
    Gui_CreateTask();
}
