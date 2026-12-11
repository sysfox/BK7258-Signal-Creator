# BK-SIGP v1.0 通信协议规范

**协议名称**: BK7258 Signal Protocol (`BK-SIGP`)  
**版本**: `1.0`  
**适用对象**: BK7258 双通道 AD9833 信号发生器固件 ↔ .NET 桌面上位机

---

## 1. 物理层与传输层

- **无线链路**: BK7258 BLE 5.x GATT Peripheral（广播名称 `BK7258-SIGGEN`）。
- **GATT 服务与特征值（128-bit UUID）**:
  - **Service**: `b7250001-5147-4352-8000-00805f9b34fb`
  - **RX Characteristic (`Write` / `WriteWithoutResponse`, Host → BK7258)**: `b7250002-5147-4352-8000-00805f9b34fb`
  - **TX Characteristic (`Notify` + CCCD `0x2902`, BK7258 → Host)**: `b7250003-5147-4352-8000-00805f9b34fb`
- **分包与连接就绪规则**: 上位机连接后需启用 TX Characteristic 的 Notification（写入 CCCD `0x0001`）以便固件识别主机就绪；单帧长度（`11 .. 267` B）超过当前协商 `ATT_MTU - 3` 时，收发双方均按 `(ATT_MTU - 3)` 字节透明分片并在接收端重组。
- **字节序**: 所有多字节整数均为 **Little-Endian（小端序）**。

---

## 2. 帧格式定义

每条消息采用定界帧格式封装，总长度为 `11 + LEN` 字节（`11 .. 267` 字节）：

| 偏移 | 字段 | 大小 | 说明 |
| :---: | :--- | :---: | :--- |
| `0` | `SOF0` | 1 B | 帧头同步字节 0，固定 `0xAA` |
| `1` | `SOF1` | 1 B | 帧头同步字节 1，固定 `0x55` |
| `2` | `VER` | 1 B | 协议版本，固定 `0x01` |
| `3` | `TYPE` | 1 B | 消息类型：`0x01=REQ`，`0x02=RSP`，`0x03=EVT` |
| `4` | `SEQ` | 1 B | 帧序号 `0..255`；`RSP` 原样回填对应 `REQ` 的 `SEQ` |
| `5` | `CMD` | 1 B | 指令或事件 ID |
| `6` | `STATUS` | 1 B | `REQ`/`EVT` 固定 `0x00`；`RSP` 返回状态码 |
| `7` | `LEN` | 2 B (`u16`) | `PAYLOAD` 字节长度（允许范围 `0 .. 256`） |
| `9` | `PAYLOAD` | `LEN` B | 负载数据 |
| `9+LEN` | `CRC16` | 2 B (`u16`) | **CRC-16/CCITT-FALSE**（多项式 `0x1021`，初值 `0xFFFF`，无反转，异或 `0x0000`），校验范围覆盖 `[VER .. PAYLOAD 末字节]` |

### 接收同步与容错规则
1. 接收端状态机搜索 `0xAA 0x55` 同步头，可自动跳过上电/调试期间的杂散文本。
2. 若 `VER != 0x01` 或 `LEN > 256` 或 `CRC16` 校验失败，则丢弃当前 `SOF0`，从 `SOF0 + 1` 处重新搜索帧头。
3. 固件端遇到 CRC 错误且已识别完整帧头时，可选返回 `STATUS = 0x05 (ERR_CRC)`；上位机在单次请求超时（默认 `400 ms`）后最多重试 2 次。

---

## 3. 状态码定义 (`STATUS`)

| 值 | 枚举名 | 说明 |
| :---: | :--- | :--- |
| `0x00` | `OK` | 执行成功 |
| `0x01` | `ERR_INVALID_CMD` | 未知指令 |
| `0x02` | `ERR_INVALID_PARAM` | 参数越界或通道号非法 |
| `0x03` | `ERR_BUSY` | 设备忙（如正在刷新硬件总线） |
| `0x04` | `ERR_HW_FAULT` | 底层外设（SPI/I2C）通信错误 |
| `0x05` | `ERR_CRC` | 帧校验失败 |
| `0x06` | `ERR_UNSUPPORTED` | 当前固件不支持该功能 |

---

## 4. 公共枚举与硬件边界

### 4.1 枚举
- **ChannelId (`u8`)**: `0 = CH1`, `1 = CH2`
- **Waveform (`u8`)**: `0 = SINE`, `1 = TRIANGLE`, `2 = SQUARE`
- **ActiveParam (`u8`)**: `0 = FREQ`, `1 = GAIN`, `2 = PHASE`, `3 = WAVE`
- **FreqStepIdx (`u8`)**: `0..6` 分别对应 `1Hz`, `10Hz`, `100Hz`, `1kHz`, `10kHz`, `100kHz`, `1MHz`

### 4.2 参数边界（与 `ap/drivers/ad9833.h` / `mcp4725.h` 对齐）
- `freq_hz`: `1 .. 12,500,000` Hz（25 MHz MCLK 下 28-bit DDS）
- `phase_deg`: `0 .. 359` 度
- `gain_pct`: `0 .. 100` %（映射到 MCP4725 + AD603 增益控制电压）
- `enabled`: `0 = OFF (静音)`, `1 = ON (输出使能)`

---

## 5. 公共数据结构（4 字节自然对齐）

### 5.1 `ChannelState`（12 字节）
| 偏移 | 字段 | 类型 | 说明 |
| :---: | :--- | :---: | :--- |
| `0` | `freq_hz` | `u32` | 频率（Hz），`1..12500000` |
| `4` | `phase_deg` | `u16` | 相位（度），`0..359` |
| `6` | `wave` | `u8` | 波形枚举（`0..2`） |
| `7` | `gain_pct` | `u8` | 增益百分比（`0..100`） |
| `8` | `enabled` | `u8` | 输出开关（`0`/`1`） |
| `9` | `reserved[3]` | `u8[3]` | 保留，置 `0` |

### 5.2 `DeviceState`（28 字节）
| 偏移 | 字段 | 类型 | 说明 |
| :---: | :--- | :---: | :--- |
| `0` | `ch1` | `ChannelState` | 通道 1 状态（12 字节） |
| `12` | `ch2` | `ChannelState` | 通道 2 状态（12 字节） |
| `24` | `active_ch` | `u8` | 当前高亮通道（`0`/`1`） |
| `25` | `active_param` | `u8` | 当前聚焦参数（`0..3`） |
| `26` | `freq_step_idx` | `u8` | 当前步进档位（`0..6`） |
| `27` | `flags` | `u8` | 位标志（bit0=硬件已就绪，其余保留） |

---

## 6. 指令与事件集

| `CMD` | 名称 | 类型 | 请求 Payload | 响应 / 事件 Payload |
| :---: | :--- | :---: | :--- | :--- |
| `0x01` | `CMD_PING` | REQ/RSP | `host_ts_ms (u32, 4B)` | `uptime_ms (u32)` + `echo_host_ts_ms (u32)` (8B) |
| `0x02` | `CMD_GET_INFO` | REQ/RSP | 空 (0B) | `DeviceInfo` (40B) |
| `0x10` | `CMD_GET_STATE` | REQ/RSP | 空 (0B) | `DeviceState` (28B) |
| `0x11` | `CMD_SET_CHANNEL` | REQ/RSP | `SetChannelReq` (16B) | `DeviceState` (28B) |
| `0x12` | `CMD_SET_OUTPUT_ALL` | REQ/RSP | `ch_mask (u8)` + `en_mask (u8)` (2B) | `DeviceState` (28B) |
| `0x13` | `CMD_SET_ACTIVE_UI` | REQ/RSP | `active_ch(u8)`+`active_param(u8)`+`step_idx(u8)`+`mask(u8)` (4B) | `DeviceState` (28B) |
| `0x14` | `CMD_RESET_DEFAULTS` | REQ/RSP | 空 (0B) | `DeviceState` (28B) |
| `0x20` | `CMD_SET_SYNC_SNAPSHOT` | REQ/RSP | `ch1 (12B)` + `ch2 (12B)` (24B) | `DeviceState` (28B) |
| `0x80` | `EVT_STATE_CHANGED` | EVT | — | `DeviceState` (28B) |
| `0x81` | `EVT_ERROR` | EVT | — | `err_code(u16)` + `source(u8)` + `severity(u8)` (4B) |

### 6.1 `DeviceInfo`（40 字节，`CMD_GET_INFO` 响应）
| 偏移 | 字段 | 类型 | 说明 |
| :---: | :--- | :---: | :--- |
| `0` | `proto_major` | `u8` | `1` |
| `1` | `proto_minor` | `u8` | `0` |
| `2` | `fw_major` | `u8` | 固件主版本 |
| `3` | `fw_minor` | `u8` | 固件次版本 |
| `4` | `fw_patch` | `u8` | 固件修订号 |
| `5` | `channel_count` | `u8` | `2` |
| `6` | `reserved` | `u16` | `0` |
| `8` | `mclk_hz` | `u32` | `25000000` |
| `12` | `freq_min_hz` | `u32` | `1` |
| `16` | `freq_max_hz` | `u32` | `12500000` |
| `20` | `capabilities` | `u32` | bit0=AD9833, bit1=MCP4725, bit2=ST7789, bit3=EC11, bit4=BLE_GATT |
| `24` | `model` | `char[16]` | UTF-8 补零字符串，如 `"BK7258-SIGGEN"` |

### 6.2 `SetChannelReq`（16 字节，`CMD_SET_CHANNEL` 请求）
| 偏移 | 字段 | 类型 | 说明 |
| :---: | :--- | :---: | :--- |
| `0` | `channel` | `u8` | `0=CH1`, `1=CH2` |
| `1` | `field_mask` | `u8` | bit0=`WAVE`, bit1=`FREQ`, bit2=`PHASE`, bit3=`GAIN`, bit4=`ENABLED` |
| `2` | `reserved` | `u16` | `0` |
| `4` | `state` | `ChannelState` | 要更新的参数字段（12 字节） |

### 6.3 `CMD_SET_ACTIVE_UI` 请求（4 字节）
- `field_mask`: bit0=`ACTIVE_CH`, bit1=`ACTIVE_PARAM`, bit2=`FREQ_STEP_IDX`
