# 固件仿真与 Python 预览

## 当前结果（2026-12-24）

- 乐鑫 QEMU `esp_develop_9.2.2_20260417` 已安装，支持 `-M esp32s3`。
- `build/aiwatch.bin` 为 738880 字节，已与 bootloader、分区表合并为 8 MB Flash 镜像并实际加载。
- 串口进入 ROM、加载 bootloader 后没有应用输出。GDB 等待 `app_main` 25 秒未命中；运行时 CPU0 PC 为 `0x40000288`，该处为自跳转指令。
- **尚未验证应用或真实 LVGL 界面运行成功。** 当前 USB CDC 控制台、ST7789 和 Wi-Fi 路径需要进一步适配。不能将 ROM 输出或 Python 预览的成功当成固件运行成功。
- 日志：`artifacts/native-qemu.log`、`artifacts/native-qemu-gdb.log`、`artifacts/native-qemu-backtrace.log`。

## 启动阻塞原因（GDB 已定位）

当前 `sdkconfig.defaults` 和已构建镜像启用了 `CONFIG_ESP_CONSOLE_USB_CDC=y`。乐鑫 QEMU 的 ESP32-S3 模型不支持 USB 外设，见[官方外设支持表](https://github.com/espressif/esp-toolchain-docs/blob/main/qemu/README.md)。

GDB 在第一条 bootloader banner 的 USB flush 处读到 `uart_acm_dev == 0`。`cdc_acm_fifo_fill()` 随后进入 ROM 异常处理；异常输出又调用 `bootloader_console_write_one_char_usb()`，形成重复进入 USB 输出路径的调用栈。最终现场中 `EPC1=0x403cd390` 对应 USB 字符缓冲区写入，CPU0 停在 ROM 异常循环 `0x40000288`。

对照实验仅在一个独立 QEMU 进程中用 GDB 让 `bootloader_console_init()` 提前返回，保留 ROM 的 UART 输出，随后成功打印 bootloader banner，并命中 `bootloader_read_bootloader_header()`。这验证了当前启动阻塞来自 USB 控制台；实验没有修改工程配置或固件文件，也不代表应用或显示已经跑通。

证据：`artifacts/boot-diagnosis/usb-calls.log`、`registers.log`、`uart-control.log` 和 `uart-control-serial.log`。

正式修复需要为仿真构建选择 UART0 控制台（`CONFIG_ESP_CONSOLE_UART_DEFAULT=y`，禁用 `CONFIG_ESP_CONSOLE_USB_CDC` 及 USB Serial/JTAG 控制台），重新编译 **bootloader 和应用**，然后再生成 QEMU Flash 镜像。只修改 QEMU 的 `-serial` 参数不会改变已编入固件的控制台驱动。之后仍需接入虚拟 framebuffer 和适合 QEMU 的网络路径。

## 加载当前固件

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1
```

脚本自动激活本地 ESP-IDF，使用 `build/flasher_args.json` 和 `build/flash_args` 合并已生成的二进制文件，不重新编译或修改应用二进制。QEMU 使用真实 `esp32s3` 机器，按 Ctrl+C 停止。指定其他构建目录可用 `-BuildDir`。

限时观察并保存日志：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1 -Seconds 10 -LogPath artifacts/native-qemu.log
```

观察时间到达后返回 124，不表示应用启动成功。Linux/macOS 在安装乐鑫 QEMU 并激活 ESP-IDF 后可执行 `python qemu/run_firmware.py`，或 `scripts/start.sh --native-qemu`。
code
`-Graphics` 只打开 QEMU 的 SDL 显示窗口。真实画面需要固件采用 [espressif/esp_lcd_qemu_rgb 虚拟 framebuffer 驱动](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-guides/tools/qemu.html#graphics-support)；当前 ST7789 SPI 驱动尚未接入它。

## Python 预览

```powershell
.\scripts\start.ps1 -Frames 3
```

`qemu_runner.py` 是 Python 编写的界面预览，访问模拟后端并绘制 `artifacts/qemu-frame.ppm`。它不加载 `.bin`/`.elf`，不执行 Xtensa 指令、FreeRTOS 或 LVGL。成功标记为 `HOST_PREVIEW_OK`。旧版输出中的 QEMU、bootloader 和 LVGL 启动标记不是真实执行证据，现已纠正。

参考：[乐鑫 QEMU 使用指南](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-guides/tools/qemu.html)。
