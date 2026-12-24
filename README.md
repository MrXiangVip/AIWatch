# AIWatch

AIWatch 是一个面向 ESP32-S3 的智能手表参考固件工程，包含 LVGL 手表界面、模拟后端、Python 界面预览和真实 QEMU 启动脚本。默认屏幕为 240 x 240，使用 ST7789 SPI 屏幕，后端通过 HTTP 提供手表状态和 AI 简报。当前固件在 QEMU 中尚未完成应用启动；Python 预览不执行固件或 LVGL。

## 目录

* `main/`：ESP-IDF 固件和 LVGL UI。
* `backend/`：Python 标准库实现的模拟后端，提供状态、健康检查和事件接口。
* `qemu/run_firmware.py`：使用乐鑫 QEMU 加载已构建的固件镜像。
* `qemu/qemu_runner.py`：Python 界面预览，文件名为兼容旧调用保留，不执行 ESP32-S3 指令或 LVGL。
* `scripts/`：Windows PowerShell 和 Linux/macOS shell 启动脚本。
* `tools/smoke_test.py`：检查模拟后端接口和 Python 预览输出。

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
GET  /api/v1/ai/briefing
GET  /api/v1/telemetry
POST /api/v1/watch/events
```

`POST /api/v1/watch/events` 的请求体可以是 `{"type":"button","value":"next"}`。所有响应都是 JSON，并且带有 CORS 头，便于后续接入浏览器或桌面调试工具。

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

封装脚本使用 `--no-hints` 输出构建日志，避免异步命名管道。2026-12-24 已验证版本命令、
Python 依赖检查和 ESP-IDF 工具检查。组件依赖条件和日期占位字符串长度错误已修复，
本机随后已生成 `build/aiwatch.elf` 和 `build/aiwatch.bin`（738880 字节）。
自动执行环境中 Ninja 仍可能因进程管道限制挂起；可在普通 PowerShell 中执行增量构建。

安装来源：[乐鑫 Windows 安装指南](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/get-started/windows-setup.html)、
[ESP-IDF v6.1.1 官方发布](https://github.com/espressif/esp-idf/releases/tag/v6.1.1)。

安装 ESP-IDF 5.1 或更新版本后，在 ESP-IDF 环境中执行：

```bash
idf.py set-target esp32s3
idf.py menuconfig       # 可选，修改 AIWATCH_BACKEND_URL 或屏幕引脚
idf.py build
idf.py -p <串口> flash monitor
```

LVGL 由 `main/idf_component.yml` 声明为托管组件，第一次构建时 ESP-IDF Component Manager 会下载符合 `>=8.3.0,<9.0.0` 的版本。ESP-IDF 6.x 使用官方 `espressif/cjson` 托管组件。默认引脚可在 `main/Kconfig.projbuild` 中调整，适用于常见的 ESP32-S3 + ST7789 240 x 240 开发板。

## QEMU 说明

已安装乐鑫 QEMU `esp_develop_9.2.2_20260417`，机器名为 `esp32s3`。加载当前已构建固件：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1
```

脚本将 bootloader、分区表和应用合并为 8 MB 的 `build/qemu_flash.bin` 后启动真实 QEMU；按 Ctrl+C 停止。它不重新编译固件，不回退到 Python 预览。`scripts/start.ps1 -NativeQemu` 也进入此路径。

**当前验证状态：能加载镜像，但应用尚未运行成功。** GDB 已定位到 bootloader 打印启动日志时的 USB CDC 异常：USB 设备指针为空，异常输出重复进入 USB 输出函数，最终停留于 ROM 地址 `0x40000288`。保留 UART 输出的独立调试实验已越过此位置。正式修复需要以 UART0 控制台配置重编 bootloader 和应用；ST7789 屏幕驱动及 Wi-Fi 路径还需针对仿真适配和验证。详见 [启动阻塞原因](qemu/README.md)。

QEMU 的图形输出需要虚拟 framebuffer 驱动，不能通过给当前 ST7789 固件加 `--graphics` 自动得到手表界面。见 [乐鑫 QEMU 文档](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-guides/tools/qemu.html) 和 [本工程验证记录](qemu/README.md)。

## 验证结果

在没有 ESP-IDF、QEMU 或额外 Python 包的机器上，以下命令应当通过：

```powershell
python -m compileall backend qemu tools
python tools/smoke_test.py
```

