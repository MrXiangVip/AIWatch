# 真实 QEMU 与 Python 预览

## 真实固件仿真

本地乐鑫 QEMU 支持 `esp32s3`。固件使用 C++17；QEMU 与真机共用源码，通过独立的 `sdkconfig` 选择底层驱动。

首次构建：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-qemu.ps1
```

产物和配置放在 `build-qemu/`，不会覆盖真机的 `build/` 和根目录 `sdkconfig`。已有 QEMU 配置时用增量构建：

```powershell
. .\scripts\activate-esp-idf.ps1
idf.py -B build-qemu "-DSDKCONFIG=$PWD/build-qemu/sdkconfig" build
```

先启动后端：

```powershell
python backend/server.py --host 127.0.0.1 --port 8080
```

另开终端打开 QEMU 窗口：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1 -BuildDir build-qemu -Graphics
```

无窗口运行并截图：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1 -BuildDir build-qemu -Headless -Seconds 15 -LogPath artifacts/native-qemu.log -Screenshot artifacts/qemu-real.ppm -ShotAt 8
python qemu/ppm_to_png.py artifacts/qemu-real.ppm artifacts/qemu-real.png
```

运行器合并已有的 bootloader、分区表和应用，不执行编译。默认构建目录仍是 `build/`，必须传 `-BuildDir build-qemu`。`-Seconds` 到时返回 124，只表示观察结束。

## 验证依据

启动链路应出现：

```text
main_task: Calling app_main()
aiwatch.lvgl: LVGL display ready (240x240)
aiwatch.app: AIWatch firmware started
main_task: Returned from app_main()
aiwatch.app: Ethernet ready, IP=10.0.2.15
```

日志的实际先后顺序可能受任务调度影响。必须进一步检查 framebuffer 截图能显示主界面。后端可用时主界面会显示 ONLINE 和服务提供的状态。

浏览器打开 `http://127.0.0.1:8080/panel`，通过固件的输入事件轮询链路检查：表盘 Home 打开应用列表；应用按钮进入详情；应用列表 Back 短按/长按回表盘；应用页 Back 未被应用消费时，短按去列表、长按回表盘。Voice 按下和松开显示语音模拟状态，语音页 Home 去列表、Back 短按恢复原页、Back 长按回表盘。表盘 Back 长按或无操作 30 秒进入息屏（沿用低亮度调暗）；息屏时 Home 短按亮屏去表盘、Voice 按下亮屏进入语音、Back 不响应。完整规则见 [交互约定](../docs/interaction-spec.md)。

QEMU RGB 驱动需要显示后端消费帧，使用 `-Graphics` 或 `-Headless`，不能仅仅关闭显示后端。`-Headless` 使用 SDL dummy 驱动，仍执行真实的 LVGL 绘制和虚拟屏幕输出。

QEMU 默认使用整帧绘图缓冲，每次重绘只提交一次；真机仍使用 40 行 DMA 双缓冲。诊断日志、内存代价以及分块/整帧对比命令见 [显示性能说明](../docs/qemu-display-performance.md)。

## 历史启动阻塞

早期将真机 USB CDC 固件直接加载到 QEMU，bootloader 的 USB 输出进入异常路径，最终停留在 ROM 地址 `0x40000288`。诊断记录保留在 `artifacts/boot-diagnosis/`。

目前 `sdkconfig.qemu.defaults` 覆盖为 UART0 控制台和 DIO Flash，并选择虚拟 RGB framebuffer、Open Ethernet 和远程输入。修改这些配置后需要重编对应的 bootloader/应用；改变 QEMU 的 `-serial` 参数不能修改固件内的控制台实现。

Open Ethernet 初始化可能报告不支持 multicast MAC filter；应以实际 DHCP、HTTP 状态刷新和持续运行情况判断网络是否可用。初始 DHCP 完成前也可能有远程输入连接失败日志。

## Python 预览

```powershell
.\scripts\start.ps1 -Frames 3
```

`qemu_runner.py` 访问后端并在宿主机上绘制 PPM，不执行 Xtensa 指令、FreeRTOS 或 LVGL，成功标记为 `HOST_PREVIEW_OK`。它适合快速检查后端和大致布局，不能代替真实 QEMU 验证。
