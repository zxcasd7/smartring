/**
 * @file    gui_task.c
 * @brief   屏幕显示任务：两屏内容，用手指【点按】切换
 *
 * 【绘制方式】直接写 ILI9341 的 GRAM，【不经过 STemWin】。
 *
 * 原因：
 *   STemWin 5.32 库与 5.44 头文件版本不一致，其绘制链路在本板上从未被验证
 *   可用（表现为"屏幕亮但一个字都不显示"）。而直接写 GRAM 的路径已经被
 *   main() 里的自检刷屏验证过可用，所以屏幕文字改走这条路。
 *   字库见 lcd/lcd_font_data.h（Consolas Bold 26px，ASCII 32~126）
 *   和 gui_text_data.h（"李政辉 / 249051191046" 的水平线段点阵）。
 *
 * 屏幕内容（共 2 屏）：
 *   第 1 屏 GUI_PAGE_SENSOR  温湿度两行，K1 控制显示 / 隐藏
 *   第 2 屏 GUI_PAGE_NAME    "李政辉 / 249051191046"
 *   两屏共用：背景色、底部页码指示块、"tap to switch" 提示。
 *
 * 重绘：
 *   GUI_EVT_REDRAW  整屏重绘（K1 切换了显示/隐藏，或换页）
 *   GUI_EVT_SENSOR  只重绘温湿度区域（DHT11 每 2s 上报一次），避免整屏闪
 */

#include "gui_task.h"
#include "lcd/bsp_ili9341_lcd_emwin.h"
#include "bsp_dht11.h"
#include "bsp_usart.h"
#include "gui_text_data.h"

/* 任务句柄 */
static TaskHandle_t s_gui_handle = NULL;

/* 当前状态（由命令任务写入，本任务只读）。
 * 温湿度文字【恒定显示】，没有开关 —— K1 已改为控制 RGB 灯，不再碰屏幕。 */
static volatile uint8_t s_page = GUI_PAGE_SENSOR;   /* 当前页 */

/* 步数与传感器状态（由步数任务写入，本任务只读） */
static volatile uint32_t s_step_count  = 0UL;   /* 累计步数 */
static volatile uint8_t  s_sensor_ok   = 0U;    /* MPU6050 是否可用 */

/* 固定背景色。文字是白色，所以选一个较深的底色最清晰。
 * 想换底色只改这一行即可（可取 ILI9341_COLOR_RED / GREEN / BLUE / BLACK 等）。 */
#define GUI_BG_COLOR        ILI9341_COLOR_BLUE

/* 文字颜色 */
#define GUI_TEXT_COLOR      ILI9341_COLOR_WHITE

/* 未选中页的指示块颜色（暗一点的蓝） */
#define GUI_DIM_COLOR       0x0010U

/* 版面（屏幕 240x320 竖屏，ASCII 字体单元高 27px、固定步进 14px） */
#define SENSOR_AREA_Y0      120    /* 温湿度区域上边界 */
#define SENSOR_AREA_Y1      200    /* 温湿度区域下边界 */
#define SENSOR_LINE1_Y      128    /* 温度行 */
#define SENSOR_LINE2_Y      166    /* 湿度行 */

#define STEP_AREA_Y0        200    /* 步数区域上边界 */
#define STEP_AREA_Y1        240    /* 步数区域下边界 */
#define STEP_LINE_Y         206    /* 步数行 */

#define NAME_ORIGIN_Y       122    /* 第 2 屏点阵的起始 y（76px 高，垂直居中） */

#define HINT_Y              250    /* "tap to switch" 提示行 */
#define IND_Y0              288    /* 页码指示块上边界 */
#define IND_Y1              296    /* 页码指示块下边界 */
#define IND_W               16     /* 单个指示块宽 */
#define IND_GAP             12     /* 指示块间距 */

/* 任务入口前置声明 */
static void Gui_Task(void *pvParameters);

/* ============================================================
 * 字符串拼装（不依赖 printf / sprintf）
 * ============================================================ */
static char *append_str(char *p, const char *s)
{
    while (*s != '\0') {
        *p++ = *s++;
    }
    return p;
}

static char *append_u8(char *p, uint8_t v)
{
    char    tmp[3];
    uint8_t n = 0U;

    if (v == 0U) {
        *p++ = '0';
        return p;
    }
    while (v != 0U) {
        tmp[n++] = (char)('0' + (v % 10U));
        v = (uint8_t)(v / 10U);
    }
    while (n != 0U) {
        *p++ = tmp[--n];
    }
    return p;
}

/** 追加一个 32 位无符号整数（步数可能超过 255，不能用 append_u8） */
static char *append_u32(char *p, uint32_t v)
{
    char     tmp[10];
    uint8_t  n = 0U;

    if (v == 0UL) {
        *p++ = '0';
        return p;
    }
    while (v != 0UL) {
        tmp[n++] = (char)('0' + (uint8_t)(v % 10UL));
        v /= 10UL;
    }
    while (n != 0U) {
        *p++ = tmp[--n];
    }
    return p;
}

/* ============================================================
 * 绘制：第 1 屏（温湿度）
 * ============================================================ */

/**
 * @brief 温湿度两行 —— 第 1 屏的主体内容，【恒定显示】，无开关
 *
 * @param clear 1 = 先用背景色擦掉这块区域再画；0 = 直接画（整屏重绘时已清过屏）
 */
static void draw_sensor_text(uint8_t clear)
{
    Dht11_Data_t d;
    char         line[40];
    char        *p;

    if (clear != 0U) {
        ILI9341_FillRect(0, SENSOR_AREA_Y0,
                         (int)macILI9341_Default_Max_Width - 1, SENSOR_AREA_Y1,
                         GUI_BG_COLOR);
    }

    if (Dht11_GetLatest(&d) == 0U) {
        ILI9341_DrawTextCentered(SENSOR_LINE1_Y, "DHT11: waiting...",
                                 GUI_TEXT_COLOR, GUI_BG_COLOR);
        return;
    }

    /* 第一行：温度 */
    p = line;
    p = append_str(p, "Temp: ");
    if (d.temp_neg != 0U) {
        *p++ = '-';
    }
    p = append_u8(p, d.temp_int);
    *p++ = '.';
    p = append_u8(p, d.temp_dec);
    p = append_str(p, " C");
    *p = '\0';
    ILI9341_DrawTextCentered(SENSOR_LINE1_Y, line, GUI_TEXT_COLOR, GUI_BG_COLOR);

    /* 第二行：湿度 */
    p = line;
    p = append_str(p, "Humi: ");
    p = append_u8(p, d.humi_int);
    *p++ = '.';
    p = append_u8(p, d.humi_dec);
    p = append_str(p, " %RH");
    *p = '\0';
    ILI9341_DrawTextCentered(SENSOR_LINE2_Y, line, GUI_TEXT_COLOR, GUI_BG_COLOR);
}

/* ============================================================
 * 绘制：步数行（第 1 屏第三行）
 * ============================================================ */

/**
 * @brief 步数行 —— 摇一下板子记一步
 *
 * @param clear 1 = 先用背景色擦掉这块区域再画；0 = 直接画（整屏重绘时已清过屏）
 *
 * MPU6050 不可用时显示 "Step: no sensor"，一眼就能看出是硬件没接，
 * 而不是程序没跑。
 */
static void draw_step_text(uint8_t clear)
{
    char  line[40];
    char *p;

    if (clear != 0U) {
        ILI9341_FillRect(0, STEP_AREA_Y0,
                         (int)macILI9341_Default_Max_Width - 1, STEP_AREA_Y1,
                         GUI_BG_COLOR);
    }

    p = line;
    p = append_str(p, "Step: ");

    if (s_sensor_ok == 0U) {
        p = append_str(p, "no sensor");
    } else {
        p = append_u32(p, s_step_count);
    }
    *p = '\0';

    ILI9341_DrawTextCentered(STEP_LINE_Y, line, GUI_TEXT_COLOR, GUI_BG_COLOR);
}

/* ============================================================
 * 绘制：第 2 屏（李政辉 / 249051191046）
 * ============================================================ */
/**
 * @brief 用 gui_text_data.h 里的水平线段点阵画出姓名 + 学号
 *
 * 点阵画布 160x76，格式 { y, x起始, x结束 }（闭区间）。
 * 每个线段是一条 1 像素高的水平线，直接用 ILI9341_FillRect 画。
 */
static void draw_name_text(void)
{
    int      ox = ((int)macILI9341_Default_Max_Width - (int)GUI_TEXT_W) / 2;
    uint32_t i;

    for (i = 0UL; i < (uint32_t)GUI_TEXT_RUN_COUNT; i++) {
        int y  = NAME_ORIGIN_Y + (int)g_gui_text_runs[i][0];
        int x0 = ox + (int)g_gui_text_runs[i][1];
        int x1 = ox + (int)g_gui_text_runs[i][2];

        ILI9341_FillRect(x0, y, x1, y, GUI_TEXT_COLOR);
    }
}

/* ============================================================
 * 绘制：公共部分
 * ============================================================ */

/** 底部页码指示块：当前页白色，另一页暗蓝 */
static void draw_page_indicator(void)
{
    int total = (int)GUI_PAGE_COUNT * IND_W + ((int)GUI_PAGE_COUNT - 1) * IND_GAP;
    int x     = ((int)macILI9341_Default_Max_Width - total) / 2;
    int i;

    for (i = 0; i < (int)GUI_PAGE_COUNT; i++) {
        uint16_t color = (i == (int)s_page) ? GUI_TEXT_COLOR : GUI_DIM_COLOR;
        ILI9341_FillRect(x, IND_Y0, x + IND_W - 1, IND_Y1, color);
        x += IND_W + IND_GAP;
    }
}

/** 整屏重绘 */
static void gui_redraw_full(void)
{
    ILI9341_FillScreen(GUI_BG_COLOR);

    if (s_page == GUI_PAGE_NAME) {
        draw_name_text();
    } else {
        draw_sensor_text(0U);
        draw_step_text(0U);
    }

    ILI9341_DrawTextCentered(HINT_Y, "tap to switch", GUI_TEXT_COLOR, GUI_BG_COLOR);
    draw_page_indicator();
}

/* ============================================================
 * 对外接口
 * ============================================================ */
void Gui_SetPage(uint8_t page)
{
    s_page = (uint8_t)(page % (uint8_t)GUI_PAGE_COUNT);
}

uint8_t Gui_GetPage(void)
{
    return s_page;
}

void Gui_SwitchPage(int8_t dir)
{
    int16_t p = (int16_t)s_page + (int16_t)dir;

    while (p < 0) {
        p += (int16_t)GUI_PAGE_COUNT;
    }
    s_page = (uint8_t)(p % (int16_t)GUI_PAGE_COUNT);
}

void Gui_CreateTask(void)
{
    xTaskCreate(Gui_Task, "GUI", TASK_STACK_GUI, NULL, TASK_PRIO_GUI, &s_gui_handle);
    configASSERT(s_gui_handle != NULL);
}

TaskHandle_t Gui_GetHandle(void)
{
    return s_gui_handle;
}

void Gui_NotifyRedraw(void)
{
    if (s_gui_handle != NULL) {
        xTaskNotify(s_gui_handle, GUI_EVT_REDRAW, eSetBits);
    }
}

void Gui_NotifySensorUpdate(void)
{
    if (s_gui_handle != NULL) {
        xTaskNotify(s_gui_handle, GUI_EVT_SENSOR, eSetBits);
    }
}

void Gui_NotifyStepUpdate(void)
{
    if (s_gui_handle != NULL) {
        xTaskNotify(s_gui_handle, GUI_EVT_STEP, eSetBits);
    }
}

/* ---- 步数接口（由步数任务写入） ---- */

void Gui_SetStepCount(uint32_t count)
{
    s_step_count = count;
}

uint32_t Gui_GetStepCount(void)
{
    return s_step_count;
}

void Gui_SetSensorOk(uint8_t ok)
{
    s_sensor_ok = (ok != 0U) ? 1U : 0U;
}

uint8_t Gui_GetSensorOk(void)
{
    return s_sensor_ok;
}

/* ============================================================
 * 任务主体
 * ============================================================ */
static void Gui_Task(void *pvParameters)
{
    uint32_t events;

    (void)pvParameters;

    BspUsart_PrintLine("[GUI] task running, direct GRAM mode (no STemWin)");

    /* 屏幕已经在 main() 里初始化过（ILI9341_Init），这里直接画初始画面：
     * 第 1 屏，温湿度默认显示。 */
    gui_redraw_full();

    BspUsart_PrintLine("[GUI] first full redraw done, page 1 (K1 toggles text, TAP screen to page 2)");

    for (;;) {
        /* 阻塞等待事件 */
        if (xTaskNotifyWait(0U, 0xFFFFFFFFUL, &events, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        /* 整屏重绘优先。
         * 注意：这里【不能】在传感器事件上 continue ——
         * 那样会把同一批到达的 K1 显示/隐藏事件一起丢掉，
         * 表现为"按 K1 偶尔没反应"。 */
        if ((events & GUI_EVT_REDRAW) != 0UL) {
            BspUsart_PrintString("[GUI] full redraw, page ");
            BspUsart_PrintU32((uint32_t)(s_page + 1U));
            BspUsart_PrintLine("");
            gui_redraw_full();

        } else if ((events & GUI_EVT_SENSOR) != 0UL) {
            /* 只有温湿度变了：局部重绘，避免整屏闪烁。
             * 不在第 1 屏时什么都不画（第 2 屏不显示温湿度）。 */
            if (s_page == GUI_PAGE_SENSOR) {
                draw_sensor_text(1U);
            }

        } else if ((events & GUI_EVT_STEP) != 0UL) {
            /* 步数变了：只重绘步数这一行 */
            if (s_page == GUI_PAGE_SENSOR) {
                draw_step_text(1U);
            }
        }
    }
}
