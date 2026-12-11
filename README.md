# BK7258-Signal-Creator

基于立创·实战派 BK7258（`bk_avdk_smp` `release/v3.1.1.9`）的可联网双通道函数发生器工程（主控 `LC-OPEN-BK7258-MOD` + 双路 `AD9833` DDS + `MCP4725` / `AD603` 程控增益放大 + `TCAN1042` CAN FD + 2.4 寸 ST7789 TFT / EC11 人机交互）。

## 当前进度

- **硬件工程**：已完成 4 页原理图与 PCB 设计，详见 `hardware/` 与接线文档 [docs/BK7258_wiring.md](docs/BK7258_wiring.md)。
- **当前固件（AP 核）**：已完成双路 AD9833 DDS / MCP4725 驱动、ST7789 320×240 仪器 UI、EC11/按键交互，以及基于 **BLE GATT (`BK7258-SIGGEN`)** 的 `BK-SIGP v1.0` 无线调参服务（`ble_gatt_uart` / `ble_proto_service`）。
- **CP 核**：`cp/cp_main.c` 负责拉起 `cp1` 启动流程。

## 目录结构

```text
BK7258-Signal-Creator/
├── ap/                         # AP 核源码与配置 (bk7258_ap)
│   ├── ap_main.c               # AP 核入口
│   ├── CMakeLists.txt
│   ├── board/                  # 板级引脚定义 (board_pins.h)
│   ├── drivers/                # 外设驱动 (ST7789, AD9833, MCP4725, BLE GATT UART)
│   ├── app/                    # 业务与交互逻辑 (input_monitor, ui_app, sig_proto, ble_proto_service)
│   ├── assets/                 # 图形解码器与内置 GIF 资源
│   └── config/bk7258_ap/       # AP 核 Kconfig / lwIP / mbedTLS / GPIO 配置
├── cp/                         # CP 核源码与配置 (bk7258)
│   ├── cp_main.c               # CP 核入口
│   ├── CMakeLists.txt
│   └── config/bk7258/          # CP 核配置与子核镜像
├── components/                 # 自定义组件目录 (已加入 EXTRA_COMPONENTS_DIRS)
├── docs/                       # 硬件与开发文档
│   └── BK7258_wiring.md        # BK7258 完整引脚与外设接线表
├── hardware/                   # 嘉立创 EDA 专业版硬件工程 (.epro2)
├── partitions/bk7258/          # Flash 分区表与 16 MiB PSRAM 规划
├── build.ps1                   # Windows 一键构建脚本
├── CMakeLists.txt
├── Makefile
└── pj_config.mk
```

> 默认要求上级目录存在官方 SDK：`../bk_avdk_smp_sdk`（可通过环境变量 `SDK_DIR` 覆盖）。

## Windows 编译环境

本工程已适配为 Windows 原生编译（无需 VMware / WSL2）：

- GNU Make (Win32)：`C:\msys64\opt\win_bin\make.exe`（来自 MSYS2 `mingw-w64-x86_64-make`）
- POSIX 工具（`sh`/`bash`/`find` 等）：`C:\msys64\usr\bin`
- 交叉编译工具链：`C:\msys64\opt\gcc-arm-none-eabi-10.3-2021.10\bin`
- CMake / Ninja / Python 3：`cmake`、`ninja`、`D:\software\miniconda\python3.exe`

## 常用构建命令

在 PowerShell 中进入当前目录执行：

```powershell
# 完整编译（AP + CP + 打包生成 all-app.bin）
.\build.ps1 bk7258

# 清理编译产物
.\build.ps1 clean

# 单独编译 AP / CP
.\build.ps1 bk7258_ap
.\build.ps1 bk7258_cp

# 打开 AP / CP menuconfig 配置界面
.\build.ps1 bk7258_ap_menuconfig
.\build.ps1 bk7258_cp_menuconfig
```

## 固件产物与烧录

完整编译成功后，整包固件位于：

`build\bk7258\BK7258-Signal-Creator\package\all-app.bin`

可通过以下任一方式烧录至实战派 BK7258：
- 网页烧录工具：https://wiki.lckfb.com/storage/html/bk7258-web-flasher/#/download
- 官方客户端工具：`BKFIL.exe`（Windows）
