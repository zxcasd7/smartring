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
#include "bsp_usart.h"
#include "bsp_delay.h"
#include "stm32f10x.h"

/* ============================================================
 * 任务句柄与队列
 * ============================================================ */
static TaskHandle_t  s_beep_handle  = NULL;
static TaskHandle_t  s_rgb_handle   = NULL;
static TaskHandle_t  s_dht11_handle = NULL;
static TaskHandle_t  s_key_handle   = NULL;
static TaskHandle_t  s_app_handle   = NULL;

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
 * ============================================================ */
static void vKeyTask(void *pvParameters)
{
    uint8_t keys;
    uint8_t cmd;

    (void)pvParameters;

    for (;;) {
        keys = Key_Scan();

        if ((keys & KEY1_PRESS) != 0U) {
            cmd = CMD_KEY1;
            (void)xQueueSend(s_cmd_queue, &cmd, 0U);
        }
        if ((keys & KEY2_PRESS) != 0U) {
            cmd = CMD_KEY2;
            (void)xQueueSend(s_cmd_queue, &cmd, 0U);
        }

        vTaskDelay(pdMS_TO_TICKS(KEY_SCAN_MS));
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
    BspUsart_PrintLine("  K1: toggle beep SOS     K2: toggle RGB cycle");
    BspUsart_PrintLine("================================================");
}

/** 切换蜂鸣器 SOS：已开则关，已关则开 */
static void toggle_beep_sos(void)
{
    if (Beep_GetMode() == BEEP_MODE_SOS) {
        Beep_SetMode(BEEP_MODE_OFF);
        BspUsart_PrintLine("[K1] beep SOS off");
    } else {
        Beep_SetMode(BEEP_MODE_SOS);
        BspUsart_PrintLine("[K1] beep SOS on");
    }
    xTaskNotify(s_beep_handle, 0U, eIncrement);
}

/** 切换 RGB 循环：已开则关，已关则开 */
static void toggle_rgb_cycle(void)
{
    if (Rgb_GetMode() == RGB_MODE_CYCLE) {
        Rgb_SetMode(RGB_MODE_OFF);
        BspUsart_PrintLine("[K2] RGB cycle off");
    } else {
        Rgb_SetMode(RGB_MODE_CYCLE);
        BspUsart_PrintLine("[K2] RGB cycle on");
    }
    xTaskNotify(s_rgb_handle, 0U, eIncrement);
}

static void vAppTask(void *pvParameters)
{
    uint8_t cmd;

    (void)pvParameters;

    vTaskDelay(pdMS_TO_TICKS(100U));   /* 等串口稳定 */
    print_help();

    for (;;) {
        /* 阻塞等待命令：串口收到的字符 或 按键事件 */
        if (xQueueReceive(s_cmd_queue, &cmd, portMAX_DELAY) != pdTRUE) {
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
                toggle_beep_sos();
                break;

            case CMD_KEY2:
                toggle_rgb_cycle();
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
    xTaskCreate(vAppTask,   "APP",   TASK_STACK_APP,   NULL, TASK_PRIO_APP,   &s_app_handle);
}
