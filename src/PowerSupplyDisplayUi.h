#pragma once

#include <lvgl.h>
#include <stdint.h>

/* ============================================================================
 *  240x240 三页界面（移植自 KNX_PSU_UI 的 ui.c）
 * ----------------------------------------------------------------------------
 *    第 0 页 主页      : 总线输出 / 辅助输出两张卡片 + 输入电压、INA/INB 状态与 NTC 温度
 *    第 1 页 温度监控  : 0..4 路 NTC（最高温度 + 每路一行）+ 迷你趋势 + 过温阈值
 *  第 2 页 系统信息  : 型号 / KNX 设备地址 / 输入切换 / 额定值 / 温度检测 / 固件版本 / 运行时间
 *
 *  翻页：由 PowerSupplyDisplayModule 监听两路 SC8815 复位按键后调用
 *  displayUiPreviousPage() / displayUiNextPage()。
 *
 *  本文件只做界面，不碰硬件、不读参数：数据由 PowerSupplyDisplayModule
 *  通过 displayUiUpdate() 推进来。
 * ========================================================================== */

/// 界面能显示的 NTC 通道数上限（与 OFM-NtcSensor 的 ChannelMax 一致）
#define DISPLAY_NTC_MAX 4

/// 一侧（总线/辅助）要显示的数值
struct PowerSupplyDisplayValues
{
    bool valid = false;             ///< 是否已收到过数据
    bool chipOk = false;            ///< SC8815 初始化是否成功
    bool inaOk = false;             ///< INA238 初始化是否成功
    bool tempOk = false;            ///< 温度传感器初始化是否成功
    bool outputOn = false;          ///< 输出是否接通（PGATE）
    uint8_t fault = 0;              ///< 故障位（OpenKNX BpsFault 的位定义）
    uint8_t alarm = 0;              ///< 扩展报警位（PowerSupplyDisplayAlarm 的位定义）
    float inputVoltage_mV = 0.0f;   ///< SC8815 ADIN 换算后的输入电压
    float inputCurrent_mA = 0.0f;   ///< SC8815 IBAT
    float outputVoltage_mV = 0.0f;  ///< INA238 输出电压
    float outputCurrent_mA = 0.0f;  ///< INA238 输出电流
    float temperatureC = 0.0f;      ///< 板载温度传感器温度
};

/// 界面需要的全部数据（模块按 DISPLAY_VALUE_REFRESH_MS 周期填一次）
struct PowerSupplyDisplayPageData
{
    PowerSupplyDisplayValues unit[2]; ///< [0] = 总线, [1] = 辅助

    float inputVoltage_mV = 0.0f;     ///< 输入电源电压（两路输入共用，取总线侧 ADIN）
    bool inputAOn = false;            ///< A 路输入电源状态
    bool inputBOn = false;            ///< B 路输入电源状态
    uint8_t ntcCount = 0;                            ///< 实际启用的 NTC 路数（0..DISPLAY_NTC_MAX）
    float ntcTemperatureC[DISPLAY_NTC_MAX] = {};      ///< 各路 NTC 温度（℃）
    bool ntcOk[DISPLAY_NTC_MAX] = {};                 ///< 该路读数是否有效（开路 / 短路时为 false）

    uint16_t ratedBus_mA = 640;       ///< ETS：总线电源额定电流
    uint16_t ratedAux_mA = 960;       ///< ETS：辅助电源额定电流
    uint16_t ratedAux_V = 24;         ///< ETS：辅助电源额定电压
    float ntcAlarmC = 85.0f;          ///< NTC 过温告警阈值
    uint32_t uptime_min = 0;          ///< 运行时间（分钟）
    bool anyFault = false;            ///< 任一路有故障 / 扩展报警
};

/// 页面编号
enum PowerSupplyDisplayPage : uint8_t
{
    PowerSupplyDisplayPage_Home = 0,
    PowerSupplyDisplayPage_Temp = 1,
    PowerSupplyDisplayPage_System = 2,
    PowerSupplyDisplayPage_Count = 3,
};

/// 建立三页界面并显示主页。重复调用只触发重绘。
/// @param modelName       系统页"设备型号"
/// @param firmwareVersion 系统页"固件版本"
/// @param individualAddress 系统页 KNX 设备地址（还没有时传 nullptr，之后用
///                          displayUiSetKnxAddress() 刷新）
void displayUiBegin(const char *modelName, const char *firmwareVersion, const char *individualAddress);

/// 更新系统页的 KNX 设备地址（值没变时不会碰 LVGL）
void displayUiSetKnxAddress(const char *individualAddress);

/// 刷新三页上的数值（内部做了"值没变就不碰 LVGL"的判断；隐藏的页面也会更新）
void displayUiUpdate(const PowerSupplyDisplayPageData &data);

/// 切换页面（带淡入动画）
void displayUiShowPage(uint8_t page);
void displayUiNextPage();
void displayUiPreviousPage();

/// 当前页面编号
uint8_t displayUiPage();

/// 开机画面结束后切主页（只给 PowerSupplyDisplayBootUi 用：此时 sPage 已经是
/// 主页，用 displayUiShowPage() 会被"已在目标页"提前返回挡掉）
void displayUiShowHomeFromBoot();

/// 颜色反转 / 方向变更后强制整屏重绘
void displayUiRefreshAll();