#include "PowerSupplyDisplayUi.h"

#include "PowerSupplyDisplayFonts.h"

#include <stdio.h>
#include <string.h>

/* ============================================================================
 *  设计令牌 / 布局常量（单位 px，屏幕 240x240，坐标与效果图 1:1 对应）
 *
 *    ┌──────────────────────────────────────┐
 *    │ K  KNX 总线电源            运行 ●    │  顶栏 25 px
 *    ├──────────────────────────────────────┤
 *    │ 总线输出 OUT      42℃ ● ON           │  卡片 220x88 （y = 31）
 *    │ 30.2 V                     320 mA    │
 *    │ ▓▓▓▓▓▓▓▓░░░░░░                       │
 *    │ 负载 50%          额定 30V / 640mA   │
 *    ├──────────────────────────────────────┤
 *    │ 辅助输出 AUX      38℃ ● ON           │  卡片 220x88 （y = 125）
 *    │ ...                                   │
 *    ├──────────────────────────────────────┤
 *    │ 输入 IN 30.1V · NTC 46℃              │
 *    └──────────────────────────────────────┘
 * ========================================================================== */

#define UI_SCR_W 240
#define UI_SCR_H 240

/* 字体（由 tools/gen-fonts.ps1 生成） */
#define F_TINY (&lv_font_ps_10) /* 极小标注 */
#define F_SM (&lv_font_ps_11)   /* 卡片标题 / 正文 */
#define F_MD (&lv_font_ps_13)   /* 页面标题 */
#define F_LG (&lv_font_ps_16)   /* 中号数值 */
#define F_NUM (&lv_font_ps_30)  /* 主数值（只有数字） */

/* 颜色 */
#define C_BG_TOP lv_color_hex(0x111A21)
#define C_BG_BOT lv_color_hex(0x080C0F)
#define C_CARD lv_color_hex(0x182128)
#define C_CARD_DK lv_color_hex(0x111920)
#define C_CARD_AUX lv_color_hex(0x15211D)
#define C_CARD_AUX2 lv_color_hex(0x101916)
#define C_LINE lv_color_hex(0x1E2A33)
#define C_CYAN lv_color_hex(0x4FC3F7)
#define C_MINT lv_color_hex(0x58E0A8)
#define C_GREEN lv_color_hex(0x35D07F)
#define C_AMBER lv_color_hex(0xFFB020)
#define C_AMBER_HI lv_color_hex(0xFFC766)
#define C_TXT lv_color_hex(0xEAF4FA)
#define C_TXT2 lv_color_hex(0x8FA3B0)
#define C_TXT3 lv_color_hex(0x657A88)
#define C_TXT4 lv_color_hex(0x212121)
#define C_TRACK lv_color_hex(0x1B252C)
#define C_WARM_BG lv_color_hex(0x1E1A16)
#define C_WARM_BG2 lv_color_hex(0x171310)
#define C_WARM_LINE lv_color_hex(0x4A3A22)

/* 迷你趋势图：12 个采样点，每 150 s 一个 = 30 分钟 */
#define TREND_POINTS 12
#define TREND_INTERVAL_MS (150u * 1000u)
#define TREND_W 198
#define TREND_H 26

/* ============================================================================
 *  对象句柄
 * ========================================================================== */

static lv_obj_t *sScreen[PowerSupplyDisplayPage_Count] = {nullptr};
static uint8_t sPage = PowerSupplyDisplayPage_Home;

/* 主页 */
struct HomeCard
{
    lv_obj_t *value;
    lv_obj_t *unit;
    lv_obj_t *current;
    lv_obj_t *temp;
    lv_obj_t *loadPct;
    lv_obj_t *rated;
    lv_obj_t *state;
    lv_obj_t *stateDot;
    lv_obj_t *bar;
};
static HomeCard sHome[2];
static lv_obj_t *sHomeInput = nullptr;
static lv_obj_t *sHomeStatus = nullptr;    /* 顶栏右上角文字 */
static lv_obj_t *sHomeStatusDot = nullptr; /* 顶栏右上角状态点 */

static char cHomeValue[2][8] = {{0}};
static char cHomeCurrent[2][14] = {{0}};
static char cHomeTemp[2][8] = {{0}};
static char cHomePct[2][20] = {{0}};
static char cHomeRated[2][28] = {{0}};
static char cHomeState[2][10] = {{0}};
static char cHomeInput[64] = {0};
static char cHomeStatus[10] = {0};
static int cHomeLoad[2] = {-1, -1};
static int cHomeStateTone[2] = {-1, -1};

/* 温度页 */
static lv_obj_t *sTempMax = nullptr;       /* 最高温度大字 */
static lv_obj_t *sTempMaxUnit = nullptr;   /* 后面的单位 */
static lv_obj_t *sTempMaxState = nullptr;  /* 正常 / 过温 / 无数据 */
static lv_obj_t *sTempMaxDot = nullptr;
static lv_obj_t *sTempMaxBar = nullptr;
static lv_obj_t *sTempCountLabel = nullptr; /* 卡片右下角"共 n 路" */
static lv_obj_t *sTempAlarmLabel = nullptr; /* 底部告警条：阈值 */
static lv_obj_t *sTempBoards = nullptr;     /* 底部告警条：两路板载温度 */
static lv_obj_t *sTempStatus = nullptr;     /* 顶栏右上角文字 */
static lv_obj_t *sTempStatusDot = nullptr;  /* 顶栏右上角状态点 */
static lv_obj_t *sTempRow[DISPLAY_NTC_MAX] = {nullptr};
static lv_obj_t *sTempRowDot[DISPLAY_NTC_MAX] = {nullptr};
static lv_obj_t *sTempRowValue[DISPLAY_NTC_MAX] = {nullptr};
static lv_obj_t *sTempRowBar[DISPLAY_NTC_MAX] = {nullptr};
static lv_obj_t *sTempDisabled = nullptr;  /* 0 路时的提示 */
static lv_obj_t *sTrendLine = nullptr;
static lv_point_precise_t sTrendPts[TREND_POINTS];
static int sTrendValue[TREND_POINTS];
static uint32_t sTrendTimer = 0;
static bool sTrendDirty = true;

static char cTempMax[8] = {0};
static char cTempState[16] = {0};
static char cTempCount[16] = {0};
static char cTempAlarm[16] = {0};
static char cTempBoards[32] = {0};
static char cTempRowValue[DISPLAY_NTC_MAX][8] = {{0}};
static char cTempStatus[16] = {0};
static int cTempMaxBarVal = -1;
static int cTempRowBarVal[DISPLAY_NTC_MAX] = {-1, -1, -1, -1};
static int cTempTone = -1;
static int cTempRowTone[DISPLAY_NTC_MAX] = {-1, -1, -1, -1};
static uint8_t cTempRowCount = 0xFF;

/* 系统页 */
static lv_obj_t *sSysRow[7] = {nullptr};
static lv_obj_t *sSysAddress = nullptr;
static lv_obj_t *sSysBus = nullptr;
static lv_obj_t *sSysAux = nullptr;
static lv_obj_t *sSysUptime = nullptr;
static char cSysAddress[20] = {0};
static char cSysBus[24] = {0};
static char cSysAux[24] = {0};
static char cSysUptime[20] = {0};

/* ============================================================================
 *  基础封装
 * ========================================================================== */

static lv_obj_t *mkObj(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

static lv_obj_t *mkLab(lv_obj_t *parent, int32_t x, int32_t y, const lv_font_t *font, lv_color_t color,
                       const char *text)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

/// 右对齐、定宽的标签（高度随内容，避免汉字上下被裁掉）
static lv_obj_t *mkLabRight(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, const lv_font_t *font,
                            lv_color_t color, const char *text)
{
    lv_obj_t *l = mkLab(parent, x, y, font, color, text);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_RIGHT, 0);
    return l;
}

static lv_obj_t *mkScreen(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_remove_style_all(s);
    lv_obj_set_scrollable(s, false);
    lv_obj_set_style_radius(s, 0, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s, C_BG_TOP, 0);
    lv_obj_set_style_bg_grad_color(s, C_BG_BOT, 0);
    lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_text_font(s, F_SM, 0);
    lv_obj_set_style_text_color(s, C_TXT, 0);
    return s;
}

static lv_obj_t *mkCard(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, lv_color_t bg,
                        lv_color_t bg2, lv_color_t border)
{
    lv_obj_t *o = mkObj(parent, x, y, w, h);
    lv_obj_set_style_radius(o, 8, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_grad_color(o, bg2, 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, border, 0);
    return o;
}

static lv_obj_t *mkDot(lv_obj_t *parent, int32_t x, int32_t y, lv_color_t color)
{
    lv_obj_t *o = mkObj(parent, x, y, 5, 5);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, color, 0);
    return o;
}

/// 小胶囊标签（温度 chip），返回里面的文字标签
static lv_obj_t *mkChip(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, const char *text, lv_color_t color)
{
    lv_obj_t *o = mkObj(parent, x, y, w, 18);
    lv_obj_set_style_radius(o, 4, 0);
    lv_obj_set_style_bg_opa(o, 26, 0);
    lv_obj_set_style_bg_color(o, color, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, color, 0);
    lv_obj_t *l = mkLab(o, 0, 0, F_MD, color, text);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(l);
    return l;
}

/// 进度条（LVGL 的 bar 部件，只用圆角 + 纯色，没有额外装饰）
static lv_obj_t *mkBar(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, lv_color_t indicator,
                       int32_t value)
{
    lv_obj_t *b = lv_bar_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_bar_set_range(b, 0, 100);
    lv_bar_set_value(b, value, LV_ANIM_OFF);
    lv_obj_set_style_radius(b, h / 2, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, C_TRACK, LV_PART_MAIN);
    lv_obj_set_style_radius(b, h / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(b, indicator, LV_PART_INDICATOR);
    return b;
}

/// 状态点紧贴状态文字左侧（文字宽度随内容变化，改完文案后要重新对齐）
static void alignStatusDot(lv_obj_t *dot, lv_obj_t *label)
{
    if (dot != nullptr && label != nullptr)
        lv_obj_align_to(dot, label, LV_ALIGN_OUT_LEFT_MID, -4, 0);
}

/// 顶栏：Logo + 标题 + 右侧状态点与文字 + 分隔线
/// @param statusDot 非空时返回状态点句柄，供文案变化后重新对齐
static lv_obj_t *mkTopbar(lv_obj_t *screen, const char *title, const char *right, lv_color_t rightColor,
                          lv_obj_t **statusDot = nullptr)
{
    lv_obj_t *bar = mkObj(screen, 0, 0, UI_SCR_W, 26);

    lv_obj_t *logo = mkObj(bar, 0, 0, 20, 20);
    lv_obj_align(logo, LV_ALIGN_LEFT_MID, 11, 0);
    lv_obj_set_style_radius(logo, 3, 0);
    lv_obj_set_style_bg_opa(logo, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(logo, lv_color_hex(0x76FF03), 0);
    lv_obj_t *kl = mkLab(logo, 0, 0, F_TINY, C_TXT4, "PSU");
    lv_obj_center(kl);

    lv_obj_t *heading = mkLab(bar, 0, 0, F_SM, C_TXT3, title);
    lv_obj_align(heading, LV_ALIGN_LEFT_MID, 38, 0);

    // 文字按内容自适应宽度并右对齐，状态点再贴着它的左边
    lv_obj_t *r = mkLab(bar, 0, 0, F_TINY, rightColor, right);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, -11, 0);

    lv_obj_t *dot = mkDot(bar, 0, 0, C_GREEN);
    alignStatusDot(dot, r);
    if (statusDot != nullptr)
        *statusDot = dot;

    lv_obj_t *ln = mkObj(bar, 0, 25, UI_SCR_W, 1);
    lv_obj_set_style_bg_opa(ln, 16, 0);
    lv_obj_set_style_bg_color(ln, lv_color_hex(0xFFFFFF), 0);
    return r;
}

/* ============================================================================
 *  文本缓存（值没变就不碰 LVGL）
 * ========================================================================== */

static bool setText(lv_obj_t *label, char *cache, size_t cacheSize, const char *text)
{
    if (cache[0] != 0 && strncmp(cache, text, cacheSize - 1) == 0)
        return false;
    strncpy(cache, text, cacheSize - 1);
    cache[cacheSize - 1] = 0;
    lv_label_set_text(label, text);
    return true;
}

/// 大数值后面的单位标签紧跟在数值右边（数值宽度变化时要重新对齐）
static void alignUnit(lv_obj_t *unit, lv_obj_t *value, int32_t dx)
{
    if (unit != nullptr && value != nullptr)
        lv_obj_align_to(unit, value, LV_ALIGN_OUT_RIGHT_BOTTOM, dx, -1);
}

static void setBar(lv_obj_t *bar, int *cache, int32_t value)
{
    if (*cache == value)
        return;
    *cache = value;
    lv_bar_set_value(bar, value, LV_ANIM_OFF);
}

/* ============================================================================
 *  数值格式化（定点，避免依赖浮点 printf）
 * ========================================================================== */

/// 电压："30.2"
static void fmtVoltage(char *out, size_t outSize, float mV)
{
    int32_t v = (int32_t)((mV + 50.0f) / 100.0f);
    if (v < 0)
        v = 0;
    snprintf(out, outSize, "%d.%d", (int)(v / 10), (int)(v % 10));
}

/// 输出电流：总线 / 辅助统一用 mA
static void fmtMilliAmp(char *out, size_t outSize, float mA)
{
    if (mA < 0.0f)
        mA = 0.0f;
    snprintf(out, outSize, "%u mA", (unsigned)(mA + 0.5f));
}

/// 温度："46"
static void fmtTemp(char *out, size_t outSize, float celsius)
{
    snprintf(out, outSize, "%d", (int)(celsius + 0.5f));
}

/// 所有有效 NTC 通道里的最高温度；没有有效通道时返回 false
static bool ntcHighest(const PowerSupplyDisplayPageData &d, float *celsius)
{
    bool found = false;
    float highest = 0.0f;

    for (uint8_t i = 0; i < d.ntcCount && i < DISPLAY_NTC_MAX; i++)
    {
        if (!d.ntcOk[i])
            continue;
        if (!found || d.ntcTemperatureC[i] > highest)
        {
            highest = d.ntcTemperatureC[i];
            found = true;
        }
    }

    if (found && celsius != nullptr)
        *celsius = highest;
    return found;
}

/* ============================================================================
 *  第 0 页：主页
 * ========================================================================== */

static void buildHomeCard(lv_obj_t *screen, int32_t y, bool aux)
{
    const uint8_t side = aux ? 1u : 0u;
    lv_obj_t *c = mkCard(screen, 10, y, 220, 88, aux ? C_CARD_AUX : C_CARD, aux ? C_CARD_AUX2 : C_CARD_DK,
                         aux ? lv_color_hex(0x223430) : C_LINE);
    const lv_color_t accent = aux ? C_MINT : C_CYAN;

    mkLab(c, 9, 2, F_SM, C_TXT2, aux ? "辅助输出" : "总线输出");
    mkLab(c, 62, 2, F_SM, C_TXT3, aux ? "AUX" : "BUS");

    sHome[side].temp = mkChip(c, 112, 1, 40, "--℃", C_AMBER);

    // 状态点与状态文字以温度胶囊为基准垂直居中（胶囊高度变化时自动跟随）
    lv_obj_t *chip = lv_obj_get_parent(sHome[side].temp);
    sHome[side].stateDot = mkDot(c, 0, 0, C_GREEN);
    lv_obj_align_to(sHome[side].stateDot, chip, LV_ALIGN_OUT_RIGHT_MID, 29, 0);
    sHome[side].state = mkLab(c, 0, 0, F_TINY, C_GREEN, "OFF");
    lv_obj_align_to(sHome[side].state, chip, LV_ALIGN_OUT_RIGHT_MID, 37, 0);

    sHome[side].value = mkLab(c, 9, 25, F_NUM, C_TXT, "--");
    sHome[side].unit = mkLab(c, 0, 0, F_SM, accent, "V");
    alignUnit(sHome[side].unit, sHome[side].value, 2);

    sHome[side].current = mkLabRight(c, 120, 35, 91, F_MD, C_TXT, "--");

    sHome[side].bar = mkBar(c, 9, 60, 202, 5, accent, 0);

    sHome[side].loadPct = mkLab(c, 9, 70, F_TINY, C_TXT3, "负载 --%");
    sHome[side].rated = mkLabRight(c, 101, 70, 110, F_TINY, C_TXT3, "");
}

static lv_obj_t *buildHome(void)
{
    lv_obj_t *s = mkScreen();
    sHomeStatus = mkTopbar(s, "总线电源", "运行", C_GREEN, &sHomeStatusDot);

    buildHomeCard(s, 31, false);
    buildHomeCard(s, 125, true);

    sHomeInput = mkLab(s, 10, 218, F_SM, C_TXT3, "");
    lv_obj_set_width(sHomeInput, 220);
    return s;
}

static void updateHome(const PowerSupplyDisplayPageData &d)
{
    static const bool auxSide[2] = {false, true};

    for (uint8_t i = 0; i < 2; i++)
    {
        const PowerSupplyDisplayValues &v = d.unit[i];
        const bool aux = auxSide[i];
        char buffer[24];

        if (v.valid)
        {
            fmtVoltage(buffer, sizeof(buffer), v.outputVoltage_mV);
            if (setText(sHome[i].value, cHomeValue[i], sizeof(cHomeValue[i]), buffer))
                alignUnit(sHome[i].unit, sHome[i].value, 2);

            fmtMilliAmp(buffer, sizeof(buffer), v.outputCurrent_mA);
            setText(sHome[i].current, cHomeCurrent[i], sizeof(cHomeCurrent[i]), buffer);

            fmtTemp(buffer, sizeof(buffer), v.temperatureC);
            strncat(buffer, "℃", sizeof(buffer) - strlen(buffer) - 1);
            setText(sHome[i].temp, cHomeTemp[i], sizeof(cHomeTemp[i]), buffer);
        }
        else
        {
            if (setText(sHome[i].value, cHomeValue[i], sizeof(cHomeValue[i]), "--"))
                alignUnit(sHome[i].unit, sHome[i].value, 2);
            setText(sHome[i].current, cHomeCurrent[i], sizeof(cHomeCurrent[i]), "--");
            setText(sHome[i].temp, cHomeTemp[i], sizeof(cHomeTemp[i]), "--℃");
        }

        // 负载：输出电流 / ETS 额定电流
        const uint16_t rated = aux ? d.ratedAux_mA : d.ratedBus_mA;
        int32_t load = 0;
        if (v.valid && rated > 0)
        {
            load = (int32_t)((v.outputCurrent_mA * 100.0f) / (float)rated + 0.5f);
            if (load > 100)
                load = 100;
        }
        if (load < 0)
            load = 0;
        setBar(sHome[i].bar, &cHomeLoad[i], load);

        snprintf(buffer, sizeof(buffer), "负载 %d%%", (int)load);
        setText(sHome[i].loadPct, cHomePct[i], sizeof(cHomePct[i]), buffer);

        // 额定值（随 ETS 参数变化）
        if (aux)
            snprintf(buffer, sizeof(buffer), "额定 %uV / %umA", (unsigned)d.ratedAux_V, (unsigned)d.ratedAux_mA);
        else
            snprintf(buffer, sizeof(buffer), "额定 29V / %umA", (unsigned)d.ratedBus_mA);

        setText(sHome[i].rated, cHomeRated[i], sizeof(cHomeRated[i]), buffer);

        // 状态：正常 / 关闭 / 故障 / 无数据
        const char *state = "OFF";
        int tone = 0; // 0 = 灰, 1 = 绿, 2 = 琥珀
        if (!v.valid)
        {
            state = "--";
            tone = 0;
        }
        else if (v.fault != 0 || v.alarm != 0)
        {
            state = "故障";
            tone = 2;
        }
        else if (v.outputOn)
        {
            state = "ON";
            tone = 1;
        }

        if (cHomeStateTone[i] != tone)
        {
            cHomeStateTone[i] = tone;
            const lv_color_t color = (tone == 1) ? C_GREEN : (tone == 2) ? C_AMBER
                                                                         : C_TXT3;
            lv_obj_set_style_text_color(sHome[i].state, color, 0);
            lv_obj_set_style_bg_color(sHome[i].stateDot, color, 0);
        }
        setText(sHome[i].state, cHomeState[i], sizeof(cHomeState[i]), state);
    }

    // 底部：当前输入 + 所有 NTC 通道里的最高温度
    char buffer[64];
    char volt[8];
    char ntc[12];

    if (d.inputVoltage_mV > 1.0f) // 还没收到数据时 ADIN 是 0，别显示 0.0V
        fmtVoltage(volt, sizeof(volt), d.inputVoltage_mV);
    else
        snprintf(volt, sizeof(volt), "--");

    float ntcC = 0.0f;
    if (ntcHighest(d, &ntcC))
        fmtTemp(ntc, sizeof(ntc), ntcC);
    else
        snprintf(ntc, sizeof(ntc), "--");

    if (d.inputAOn)
        snprintf(buffer, sizeof(buffer), "INA %sV · NTC %s℃", volt, ntc);
    else if (d.inputBOn)
        snprintf(buffer, sizeof(buffer), "INB %sV · NTC %s℃", volt, ntc);
    else
        snprintf(buffer, sizeof(buffer), "IN -- · NTC %s℃", ntc);

    setText(sHomeInput, cHomeInput, sizeof(cHomeInput), buffer);

    // 顶栏状态
    const char *status = d.anyFault ? "故障" : "运行";
    const lv_color_t color = d.anyFault ? C_AMBER : C_GREEN;
    if (strncmp(cHomeStatus, status, sizeof(cHomeStatus) - 1) != 0)
    {
        strncpy(cHomeStatus, status, sizeof(cHomeStatus) - 1);
        lv_label_set_text(sHomeStatus, status);
        lv_obj_set_style_text_color(sHomeStatus, color, 0);
        alignStatusDot(sHomeStatusDot, sHomeStatus);
    }
}

/* ============================================================================
 *  第 1 页：温度监控
 * ========================================================================== */

static void trendReset(float celsius, bool valid)
{
    int value = valid ? (int)(celsius + 0.5f) : 25;
    if (value < 0)
        value = 0;
    if (value > 120)
        value = 120;
    for (uint8_t i = 0; i < TREND_POINTS; i++)
        sTrendValue[i] = value;
    sTrendTimer = lv_tick_get();
    sTrendDirty = true;
}

static void trendPush(float celsius, bool valid)
{
    if (lv_tick_elaps(sTrendTimer) < TREND_INTERVAL_MS)
        return;
    sTrendTimer = lv_tick_get();

    for (uint8_t i = 0; i < TREND_POINTS - 1; i++)
        sTrendValue[i] = sTrendValue[i + 1];

    int value = valid ? (int)(celsius + 0.5f) : sTrendValue[TREND_POINTS - 2];
    if (value < 0)
        value = 0;
    if (value > 120)
        value = 120;
    sTrendValue[TREND_POINTS - 1] = value;
    sTrendDirty = true;
}

static void trendRedraw(void)
{
    for (uint8_t i = 0; i < TREND_POINTS; i++)
    {
        // 20..88 ℃ 映射到 24..0 px
        int32_t y = TREND_H - (sTrendValue[i] - 20) * TREND_H / 68;
        if (y < 0)
            y = 0;
        if (y > TREND_H)
            y = TREND_H;
        sTrendPts[i].x = (lv_value_precise_t)(i * TREND_W / (TREND_POINTS - 1));
        sTrendPts[i].y = (lv_value_precise_t)y;
    }
    lv_line_set_points(sTrendLine, sTrendPts, TREND_POINTS);
}

static lv_obj_t *buildTemp(void)
{
    lv_obj_t *s = mkScreen();
    sTempStatus = mkTopbar(s, "温度监控", "NTC 正常", C_GREEN, &sTempStatusDot);

    /* 顶部：所有 NTC 通道里的最高温度 */
    lv_obj_t *c = mkCard(s, 10, 30, 220, 66, C_WARM_BG, C_WARM_BG2, C_WARM_LINE);
    mkLab(c, 9, 2, F_SM, lv_color_hex(0xB9CBD6), "NTC 最高温度");

    sTempMax = mkLab(c, 9, 13, F_NUM, lv_color_hex(0xFFF4E2), "--");
    sTempMaxUnit = mkLab(c, 0, 0, F_SM, C_AMBER_HI, "℃");
    alignUnit(sTempMaxUnit, sTempMax, 2);

    // 状态点与状态文字共享同一条垂直中心线
    sTempMaxState = mkLab(c, 0, 0, F_TINY, C_GREEN, "--");
    lv_obj_align(sTempMaxState, LV_ALIGN_TOP_RIGHT, -9, 3);
    sTempMaxDot = mkDot(c, 0, 0, C_GREEN);
    alignStatusDot(sTempMaxDot, sTempMaxState);

    sTempMaxBar = mkBar(c, 9, 50, 202, 4, C_AMBER, 0);

    mkLab(c, 9, 56, F_TINY, C_TXT2, "NTC 10k · B3950");
    sTempCountLabel = mkLabRight(c, 120, 56, 91, F_TINY, C_TXT3, "");

    /* 每路一行：状态点 / NTCn / 进度条 / 温度 */
    static const char *const rowNames[DISPLAY_NTC_MAX] = {"NTC1", "NTC2", "NTC3", "NTC4"};
    for (uint8_t i = 0; i < DISPLAY_NTC_MAX; i++)
    {
        lv_obj_t *row = mkObj(s, 10, 100 + (int32_t)i * 17, 220, 17);
        sTempRow[i] = row;

        sTempRowDot[i] = mkDot(row, 3, 6, C_TXT3);
        mkLab(row, 12, 1, F_TINY, C_TXT2, rowNames[i]);
        sTempRowBar[i] = mkBar(row, 50, 7, 86, 4, C_GREEN, 0);
        sTempRowValue[i] = mkLabRight(row, 146, 0, 72, F_SM, C_TXT, "--");
    }

    sTempDisabled = mkLab(s, 10, 134, F_SM, C_TXT3, "NTC 未启用（ETS：NTC 路数）");
    lv_obj_set_hidden(sTempDisabled, true);

    /* 迷你趋势（1 px 折线，12 个点 = 近 30 分钟，曲线画的是最高温度） */
    sTrendLine = lv_line_create(s);
    lv_obj_remove_style_all(sTrendLine);
    lv_obj_set_pos(sTrendLine, 12, 184);
    lv_obj_set_style_line_width(sTrendLine, 1, 0);
    lv_obj_set_style_line_color(sTrendLine, C_AMBER, 0);
    lv_obj_set_style_line_rounded(sTrendLine, true, 0);
    trendReset(25.0f, false);
    trendRedraw();

    mkLabRight(s, 150, 170, 78, F_TINY, C_TXT3, "近 30 分钟");

    /* 底部：过温阈值 + 两路板载温度 */
    lv_obj_t *ab = mkCard(s, 10, 214, 220, 18, lv_color_hex(0x241D14), lv_color_hex(0x1D1711), C_WARM_LINE);
    mkLab(ab, 9, 2, F_TINY, C_TXT2, "过温阈值");
    sTempAlarmLabel = mkLab(ab, 66, 2, F_TINY, C_AMBER_HI, "");
    sTempBoards = mkLabRight(ab, 110, 2, 101, F_TINY, C_TXT3, "");
    return s;
}

static void updateTemp(const PowerSupplyDisplayPageData &d)
{
    char buffer[24];

    /* ---- 通道行：路数变化时才动 HIDDEN 标记 ---- */
    if (cTempRowCount != d.ntcCount)
    {
        cTempRowCount = d.ntcCount;
        for (uint8_t i = 0; i < DISPLAY_NTC_MAX; i++)
        {
            if (i < d.ntcCount)
                lv_obj_set_hidden(sTempRow[i], false);
            else
                lv_obj_set_hidden(sTempRow[i], true);
        }

        if (d.ntcCount == 0)
            lv_obj_set_hidden(sTempDisabled, false);
        else
            lv_obj_set_hidden(sTempDisabled, true);
    }

    /* ---- 每路数值 ---- */
    for (uint8_t i = 0; i < d.ntcCount && i < DISPLAY_NTC_MAX; i++)
    {
        const bool ok = d.ntcOk[i];
        const bool over = ok && d.ntcTemperatureC[i] >= d.ntcAlarmC;

        if (ok)
        {
            fmtTemp(buffer, sizeof(buffer), d.ntcTemperatureC[i]);
            strncat(buffer, "℃", sizeof(buffer) - strlen(buffer) - 1);
        }
        else
        {
            snprintf(buffer, sizeof(buffer), "--");
        }
        setText(sTempRowValue[i], cTempRowValue[i], sizeof(cTempRowValue[i]), buffer);

        int32_t bar = ok ? (int32_t)(d.ntcTemperatureC[i] + 0.5f) : 0;
        if (bar > 100)
            bar = 100;
        if (bar < 0)
            bar = 0;
        setBar(sTempRowBar[i], &cTempRowBarVal[i], bar);

        const int tone = ok ? (over ? 2 : 1) : 0; /* 0 灰 / 1 绿 / 2 琥珀 */
        if (cTempRowTone[i] != tone)
        {
            cTempRowTone[i] = tone;
            const lv_color_t color = (tone == 1) ? C_GREEN : (tone == 2) ? C_AMBER
                                                                         : C_TXT3;
            lv_obj_set_style_bg_color(sTempRowDot[i], color, 0);
            lv_obj_set_style_text_color(sTempRowValue[i], color, 0);
        }
    }

    /* ---- 最高温度 ---- */
    float highestC = 0.0f;
    const bool anyOk = ntcHighest(d, &highestC);
    const bool over = anyOk && highestC >= d.ntcAlarmC;

    if (anyOk)
        fmtTemp(buffer, sizeof(buffer), highestC);
    else
        snprintf(buffer, sizeof(buffer), "--");
    if (setText(sTempMax, cTempMax, sizeof(cTempMax), buffer))
        alignUnit(sTempMaxUnit, sTempMax, 2);

    const int tone = anyOk ? (over ? 2 : 1) : 0;
    if (cTempTone != tone)
    {
        cTempTone = tone;
        const lv_color_t color = (tone == 1) ? C_GREEN : (tone == 2) ? C_AMBER
                                                                     : C_TXT3;
        lv_obj_set_style_text_color(sTempMaxState, color, 0);
        lv_obj_set_style_bg_color(sTempMaxDot, color, 0);
    }

    if (setText(sTempMaxState, cTempState, sizeof(cTempState),
                anyOk ? (over ? "过温" : "正常") : (d.ntcCount == 0 ? "未启用" : "无数据")))
        alignStatusDot(sTempMaxDot, sTempMaxState);

    int32_t maxBar = anyOk ? (int32_t)(highestC + 0.5f) : 0;
    if (maxBar > 100)
        maxBar = 100;
    if (maxBar < 0)
        maxBar = 0;
    setBar(sTempMaxBar, &cTempMaxBarVal, maxBar);

    /* ---- 通道数 / 过温阈值 ---- */
    snprintf(buffer, sizeof(buffer), "共 %u 路", (unsigned)d.ntcCount);
    setText(sTempCountLabel, cTempCount, sizeof(cTempCount), buffer);

    snprintf(buffer, sizeof(buffer), "%d ℃", (int)(d.ntcAlarmC + 0.5f));
    setText(sTempAlarmLabel, cTempAlarm, sizeof(cTempAlarm), buffer);

    /* ---- 底部：两路板载温度 ---- */
    char busTemp[8];
    char auxTemp[8];
    if (d.unit[0].valid)
        fmtTemp(busTemp, sizeof(busTemp), d.unit[0].temperatureC);
    else
        snprintf(busTemp, sizeof(busTemp), "--");
    if (d.unit[1].valid)
        fmtTemp(auxTemp, sizeof(auxTemp), d.unit[1].temperatureC);
    else
        snprintf(auxTemp, sizeof(auxTemp), "--");

    snprintf(buffer, sizeof(buffer), "总线 %s℃ · 辅助 %s℃", busTemp, auxTemp);
    setText(sTempBoards, cTempBoards, sizeof(cTempBoards), buffer);

    /* ---- 趋势（只有真的滚入新采样点时才重画） ---- */
    trendPush(highestC, anyOk);
    if (sTrendDirty)
    {
        trendRedraw();
        sTrendDirty = false;
    }

    /* ---- 顶栏状态 ---- */
    const char *status = (d.ntcCount == 0) ? "NTC 关闭" : !anyOk ? "NTC 无数据" : over ? "过温" : "NTC 正常";
    const lv_color_t color = (d.ntcCount == 0 || !anyOk || over) ? C_AMBER : C_GREEN;
    if (strncmp(cTempStatus, status, sizeof(cTempStatus) - 1) != 0)
    {
        strncpy(cTempStatus, status, sizeof(cTempStatus) - 1);
        lv_label_set_text(sTempStatus, status);
        lv_obj_set_style_text_color(sTempStatus, color, 0);
        alignStatusDot(sTempStatusDot, sTempStatus);
    }
}

/* ============================================================================
 *  第 2 页：系统信息
 * ========================================================================== */

static void buildRow(lv_obj_t *screen, uint8_t index, int32_t y, const char *key, const char *value)
{
    mkLab(screen, 14, y + 4, F_SM, C_TXT3, key);
    sSysRow[index] = mkLabRight(screen, 100, y + 3, 126, F_SM, C_TXT, value);

    lv_obj_t *ln = mkObj(screen, 14, y + 23, 212, 1);
    lv_obj_set_style_bg_opa(ln, 14, 0);
    lv_obj_set_style_bg_color(ln, lv_color_hex(0xFFFFFF), 0);
}

static lv_obj_t *mkBadge(lv_obj_t *screen, int32_t x, int32_t y, int32_t w, const char *text)
{
    lv_obj_t *o = mkObj(screen, x, y, w, 17);
    lv_obj_set_style_radius(o, 4, 0);
    lv_obj_set_style_bg_opa(o, 16, 0);
    lv_obj_set_style_bg_color(o, C_CYAN, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(0x2C5A70), 0);
    lv_obj_t *l = mkLab(o, 0, 1, F_TINY, lv_color_hex(0x8FD4F8), text);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return o;
}

static lv_obj_t *buildSystem(const char *model, const char *version, const char *individualAddress)
{
    lv_obj_t *s = mkScreen();
    mkTopbar(s, "系统信息", "设备正常", C_GREEN);

    buildRow(s, 0, 33, "设备型号", (model != nullptr) ? model : "--");
    buildRow(s, 1, 57, "KNX设备地址", (individualAddress != nullptr) ? individualAddress : "--");
    sSysAddress = sSysRow[1];
    buildRow(s, 2, 81, "输入切换", "LTC4418");
    buildRow(s, 3, 105, "总线电源", "--");
    sSysBus = sSysRow[3];
    buildRow(s, 4, 129, "辅助电源", "--");
    sSysAux = sSysRow[4];
    buildRow(s, 5, 153, "温度检测", "NTC + TMP102");
    buildRow(s, 6, 177, "固件版本", (version != nullptr) ? version : "--");

    mkBadge(s, 14, 208, 38, "KNX");
    mkBadge(s, 57, 208, 32, "CE");
    sSysUptime = mkLabRight(s, 140, 209, 86, F_TINY, C_TXT3, "");
    return s;
}

static void updateSystem(const PowerSupplyDisplayPageData &d)
{
    char buffer[24];

    snprintf(buffer, sizeof(buffer), "SC8815 %umA", (unsigned)d.ratedBus_mA);
    setText(sSysBus, cSysBus, sizeof(cSysBus), buffer);

    snprintf(buffer, sizeof(buffer), "SC8815 %uV/%umA", (unsigned)d.ratedAux_V, (unsigned)d.ratedAux_mA);
    setText(sSysAux, cSysAux, sizeof(cSysAux), buffer);

    snprintf(buffer, sizeof(buffer), "运行 %u h", (unsigned)(d.uptime_min / 60u));
    setText(sSysUptime, cSysUptime, sizeof(cSysUptime), buffer);
}

/* ============================================================================
 *  对外接口
 * ========================================================================== */

void displayUiBegin(const char *modelName, const char *firmwareVersion, const char *individualAddress)
{
    if (sScreen[PowerSupplyDisplayPage_Home] != nullptr)
    {
        lv_obj_invalidate(lv_screen_active());
        return;
    }

    sScreen[PowerSupplyDisplayPage_Home] = buildHome();
    sScreen[PowerSupplyDisplayPage_Temp] = buildTemp();
    sScreen[PowerSupplyDisplayPage_System] = buildSystem(modelName, firmwareVersion, individualAddress);

    sPage = PowerSupplyDisplayPage_Home;
    lv_screen_load(sScreen[sPage]);
}

void displayUiSetKnxAddress(const char *individualAddress)
{
    if (sSysAddress == nullptr)
        return;
    setText(sSysAddress, cSysAddress, sizeof(cSysAddress), (individualAddress != nullptr) ? individualAddress : "--");
}

void displayUiUpdate(const PowerSupplyDisplayPageData &d)
{
    if (sScreen[PowerSupplyDisplayPage_Home] == nullptr)
        return;

    updateHome(d);
    updateTemp(d);
    updateSystem(d);
}

void displayUiShowPage(uint8_t page)
{
    if (sScreen[PowerSupplyDisplayPage_Home] == nullptr)
        return;
    if (page >= PowerSupplyDisplayPage_Count)
        page = PowerSupplyDisplayPage_Home;
    if (page == sPage)
        return;

    sPage = page;
    lv_screen_load_anim(sScreen[sPage], LV_SCREEN_LOAD_ANIM_FADE_IN, 180, 0, false);
}

void displayUiNextPage()
{
    displayUiShowPage((uint8_t)((sPage + 1) % PowerSupplyDisplayPage_Count));
}

void displayUiPreviousPage()
{
    displayUiShowPage((uint8_t)((sPage + PowerSupplyDisplayPage_Count - 1) % PowerSupplyDisplayPage_Count));
}

uint8_t displayUiPage()
{
    return sPage;
}

void displayUiRefreshAll()
{
    for (uint8_t i = 0; i < PowerSupplyDisplayPage_Count; i++)
        if (sScreen[i] != nullptr)
            lv_obj_invalidate(sScreen[i]);
}