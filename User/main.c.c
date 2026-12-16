/**
 * @file    main.c
 * @brief   STM32F103VET6（野火指南者）串口 char 命令控制红灯 + 蜂鸣器
 *
 * 功能：
 *   - SysTick 250us 中断作精准时基：2000 个节拍 = 精准 500ms
 *   - 串口助手输入（char 型，115200）：
 *       '1' -> RGB 红灯（PB5）亮
 *       '2' -> RGB 红灯灭
 *       '3' -> 蜂鸣器（PA8）响（有源蜂鸣器：持续高电平即响）
 *       '4' -> 蜂鸣器停止
 *       其它字符 -> 不响应（灯和蜂鸣器保持原状态）
 *
 * 蜂鸣器驱动说明（关键）：
 *   指南者板载的是"有源蜂鸣器"，内部自带振荡电路，只要持续供电就响。
 *   野火官方资料明确：PA8 置高 -> 蜂鸣器响。
 *   因此这里用"直流高电平"驱动，而不是方波/PWM —— 有源蜂鸣器加
 *   快速通断的方波反而因内部振荡器来不及起振而不响/声音很弱。
 *
 * 实现：USART1 接收中断只置"命令标志"，主循环解析并直接写 GPIO；
 *       SysTick 中断只负责精准 500ms 节拍计数，不碰蜂鸣器，互不干扰。
 * 用法：Keil 新建 STM32F103VET6 工程，把 main.c + main.h 加入，
 *       使用 IDE 自带启动文件即可，无需标准库/HAL。
 */
#include "main.h"

/* ============================================================
 * 全局状态（中断与主循环共享，volatile 防止被优化）
 * ============================================================ */
static volatile uint8_t  g_cmd        = 0U;   /* 串口收到的命令字符，主循环消费 */
static volatile uint16_t g_tick_500ms = 0U;   /* 250us 节拍计数，满 2000 = 500ms */
static volatile uint8_t  g_500ms_flag = 0U;   /* 500ms 到标志（可扩展使用） */

/* ============================================================
 * 底层 GPIO
 * ============================================================ */
/** 配置 GPIO 模式：cfg 为 CNF+MODE 的 4 位组合值 */
static void gpio_cfg(GPIO_TypeDef *gpio, uint8_t pin, uint8_t cfg)
{
    volatile uint32_t *cr = (pin < 8U) ? &gpio->CRL : &gpio->CRH;
    uint32_t shift = (uint32_t)(pin & 0x07U) * 4UL;
    *cr &= ~(0xFUL << shift);
    *cr |=  ((uint32_t)cfg << shift);
}

static void gpio_write(GPIO_TypeDef *gpio, uint8_t pin, uint8_t level)
{
    if (level != 0U) {
        gpio->BSRR = (1UL << pin);
    } else {
        gpio->BRR  = (1UL << pin);
    }
}

/* ============================================================
 * USART1 初始化
 * ============================================================ */
static void usart1_echo_init(void)
{
    uint32_t clk = SystemCoreClock;
    uint32_t baud = ECHO_BAUD;
    uint16_t brr;

    if (clk == 0U) {
        clk = 72000000UL;                     /* 取不到系统时钟按 72MHz 兜底 */
    }
    baud = (baud > 0UL) ? baud : 115200UL;
    brr = (uint16_t)((clk + (baud >> 1U)) / baud);   /* 四舍五入 USARTDIV */

    /* 1) 开时钟：AFIOEN(bit0)、GPIOAEN(bit2)、USART1EN(bit14) */
    RCC->APB2ENR |= (1UL << 0) | (1UL << 2) | (1UL << 14);

    /* 2) GPIO：PA9(TX)=复用推挽 50MHz(0xB)，PA10(RX)=浮空输入(0x4) */
    gpio_cfg(GPIOA, ECHO_TX_PIN, 0xBU);
    gpio_cfg(GPIOA, ECHO_RX_PIN, 0x4U);

    /* 3) 波特率 */
    USART1->BRR = (uint32_t)brr;

    /* 4) CR1：UE+TE+RE+RXNEIE，8 位字长、1 停止位、无校验 */
    USART1->CR1 = (1UL << 13) | (1UL << 3) | (1UL << 2) | (1UL << 5);

    /* 5) NVIC 使能 USART1 中断（IRQ37 -> ISER[1] bit5） */
    NVIC->ISER[ECHO_USART_IRQ_INDEX] |= (1UL << ECHO_USART_IRQ_BIT);
}

/** 阻塞发送 1 个 char（上电提示用） */
static void usart1_send_char(char ch)
{
    while ((USART1->SR & (1UL << 7)) == 0UL) {
    }
    USART1->DR = (uint32_t)(uint8_t)ch;
}

/* ============================================================
 * SysTick 精准节拍初始化（中断方式）
 * ============================================================ */
static void systick_tick_init(void)
{
    uint32_t clk = SystemCoreClock;
    uint32_t reload;

    if (clk == 0U) {
        clk = 72000000UL;
    }
    /* CLKSOURCE=HCLK；中断周期 TICK_US 微秒 -> LOAD = clk*TICK_US/1e6 - 1
     * 注意：必须强制 64 位乘法！若写 (uint32_t)(clk*TICK_US)/1e6，
     * 72MHz*250=180亿>2^32(约42.9亿) 会溢出，导致 LOAD 错误。
     * 72MHz -> (72000000*250)/1000000-1 = 18000-1 = 17999 */
    reload = (uint32_t)(((uint64_t)clk * (uint64_t)TICK_US) / 1000000UL);
    if (reload == 0UL) {
        reload = 1UL;
    }
    SysTick->LOAD = reload - 1UL;
    SysTick->VAL  = 0UL;
    /* bit0 ENABLE + bit1 TICKINT(中断) + bit2 CLKSOURCE(HCLK) */
    SysTick->CTRL = 0x00000007UL;
}

/** SysTick 中断服务函数：250us 精准节拍
 *  仅累计 500ms 标志，不操作蜂鸣器（有源蜂鸣器需要直流电平，不能方波驱动）。 */
void SysTick_Handler(void)
{
    g_tick_500ms++;
    if (g_tick_500ms >= TICKS_PER_500MS) {
        g_tick_500ms = 0U;
        g_500ms_flag = 1U;
    }
}

/** USART1 中断：收到 char -> 存到 g_cmd 交主循环解析 */
void USART1_IRQHandler(void)
{
    if ((USART1->SR & (1UL << 5)) != 0UL) {
        g_cmd = (uint8_t)(USART1->DR & 0xFFUL);   /* 读 DR 同时清 RXNE */
    }
}

/* ============================================================
 * 主函数
 * ============================================================ */
int main(void)
{
    char tmp;

    /* 开 GPIOB 时钟（APB2ENR bit3）；GPIOA 在 usart1_echo_init 里已开 */
    RCC->APB2ENR |= (1UL << 3);

    /* RGB 红灯 PB5 = 推挽输出 50MHz(0x3)，初始熄灭 */
    gpio_cfg(GPIOB, LED_R_PIN, 0x3U);
    gpio_write(LED_R_PORT, LED_R_PIN, LED_OFF);

    /* 蜂鸣器 PA8 = 推挽输出 50MHz(0x3)，初始关闭（低电平） */
    gpio_cfg(GPIOA, BEEP_PIN, 0x3U);
    gpio_write(BEEP_PORT, BEEP_PIN, BEEP_OFF);

    usart1_echo_init();
    systick_tick_init();

    /* 上电提示，便于确认串口工作（不需要可删） */
    tmp = 'R';
    usart1_send_char(tmp);
    tmp = 'D';
    usart1_send_char(tmp);
    tmp = 'Y';
    usart1_send_char(tmp);
    tmp = '\r';
    usart1_send_char(tmp);
    tmp = '\n';
    usart1_send_char(tmp);

    for (;;) {
        /* 500ms 节拍标志：用户可在此扩展周期任务；这里清掉以便循环使用 */
        if (g_500ms_flag != 0U) {
            g_500ms_flag = 0U;
        }

        /* 解析串口命令 */
        if (g_cmd != 0U) {
            uint8_t cmd = g_cmd;
            g_cmd = 0U;                       /* 先清，避免重复执行 */

            switch (cmd) {
                case CMD_LED_ON:              /* '1' 红灯亮 */
                    gpio_write(LED_R_PORT, LED_R_PIN, LED_ON);
                    break;
                case CMD_LED_OFF:             /* '2' 红灯灭 */
                    gpio_write(LED_R_PORT, LED_R_PIN, LED_OFF);
                    break;
                case CMD_BEEP_ON:             /* '3' 蜂鸣器响：PA8 持续高电平 */
                    gpio_write(BEEP_PORT, BEEP_PIN, BEEP_ON);
                    break;
                case CMD_BEEP_OFF:            /* '4' 蜂鸣器停：PA8 拉低 */
                    gpio_write(BEEP_PORT, BEEP_PIN, BEEP_OFF);
                    break;
                default:                      /* 其它字符：不响应 */
                    break;
            }
        }
    }
}
