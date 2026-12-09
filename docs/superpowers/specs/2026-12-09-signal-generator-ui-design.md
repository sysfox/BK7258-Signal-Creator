# BK7258 双通道 DDS 信号发生器主界面与驱动设计

**日期**: 2026-12-09  
**目标**: 将当前 BK7258 测试固件重构为双通道函数信号发生器，以现代前端 UI 设计规范打造 320×240 ST7789 仪表界面，并完成双路 AD9833 DDS 与 MCP4725/AD603 增益控制驱动集成。

---

## 1. 硬件架构与引脚冲突解决

### 1.1 物理连接（依据 `docs/BK7258_wiring.md`）
- **DDS SPI 总线 (`SPI_ID_1`)**:
  - `AD_SCK`: `GPIO_2` (`GPIO_DEV_SPI1_SCK`)
  - `AD_SDA`: `GPIO_4` (`GPIO_DEV_SPI1_MOSI`)
  - `CS1` (CH1 `U7` FSYNC): `GPIO_3` (手动 GPIO 输出控制)
  - `CS2` (CH2 `U13` FSYNC): `GPIO_14` (手动 GPIO 输出控制)
  - 时钟基准: `MCLK = 25.000 MHz`
- **增益 DAC I2C 总线 (`I2C_ID_1`)**:
  - `I2C_SCL`: `GPIO_42` (`GPIO_DEV_I2C1_SCL`)
  - `I2C_SDA`: `GPIO_43` (`GPIO_DEV_I2C1_SDA`)
  - `MCP4725` CH1 (`U6`): 7 位地址 `0x61`
  - `MCP4725` CH2 (`U12`): 7 位地址 `0x60`
- **人机交互输入**:
  - `EC11_A`: `GPIO_36`, `EC11_B`: `GPIO_35`, `EC11_PUSH`: `GPIO_0`
  - `KEY0`: `GPIO_8`, `KEY1`: `GPIO_7`, `KEY2`: `GPIO_6`, `KEY3`: `GPIO_5`

### 1.2 引脚复用冲突规避
1. `bk_spi_init(SPI_ID_1)` 默认将 `GPIO_3` 映射为 `SPI1_CSN`、将 `GPIO_5` 映射为 `SPI1_MISO`（与 `KEY3` 冲突）。`ad9833_init()` 在初始化 `SPI_ID_1` 后需立即 `gpio_dev_unmap(GPIO_3)` 与 `gpio_dev_unmap(GPIO_5)`，并在 `ap_main.c` 中先初始化显示与外设驱动，最后初始化 `input_monitor_init()`。
2. `CONFIG_GPIO_DEFAULT_SET_SUPPORT=y` 时 SDK `bk_i2c_init()` 不会设置引脚，而 `I2C1_LL` 默认引脚为 `GPIO_0/1`（已被 `EC11_PUSH` / `TFT_DC` 占用）。因此 `mcp4725_init()` 需显式将 `GPIO_42/43` 映射到 `GPIO_DEV_I2C1_SCL` / `GPIO_DEV_I2C1_SDA`。
3. 更新 `ap/config/bk7258_ap/usr_gpio_cfg.h`，移除 `GPIO_2/3/4` 的 SDIO 默认映射与 `GPIO_42/43` 的 LCD 默认映射。

---

## 2. 驱动设计

### 2.1 AD9833 (`ap/drivers/ad9833.h/.c`)
- SPI 模式: Mode 2 (`SPI_POLARITY_HIGH`, `SPI_PHASE_1ST_EDGE`, 8-bit MSB first, 4 MHz, 3-wire)。
- 支持双通道独立配置：
  - 波形: `SINE` (`0x2000`), `TRIANGLE` (`0x2002`), `SQUARE` (`0x2028`), `OFF` (`0x21C0` RESET+SLEEP1+SLEEP12)
  - 频率: `1 Hz` ~ `12,500,000 Hz`（`freq_reg = round(freq_hz * 2^28 / 25e6)`）
  - 相位: `0°` ~ `359°`（`phase_reg = round(deg * 4096 / 360) & 0x0FFF`）
- 采用 `FREQ0/PHASE0` 与 `FREQ1/PHASE1` 乒乓切换（`FSEL`/`PSEL` 原子切换），旋转编码器连续调频无相位突变毛刺。

### 2.2 MCP4725 (`ap/drivers/mcp4725.h/.c`)
- I2C1 100 kHz 主模式，Fast Mode 2 字节写 DAC 寄存器（不写 EEPROM）。
- `gain_pct` (`0..100%`) 线性映射到 AD603 有效线性控制区间 `0.45V ~ 1.65V`（围绕 `V_GNEG ≈ 1.055V`），通道关闭时写 `0`（最大衰减静音）。

---

## 3. 前端风格 320×240 UI 设计系统

### 3.1 渲染管线 (`ap/app/ui_gfx.h/.c`)
- 在 16 MiB PSRAM 中维护 `320 × 240 × 2 = 153,600` 字节 RGB565 大端离屏帧缓冲。
- 仅对脏区域对应的横向整带宽带（`TopBar`、`ScopeCard`、`ChannelCards`、`FooterBar`）调用 `st7789_blit_rgb565_be()` 通过 49 MHz SPI DMA 刷屏，实现零闪烁、零撕裂、抗锯齿波形与圆角卡片渲染。
- 内置三级字体排版系统：
  - `6×8` 微型像素字体：标签、单位、按键栏提示
  - `8×16` 标准字体：通道标题、次级参数
  - `11×20` 仪表数字字体：等宽大号频率读数与单位

### 3.2 设计令牌 (Design Tokens)
- 背景色 `#090D16`，卡片表面 `#121A2B` / 激活态 `#162138`，示波区 `#070B12`
- CH1 主色：电光青 `#38BDF8`；CH2 主色：琥珀金 `#FBBF24`
- 状态语义色：`ON` 翠绿 `#22C55E`，`OFF` 灰蓝 `#64748B`，警告/边界线 `#263554`

### 3.3 320×240 像素栅格布局
- **TopBar (`y=0..23`, 24px)**: `SIGNAL GEN` 标题、CH1/CH2 状态指示灯、`MCLK 25M` 徽标、输出总览徽章。
- **Live Scope Card (`x=6..313, y=28..111`, 308×84px)**:
  - 左侧 `226×76` 实时示波器画布：虚线格栅、零电平基准线、非激活通道弱化参考波形、激活通道 2px 抗锯齿高亮波形（随波形类型/频率密度/增益幅度/相位实时重绘；关闭输出时显示 `OUTPUT MUTED` 基准线）。
  - 右侧 `74px` 遥测面板：激活通道标牌、矢量波形缩略图、增益与相位状态。
- **Dual Channel Cards (`y=116..212`, 151×97px × 2)**:
  - CH1 (`x=6..156`) & CH2 (`x=163..313`)，激活通道带 2px 发光边框与顶部色条。
  - 头部：通道徽标 + 波形小图标/名称 + `ON/OFF` 发光胶囊。
  - 核心区：8 位等宽频率读数（前导零弱化显示，`1Hz`~`1MHz` 步进光标高亮下划线）+ 步进提示。
  - 底部区：`GAIN XX%` 与 `PH XXX°` 可聚焦参数胶囊。
- **Footer Softkey Dock (`y=217..239`, 23px)**:
  - 5 个物理按键实时映射栏：`K0:CH` | `K1:WAVE` | `K2:OUT` | `K3:STEP` | `EC:ADJ`，按键按下时对应软键同步高亮反馈。

---

## 4. 交互状态机
- `KEY0` 短按：切换当前控制通道 (`CH1` ↔ `CH2`)
- `KEY1` 短按：切换当前通道波形 (`SIN` → `TRI` → `SQR`)
- `KEY2` 短按：切换当前通道输出 (`ON` ↔ `OFF`)；长按 `1.0s`：双通道同步全开/全关
- `KEY3` 短按：循环频率步进位 (`1Hz` → `10Hz` → `100Hz` → `1kHz` → `10kHz` → `100kHz` → `1MHz`)
- `EC11` 旋转：按当前聚焦参数与步进调节数值（`FREQ` / `GAIN` / `PHASE` / `WAVE`）
- `EC11 PUSH` 短按：切换聚焦参数 (`FREQ` → `GAIN` → `PHASE` → `WAVE`)；长按 `1.5s`：恢复默认安全参数
