# RP2350 PianoPad · 电子琴拓展版

基于 **RP2350B 核心板（STEP-RP2350B）+ 电子琴拓展版** 的多复音电子琴开源项目：双核固件（C11 / Pico SDK 2.2.0）、纯静态浏览器上位机（原生 JS，零依赖），完整开源固件源码、上位机、硬件原理图与预编译固件。

> **EN** — An open-source polyphonic electronic piano / synth built on STEP-RP2350B (RP2350B) + a piano expansion board.
> Dual-core firmware (C11, Pico SDK 2.2.0), a dependency-free browser host app (Web Serial + WebAudio), plus full hardware schematics (PDF & PNG), sources and a prebuilt UF2.

![上位机界面](docs/images/preview.png)

<p align="center"><img src="docs/images/preview-editor.png" alt="网格编辑器" width="86%"></p>

---

## ✨ 功能特性

- **13 键多复音演奏**：C4~C5 一个八度 + 最高 C，16 复音池，任意和弦同时发声。
- **钢琴式谐波音色**：每音高 512 点波表，基音 + 最多 15 次谐波（按音高自动截断防混叠），4 ms 起音 + 按音高变化的指数衰减 + 松手快速释放。
- **双输出通道，运行中可切换**：扬声器通路（PWM DAC → RC → RV1 → 8002B 功放）输出谐波音色；蜂鸣器通路（S8050 + 单音方波）。由 SW16 切换，无需重启。
- **八度切换**：SW14 / SW15 降 / 升八度，范围 C1~C7，两位数码管显示当前基准音（`C4` 等）。
- **8 级音量 + LED 音量条**：核心板 8 颗 Charlieplex LED 实时显示音量；KEY4 循环 0→8→0；与上位机滑块双向联动。
- **板载录音机**：KEY1 开始/停止并保存（最多 1000 个音符事件，写入 Flash 最后 8KB，带 magic / 版本 / CRC32，掉电不丢）；KEY2 回放/停止；KEY3 清空。
- **上位机（浏览器）**：
  - 下落音符舞台、键位提示、正在发声高亮、实体琴键橙色高亮、板载回放紫色高亮；
  - 6 首内置曲（部分带和弦伴奏）、自定义网格编辑器（可试听、存 localStorage）、标准 MIDI 文件导入（format 0/1）；
  - WebAudio 合成与固件同款谐波音色；可选把**板载实体琴键 / 板载回放录音镜像到电脑声卡**；
  - Web Serial 串口协议实时双向同步（音符下发、音量、八度、模式、录音状态、物理琴键事件）。

---

## 🧭 系统框架图

![系统框架图](docs/images/architecture.svg)

## 🔄 固件主程序流程图

![固件主程序流程图](docs/images/flowchart.svg)

> 两个图均为纯黑白线框风格，源文件是 `docs/images/` 下的 SVG，可直接用于文档 / 报告 / 论文排版。

---

## 🛠 硬件

### 硬件组成

| 部件 | 说明 |
|---|---|
| 主控核心板 | **STEP-RP2350B**（RP2350B，48 GPIO，2 MB Flash，双核 Cortex-M33） |
| 扩展板 | **电子琴拓展版**（13 琴键 + 2 八度键 + SW16 模式开关 + 电位器 RV1 + 8002B 功放 + 蜂鸣器） |
| 板间接口 | 两块板 40-pin 排针（J1 ↔ J3）一一对插 |

### 原理图（开源）

完整 PDF 位于 [`hardware/schematics/`](hardware/schematics/)，此处同时提供 PNG 预览：

| 文件 | 预览 |
|---|---|
| [电子琴拓展版原理图 PDF](hardware/schematics/piano-expansion-board-schematic.pdf) | ![拓展版原理图](docs/hardware/expansion-board-1.png) |
| [STEP-RP2350B 主控原理图 PDF](hardware/schematics/step-rp2350b-core-board-schematic.pdf) | 见下方 4 页预览 |

<p align="center">
  <img src="docs/hardware/core-board-1.png" alt="主控板 P1 MCU" width="48%">
  <img src="docs/hardware/core-board-4.png" alt="主控板 P4 按键梯形" width="48%">
  <img src="docs/hardware/core-board-2.png" alt="主控板 P2 4IO_8LEDS" width="48%">
  <img src="docs/hardware/core-board-3.png" alt="主控板 P3 2x7SEG" width="48%">
</p>

### 引脚映射（以原理图为准）

| 功能 | 连接 | GPIO / 说明 |
|---|---|---|
| 13 个琴键 | SW1~SW13 → GPIO4~GPIO16 | 低电平有效，4.7k 上拉；从 C 到高八度 C |
| 八度键 | SW14 → GPIO17（降），SW15 → GPIO18（升） | 低电平有效 |
| 输出模式开关 | SW16（D/A）→ GPIO29 | 高 = 扬声器，低 = 蜂鸣器 |
| 扬声器输出 | GPIO20 → RC → RV1 → 8002B | PWM slice 2 通道 A |
| 蜂鸣器输出 | GPIO21 → R19 4.7k → S8050 | PWM slice 2 通道 B，50% 方波 |
| LED 音量条 | GPIO27/26/25/24（IO1~IO4） | 4 线查理复用 8 颗 LED（D3~D10） |
| 7 段数码管 | SER=GPIO0，RCLK=GPIO1，SRCLK=GPIO2 | 2×74HC595 级联（U4 段、U5 位） |
| 核心板按键 | Vout → GPIO47（ADC7） | 8 键电阻梯形，KEY1~KEY4 比例判定 |
| 状态灯 | GPIO3 | D12，录音/回放时点亮 |
| WS2812 | GPIO46 | 2 颗，本工程未使用 |

**LED 顺序**：D3 → D10（位置 1 → 8）。每颗跨接两根复用线：D3: A→B，D4: B→C，D5: C→D，D6: B→A，D7: C→B，D8: D→C，D9: B→D，D10: D→B。

**ADC 按键（上电自动校准空闲电平，按比例判定）**：

| 按键 | 理论电压 | 理论 ADC | 占空闲比例 | 功能 |
|---|---|---|---|---|
| KEY1 | 1.629 V | ≈2022 | 0.497 | 开始/停止录音并保存 |
| KEY2 | 2.453 V | ≈3044 | 0.748 | 回放 / 停止 |
| KEY3 | 2.866 V | ≈3556 | 0.874 | 清空录音 |
| KEY4 | 3.073 V | ≈3813 | 0.937 | 循环调节音量（同步上位机） |
| 未按 | 3.280 V | ≈4071 | 1.000 | — |

### 硬件实测注意点

> 以下两点与原理图符号标注不同，但已在实物板上反复验证，代码按**实物行为**实现：

1. **数码管极性**：原理图符号标 `DA04-11EWA`（数据手册为共阳），但实物板上的 2 位数码管实际表现为**共阴极**：位选（U5 QA=DIG1、QB=DIG2）低有效，段码（U4）高有效，DIG1 为左位。用共阳驱动会出现整字取反 + 小数点常亮。
2. **ADC 按键阈值**：固定绝对阈值窗口过窄，个别板子 KEY3 会落入 KEY2 区间（按“清空”变成“回放”）。固件改为上电采样空闲电平后按比例判定，并要求松手后才能再次触发。

---

## 📦 仓库结构

```
rp2350-piano-pad/
├── firmware/                 RP2350B 固件（Pico SDK 2.2.0 / C11）
│   ├── board/piano_rp2350b.h 自定义板级头（RP2350B / 48 GPIO / 2MB Flash）
│   ├── src/                  config / main / audio / piano_keys / led_bar / seg7 /
│   │                         buttons_adc / recorder / usb_link
│   ├── CMakeLists.txt        CMake 工程（含 VS Code Pico 插件集成）
│   ├── build.bat             一键编译脚本（Windows）
│   └── .vscode/              VS Code 配置与任务
├── host/                     上位机（index.html + app.js + core.js + style.css）
│   ├── start_host.bat        双击用默认浏览器打开
│   └── samples/*.mid         两个示例 MIDI
├── hardware/schematics/      两块板的原理图 PDF
├── prebuilt/piano_pad.uf2    预编译固件（可直接拖入 RP2350 盘烧录）
├── tools/gen_sample_midi.py  示例 MIDI 生成脚本
├── docs/images/              界面截图、架构图、流程图（SVG）
├── docs/hardware/            原理图 PNG 预览
├── LICENSE                   MIT License
└── README.md
```

---

## 🚀 快速开始

### 0. 下载

- **直接使用**：`prebuilt/piano_pad.uf2` + 本仓库 `host/` 目录。
- **整包下载（含固件工程、上位机、预编译文件等，7z 压缩包）**：见 [Releases](../../releases/latest) 中的附件 `PianoPad-Full-Project.7z`（即原始的 `电子琴.7z`），所有人可自由下载。
- 硬件原理图：[`hardware/schematics/`](hardware/schematics/)。

### 1. 烧录固件（UF2 拖拽，无需调试器）

1. 核心板按住 **BOOTSEL** 键插入 USB（或按住 BOOTSEL 按一下 RUN），电脑出现名为 `RP2350` 的 U 盘；
2. 把 `prebuilt/piano_pad.uf2` 拖进去，等它自动弹出并重启即可。
   - 也可用 `picotool load prebuilt/piano_pad.uf2 -fx` 或 VS Code Pico 插件烧录。

### 2. 打开上位机

1. 用 **Chrome 或 Edge** 打开 `host/index.html`（或双击 `host/start_host.bat`）；
2. 点右上角 **连接核心板**，选择串口（形如 `USB 串行设备 (COMx)`）；
3. 连上后顶部显示模式 / 八度 / 录音状态 / 记录条数，即可在曲库点歌播放、点屏幕琴键，或直接弹板子。

> 若浏览器限制 `file://` 下的 Web Serial，可在 `host/` 下执行 `python -m http.server 8000`，访问 `http://localhost:8000`。

### 3. 板载操作速查

| 操作 | 作用 |
|---|---|
| 13 个琴键 | 演奏；多键同时按 = 和弦 |
| SW14 / SW15 | 降 / 升八度（C1~C7） |
| SW16 | VCC 侧 = 扬声器（谐波音色）；GND 侧 = 蜂鸣器（单音方波） |
| 电位器 RV1 | 功放模拟音量（建议 70%~100%；MCU 读不到它） |
| KEY1 | 开始录音（数码管 `rC` 闪烁）→ 再按停止并保存 |
| KEY2 | 回放 / 停止已保存的旋律 |
| KEY3 | 清空已保存的录音 |
| KEY4 | 循环调节数字音量 0→8→0（同步上位机 + LED） |

---

## 🔨 从源码编译固件

**环境**：Raspberry Pi Pico SDK 2.2.0、`arm-none-eabi-gcc 14.2`、CMake ≥ 3.13、Ninja、Python 3、picotool 2.2.0。工程路径建议只含英文、数字、下划线。

### 方法 A：一键脚本（Windows）

```bat
cd firmware
build.bat
```

产物在 `firmware/build/`：`piano_pad.uf2 / .elf / .bin / .hex / .map`。VS Code 打开 `firmware` 目录后 `Ctrl+Shift+B` 即执行同一脚本。

### 方法 B：命令行

```bat
cd firmware
set PICO_SDK_PATH=%USERPROFILE%\.pico-sdk\sdk\2.2.0
set PATH=%USERPROFILE%\.pico-sdk\toolchain\14_2_Rel1\bin;%USERPROFILE%\.pico-sdk\ninja\v1.12.1;%PATH%
%USERPROFILE%\.pico-sdk\cmake\v3.31.5\bin\cmake.exe -S . -B build -G Ninja ^
  -DCMAKE_MAKE_PROGRAM=%USERPROFILE%\.pico-sdk\ninja\v1.12.1\ninja.exe ^
  -Dpicotool_DIR=%USERPROFILE%\.pico-sdk\picotool\2.2.0-a4\picotool
%USERPROFILE%\.pico-sdk\ninja\v1.12.1\ninja.exe -C build
```

### 使用 VS Code Raspberry Pi Pico 插件

工程已带 `.vscode/` 配置、`pico-vscode.cmake` 集成与自定义板级头 `board/piano_rp2350b.h`（`PICO_BOARD=piano_rp2350b`），可直接 **Configure CMake → Compile Project**。

**参考编译结果**：`text ≈ 62,260 B`、`bss 160,404 B`（含 128 KB 波表、8 KB 录音缓冲、8 KB Flash 暂存），0 warning / 0 error；`piano_pad.uf2 ≈ 113 KB`。

---

## 🔌 USB CDC 协议（115200 8N1，ASCII 行）

**上位机 → 核心板**

| 命令 | 含义 |
|---|---|
| `HELLO` | 请求设备状态（回复 `HELLO <ver> MODE=.. OCT=.. VOL=.. STATE=.. N=..`） |
| `ON <midi>` / `OFF <midi>` | 音符开 / 关（midi 0~127） |
| `ALLOFF` | 释放全部音符 |
| `VOL <0..8>` | 设置数字音量 |
| `PING` | 连通性测试（回复 `PONG`） |

**核心板 → 上位机**

| 消息 | 含义 |
|---|---|
| `HELLO ...` | 连接/握手状态 |
| `K <idx> <on> <midi>` | 物理琴键事件（idx 0~12） |
| `OCT <shift> <base>` | 八度变化（base = 最低键 MIDI） |
| `MODE SPK` / `MODE BUZ` | 输出模式开关变化 |
| `ST IDLE` / `ST REC` / `ST PLAY` | 录音机状态变化 |
| `P <midi> <on>` | 板载录音回放触发的音符 |
| `VOL <0..8>` | KEY4 调节音量（上位机滑块跟随） |
| `BTN <code> <raw>` | ADC 按键诊断信息（按键码 + 原始 ADC 值） |
| `MSG <text…>` | 状态提示（`REC` / `PLAY` / `SAVED n` / `CLEARED` / `EMPTY` / `MODE SPK|BUZ` 等） |
| `PONG` | `PING` 应答 |

---

## 💻 上位机使用

1. **连接**：点“连接核心板”选串口；连接后顶部状态条显示模式 / 八度 / 录音状态 / 记录条数。
2. **播放曲库**：左侧点歌 → 播放（空格 = 播放/暂停，Esc = 停止）。落下的音符到判定线时：电脑声卡发声 + 核心板同步演奏（均可单独关闭）。
3. **音量**：右上滑块 0~100 联动上位机增益 + 核心板 LED；核心板 KEY4 也会反向同步滑块。
4. **弹奏**：直接按板载琴键，屏幕键盘橙色高亮；勾选“电脑发声”后电脑声卡同步响（板载回放录音也会镜像）。鼠标/触摸点屏幕琴键也能发声并下发到板子。
5. **MIDI 导入**：点「📥 导入 MIDI」选择 `.mid`（示例在 `host/samples/`）。
6. **自定义歌曲**：点「✏️ 新建自定义」，在网格点格子加/删音符（同一列多个音 = 和弦），可试听并保存到曲库（localStorage）。

---

## ✅ 测试与验证

- **真机验收**：单键音高 / 音量、八度切换与 C1~C7 限位、扬声器↔蜂鸣器切换、KEY1 录音 / KEY2 回放 / KEY4 音量、掉电保存、实体 3 键和弦与拖音、KEY3 清空、上位机连接 / 播放 / 屏幕琴键 / MIDI 导入全部通过。
- 真机验收中发现并修复的问题：
  1. 上位机播放时板子丢和弦、无拖音 → 改为按“当前应发声音高集合”差分下发，修复迟到音符导致的 `OFF` 刷屏；
  2. 数码管乱码（取反 + 小数点常亮）→ 按实物共阴极性驱动；
  3. KEY3 偶发被识别为 KEY2 → ADC 比例判定 + 上电校准 + 松手再触发；
  4. LED 鬼影、0 档未完全熄灭 → 重写槽位表，0 档四线全拉低。
- **固件**：`arm-none-eabi-gcc 14.2` + Pico SDK 2.2.0 从零编译通过（0 warning / 0 error），`picotool info` 校验 `piano_pad.uf2` 为合法 `rp2350-arm-s` 固件。
- **上位机**：`node --check` 通过；`core.js` 在 Node 下验证内置曲库 / 网格转换 / MIDI 解析；无头浏览器实测播放指令序列、暂停继续、界面交互，无未捕获异常。

---

## ⚠️ 已知限制

- 蜂鸣器通路为单音方波，无法演奏和弦（硬件形态决定）；和弦与谐波音色在扬声器通路生效。
- 电位器 RV1 在功放模拟通路上，MCU 无法读取其位置；LED 音量条与“音量同步”对应的是数字音量等级（滑块 / KEY4）。
- LED 音量条为 4 线查理复用，硬件上 2~5 档必须借助一个高阻脚才能只点亮当前应亮的 LED，会存在轻微的两灯串联漏电鬼影（6/7/8 档已做到纯推挽无鬼影）；0 档四线全拉低确保全灭。
- 数码管实物为共阴特性，与原理图符号标注的 DA04-11EWA（共阳）相反，代码按实物实现。
- 回放录音与上位机下发曲目同时进行时共用复音池，发声会叠加，属预期。

---

## 📄 License

本项目采用 [MIT License](LICENSE) 开源，可自由使用、修改、分发；硬件原理图版权归原作者 / 原厂商所有，仅随项目作学习与复现参考。

## 🙏 致谢

- Raspberry Pi Pico SDK 与 RP2350 文档
- Kingbright DA04-11EWA / 8002B 等器件数据手册
- 参考工程 `Piano_Pad_RP2350B`、`ToneBox_RP2350`（仅作引脚与阈值交叉核对）
