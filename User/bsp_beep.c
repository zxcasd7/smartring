/**
 * @file    bsp_beep.c
 * @brief   蜂鸣器驱动实现（FreeRTOS 版）
 */

#include "bsp_beep.h"
#include "bsp.h"
#include "stm32f10x.h"

/* 当前模式；由 Beep_SetMode 写、蜂鸣器任务读。
 * 任务之间通过任务通知同步，这里只是保存状态，
 * 用 volatile 保证任务读到的始终是最新的值。 */
static volatile BeepMode_t s_beep_mode = BEEP_MODE_OFF;

void Beep_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(BEEP_RCC, ENABLE);

    gpio.GPIO_Pin   = BEEP_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BEEP_GPIO_PORT, &gpio);

    Beep_Off();
}

void Beep_On(void)
{
    if (BEEP_ON_LEVEL != 0) {
        GPIO_SetBits(BEEP_GPIO_PORT, BEEP_GPIO_PIN);
    } else {
        GPIO_ResetBits(BEEP_GPIO_PORT, BEEP_GPIO_PIN);
    }
}

void Beep_Off(void)
{
    if (BEEP_OFF_LEVEL != 0) {
        GPIO_SetBits(BEEP_GPIO_PORT, BEEP_GPIO_PIN);
    } else {
        GPIO_ResetBits(BEEP_GPIO_PORT, BEEP_GPIO_PIN);
    }
}

void Beep_SetMode(BeepMode_t mode)
{
    s_beep_mode = mode;
}

BeepMode_t Beep_GetMode(void)
{
    return s_beep_mode;
}
