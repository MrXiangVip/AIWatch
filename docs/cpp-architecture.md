# C++ 固件结构

项目固件使用 C++17，命名空间为 `aiwatch`。ESP-IDF、FreeRTOS、LVGL 和托管驱动仍使用原有 API；后端和宿主机预览继续使用 Python。

Home/Back/Voice、页面返回、息屏唤醒与应用状态保留的产品规则见 [交互约定](interaction-spec.md)。

## 模块和依赖

`main.cpp` 只保留 `extern "C" app_main()`。该函数创建静态 `Application`，再调用 `start()`。

| 模块 | 职责 |
| --- | --- |
| `application.*` | 持有模块实例，按顺序初始化，启动状态刷新任务 |
| `apps/heart/`、`steps/`、`weather/`、`settings/` | 各自实现 `App`，管理独立页面和内部交互；Weather 显示 IP 定位城市的真实天气，其余仍为演示内容 |
| `framework/app/` | 应用接口、稳定 ID、注册表和生命周期宿主 |
| `framework/model/` | 手表状态数据，不依赖具体应用或硬件 |
| `framework/services/` | 共享状态缓存、显示控制接口；后续按实际需求增加业务服务 |
| `framework/navigation/` | 导航任务、Home/Back/Voice 规则和系统页面接口 |
| `framework/input/` | 输入事件和 FreeRTOS 队列，支持任务和 ISR 投递 |
| `framework/ui/` | 共享控件、提示框和 LVGL 锁的 RAII 包装 |
| `system_ui/` | 产品界面：表盘、从注册表生成的可滚动应用列表、语音演示 |
| `platform/display.*` | 显示驱动、LVGL 任务、背光和休眠状态 |
| `platform/button_input.*` | 实体按键扫描、消抖和长按 |
| `platform/touch_input.*` | 电容触摸驱动及 LVGL 输入回调 |
| `network/network_manager.*` | Wi-Fi、QEMU 以太网和默认链路选择 |
| `network/watch_client.*` | 请求和解析手表状态 |
| `framework/services/location_service.*` | 共享城市快照与失败保留 |
| `network/location_client.*` | 从项目后端获取 IP 城市定位，后台任务执行请求 |
| `framework/services/weather_service.*` | 共享天气快照，Weather 和表盘通过依赖注入读取 |
| `network/weather_client.*` | 从项目后端获取并校验天气、城市与有效性状态 |
| `network/http_get.hpp` | 有界 HTTP 响应缓冲区和 HTTP/JSON 资源自动释放 |
| `network/remote_input.*` | 轮询开发后端，转成统一输入事件 |

`Application` 是唯一组装入口，持有服务、应用实例和注册清单，通过构造函数引用注入依赖。框架不包含 `apps/`、`system_ui/`、`platform/` 或 `network/` 中的具体类型：系统界面实现 `NavigationUi`，硬件显示实现 `DisplayControl`。应用不互相包含，也不持有整个 `Application`。

## 注册表和应用生命周期

`AppRegistry` 借用不可变的 `AppDescriptor` 数组，每项包含 ID、名称和应用引用。启动时验证空清单、无效名称、`None`、重复 ID 和重复实例。清单顺序决定入口顺序，`find()` 线性查找；不依赖枚举连续性、不用 ID 计算数组下标、不使用全局构造函数自动注册。

`AppId` 是协议身份，现有 Heart=1、Steps=2、Weather=3、Settings=4 保持不变。名称字符串、清单和实例必须比注册表使用者存活更久。

`AppHost` 管理以下流程，所有页面回调都在 LVGL 锁内运行：

1. 首次打开时创建应用独占的根屏幕，再调用 `create(parent)`。失败时调用 `destroy()` 清理部分资源、删除根屏幕，保留当前应用。
2. 目标准备成功后调用原应用的 `onExit()`，向目标调用 `onStateChanged(snapshot)`，加载目标屏幕，再调用 `onEnter()`。
3. 重复打开当前应用直接成功，不重复进入。退出后保留页面和内部状态，下次进入复用。
4. 语音覆盖时退出应用，记住应用 ID；语音页 Back 短按时重新传入最新快照并进入原应用，Home 短按去应用列表，Back 长按去表盘，后两者不重新进入原应用。
5. `release(id)` 只允许回收不活跃、且不是 LVGL 当前屏幕的页面。应用的 `destroy()` 取消自身定时器/订阅并清空指针，宿主统一删除根屏幕及其子控件；重复释放安全。当前不自动淘汰页面。

`create()` 失败也可能触发 `destroy()`，因此后者必须接受部分初始化状态。应用不自行删除宿主根屏幕。`onEnter()` 启动前台活动，`onExit()` 停止界面定时器并释放自己的服务需求，不能关闭其他使用者仍需要的共享资源。现有四个演示应用没有后台活动，这两个钩子暂为空实现，数据更新钩子也保留到实际页面接入时使用。

Home 和 Voice 由系统处理；应用页 Back 先交给应用的 `onInput()`，未消费时短按返回应用列表、长按返回表盘，方便以后实现应用内部多级页面。应用列表 Back 短按/长按均返回表盘。息屏沿用显示调暗状态，不等于退出应用；Home 短按唤醒回表盘，Voice 按下唤醒并进入语音页。

## 共享状态和服务边界

`WatchStateService` 集中缓存最新状态、连接标记、是否有有效数据及版本号。HTTP 请求继续由后台刷新任务执行，请求结束后获取 LVGL 锁，发布快照并刷新系统 UI、通知当前应用。隐藏应用不接收通知，重新进入时读取最新快照。失败只更新连接状态，保留最后一次成功数据。

这是一份受 UI 锁保护的缓存，不是任意线程可直接访问的无锁服务：`publish()`、`snapshot()` 和所有生命周期回调使用同一把 LVGL 锁，返回的快照引用不能跨解锁保存。后台不得持有控件指针或直接操作页面。生命周期和输入回调中禁止阻塞网络、等待传感器或重复加锁。

健康、天气、设置服务放入 `framework/services/`，按应用需要注入；硬件实现保留在 `platform/`，HTTP 和协议适配保留在 `network/`。当前已接入真实天气 API，尚无真实传感器采集或设置持久化。

城市和天气已按此边界接入：`Application` 持有 `LocationService`、`WeatherService`，同一后台任务通过各自 Client 请求后端；I/O 在锁外，快照发布和前台通知在 LVGL 锁内。Weather 与表盘共享天气快照，城市名与天气来自同一份响应；重新进入应用读取最新快照，更新不唤醒息屏页面。定位/天气状态不复用 `WatchSnapshot.connected`，避免将后端连通误认为数据可用。实现、开发模式和限制见 [IP 城市定位](city-location.md) 和 [天气查询](weather-query.md)。

## 生命周期与并发

- 构造函数只设置对象状态和依赖引用，不启动硬件、定时器或任务。
- `Application` 及其成员持续存在至固件结束。回调的 `void*` 上下文引用这些稳定的对象，禁止复制它们。
- 当前采用启动后持续运行的固件模型，不支持运行时销毁或反复启动 `Application`。长期持有的显示和网络资源也持续存在；不提供可能在任务运行时释放它们的析构逻辑。
- `Navigator` 的页面状态由唯一导航任务访问；其他输入来源只投递事件。`AppHost` 的导航和状态通知通过 LVGL 锁串行执行。
- `InputEvent` 必须保持可按字节复制，由 `static_assert` 约束，不能添加 `std::string` 等持有动态资源的成员。
- 跨任务操作 LVGL 时使用 `LvglLock`。离开作用域时自动解锁；不要持锁执行 HTTP 请求或长时间等待。
- 导航、活动通知和调暗/唤醒使用 `DisplayControl::WaitForever` 等待 UI 锁，避免渲染耗时超过 100ms 时丢弃已出队的输入。它只阻塞调用任务，不忙等；状态刷新仍使用有限等待。所有应用回调必须快速返回，不能阻塞 I/O。
- LVGL 回调执行时任务已持锁，直接操作 UI，不能再次创建 `LvglLock`。
- 调暗状态使用原子布尔值，导航任务读取时不直接访问普通共享变量。
- 每次 HTTP 请求拥有自己的客户端和有界缓冲区；JSON 文档由 `std::unique_ptr` 管理。申请内存失败通过错误码处理，不依赖异常。

## 扩展约定

MQChat 第一阶段的服务接口、后台会话、独立持久化分区和 Java 协议互通验证见
[MQChat 通信核心](mqchat.md)。默认配置关闭该功能，聊天界面在后续阶段接入。

增加应用时新建 `apps/<name>/`、实现 `App`、分配稳定 ID，在 `Application` 中创建实例并加入清单，将 `.cpp` 加入 `main/CMakeLists.txt`。应用列表和通用导航自动识别，不需要增加页面分支；远程面板如果需要通过名称打开新应用，还需更新后端名称映射。

增加应用内部子页面放在自己的应用目录；增加输入来源时投递 `InputQueue`；新增共享业务能力放入 `framework/services/`。当前后端仍提供整体 `WatchState`，接入真实功能后再逐步拆分领域服务，避免提前建立空的服务体系。

真机和 QEMU 共用源码，通过 Kconfig 选择屏幕、网络和输入路径。真机使用 `build/` 和根目录 `sdkconfig`；QEMU 使用 `build-qemu/` 和其中独立的 `sdkconfig`。C++ 迁移不新增异常、RTTI 或第三方框架依赖，保留已有 SDK 设置。

## 构建与验证

首次生成 QEMU 配置：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-qemu.ps1
```

已有 QEMU 配置时增量构建（不必再次 `set-target`）：

```powershell
. .\scripts\activate-esp-idf.ps1
idf.py -B build-qemu "-DSDKCONFIG=$PWD/build-qemu/sdkconfig" build
```

真机配置编译：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\idf.ps1 build
```

运行验证必须使用真实 QEMU：检查 `AIWatch firmware started` 和 `Returned from app_main()`，再通过 framebuffer 截图检查主界面。通过后端 `/api/v1/input/events` 投递 Home、Back、Voice 和打开应用事件，验证页面切换、语音模拟、调暗及唤醒。Python 预览的 smoke test 不能代替这些验证。

已有 `build-qemu` 镜像时，可以运行自动验证（先激活 ESP-IDF）：

```powershell
. .\scripts\activate-esp-idf.ps1
python tools/verify_firmware.py
```

脚本使用默认配置的本地 8080 后端；已有服务会被复用，只停止脚本自己启动的服务。它会投递测试输入，因此不要同时运行另一个消费这些事件的 QEMU。截图和串口日志保存在 `artifacts/framework-*`，成功标记为 `FRAMEWORK_QEMU_VERIFY_OK`。检查四个页面、缓存复用和成对进入/离开、未知 ID、语音返回原应用、手动/自动调暗及唤醒。

真机配置编译通过仅代表编译和链接通过，仍需实际设备验证屏幕、触摸、实体按键、网络和功耗。
