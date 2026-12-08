#include "PowerSupplyDisplayModule.h"

#include "ModuleVersionCheck.h"
#include "PowerSupplyDisplayBootUi.h"
#include "PowerSupplyDisplayPort.h"

// 可选依赖：NTC 温度检测模块（lib/OFM-NtcSensor）。没有这个库时温度页显示"--"。
#if __has_include("NtcSensorModule.h")
    #include "NtcSensorModule.h"
    #define BPS_HAS_NTC_SENSOR 1
#else
    #define BPS_HAS_NTC_SENSOR 0
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

PowerSupplyDisplayModule openknxPowerSupplyDisplayModule;

/* ============================================================================
 *  常量
 * ========================================================================== */

/// 数值刷新周期（数值变化很慢，4 Hz 足够，省 CPU 给 KNX 栈）
#define DISPLAY_VALUE_REFRESH_MS 250

/// KNX 设备地址刷新周期（地址只在 ETS 下载时变，1 s 足够）
#define DISPLAY_ADDRESS_REFRESH_MS 1000

/// LVGL 心跳周期
#define DISPLAY_LVGL_TICK_MS 5

/// 故障位去抖时间：连续这么久有故障才认为“真的有故障”（防止 I2C 偶发读错、
/// 输入电压抖动导致背光熄灭后又自己亮起来）
#define DISPLAY_FAULT_STABLE_MS 3000

/// ETS“背光超时”的上限（秒），与 share.xml 的 maxInclusive 一致
#define DISPLAY_TIMEOUT_MAX_S 3600

/// 翻页键按下后需要保持多久才当真的按下（滤掉线上的毛刺）
#define DISPLAY_BUTTON_CONFIRM_MS 50

/// 按住超过这个时间就算“长按 = 复位”，松开时不能再翻页。
/// 电源模块的长按复位是 3000 ms，这里取 1000 ms 留足裕量：
/// 短按（翻页）一定远小于它，而长按（复位）一定超过它。
#define DISPLAY_PAGE_LONGPRESS_MS 1000

static void initInputStatusPins()
{
#ifdef OPENKNX_BPS_INPUT_A_POWER_STATUS_PIN
    openknx.gpio.pinMode(OPENKNX_BPS_INPUT_A_POWER_STATUS_PIN, INPUT);
#endif
#ifdef OPENKNX_BPS_INPUT_B_POWER_STATUS_PIN
    openknx.gpio.pinMode(OPENKNX_BPS_INPUT_B_POWER_STATUS_PIN, INPUT);
#endif
}

/* ============================================================================
 *  模块基本信息
 * ========================================================================== */

const std::string PowerSupplyDisplayModule::name()
{
    return "PowerSupplyDisplay";
}

const std::string PowerSupplyDisplayModule::version()
{
    return MODULE_PowerSupplyDisplay_Version;
}

/* ============================================================================
 *  参数
 * ========================================================================== */

void PowerSupplyDisplayModule::applyParameters(bool configured)
{
    if (!configured)
    {
        // 没下载过 ETS 参数：按最保守的方式开屏（全亮、常亮）
        _enabled = true;
        _brightness = 100;
        _timeoutS = 0;
        return;
    }

    _enabled = ParamDSP_Enabled;

    _brightness = (uint8_t)ParamDSP_Brightness;
    if (_brightness < 1)
        _brightness = 1; // 要关屏请用"背光超时"，亮度 0 会让人以为屏坏了
    if (_brightness > 100)
        _brightness = 100;

    // 背光超时现在是 ETS 里直接输入的秒数（0 = 常亮）
    _timeoutS = (uint16_t)ParamDSP_BacklightTimeout;
    if (_timeoutS > DISPLAY_TIMEOUT_MAX_S)
        _timeoutS = DISPLAY_TIMEOUT_MAX_S;

    // 额定值取自电源模块的 ETS 参数（同一份 knxprod.h；没有电源模块时用默认值）
#ifdef ParamBPS_SC8815BusCurrent
    if (ParamBPS_SC8815BusCurrent > 0)
        _ratedBus_mA = (uint16_t)ParamBPS_SC8815BusCurrent;
#endif
#ifdef ParamBPS_SC8815AuxCurrent
    if (ParamBPS_SC8815AuxCurrent > 0)
        _ratedAux_mA = (uint16_t)ParamBPS_SC8815AuxCurrent;
#endif
#ifdef ParamBPS_SC8815AuxVoltage
    if (ParamBPS_SC8815AuxVoltage > 0)
        _ratedAux_V = (uint16_t)ParamBPS_SC8815AuxVoltage;
#endif
}

/* ============================================================================
 *  生命周期
 * ========================================================================== */

void PowerSupplyDisplayModule::setup(bool configured)
{
    applyParameters(configured);

    _displayOk = displayPortBegin();
    if (!_displayOk)
    {
        logErrorP("Display: ST7789 init failed - display disabled");
        return;
    }

    registerPageButtons();
    initInputStatusPins();

    _uptimeStart = delayTimerInit();
    _backlightOn = true;
    _lastActivity = delayTimerInit();

    char version[16];
    snprintf(version, sizeof(version), "%u.%u.%u", (unsigned)MODULE_PowerSupplyDisplay_Version_Major,
             (unsigned)MODULE_PowerSupplyDisplay_Version_Minor,
             (unsigned)MODULE_PowerSupplyDisplay_Version_Revision);

    // 设备地址在 setup() 阶段还取不到：KNX 栈要等 knx.start() 之后才从
    // EEPROM 恢复 _ownAddress（那时 knx.configured() 也才是 true），
    // 所以这里先建界面，地址交给 loop 里的 sampleKnxAddress() 刷新。
    displayUiBegin(HARDWARE_NAME, version, nullptr);

    // 先把第一帧推上去（此时还没收到电源数据，显示 "--"），再决定背光
    pushUiData(_lastActivity);
    if (displayPortDisplay() != nullptr)
        lv_refr_now(displayPortDisplay());

    displayPortSetBacklight(_enabled ? _brightness : 0);

    logInfoP("Display: 240x240 ST7789 ready, %s, brightness %u%%, backlight timeout %us",
             _enabled ? "enabled" : "disabled", _brightness, _timeoutS);
    logInfoP("Display: page buttons bus=prev(GPIO%u) aux=next(GPIO%u), NTC module %s",
             (unsigned)(_pageButtonCount > 0 ? _pageButton[0].pin : 0),
             (unsigned)(_pageButtonCount > 1 ? _pageButton[1].pin : 0),
             BPS_HAS_NTC_SENSOR ? "available" : "not linked");
}

void PowerSupplyDisplayModule::loop(bool configured)
{
    if (!_displayOk)
        return;

    const uint32_t now = delayTimerInit();

    if (!_enabled)
    {
        // ETS 里关掉了显示：不跑 LVGL，背光也关掉
        setBacklight(false);
        return;
    }

    // LVGL 心跳（只有真的有东西要重绘时才干活）
    if (delayCheck(_lvglTimer, DISPLAY_LVGL_TICK_MS))
    {
        _lvglTimer = now;
        lv_timer_handler();
    }

    updatePageButtons(now);
    sampleKnxAddress(now);

    if (delayCheck(_uiTimer, DISPLAY_VALUE_REFRESH_MS))
    {
        _uiTimer = now;
        pushUiData(now);
    }

    updateBacklight(now);
}

/* ============================================================================
 *  数据入口
 * ========================================================================== */

void PowerSupplyDisplayModule::setUnit(bool isAux, bool chipOk, bool inaOk, bool tempOk, bool outputOn,
                                       float inputVoltage_mV, float inputCurrent_mA,
                                       float outputVoltage_mV, float outputCurrent_mA, float temperatureC,
                                       uint8_t faultCode, uint8_t alarmCode)
{
    PowerSupplyDisplayValues &v = _unit[isAux ? PowerSupplyDisplay_Aux : PowerSupplyDisplay_Bus];

    v.valid = chipOk || inaOk || tempOk;
    v.chipOk = chipOk;
    v.inaOk = inaOk;
    v.tempOk = tempOk;
    v.outputOn = outputOn;
    v.fault = faultCode;
    v.alarm = alarmCode;
    v.inputVoltage_mV = inputVoltage_mV;
    v.inputCurrent_mA = inputCurrent_mA;
    v.outputVoltage_mV = outputVoltage_mV;
    v.outputCurrent_mA = outputCurrent_mA;
    v.temperatureC = temperatureC;
}

/// 把 _unit[] + NTC 模块 + ETS 额定值组装成界面数据
void PowerSupplyDisplayModule::pushUiData(uint32_t now)
{
    PowerSupplyDisplayPageData data;

    data.unit[0] = _unit[PowerSupplyDisplay_Bus];
    data.unit[1] = _unit[PowerSupplyDisplay_Aux];

    // 两路输入共用一路电源：优先用总线侧 ADIN，总线侧没数据时退回辅助侧
    if (_unit[PowerSupplyDisplay_Bus].valid)
        data.inputVoltage_mV = _unit[PowerSupplyDisplay_Bus].inputVoltage_mV;
    else
        data.inputVoltage_mV = _unit[PowerSupplyDisplay_Aux].inputVoltage_mV;

#if defined(OPENKNX_BPS_INPUT_A_POWER_STATUS_PIN) && defined(OPENKNX_BPS_INPUT_A_POWER_STATUS_ACTIVE_ON)
    data.inputAOn = openknx.gpio.digitalRead(OPENKNX_BPS_INPUT_A_POWER_STATUS_PIN) ==
                    OPENKNX_BPS_INPUT_A_POWER_STATUS_ACTIVE_ON;
#endif
#if defined(OPENKNX_BPS_INPUT_B_POWER_STATUS_PIN) && defined(OPENKNX_BPS_INPUT_B_POWER_STATUS_ACTIVE_ON)
    data.inputBOn = openknx.gpio.digitalRead(OPENKNX_BPS_INPUT_B_POWER_STATUS_PIN) ==
                    OPENKNX_BPS_INPUT_B_POWER_STATUS_ACTIVE_ON;
#endif

#if BPS_HAS_NTC_SENSOR
    // NTC 由 OFM-NtcSensor 采样：路数 / 有效位 / 过温阈值都按 ETS 参数走
    data.ntcCount = openknxNtcSensorModule.channelCount();
    if (data.ntcCount > DISPLAY_NTC_MAX)
        data.ntcCount = DISPLAY_NTC_MAX;
    for (uint8_t i = 0; i < data.ntcCount; i++)
    {
        data.ntcOk[i] = openknxNtcSensorModule.channelOk(i);
        data.ntcTemperatureC[i] = openknxNtcSensorModule.temperature(i);
    }
    data.ntcAlarmC = openknxNtcSensorModule.alarmThresholdC();
#endif

    data.ratedBus_mA = _ratedBus_mA;
    data.ratedAux_mA = _ratedAux_mA;
    data.ratedAux_V = _ratedAux_V;

    data.uptime_min = (now - _uptimeStart) / 60000u;

    data.anyFault = (_unit[PowerSupplyDisplay_Bus].fault != 0) || (_unit[PowerSupplyDisplay_Bus].alarm != 0) ||
                    (_unit[PowerSupplyDisplay_Aux].fault != 0) || (_unit[PowerSupplyDisplay_Aux].alarm != 0);
#if BPS_HAS_NTC_SENSOR
    data.anyFault = data.anyFault || openknxNtcSensorModule.anyAlarm();
#endif

    displayUiUpdate(data);
}

/* ============================================================================
 *  KNX 设备地址（系统信息页）
 * ----------------------------------------------------------------------------
 *  setup() 阶段取不到：KNX 栈在 knx.start() 之后才从 EEPROM 恢复 _ownAddress，
 *  在此之前 knx.configured() 是 false、individualAddress() 还是 0xFFFF。
 *  所以这里在 loop 里每秒读一次，地址变化了就更新标签：
 *      15.15.255  设备还没在 ETS 里编程（KNX 栈的默认地址）
 *      0.0.0      地址还没恢复出来
 * ========================================================================== */

void PowerSupplyDisplayModule::sampleKnxAddress(uint32_t now)
{
    // 第一次调用必须立刻执行（_addressTimer 初值 0）
    if (_addressTimer != 0 && !delayCheck(_addressTimer, DISPLAY_ADDRESS_REFRESH_MS))
        return;
    _addressTimer = now;

    const uint16_t address = knx.individualAddress();
    char buffer[16];
    if (address == 0x0000)
        snprintf(buffer, sizeof(buffer), "--");
    else
        snprintf(buffer, sizeof(buffer), "%u.%u.%u", (unsigned)((address >> 12) & 0x0F),
                 (unsigned)((address >> 8) & 0x0F), (unsigned)(address & 0xFF));

    if (strncmp(_knxAddress, buffer, sizeof(_knxAddress) - 1) == 0)
        return;

    strncpy(_knxAddress, buffer, sizeof(_knxAddress) - 1);
    _knxAddress[sizeof(_knxAddress) - 1] = 0;
    displayUiSetKnxAddress(buffer);
    logInfoP("Display: KNX address %s (%s)", buffer, knx.configured() ? "configured" : "unconfigured");
}

/* ============================================================================
 *  翻页按键（两路 SC8815 的外部复位按键，短按翻页）
 * ========================================================================== */

void PowerSupplyDisplayModule::registerPageButtons()
{
    _pageButtonCount = 0;

    // 0 = 上一页（总线复位按键），1 = 下一页（辅助复位按键）
#if defined(OPENKNX_BPS_SC8815_BUS_POWER_SUPPLY_RESET_PIN) && defined(OPENKNX_BPS_SC8815_BUS_POWER_SUPPLY_RESET_PIN_ACTIVE_ON)
    _pageButton[_pageButtonCount].pin = OPENKNX_BPS_SC8815_BUS_POWER_SUPPLY_RESET_PIN;
    _pageButton[_pageButtonCount].activeLevel = OPENKNX_BPS_SC8815_BUS_POWER_SUPPLY_RESET_PIN_ACTIVE_ON;
    _pageButton[_pageButtonCount].raw = false;
    _pageButton[_pageButtonCount].pressed = false;
    _pageButton[_pageButtonCount].timer = 0;
    _pageButton[_pageButtonCount].pressStart = 0;
    _pageButton[_pageButtonCount].longPress = false;
    _pageButtonCount++;
#endif
#if defined(OPENKNX_BPS_SC8815_AUX_POWER_SUPPLY_RESET_PIN) && defined(OPENKNX_BPS_SC8815_AUX_POWER_SUPPLY_RESET_PIN_ACTIVE_ON)
    _pageButton[_pageButtonCount].pin = OPENKNX_BPS_SC8815_AUX_POWER_SUPPLY_RESET_PIN;
    _pageButton[_pageButtonCount].activeLevel = OPENKNX_BPS_SC8815_AUX_POWER_SUPPLY_RESET_PIN_ACTIVE_ON;
    _pageButton[_pageButtonCount].raw = false;
    _pageButton[_pageButtonCount].pressed = false;
    _pageButton[_pageButtonCount].timer = 0;
    _pageButton[_pageButtonCount].pressStart = 0;
    _pageButton[_pageButtonCount].longPress = false;
    _pageButtonCount++;
#endif
}

/**
 * @brief 扫描翻页按键
 *
 * **翻页发生在"松开"时，而且只有短按才翻页。**
 *
 * 这两根线同时是 SC8815 的外部复位按键：按住 3 s 会复位电源（见
 * OFM-SC8815PowerSupply 的 BPS_BUTTON_HOLD_MS）。以前是"按下就翻页"，
 * 于是长按复位总会顺带翻一页，现场看到的就是"复位一次页面跳一次"。
 *
 * 现在的规则：
 *   按下            -> 只点亮背光（开机画面期间则跳过开机画面），不翻页
 *   按住 >= 1 s     -> 记为长按（复位），松开时绝不翻页
 *   短按后松开      -> 翻一页
 *
 * 纯旁听：不 pinMode、不消费事件，所以既不影响 OpenKNX 的编程模式，
 * 也不影响电源模块的长按 3 s 复位判定。
 */
void PowerSupplyDisplayModule::updatePageButtons(uint32_t now)
{
    for (uint8_t i = 0; i < _pageButtonCount; i++)
    {
        PageButton &b = _pageButton[i];
        const bool raw = (openknx.gpio.digitalRead(b.pin) == b.activeLevel);

        // 原始电平有变化 -> 重新去抖计时，本次不判断
        if (raw != b.raw)
        {
            b.raw = raw;
            b.timer = now;
            continue;
        }

        // 按下还要再稳一会儿才算数（30 ms 太短，线上的偶发毛刺会让屏幕
        // 熄灭后自己亮起来）
        if (b.pressed != b.raw && !delayCheckMillis(b.timer, DISPLAY_BUTTON_CONFIRM_MS))
            continue;

        const bool wasPressed = b.pressed;
        b.pressed = b.raw;

        if (b.pressed && !wasPressed)
        {
            // ---- 按下边沿：只唤醒屏幕，不翻页 ----
            b.pressStart = now;
            b.longPress = false;

            const bool bootWasActive = displayUiBootActive();
            const bool backlightWasOn = _backlightOn;

            _userOff = false; // 有按键动作就以"要看得见"为准
            wake("button");

            if (bootWasActive)
            {
                // 开机画面期间按任意键 = 跳过开机画面，这一下不再翻页
                displayUiBootSkip();
                b.longPress = true;
            }
            else if (!backlightWasOn)
            {
                // 背光原本是灭的：第一下只点亮屏幕，不翻页
                b.longPress = true;
            }
            continue;
        }

        if (!b.pressed && wasPressed)
        {
            // ---- 松开边沿：短按才翻页 ----
            const bool longPress = b.longPress || delayCheckMillis(b.pressStart, DISPLAY_PAGE_LONGPRESS_MS);
            b.longPress = false;

            if (longPress)
            {
                logDebugP("Display: %s button release ignored (held long or used to wake)", i == 0 ? "bus" : "aux");
                continue;
            }

            pageFromButton(i);
        }
        else if (b.pressed && !b.longPress && delayCheckMillis(b.pressStart, DISPLAY_PAGE_LONGPRESS_MS))
        {
            // 按住不放：标成长按，松开时就不翻页了
            b.longPress = true;
            logInfoP("Display: %s button long press, page switch suppressed", i == 0 ? "bus" : "aux");
        }
    }
}

/// 短按松开后翻页（0 = 上一页 / 1 = 下一页）
void PowerSupplyDisplayModule::pageFromButton(uint8_t index)
{
    if (index == 0)
        displayUiPreviousPage();
    else
        displayUiNextPage();

    logInfoP("Display: page %u (%s button)", (unsigned)displayUiPage(), index == 0 ? "bus" : "aux");
}

/* ============================================================================
 *  背光
 * ========================================================================== */

void PowerSupplyDisplayModule::setBacklight(bool on)
{
    if (on == _backlightOn)
        return;
    _backlightOn = on;
    displayPortSetBacklight(on ? _brightness : 0);
}

void PowerSupplyDisplayModule::wake(const char *reason)
{
    const bool wasOn = _backlightOn;
    _lastActivity = delayTimerInit();
    setBacklight(true);

    // 熄灭 -> 点亮时打一条日志：现场如果又出现"自己亮起来"，
    // 从串口就能看出是谁点的灯
    if (!wasOn)
        logInfoP("Display: backlight on (%s)", reason);
}

void PowerSupplyDisplayModule::updateBacklight(uint32_t now)
{
    // 控制台 disp off：保持熄灭，直到 disp on 或按一下翻页按键
    if (_userOff)
    {
        setBacklight(false);
        return;
    }

    // 故障 / 过温时屏幕要能看见，但**不能直接拿瞬时故障位点灯**：
    // SC8815 / INA238 / TMP102 偶发一次 I2C 读错、或者输入电压在阈值附近
    // 抖动一下，都会让故障位闪一下就消失。以前那样处理的结果就是屏幕熄灭
    // 之后时不时自己又亮起来（实测就是这么个现象）。
    // 这里加 3 s 的滞回：连续 3 s 有故障才算“真的有故障”，连续 3 s 没有
    // 才算恢复，中间的一闪而过直接忽略。
    bool fault = (_unit[PowerSupplyDisplay_Bus].fault != 0) || (_unit[PowerSupplyDisplay_Bus].alarm != 0) ||
                 (_unit[PowerSupplyDisplay_Aux].fault != 0) || (_unit[PowerSupplyDisplay_Aux].alarm != 0);
#if BPS_HAS_NTC_SENSOR
    fault = fault || openknxNtcSensorModule.anyAlarm();
#endif

    if (fault != _faultRaw)
    {
        _faultRaw = fault;
        _faultTimer = now;
    }
    else if (fault != _faultStable && delayCheck(_faultTimer, DISPLAY_FAULT_STABLE_MS))
    {
        _faultStable = fault;
        logInfoP("Display: fault state %s", fault ? "active (backlight stays on)" : "cleared");
    }

    // 开机画面期间保持点亮（动画只有 2.5 s，不能让它中途灭掉）
    if (displayUiBootActive())
    {
        wake("boot screen");
        return;
    }

    // 常亮（ETS 里超时 = 0）就一直亮。
    // 故障只用来“保持点亮”，绝不再用它来“点亮”：屏幕熄灭以后，只有
    // 用户按键 / 控制台命令能让它亮起来，否则故障位哪怕稳定存在也会让
    // 屏幕在夜里自己亮（现场反馈的就是这个问题）。
    if (_timeoutS == 0)
    {
        wake("always on");
        return;
    }

    if (_faultStable && _backlightOn)
    {
        wake("fault"); // 故障期间不进入超时倒计时
        return;
    }

    if (_backlightOn && delayCheck(_lastActivity, (uint32_t)_timeoutS * 1000u))
        setBacklight(false);
}

/* ============================================================================
 *  控制台
 * ========================================================================== */

void PowerSupplyDisplayModule::showInformations()
{
    logInfoP("Display: %s, %s, brightness %u%%, invert %u, rotation %u, timeout %us, page %u",
             _displayOk ? "port ok" : "port FAILED", _enabled ? "enabled" : "disabled", _brightness,
             displayPortInvert() ? 1 : 0, displayPortRotation(), _timeoutS, (unsigned)displayUiPage());
    logInfoP("Display: backlight %s, rated bus %u mA / aux %u V %u mA", _backlightOn ? "on" : "off",
             (unsigned)_ratedBus_mA, (unsigned)_ratedAux_V, (unsigned)_ratedAux_mA);
#if BPS_HAS_NTC_SENSOR
    logInfoP("Display: NTC %u/%u channel(s) from NtcSensor, alarm %.0f C",
             (unsigned)openknxNtcSensorModule.channelCount(), (unsigned)openknxNtcSensorModule.availableChannels(),
             (double)openknxNtcSensorModule.alarmThresholdC());
#endif
    logInfoP("Display: %u page button(s) armed (bus = prev, aux = next)", _pageButtonCount);

    static const char *const sideNames[PowerSupplyDisplay_SideCount] = {"总线", "辅助"};
    for (uint8_t s = 0; s < PowerSupplyDisplay_SideCount; s++)
    {
        const PowerSupplyDisplayValues &v = _unit[s];
        logInfoP("Display %s: %s, in %.1f V / %.0f mA, out %.1f V / %.0f mA, %.1f C, fault 0x%02X, alarm 0x%02X",
                 sideNames[s], v.valid ? (v.outputOn ? "on" : "off") : "no data", (double)(v.inputVoltage_mV / 1000.0f),
                 (double)v.inputCurrent_mA, (double)(v.outputVoltage_mV / 1000.0f), (double)v.outputCurrent_mA,
                 (double)v.temperatureC, v.fault, v.alarm);
    }
}

void PowerSupplyDisplayModule::showHelp()
{
    openknx.console.printHelpLine("disp", "显示电源显示模块的帮助");
    openknx.console.printHelpLine("disp info", "显示屏幕状态、当前页与两路测量值");
    openknx.console.printHelpLine("disp on|off", "开 / 关背光（不带参数则切换）");
    openknx.console.printHelpLine("disp bright <1..100>", "设置背光亮度（%）");
    openknx.console.printHelpLine("disp invert on|off", "屏幕反色开关（画面像底片时切换）");
    openknx.console.printHelpLine("disp rot <0..3>", "屏幕方向 0/90/180/270 度");
    openknx.console.printHelpLine("disp timeout <0..300>", "背光超时秒数（0 = 常亮）");
    openknx.console.printHelpLine("disp page <0..2>", "跳到指定页：0 主页 / 1 温度 / 2 系统");
    openknx.console.printHelpLine("disp boot", "重播开机画面（OpenKNX 字标淡入 + 光带 + 进度条）");
    openknx.console.printHelpLine("disp redraw", "整屏强制重绘");
    openknx.console.printHelpLine("(硬件)", "短按总线复位按键 = 上一页，短按辅助复位按键 = 下一页");
    openknx.console.printHelpLine("(硬件)", "长按（>=1 s）这两个按键 = 电源复位，不翻页；开机画面期间按任意键 = 跳过");
}

bool PowerSupplyDisplayModule::processCommand(const std::string cmd, bool diagnoseKo)
{
    if (cmd.compare(0, 4, "disp") != 0)
        return false;

    if (cmd.length() == 4)
    {
        showHelp();
        return true;
    }

    const std::string arguments = cmd.substr(5);

    if (arguments == "info" || arguments == "status")
    {
        showInformations();
        return true;
    }

    if (arguments.rfind("on", 0) == 0 && arguments.length() == 2)
    {
        _userOff = false;
        wake("console");
        logInfoP("Display: backlight on");
        return true;
    }

    if (arguments.rfind("off", 0) == 0 && arguments.length() == 3)
    {
        _userOff = true;
        _backlightOn = true; // 让 setBacklight 真的写一次
        setBacklight(false);
        logInfoP("Display: backlight off");
        return true;
    }

    if (arguments.rfind("bright ", 0) == 0)
    {
        const int value = atoi(arguments.c_str() + 7);
        if (value >= 1 && value <= 100)
        {
            _brightness = (uint8_t)value;
            _userOff = false;
            _backlightOn = false; // 强制重写
            setBacklight(true);
            logInfoP("Display: brightness %u%%", _brightness);
        }
        else
        {
            logInfoP("disp: brightness out of range (1..100)");
        }
        return true;
    }

    if (arguments.rfind("invert ", 0) == 0)
    {
        displayPortSetInvert(arguments.find("off") == std::string::npos);
        displayUiRefreshAll();
        logInfoP("Display: invert %s", displayPortInvert() ? "on" : "off");
        return true;
    }

    if (arguments.rfind("rot ", 0) == 0)
    {
        const int value = atoi(arguments.c_str() + 4);
        if (value >= 0 && value <= 3)
        {
            displayPortSetRotation((uint8_t)value);
            displayUiRefreshAll();
            logInfoP("Display: rotation %u", displayPortRotation());
        }
        else
        {
            logInfoP("disp: rotation out of range (0..3)");
        }
        return true;
    }

    if (arguments.rfind("timeout ", 0) == 0)
    {
        const int value = atoi(arguments.c_str() + 8);
        if (value >= 0 && value <= 3600)
        {
            _timeoutS = (uint16_t)value;
            wake("console");
            logInfoP("Display: backlight timeout %us", _timeoutS);
        }
        else
        {
            logInfoP("disp: timeout out of range (0..3600)");
        }
        return true;
    }

    if (arguments.rfind("page ", 0) == 0)
    {
        const int value = atoi(arguments.c_str() + 5);
        if (value >= 0 && value < PowerSupplyDisplayPage_Count)
        {
            wake("console");
            displayUiShowPage((uint8_t)value);
            logInfoP("Display: page %u", (unsigned)displayUiPage());
        }
        else
        {
            logInfoP("disp: page out of range (0..2)");
        }
        return true;
    }

    if (arguments == "boot")
    {
        if (!_displayOk || !_enabled)
        {
            logInfoP("disp: display not available");
            return true;
        }
        _userOff = false;
        wake("console");
        displayUiBootReplay();
        logInfoP("Display: boot screen replayed");
        return true;
    }

    if (arguments == "redraw")
    {
        displayUiRefreshAll();
        logInfoP("Display: redraw");
        return true;
    }

    if (arguments == "reset")
    {
        displayPortSetInvert(true);
        displayPortSetRotation(OPENKNX_BPS_DISPLAY_ROTATION);
        displayUiRefreshAll();
        logInfoP("Display: panel settings reset to defaults");
        return true;
    }

    logInfoP("disp: bad arguments");
    if (diagnoseKo)
        openknx.console.writeDiagenoseKo("disp: bad arguments");

    showHelp();
    return true;
}