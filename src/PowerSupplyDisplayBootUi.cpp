#include "PowerSupplyDisplayBootUi.h"

#include "images/PowerSupplyDisplayImages.h"
#include "PowerSupplyDisplayUi.h"

#include <string.h>

/* ============================================================================
 *  设计令牌（与 ui_theme.h 保持一致；本文件只用开机画面需要的几个）
 * ========================================================================== */

extern const lv_font_t lv_font_ps_10;
extern const lv_font_t lv_font_ps_11;

#define F_TINY (&lv_font_ps_10)
#define F_SM (&lv_font_ps_11)

#define UI_SCR_W 240
#define UI_SCR_H 240

#define C_CYAN lv_color_hex(0x4FC3F7)
#define C_GREEN lv_color_hex(0x35D07F)
#define C_TXT3 lv_color_hex(0x657A88)
#define C_TRACK lv_color_hex(0x1B252C)
#define C_BOOT_TXT lv_color_hex(0xB9CBD6)
#define C_BOOT_BG lv_color_hex(0x0E161B)
#define C_BOOT_BG2 lv_color_hex(0x06090B)
#define C_BOOT_VER lv_color_hex(0x4E626F)

/* 时间轴（ms），与 ui_boot.c 一致 */
#define BOOT_FADE_MS 900
#define BOOT_BAR_MS 1600
#define BOOT_HOLD_MS 600
#define BOOT_SWEEP_MS 700

/* ============================================================================
 *  状态
 * ========================================================================== */

static lv_obj_t *sBootScr = nullptr;
static lv_obj_t *sBootGroup = nullptr; /* 随字标一起淡入的容器 */
static lv_obj_t *sBootSweep = nullptr; /* 光带 */
static lv_obj_t *sBootBar = nullptr;
static lv_obj_t *sBootState = nullptr;

static bool sBootActive = false;
static bool sBootStarted = false;
static lv_timer_t *sHoldTimer = nullptr;
static char sBootVersionText[32] = {0};

/* ============================================================================
 *  局部控件封装
 * ========================================================================== */

static lv_obj_t *bObj(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

static lv_obj_t *bLab(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text, lv_align_t align,
                      int32_t x, int32_t y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_align(l, align, x, y);
    return l;
}

static lv_obj_t *bBar(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, int32_t value)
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
    lv_obj_set_style_bg_color(b, C_CYAN, LV_PART_INDICATOR);
    return b;
}

/* ============================================================================
 *  动画回调
 * ========================================================================== */

static void animOpaCb(void *obj, int32_t value)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)value, 0);
}

static void animXCb(void *obj, int32_t value)
{
    lv_obj_set_x((lv_obj_t *)obj, value);
}

static void animBarCb(void *obj, int32_t value)
{
    lv_bar_set_value((lv_obj_t *)obj, value, LV_ANIM_OFF);
}

/// 停止开机画面（删掉等待定时器）；返回之前是否在播放
static bool stopBoot(void)
{
    if (!sBootActive)
        return false;

    sBootActive = false;
    sBootStarted = false;

    if (sHoldTimer != nullptr)
    {
        lv_timer_delete(sHoldTimer);
        sHoldTimer = nullptr;
    }
    return true;
}

static void holdTimerCb(lv_timer_t *timer)
{
    sHoldTimer = nullptr;
    lv_timer_delete(timer);

    if (stopBoot())
        displayUiShowHomeFromBoot();
}

/* 进度条走完：状态文字变绿，等一小会儿再切主页 */
static void barCompletedCb(lv_anim_t *anim)
{
    (void)anim;

    lv_label_set_text(sBootState, "初始化完成");
    lv_obj_set_style_text_color(sBootState, C_GREEN, 0);

    if (sHoldTimer == nullptr)
    {
        sHoldTimer = lv_timer_create(holdTimerCb, BOOT_HOLD_MS, nullptr);
        lv_timer_set_repeat_count(sHoldTimer, 1);
    }
}

/* 没有触摸屏，点击跳过只是保留原设计（有触摸的硬件上可用） */
static void skipCb(lv_event_t *event)
{
    (void)event;
    displayUiBootSkip();
}

/* ============================================================================
 *  构建
 * ========================================================================== */

static lv_obj_t *bootCreate(const char *version)
{
    lv_obj_t *s = lv_obj_create(nullptr);
    lv_obj_remove_style_all(s);
    lv_obj_set_scrollable(s, false);
    lv_obj_set_style_radius(s, 0, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s, C_BOOT_BG, 0);
    lv_obj_set_style_bg_grad_color(s, C_BOOT_BG2, 0);
    lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_text_font(s, F_SM, 0);
    sBootScr = s;

    /* 淡入容器：字标 + 品牌行 + 分隔线 + 进度条 + 状态 + 版本 */
    sBootGroup = bObj(s, 0, 0, UI_SCR_W, UI_SCR_H);
    lv_obj_set_style_bg_opa(sBootGroup, LV_OPA_TRANSP, 0);

    lv_obj_t *logo = lv_image_create(sBootGroup);
    lv_image_set_src(logo, &ui_img_openknx_logo);
    lv_obj_align(logo, LV_ALIGN_TOP_MID, 0, 61);
    lv_obj_set_style_shadow_color(logo, C_CYAN, 0);
    lv_obj_set_style_shadow_opa(logo, 50, 0);
    lv_obj_set_style_shadow_width(logo, 18, 0);

    lv_obj_t *brand = bLab(sBootGroup, F_TINY, C_BOOT_TXT, "BUS POWER SUPPLY", LV_ALIGN_TOP_MID, 0, 152);
    lv_obj_set_style_text_letter_space(brand, 1, 0);

    lv_obj_t *rule = bObj(sBootGroup, 72, 172, 96, 1);
    lv_obj_set_style_bg_color(rule, C_CYAN, 0);
    lv_obj_set_style_bg_opa(rule, 110, 0);
    lv_obj_set_style_radius(rule, 1, 0);

    sBootBar = bBar(sBootGroup, 64, 190, 112, 4, 0);

    sBootState = bLab(sBootGroup, F_TINY, C_TXT3, "系统启动中…", LV_ALIGN_TOP_MID, 0, 199);

    bLab(sBootGroup, F_TINY, C_BOOT_VER, (version != nullptr) ? version : "", LV_ALIGN_BOTTOM_MID, 0, -12);

    /* 光带：加色混合，扫过时形成真实高光 */
    sBootSweep = bObj(s, -70, -40, 40, 320);
    lv_obj_set_style_radius(sBootSweep, 20, 0);
    lv_obj_set_style_bg_color(sBootSweep, lv_color_hex(0xBFEBFF), 0);
    lv_obj_set_style_bg_opa(sBootSweep, 46, 0);
    lv_obj_set_style_shadow_color(sBootSweep, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_shadow_opa(sBootSweep, 28, 0);
    lv_obj_set_style_shadow_width(sBootSweep, 16, 0);
    lv_obj_set_style_blend_mode(sBootSweep, LV_BLEND_MODE_ADDITIVE, 0);
    lv_obj_set_clickable(sBootSweep, false);

    lv_obj_add_event_cb(s, skipCb, LV_EVENT_CLICKED, nullptr);
    return s;
}

/* ============================================================================
 *  动画
 * ========================================================================== */

static void bootStart(void)
{
    if (sBootScr == nullptr || sBootStarted)
        return;

    sBootStarted = true;
    sBootActive = true;

    // 重播时先把上一轮遗留的动画 / 定时器清掉
    lv_anim_delete(sBootGroup, animOpaCb);
    lv_anim_delete(sBootSweep, animXCb);
    lv_anim_delete(sBootBar, animBarCb);
    if (sHoldTimer != nullptr)
    {
        lv_timer_delete(sHoldTimer);
        sHoldTimer = nullptr;
    }

    lv_anim_t a;

    /* 字标整组淡入 */
    lv_obj_set_style_opa(sBootGroup, LV_OPA_TRANSP, 0);
    lv_anim_init(&a);
    lv_anim_set_var(&a, sBootGroup);
    lv_anim_set_exec_cb(&a, animOpaCb);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_duration(&a, BOOT_FADE_MS);
    lv_anim_set_delay(&a, 150);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);

    /* 光带扫过 */
    lv_anim_init(&a);
    lv_anim_set_var(&a, sBootSweep);
    lv_anim_set_exec_cb(&a, animXCb);
    lv_anim_set_values(&a, -70, 250);
    lv_anim_set_duration(&a, BOOT_SWEEP_MS);
    lv_anim_set_delay(&a, 150 + BOOT_FADE_MS / 2);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_start(&a);

    /* 进度条，走完后变“初始化完成”再切主页 */
    lv_bar_set_value(sBootBar, 0, LV_ANIM_OFF);
    lv_label_set_text(sBootState, "系统启动中…");
    lv_obj_set_style_text_color(sBootState, C_TXT3, 0);

    lv_anim_init(&a);
    lv_anim_set_var(&a, sBootBar);
    lv_anim_set_exec_cb(&a, animBarCb);
    lv_anim_set_values(&a, 0, 100);
    lv_anim_set_duration(&a, BOOT_BAR_MS);
    lv_anim_set_delay(&a, 250);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_completed_cb(&a, barCompletedCb);
    lv_anim_start(&a);
}

/* ============================================================================
 *  对外接口
 * ========================================================================== */

bool displayUiBootActive()
{
    return sBootActive;
}

void displayUiBootBegin(const char *version)
{
    if (sBootScr == nullptr)
    {
        if (version != nullptr)
        {
            strncpy(sBootVersionText, version, sizeof(sBootVersionText) - 1);
            sBootVersionText[sizeof(sBootVersionText) - 1] = 0;
        }
        bootCreate((sBootVersionText[0] != 0) ? sBootVersionText : nullptr);
    }

    lv_screen_load(sBootScr);
    bootStart();
}

void displayUiBootReplay()
{
    if (sBootScr == nullptr)
    {
        displayUiBootBegin(nullptr);
        return;
    }

    lv_screen_load(sBootScr);
    bootStart();
}

void displayUiBootSkip()
{
    if (stopBoot())
        displayUiShowHomeFromBoot();
}

void displayUiBootCancel()
{
    stopBoot();
}