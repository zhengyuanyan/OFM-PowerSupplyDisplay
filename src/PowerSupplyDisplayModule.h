#pragma once

#include "OpenKNX.h"
#include "hardware.h"
#include "knxprod.h"

#include "PowerSupplyDisplayUi.h"

/* ============================================================================
 *  ETS 模块 "电源显示" (PowerSupplyDisplay)
 * ----------------------------------------------------------------------------
 *  1.54" ST7789 (240x240, SPI) 状态屏，LVGL 9.6，全中文界面（三页，移植自
 *  KNX_PSU_UI 的 ui.c）：
 *
 *    第 0 页 主页      : 总线输出 / 辅助输出 两张卡片
 *                        （输出电压 / 输出电流 / 温度 / 负载条 / 额定值）
 *                        底部：输入电压 + INA/INB 状态 + NTC(MOS 管) 温度
 *    第 1 页 温度监控  : NTC 温度（GPIO26）+ 总线/辅助板载温度 + 近 30 分钟
 *                        迷你趋势 + 过温保护阈值
 *    第 2 页 系统信息  : 设备型号 / KNX 设备地址 / 输入切换 / 额定值 /
 *                        温度检测 / 固件版本 / 运行时间
 *
 *  翻页用两路 SC8815 的外部复位按键（短按）：
 *      总线复位按键 -> 上一页
 *      辅助复位按键 -> 下一页
 *  两根线只读，不 pinMode、不消费事件：长按 3 s 的复位判定仍由
 *  OFM-SC8815PowerSupply 负责，本模块不会干扰它。
 *
 *  数据来源：由 OFM-SC8815PowerSupply 通过 setUnit() 推送（与 OFM-BuzzerAlert 的
 *  setFaults() 同样的"可选依赖"模式），本模块不反向依赖 SC8815 驱动，
 *  也不自己碰 I2C 总线（只有 NTC 走本机 ADC）。
 *
 *  硬件引脚见 include/hardware.h 的 OPENKNX_BPS_DISPLAY_* / OPENKNX_BPS_NTC_*。
 * ========================================================================== */

/// 供别的模块用 __has_include 判断本模块是否存在
#define OPENKNX_POWER_SUPPLY_DISPLAY_AVAILABLE 1

/// 供电侧编号（顺序与 setUnit() 的参数、界面上下半屏一致）
enum PowerSupplyDisplaySide : uint8_t
{
    PowerSupplyDisplay_Bus = 0,
    PowerSupplyDisplay_Aux = 1,
    PowerSupplyDisplay_SideCount = 2,
};

/**
 * @brief 故障位定义
 *
 * 必须与 OFM-SC8815PowerSupply 的 BpsFault 一致（这里不包含它的头文件，
 * 免得两个模块互相拽依赖）。主页用它把该路状态显示成"故障"。
 */
enum PowerSupplyDisplayFault : uint8_t
{
    DisplayFault_SC8815NoAnswer = 0x01,
    DisplayFault_INANoAnswer = 0x02,
    DisplayFault_TempNoAnswer = 0x04,
    DisplayFault_VbusShort = 0x08,
    DisplayFault_OTP = 0x10,
    DisplayFault_OverCurrent = 0x20,
    DisplayFault_InputHigh = 0x40,
    DisplayFault_InputLow = 0x80,
};

/**
 * @brief 扩展报警位定义（BpsFault 的 8 位已占满，新增报警放在第二个字节）
 *
 * 由电源模块自己判断后一起推过来（一样不互相包含头文件）。
 */
enum PowerSupplyDisplayAlarm : uint8_t
{
    DisplayAlarm_OutputCheckFailed = 0x01,     ///< 启动核对失败：INA238 电压与设定值不符，输出 MOS 保持断开
    DisplayAlarm_OutputVoltageMismatch = 0x02, ///< 运行中 INA238 实测电压超出允许误差
};

class PowerSupplyDisplayModule : public OpenKNX::Module
{
  public:
    const std::string name() override;
    const std::string version() override;

    void setup(bool configured) override;
    void loop(bool configured) override;

    bool processCommand(const std::string cmd, bool diagnoseKo) override;
    void showHelp() override;
    void showInformations() override;

    // ---- 对外 API：给电源模块推送实时数据 ----
    /// 推送一路的全部显示数据（每轮 loop 调一次即可）
    /// @param faultCode BpsFault 位（bit0..bit7）
    /// @param alarmCode PowerSupplyDisplayAlarm 位（扩展报警，bit0..bit7）
    void setUnit(bool isAux, bool chipOk, bool inaOk, bool tempOk, bool outputOn,
                 float inputVoltage_mV, float inputCurrent_mA,
                 float outputVoltage_mV, float outputCurrent_mA, float temperatureC,
                 uint8_t faultCode, uint8_t alarmCode = 0);

    /// 显示是否可用（初始化失败时为 false，控制台仍可查询）
    bool available() const { return _displayOk; }

  private:
    /// 翻页按键（两路 SC8815 的外部复位按键）
    struct PageButton
    {
        uint8_t pin = 0;
        uint8_t activeLevel = LOW;
        bool raw = false;          ///< 上一次读到的原始有效电平
        bool pressed = false;      ///< 去抖后的状态
        uint32_t timer = 0;
        uint32_t pressStart = 0;   ///< 本次按下的时间戳（判断短按 / 长按）
        bool longPress = false;    ///< 本次按住已经达到"复位"长度，松开时不要翻页
    };

    PowerSupplyDisplayValues _unit[PowerSupplyDisplay_SideCount];

    bool _displayOk = false;
    bool _enabled = true;     // ETS：显示总开关
    uint8_t _brightness = 100; // ETS：背光亮度 %
    uint16_t _timeoutS = 0;   // ETS：背光超时（0 = 常亮）
    bool _backlightOn = true;
    bool _userOff = false; // 控制台 disp off：一直保持熄灭，直到 disp on 或按键
    uint32_t _lastActivity = 0;

    // ---- 故障位去抖（背光用，见 updateBacklight）----
    bool _faultRaw = false;    // 原始故障状态（瞬时）
    bool _faultStable = false; // 去抖后的故障状态
    uint32_t _faultTimer = 0;

    uint32_t _lvglTimer = 0;
    uint32_t _uiTimer = 0;
    uint32_t _addressTimer = 0;
    uint32_t _uptimeStart = 0;

    /// 上一次显示过的 KNX 设备地址（用来判断地址是否变化）
    char _knxAddress[16] = {0};

    // ---- ETS 额定值（来自电源模块的参数，宏不存在时用默认值）----
    uint16_t _ratedBus_mA = 640;
    uint16_t _ratedAux_mA = 960;
    uint16_t _ratedAux_V = 24;

    // ---- 翻页按键 ----
    PageButton _pageButton[2];
    uint8_t _pageButtonCount = 0;

    void applyParameters(bool configured);
    void registerPageButtons();
    void updatePageButtons(uint32_t now);
    void pageFromButton(uint8_t index);
    void sampleKnxAddress(uint32_t now);
    void pushUiData(uint32_t now);

    void setBacklight(bool on);
    void wake(const char *reason = "console");
    void updateBacklight(uint32_t now);
};

extern PowerSupplyDisplayModule openknxPowerSupplyDisplayModule;