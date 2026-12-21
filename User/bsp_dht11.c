/**
 * @file    bsp_dht11.c
 * @brief   DHT11 温湿度驱动实现（FreeRTOS 版）
 *
 * DHT11 单总线时序：
 *   主机：拉低 >=18ms -> 释放总线 -> 等待 20~40us
 *   传感器应答：拉低 83us -> 拉高 87us
 *   40bit 数据：每位 = 54us 低电平 + (24us 高 = '0' / 71us 高 = '1')
 *   校验：前 4 字节之和 == 第 5 字节
 */

#include "bsp_dht11.h"
#include "bsp.h"
#include "bsp_delay.h"
#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

static volatile uint8_t s_enable = 1U;

/* 最近一次有效数据 + 保护它的互斥量 */
static Dht11_Data_t   s_latest;
static SemaphoreHandle_t s_latest_mutex = NULL;

/* ============================================================
 * 底层总线操作（PE6 开漏输出）
 * ============================================================ */
static void dht_pin_low(void)
{
    GPIO_ResetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN);
}

static void dht_pin_release(void)
{
    GPIO_SetBits(DHT11_GPIO_PORT, DHT11_GPIO_PIN);   /* 开漏写 1 = 释放总线 */
}

static uint8_t dht_pin_read(void)
{
    return (uint8_t)GPIO_ReadInputDataBit(DHT11_GPIO_PORT, DHT11_GPIO_PIN);
}

void Dht11_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(DHT11_RCC, ENABLE);

    /* 开漏输出 50MHz：写 1 时总线靠外部 4K7 上拉为高 */
    gpio.GPIO_Pin   = DHT11_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_GPIO_PORT, &gpio);

    dht_pin_release();

    /* 互斥量在调度器启动前创建，不存在并发竞争 */
    s_latest_mutex = xSemaphoreCreateMutex();
    configASSERT(s_latest_mutex != NULL);

    s_latest.valid = 0U;
}

/**
 * 等待总线变为指定电平。
 * @return 0=成功，1=超时
 */
static uint8_t dht_wait_level(uint8_t level, uint16_t tries)
{
    while (dht_pin_read() != level) {
        if (tries-- == 0U) {
            return 1U;
        }
        BspDelay_us(1UL);
    }
    return 0U;
}

/* ============================================================
 * 读取 40bit
 * ============================================================ */
uint8_t Dht11_Read(uint8_t *buf)
{
    uint8_t i;
    uint8_t j;
    uint8_t byte;
    uint8_t bit;
    uint8_t ret = DHT11_OK;

    if (buf == NULL) {
        return DHT11_ERR_NO_LOW;
    }

    /* ---- 起始信号：主机拉低 20ms ----
     * 这一步用 vTaskDelay：不让出 CPU 的话 20ms 全是空转，
     * 而且拉低时长稍微长一点（20~21ms）DHT11 完全能接受。 */
    dht_pin_low();
    vTaskDelay(pdMS_TO_TICKS(20U));

    /* ---- 以下进入临界区：约 4~5ms，禁止任务切换与中断抢占 ----
     * DHT11 数据位是 24us/71us 的脉宽，被抢占一次就会整帧错位。 */
    taskENTER_CRITICAL();

    dht_pin_release();
    BspDelay_us(30UL);

    /* 传感器应答：先低 83us，再高 87us */
    if (dht_wait_level(0U, 200U) != 0U) {
        ret = DHT11_ERR_NO_LOW;
    } else if (dht_wait_level(1U, 200U) != 0U) {
        ret = DHT11_ERR_NO_HIGH;
    } else if (dht_wait_level(0U, 200U) != 0U) {
        ret = DHT11_ERR_NO_START;
    } else {
        /* 40bit，高位先送 */
        for (i = 0U; i < 5U; i++) {
            byte = 0U;
            for (j = 0U; j < 8U; j++) {
                if (dht_wait_level(1U, 200U) != 0U) {
                    ret = DHT11_ERR_BIT;
                    break;
                }
                /* 高电平持续 24us('0') 或 71us('1')，
                 * 延迟 40us 后采样：此时 '0' 已变低、'1' 仍为高 */
                BspDelay_us(40UL);
                bit  = dht_pin_read();
                byte = (uint8_t)((byte << 1) | (bit & 1U));

                /* 必须等本数据位的高电平结束（下降沿）再进下一位，
                 * 否则连续多个 '1' 时下一轮"等变高"会立即返回，导致全部错位 */
                if (dht_wait_level(0U, 200U) != 0U) {
                    ret = DHT11_ERR_BIT;
                    break;
                }
            }
            if (ret != DHT11_OK) {
                break;
            }
            buf[i] = byte;
        }

        if (ret == DHT11_OK) {
            if ((uint8_t)(buf[0] + buf[1] + buf[2] + buf[3]) != buf[4]) {
                ret = DHT11_ERR_CHECKSUM;
            }
        }
    }

    taskEXIT_CRITICAL();

    /* 释放总线，等待下一次读取 */
    dht_pin_release();
    return ret;
}

void Dht11_SetEnable(uint8_t en)
{
    s_enable = (en != 0U) ? 1U : 0U;
}

uint8_t Dht11_GetEnable(void)
{
    return s_enable;
}

void Dht11_StoreLatest(const uint8_t *buf)
{
    if ((buf == NULL) || (s_latest_mutex == NULL)) {
        return;
    }

    (void)xSemaphoreTake(s_latest_mutex, portMAX_DELAY);
    s_latest.valid    = 1U;
    s_latest.temp_neg = (uint8_t)((buf[3] & 0x80U) ? 1U : 0U);
    s_latest.temp_int = buf[2];
    s_latest.temp_dec = (uint8_t)(buf[3] & 0x7FU);
    s_latest.humi_int = buf[0];
    s_latest.humi_dec = buf[1];
    (void)xSemaphoreGive(s_latest_mutex);
}

uint8_t Dht11_GetLatest(Dht11_Data_t *out)
{
    uint8_t valid;

    if ((out == NULL) || (s_latest_mutex == NULL)) {
        return 0U;
    }

    (void)xSemaphoreTake(s_latest_mutex, portMAX_DELAY);
    *out  = s_latest;
    valid = s_latest.valid;
    (void)xSemaphoreGive(s_latest_mutex);

    return valid;
}
