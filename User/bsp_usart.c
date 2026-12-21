/**
 * @file    bsp_usart.c
 * @brief   USART1 驱动实现（FreeRTOS 版）
 *
 * 说明：
 *   - 波特率按 SystemCoreClock 自动计算（72MHz / 115200 -> BRR = 0x0271）
 *   - USART1 中断抢占优先级 = 6（>= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY=5），
 *     这样 ISR 里可以安全调用 xQueueSendFromISR()
 *   - 发送互斥锁在 BspUsart_Init() 中创建（此时调度器尚未启动，无并发竞争）
 */

#include "bsp_usart.h"
#include "bsp.h"

/* 接收队列句柄（由 App 传入，ISR 使用） */
static QueueHandle_t s_rx_queue = NULL;

/* 打印互斥锁 */
static SemaphoreHandle_t s_print_mutex = NULL;

/* ============================================================
 * 初始化
 * ============================================================ */
void BspUsart_Init(QueueHandle_t rx_queue)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef usart;
    NVIC_InitTypeDef  nvic;

    s_rx_queue = rx_queue;

    RCC_APB2PeriphClockCmd(DEBUG_GPIO_RCC | DEBUG_USART_RCC, ENABLE);

    /* TX = 复用推挽 50MHz */
    gpio.GPIO_Pin   = DEBUG_TX_GPIO_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DEBUG_TX_GPIO_PORT, &gpio);

    /* RX = 浮空输入 */
    gpio.GPIO_Pin  = DEBUG_RX_GPIO_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(DEBUG_RX_GPIO_PORT, &gpio);

    usart.USART_BaudRate            = DEBUG_BAUD;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(DEBUG_USART, &usart);

    /* 接收缓冲区非空中断 */
    USART_ITConfig(DEBUG_USART, USART_IT_RXNE, ENABLE);

    nvic.NVIC_IRQChannel                   = DEBUG_USART_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = DEBUG_USART_PRIO;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(DEBUG_USART, ENABLE);

    /* 打印互斥锁在这里创建：此时调度器尚未启动，不存在并发竞争。
     * 不要改到第一次打印时惰性创建 —— 那样两个任务同时首次打印
     * 会各自创建一把锁，导致互斥完全失效。 */
    s_print_mutex = xSemaphoreCreateMutex();
    configASSERT(s_print_mutex != NULL);
}

/* ============================================================
 * 发送
 * ============================================================ */
void BspUsart_SendByte(uint8_t ch)
{
    while (USART_GetFlagStatus(DEBUG_USART, USART_FLAG_TXE) == RESET) {
        /* 等待发送寄存器空 */
    }
    USART_SendData(DEBUG_USART, (uint16_t)ch);
}

static void print_lock(void)
{
    if (s_print_mutex != NULL) {
        (void)xSemaphoreTake(s_print_mutex, portMAX_DELAY);
    }
}

static void print_unlock(void)
{
    if (s_print_mutex != NULL) {
        (void)xSemaphoreGive(s_print_mutex);
    }
}

static void send_string_raw(const char *s)
{
    while (*s != '\0') {
        BspUsart_SendByte((uint8_t)(*s));
        s++;
    }
}

void BspUsart_PrintString(const char *s)
{
    if (s == NULL) {
        return;
    }
    print_lock();
    send_string_raw(s);
    print_unlock();
}

void BspUsart_PrintU32(uint32_t v)
{
    char buf[11];
    uint8_t n = 0U;

    print_lock();
    if (v == 0UL) {
        BspUsart_SendByte((uint8_t)'0');
    } else {
        while (v != 0UL) {
            buf[n++] = (char)('0' + (v % 10UL));
            v /= 10UL;
        }
        while (n != 0U) {
            BspUsart_SendByte((uint8_t)buf[--n]);
        }
    }
    print_unlock();
}

void BspUsart_PrintS32(int32_t v)
{
    /* 负数先转成绝对值再打印。
     * 注意不能直接写 -v：v == INT32_MIN 时 -v 溢出回绕，所以先提升到 uint32 处理。 */
    print_lock();
    if (v < 0) {
        BspUsart_SendByte((uint8_t)'-');
    }
    print_unlock();

    BspUsart_PrintU32((uint32_t)((v < 0) ? (-(v + 1)) + 1L : v));
}

void BspUsart_PrintLine(const char *s)
{
    print_lock();
    if (s != NULL) {
        send_string_raw(s);
    }
    send_string_raw("\r\n");
    print_unlock();
}

void BspUsart_PrintRaw(const char *s)
{
    if (s != NULL) {
        send_string_raw(s);
    }
}

/* ============================================================
 * 中断：接收字节投递到队列
 * ============================================================ */
void USART1_IRQHandler(void)
{
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    uint8_t    ch;

    if (USART_GetITStatus(DEBUG_USART, USART_IT_RXNE) != RESET) {
        ch = (uint8_t)(USART_ReceiveData(DEBUG_USART) & 0xFFU);

        if (s_rx_queue != NULL) {
            /* 队列满则丢弃本次字节，不阻塞中断 */
            (void)xQueueSendFromISR(s_rx_queue, &ch, &xHigherPriorityTaskWoken);
        }
    }

    /* 若唤醒了更高优先级任务，请求在中断退出时切换 */
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}
