# AIWatch

AIWatch 是一个面向 ESP32-S3 的智能手表参考固件工程，包含 LVGL 手表界面、模拟后端、Python 界面预览和真实 QEMU 启动脚本。默认屏幕为 240 x 240，使用 ST7789 SPI 屏幕，后端通过 HTTP 提供手表状态和 AI 简报。固件使用 C++17；QEMU 路径采用独立配置和虚拟 RGB framebuffer。Python 预览不执行固件或 LVGL。

MQChat 已接入独立身份、MQTT TLS、好友和加密私聊，并提供消息、联系人、个人信息、快捷回复和有界历史页面。默认关闭，使用时需明确配置 Broker。配置和本机 Java/QEMU 互通验证见 [MQChat 使用说明](docs/mqchat.md)。

## 目录

* `main/apps/`：心率、步数、天气、设置和可选 MQChat 应用，各自管理页面和交互。
* `main/framework/`：应用生命周期、注册表、导航、统一输入、共享状态及公共 UI。
* `main/system_ui/`：表盘、应用列表和语音页面。
* `main/platform/`、`main/network/`：硬件适配与网络通信，由 `Application` 连接依赖。
* `docs/cpp-architecture.md`：模块职责、生命周期、并发约定和扩展方式。
* `backend/`：Python 标准库实现的模拟后端，提供状态、健康检查和事件接口。
* `qemu/run_firmware.py`：使用乐鑫 QEMU 加载已构建的固件镜像。
* `qemu/qemu_runner.py`：Python 界面预览，文件名为兼容旧调用保留，不执行 ESP32-S3 指令或 LVGL。
* `scripts/`：Windows PowerShell 和 Linux/macOS shell 启动脚本。
* `tools/smoke_test.py`：检查模拟后端接口和 Python 预览输出。
* `tools/verify_firmware.py`：在真实 QEMU 中验证四个应用、生命周期、长按返回、语音导航、息屏与唤醒。

## 直接运行

只需要 Python 3.9 或更新版本即可验证后端和 Python 预览：

```powershell
python tools/smoke_test.py
```

或者启动一次包含 5 帧 UI 输出的会话：

```powershell
.\scripts\start.ps1
```

```bash
./scripts/start.sh
```

预览器从 `http://127.0.0.1:8080` 读取后端数据，用 Python 绘制简化界面，在 `artifacts/` 中写入日志和最后一帧的 PPM 文件，不打开交互式手表窗口。使用 `-KeepBackend`（PowerShell）或 `--keep-backend`（shell）可以在预览结束后保留后端。

## 启动后端

```powershell
python backend/server.py --host 127.0.0.1 --port 8080
```

接口示例：

```text
GET  /api/v1/health
GET  /api/v1/watch/state
GET  /api/v1/location/city
GET  /api/v1/weather/current
GET  /api/v1/ai/briefing
GET  /api/v1/telemetry
POST /api/v1/watch/events
```

`POST /api/v1/watch/events` 的请求体可以是 `{"type":"button","value":"next"}`。所有响应都是 JSON，并且带有 CORS 头，便于后续接入浏览器或桌面调试工具。

天气应用和表盘已接入 Open-Meteo，按 IP 定位的近似位置显示天气；Weather 详情包含温度、体感温度、高低温、湿度和风速。本地 QEMU 开发时在上述后端命令后加 `--location-dev-egress`，并确保后端能够访问定位与天气 HTTPS 服务。详见 [天气查询与验证](docs/weather-query.md)。其他健康指标仍是模拟数据。

## 编译真实固件

本机已在 `esp-idf-env/` 安装 ESP-IDF **v6.1.1**、Python **3.11.15** 及 ESP32-S3 所需工具。
SDK 路径为 `esp-idf-env/v6.1.1/esp-idf`，工具和 Python 环境也位于当前工程目录。
没有修改系统 PATH；每次打开新的 PowerShell 后执行：

```powershell
. .\scripts\activate-esp-idf.ps1
idf.py --version
idf.py build
```

也可通过封装脚本自动激活环境后执行命令：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\idf.ps1 --version
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\idf.ps1 build
```

封装脚本使用 `--no-hints` 输出构建日志。自动执行环境中若出现进程管道权限错误，应在具有相应权限的 PowerShell 中构建。

安装来源：[乐鑫 Windows 安装指南](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/get-started/windows-setup.html)、
[ESP-IDF v6.1.1 官方发布](https://github.com/espressif/esp-idf/releases/tag/v6.1.1)。

在项目使用的 ESP-IDF v6.1.1 环境中执行：

```bash
idf.py set-target esp32s3
idf.py menuconfig       # 可选，修改 AIWATCH_BACKEND_URL 或屏幕引脚
idf.py build
idf.py -p <串口> flash monitor
```

LVGL 由 `main/idf_component.yml` 声明为托管组件，第一次构建时 ESP-IDF Component Manager 会下载符合 `>=8.3.0,<9.0.0` 的版本。ESP-IDF 6.x 使用官方 `espressif/cjson` 托管组件。默认引脚可在 `main/Kconfig.projbuild` 中调整，适用于常见的 ESP32-S3 + ST7789 240 x 240 开发板。

## QEMU 说明

首次构建独立的 QEMU 固件（UART0、DIO Flash、虚拟 RGB 屏幕、Open Ethernet 和远程输入）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-qemu.ps1
```

已有配置时可以增量构建，不必重新设置目标：

```powershell
. .\scripts\activate-esp-idf.ps1
idf.py -B build-qemu "-DSDKCONFIG=$PWD/build-qemu/sdkconfig" build
```

在另一个终端启动上文的后端，再打开真实 QEMU 窗口：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1 -BuildDir build-qemu -Graphics
```

无窗口运行并抓取 framebuffer：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1 -BuildDir build-qemu -Headless -Seconds 15 -LogPath artifacts/native-qemu.log -Screenshot artifacts/qemu-real.ppm -ShotAt 8
python qemu/ppm_to_png.py artifacts/qemu-real.ppm artifacts/qemu-real.png
```

`run-qemu.ps1` 不重新编译固件，需要显式指定 `-BuildDir build-qemu`。脚本合并 bootloader、分区表和应用为 8 MB Flash 镜像后运行真实 QEMU。`-Seconds` 到时返回 124，按 Ctrl+C 停止返回 130。

确认日志出现 `AIWatch firmware started`、`Returned from app_main()` 和 `Ethernet ready`，再检查 240×240 framebuffer 截图。浏览器访问 `http://127.0.0.1:8080/panel` 可投递虚拟按键。详见 [交互约定](docs/interaction-spec.md)、[IP 城市定位](docs/city-location.md)、[QEMU 使用与历史启动问题](qemu/README.md)、[C++ 固件结构](docs/cpp-architecture.md) 和 [QEMU 显示性能与对比方法](docs/qemu-display-performance.md)。

真机 `build/` 默认使用 USB CDC、ST7789 和 Wi-Fi，不能代替专用 QEMU 构建。历史 USB CDC bootloader 阻塞已通过 QEMU 配置中的 UART0 控制台解决。

## 验证结果

在没有 ESP-IDF、QEMU 或额外 Python 包的机器上，以下命令应当通过：

```powershell
python -m compileall backend qemu tools
python tools/smoke_test.py
```

