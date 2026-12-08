# OFM-PowerSupplyDisplay

1.54 英寸 **ST7789（240×240，SPI）** 状态显示屏模块，基于 **LVGL 9.6**，界面全中文。
界面移植自 `KNX_PSU_UI` 的 `src/ui/ui.c`（三页布局），并按 OpenKNX 的数据来源重写了数据层。

用于 OpenKNX 的 SC8815 电源设备（本仓库配套 `OFM-SC8815PowerSupply`）。

## 开机画面

上电先放开机画面（移植自 `KNX_PSU_UI` 的 `ui_boot.c`）：

* OpenKNX 字标（150×89 RGB565）整组淡入 + `BUS POWER SUPPLY` 品牌行
* 光带自左向右扫过（加色混合高光）
* 进度条 0 → 100 %，随后状态文字变绿“初始化完成”
* 约 2.5 s 后淡切到主页；底部显示固件版本与型号

开机画面期间按任意键 = 跳过，背光始终点亮；控制台 `disp boot` 可重播。
`-D OPENKNX_DISPLAY_BOOT_SCREEN=0` 可关掉开机画面，上电直接进主页。

## 三页界面

用两路 SC8815 的外部复位按键**短按翻页**：

| 按键 | 动作 |
|---|---|
| 总线侧复位按键 `OPENKNX_BPS_SC8815_BUS_POWER_SUPPLY_RESET_PIN` | 短按 = 上一页 |
| 辅助侧复位按键 `OPENKNX_BPS_SC8815_AUX_POWER_SUPPLY_RESET_PIN` | 短按 = 下一页 |

**翻页在松开时生效，而且只有短按才翻页。** 这两根线同时是电源复位按键，
按住 3 s 会复位对应电源；按住超过 1 s 就记为长按，松开时**不会**翻页
（以前是按下就翻页，于是长按复位总会顺带跳一页）。
这两根线只读，不 `pinMode`、不消费事件：长按 3 s 的复位判定仍由
`OFM-SC8815PowerSupply` 负责，本模块不会干扰它。
背光因超时熄灭时，第一下按键只点亮屏幕、不翻页。

### 第 0 页 · 主页

上下两张卡片：**总线输出** / **辅助输出**，每张显示

| 内容 | 数据来源 |
|---|---|
| 输出电压 / 输出电流 | 输出侧 INA238 |
| 温度 | 该路板载温度传感器（TMP102，掉线时退回 INA238 内部温度） |
| 负载条 / 负载% | 输出电流 ÷ ETS 里设置的额定电流 |
| 额定值 | 总线 30 V / ETS 额定电流；辅助 ETS 额定电压 / 额定电流 |
| 状态 | `ON`（绿）/ `OFF`（灰，输出未接通）/ `故障`（琥珀）/ `--`（无数据） |

卡片右上角是这一路的温度 chip，底部一行是**当前输入电源电压**与 **NTC 最高温度**。

### 第 1 页 · 温度监控

* 大字：NTC 温度（`OFM-NtcSensor` 开了多路时显示**最高**的那一路），
  带 `正常` / `过温` / `无数据` / `未启用` 状态与进度条
* 两张副卡：总线 / 辅助两路的板载温度（TMP102，掉线时退回 INA238 内部温度）
* 迷你趋势：最近 30 分钟，每 150 秒一个采样点（1 px 折线，画的是 NTC 最高温度）
* 底部告警条：过温保护阈值（ETS 参数，默认 85 ℃）与当前最高温度

### 第 2 页 · 系统信息

设备型号（`HARDWARE_NAME`）、**KNX 设备地址**、输入切换（LTC4418）、两路额定值、
温度检测（NTC + TMP102）、固件版本、运行时间。

设备地址每秒从 KNX 栈读一次（`knx.individualAddress()`），下载 ETS 后不用重启就会跟着变；
刚上电时先显示 `--`，等 KNX 栈从 EEPROM 恢复出地址后自动刷新
（还没在 ETS 里编程的设备显示默认地址 `15.15.255`）。

### 故障表现

任一路的 `fault` / `alarm` 位非 0 时，主页该路状态变成**故障**（琥珀），顶栏也变成“故障”；
NTC 超过告警阈值时温度页显示“过温”。
**故障 / 过温连续 3 秒以上时背光不会因超时熄灭**；一闪而过的故障位（I2C 偶发读错、
输入电压在阈值附近抖动）不会把熄灭的屏幕重新点亮。

## NTC 温度

**NTC 采样不在本模块里**，而是由独立的 [`OFM-NtcSensor`](https://github.com/zhengyuanyan/OFM-NtcSensor)
模块负责（1..4 路，路数与过温阈值都在 ETS 里选）。本模块通过**可选依赖**读它：

```cpp
#if __has_include("NtcSensorModule.h")
    #include "NtcSensorModule.h"
    #define BPS_HAS_NTC_SENSOR 1
#endif
```

没有这个库时温度页显示 `--` / “NTC 未启用”，其它功能照常。
接线、Beta 参数与分压方向等配置见 `OFM-NtcSensor` 的 README。

有 NTC 过温时，本模块会让**背光不再因超时熄灭**，顶栏和温度页同时变成“过温”。

## 硬件

屏幕引脚全部在 `include/hardware.h` 的 `OPENKNX_BPS_DISPLAY_*` 宏里定义（本模块无硬编码引脚）：

```c
#define OPENKNX_BPS_DISPLAY_SPI          SPI1
#define OPENKNX_BPS_DISPLAY_SCK_PIN      10
#define OPENKNX_BPS_DISPLAY_MOSI_PIN     11
#define OPENKNX_BPS_DISPLAY_CS_PIN       9
#define OPENKNX_BPS_DISPLAY_DC_PIN       8
#define OPENKNX_BPS_DISPLAY_RST_PIN      -1   // -1 = 屏幕 RST 没接 MCU
#define OPENKNX_BPS_DISPLAY_BL_PIN       21   // 背光（PWM 调亮度）
#define OPENKNX_BPS_DISPLAY_SPI_HZ       40000000
#define OPENKNX_BPS_DISPLAY_ROTATION     0
```

**只写了 SPI + 背光，没有触摸**，所以翻页完全靠上面两个按键。

面板颜色/方向与实物不符时按现象调整（前两项可用控制台现场试，确认后再固化成宏）：

| 现象 | 处理 |
|---|---|
| 整屏像底片（黑变白/反色） | `disp invert on\|off`，或改 `OPENKNX_BPS_DISPLAY_INVERT` |
| 红蓝互换 | 改 `OPENKNX_BPS_DISPLAY_BGR 1` |
| 图像整体偏移 | 改 `OPENKNX_BPS_DISPLAY_GAP_X/Y` |
| 方向不对 | `disp rot 0..3`，或改 `OPENKNX_BPS_DISPLAY_ROTATION` |

## 集成方法

1. `platformio.custom.ini` 里加依赖与 LVGL 配置入口：

   ```ini
   [custom]
   lib_deps =
     lvgl/lvgl@9.6.0
   build_flags =
     -D LV_CONF_INCLUDE_SIMPLE
     -I lib/OFM-PowerSupplyDisplay/src
   ```

2. `src/main.cpp` 注册模块即可（界面创建由模块自己管理）：

   ```cpp
   #include "PowerSupplyDisplayModule.h"
   openknx.addModule(3, openknxPowerSupplyDisplayModule);
   ```

3. 电源模块通过**可选依赖**推送数据（`__has_include("PowerSupplyDisplayModule.h")`），
   本模块不反向依赖 SC8815 驱动、也不占用 I2C / ADC（NTC 由 `OFM-NtcSensor` 采样）：

   ```cpp
   openknxPowerSupplyDisplayModule.setUnit(false /*bus*/, chipOk, inaOk, tempOk, outputOn,
                                            inputVoltage_mV, inputCurrent_mA,
                                            outputVoltage_mV, outputCurrent_mA, temperatureC, faultCode);
   ```

> 注意：本目录必须是**独立的 git 仓库**（`git init` 过），
> 否则 OGM-Common 的 `scripts/pio/prepare.py` 在生成 `include/versions.h` 时会报
> `TypeError: can only concatenate str (not "bool") to str`。与其它 OFM 模块一致。

## ETS 参数

一个通道 `电源显示屏`，3 个参数：

| 参数 | 说明 |
|---|---|
| 启用显示屏 | 否 = 不跑 LVGL、背光关闭（硬件没有配屏的机型可以关掉） |
| 背光亮度 | 10..100 %，PWM 占空比 |
| 背光超时 | **直接输入秒数**（0 = 常亮，最大 3600）；熄灭后短按任一路 SC8815 复位按键或 `disp on` 点亮，**不会再被故障自动点亮** |

主页的**额定电流 / 额定电压**直接读电源模块的 ETS 参数
（`ParamBPS_SC8815BusCurrent` / `ParamBPS_SC8815AuxCurrent` / `ParamBPS_SC8815AuxVoltage`），
没有这些参数时用 640 mA / 960 mA / 24 V。

## 控制台命令

```
disp                    显示帮助
disp info               屏幕状态 + 当前页 + NTC 路数 + 两路测量值
disp on | off           开 / 关背光
disp bright <1..100>    背光亮度
disp invert on | off    屏幕反色
disp rot <0..3>         屏幕方向
disp timeout <0..3600>  背光超时秒数（0 = 常亮）
disp page <0..2>        跳到指定页（0 主页 / 1 温度 / 2 系统）
disp boot               重播开机画面
disp redraw             整屏强制重绘
disp reset              面板参数恢复默认
```

## 中文字库

`src/fonts/` 是**生成物**，由 `tools/gen-fonts.ps1` 生成（只包含源码字符串里实际出现的
字符 + ASCII，约 126 个）：

| 字库 | 用途 |
|---|---|
| `lv_font_ps_10` | 极小标注 |
| `lv_font_ps_11` | 卡片标题 / 正文 |
| `lv_font_ps_13` | 页面标题 / 中号数值（`F_LG` 也用它） |
| `lv_font_ps_30` | 主数值（**只有** `.-/0-9`，30 px 汉字太占 flash） |

脚本只扫描 `PowerSupplyDisplayUi.cpp` / `PowerSupplyDisplayBootUi.cpp` 里的字符串
（只有这些字符串会被画到屏上）；控制台帮助与日志里的汉字不进字库，否则多出
80 多个字、约 28 KB flash。

**改了任何界面文案后必须重新生成**，否则新字会画成方框：

```powershell
powershell -ExecutionPolicy Bypass -File tools\gen-fonts.ps1
```

脚本默认用 `C:\Windows\Fonts\simhei.ttf`，可用 `-FontFile` 换成别的中文字体。

## 注意：app 分区只有 1 MB

RP2040 上留给固件的是 1 MB（`0x000f4000` 之前是固件，之后是 KNX 数据与文件系统）。
`src/lv_conf.h` 里关掉了所有用不到的部件，只留 `OBJ` + `LABEL` + `BAR` + `LINE` + `IMAGE`
+ 默认主题（并关了 flex/grid、simple 主题）。

当前占用约 **93 % flash（991 KB，剩余约 7 KB）/ 61 % RAM**（LVGL 堆 80 KB，
三页界面 + 开机画面同时常驻）。

开机画面的字标在 `src/images/PowerSupplyDisplayLogo.c`（150×89 **RGB565**，26.7 KB）：
按开机画面那一行的渐变背景做了预合成，所以没有 alpha 通道——整组淡入时图片底
正好等于背景色，不会露出接缝；换成 ARGB8888 会多占 26.7 KB，放不下。
要加新部件（表格、图表、按钮…）前请先确认放得下。

## 文件结构

```
src/PowerSupplyDisplayModule.{h,cpp}   OpenKNX 模块：ETS 参数、翻页按键、NTC 采样、控制台
src/PowerSupplyDisplayUi.{h,cpp}       LVGL 界面：三页布局、数值格式化、迷你趋势
src/PowerSupplyDisplayPort.{h,cpp}     ST7789 + LVGL 移植：SPI、面板参数、背光、tick
src/lv_conf.h                          LVGL 9.6 配置（含裁剪说明）
src/fonts/                             生成的中文字库
src/PowerSupplyDisplay.share.xml       ETS 参数定义
src/Baggages/Help_cn/                  ETS 上下文帮助（中文）
tools/gen-fonts.ps1                    字库生成脚本
```