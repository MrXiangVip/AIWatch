# QEMU 显示性能

QEMU 与真机共用页面代码，显示缓冲策略分开配置。当前优化只针对 QEMU framebuffer 提交，不改变 250ms 开发按键轮询、30ms LVGL 刷新周期、页面布局或切换动画。

## 显示路径

原路径使用两个 `240 × 40 × 2` 字节的 DMA 缓冲。全屏刷新分为六块，每块调用一次 QEMU 驱动；该驱动会同步等待宿主显示端消费更新。

启用 `CONFIG_AIWATCH_QEMU_FULL_FRAME` 后使用一个内部 RAM RGB565 整帧缓冲，并开启 LVGL 8 的 `full_refresh`。每次实际重绘提交一整帧，驱动完成同步等待后才调用 `lv_disp_flush_ready()`，不会提前复用缓冲，也没有删除驱动要求的同步。

240×240 下绘图缓冲从合计 38,400 字节变为 115,200 字节，净增加 76,800 字节。申请整帧内存失败时会记录警告并退回原分块双缓冲；分块缓冲也申请失败则明确报错停止初始化。启动日志报告实际使用的模式：

```text
QEMU render mode=full buffer_bytes=115200 buffers=1
```

真机 ST7789 仍采用原来的 40 行 DMA 双缓冲和异步传输完成回调。整帧模式会增加小区域更新时的绘制量，因此它是 QEMU 专用选项，不能直接视为真机优化。

## 性能统计

`CONFIG_AIWATCH_QEMU_PERF_ENABLE` 控制诊断。计数器在内存中累计，使用短临界区保护；独立低优先级任务每五秒输出摘要，显示任务不逐帧打印日志。

| 字段 | 含义 |
| --- | --- |
| `frames` / `flushes` / `max_flushes` | 完整刷新次数、显示提交次数、一次刷新最多提交几次 |
| `flush_*_us` | 单次同步显示提交耗时 |
| `frame_submit_*_us` | 一次刷新中各次显示提交耗时之和 |
| `handler_*_us` | 所有 `lv_timer_handler()` 调用的耗时 |
| `render_*_us` | 实际发生显示提交的 handler 调用耗时，包含绘制和同步提交 |
| `input_*_us` | 输入出队到导航处理结束，包含期间锁等待，不包含 HTTP 轮询和随后显示完成的时间 |
| `lock_*_us` | 所有显示锁申请的等待时间，包含有限等待失败的申请 |
| `heap_free` / `heap_min` / `heap_largest` | 内部可按字节访问 RAM 的当前空闲量、历史最低空闲量和最大连续空闲块 |
| `created app … create_us=…` | 首次创建应用根屏幕和控件的耗时 |

时间以模拟器内的微秒计，不等同于宿主墙钟。平均值和最大值从开机累计；静止页面没有持续绘制是正常行为，不通过这些计数推算静止时 FPS。

## 对比方法

先激活 ESP-IDF，并使用独立 QEMU 配置：

```powershell
. .\scripts\activate-esp-idf.ps1
idf.py -B build-qemu "-DSDKCONFIG=$PWD/build-qemu/sdkconfig" menuconfig
```

基线关闭 `AIWATCH_QEMU_FULL_FRAME`，保留性能统计开启；保存并构建后运行：

```powershell
idf.py -B build-qemu "-DSDKCONFIG=$PWD/build-qemu/sdkconfig" build
python tools/benchmark_qemu_display.py --label chunked --graphics
```

然后开启整帧选项，以相同构建目录、窗口模式和轮数重跑：

```powershell
idf.py -B build-qemu "-DSDKCONFIG=$PWD/build-qemu/sdkconfig" build
python tools/benchmark_qemu_display.py --label full --graphics
python tools/verify_firmware.py
```

不传 `--graphics` 时使用 SDL dummy 后端。启动脚本显式指定 `--graphics` 后，即使同时请求截图也会保留可见窗口；仅截图/无头运行才默认选择 dummy。

基准使用默认本地 8080 后端，复用已有服务并只停止自己启动的服务。它投递开发输入事件，运行期间不要同时启动另一个消费同一后端事件的 QEMU，也不要手动操作被测窗口。

基准首次打开四个应用，记录页面最后变化的宿主时间，以 300ms 不变作为首次页面稳定的估计。随后三轮循环切换，逐次匹配已保存的目标 framebuffer 像素。报告同时记录截图采样开销、宿主响应时间及固件累计统计；结果位于 `artifacts/qemu-perf-<label>.json`、`.log` 和各应用 PNG。

宿主响应时间包含原有 250ms 轮询、HTTP 和截图采样开销；截图观察的是 QEMU 的显示 surface，不是 SDL 窗口或物理显示器真正呈现每帧的时间。它可用于比较页面完成更新的时间，但不能据此承诺物理屏幕 FPS。性能判断应结合多次同场景样本、提交次数和固件耗时。

完整功能回归还验证四个页面、缓存复用、语音恢复、手动/自动调暗和唤醒。真机配置另行构建，防止 QEMU 专用改动影响 SPI 路径。

## 本机实测（2026-12-25）

Windows 上使用真实 QEMU SDL 窗口，两组各首次打开四个应用，再循环三轮共十二次缓存页面切换；两组均保留性能统计、250ms 输入轮询与 30ms LVGL 刷新周期。原始数据在 `artifacts/qemu-perf-chunked.json` 和 `artifacts/qemu-perf-full.json`，串口日志使用同名 `.log` 文件。

| 指标 | 原分块模式 | 整帧模式 |
| --- | ---: | ---: |
| 完整更新 / 提交次数 | 20 / 120 | 20 / 20 |
| 一次更新最多提交次数 | 6 | 1 |
| 一次更新中提交耗时之和，平均 | 93.904ms | 9.011ms |
| 实际绘制的 handler 耗时，平均 | 100.603ms | 12.481ms |
| 实际绘制的 handler 耗时，最大 | 192.514ms | 37.886ms |
| 所有显示锁申请等待，最大 | 171.739ms | 10.834ms |
| 宿主首次打开页面完成时间，平均，4 次 | 242.051ms | 195.892ms |
| 宿主缓存页面完成时间，平均，12 次 | 257.770ms | 254.508ms |
| 宿主截图采样开销，平均 | 6.609ms | 6.082ms |
| 最后报告的内部空闲堆 | 248,716 字节 | 169,188 字节 |
| 历史最低内部空闲堆 | 240,868 字节 | 162,108 字节 |
| 最后报告的最大连续空闲块 | 204,800 字节 | 124,928 字节 |

提交与 handler 耗时使用固件计时；宿主页面完成与截图开销使用 Python 单调时钟。这是一组本机小样本对照，首次打开与缓存切换的样本数不同，也受轮询相位、宿主调度和截图采样影响，不能据此推算固定 FPS 或普遍加速倍数。

结果确认同步提交从六次减为一次，绘制占锁时间明显缩短；缓存切页的整体响应仍约 255ms，说明仅优化显示提交不足以消除输入等待。后续若继续优化，应单独评估远程输入轮询与数据更新频率，本次未修改它们。

四个应用优化前后导出的 PNG 逐字节相同，整帧缓冲申请成功，没有触发内存不足回退。缓冲本身净增 76,800 字节（75KiB）；实测空闲堆还受运行时网络等分配影响，不应将堆差值全部归因于绘图缓冲。

整帧版本完整回归通过：启动、framebuffer、四个应用、生命周期/缓存复用、未知应用 ID、导航、语音返回、手动调暗与唤醒、31 秒无操作自动调暗与再次唤醒。回归中最后一次性能摘要为 `frames=35 flushes=35 max_flushes=1`，历史最低内部空闲堆 157,980 字节，无崩溃、断言或显示锁超时。QEMU 与真机配置均构建成功；真机仅验证编译，未在实体手表上测试。
