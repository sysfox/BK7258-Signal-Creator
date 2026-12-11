# BK7258 Signal Creator — .NET 10 上位机

基于 **.NET 10 WPF + WebView2** 构建的现代前端风格双通道信号发生器上位机，通过 **BK-SIGP v1.0** 二进制帧协议（[BK-SIGP-v1.md](../docs/protocol/BK-SIGP-v1.md)）经由 **Windows BLE GATT** 无线连接与 BK7258 通信。

## 目录结构

```text
host/
├── SignalCreator.Host.slnx
├── src/
│   ├── SignalCreator.Protocol/   # BK-SIGP v1.0 帧编解码、CRC16-CCITT、载荷序列化
│   ├── SignalCreator.Core/       # BLE GATT / 虚拟仿真传输、会话管理、扫频引擎、预设库、WebView2 桥接分发器
│   └── SignalCreator.App/        # .NET 10 WPF 桌面壳与 wwwroot 现代前端工作台
└── tests/
    ├── SignalCreator.Protocol.Tests/  # 协议层 xUnit 单元测试
    ├── SignalCreator.Core.Tests/      # 会话、仿真器、扫频、预设、桥接 xUnit 测试
    └── Frontend.Tests/                # 前端数学/格式化逻辑 node --test 测试
```

## 运行与测试

```powershell
# 运行全量 .NET 单元测试
dotnet test .\host\SignalCreator.Host.slnx

# 运行前端纯逻辑单元测试
node --test .\host\tests\Frontend.Tests\signalMath.test.mjs

# 启动桌面端上位机
dotnet run --project .\host\src\SignalCreator.App\SignalCreator.App.csproj
```

> 在尚未刷入支持 `BK-SIGP v1.0` 的 BK7258 固件前，可在蓝牙设备下拉框中选择 `BK7258 Virtual Signal Generator (Demo / Loopback)` 体验完整双向协议通信、双通道示波器渲染、自动扫频、预设下发与报文抓包。
