# 天气查询

Weather 应用和表盘通过共享的 `WeatherService` 显示同一份真实天气。Weather 显示城市、当前温度、天气类型、体感温度、当天最低/最高温度、相对湿度、风速和数据当地时间；表盘保留温度与天气。页面注明 `IP location` 和 `Open-Meteo.com`，默认字体仍使用英文城市和天气名称。

## 数据链路

```text
Application 的后台城市/天气任务
  → 项目后端 GET /api/v1/weather/current
  → LocationService 按连接来源 IP 查询城市和近似经纬度
  → WeatherService 异步调用 Open-Meteo、缓存结果
  → WeatherClient 校验并生成 WeatherSnapshot
  → 在 LVGL 锁内发布到固件 WeatherService
  → 天气应用和表盘更新
```

定位的经纬度仅供后端使用，不包含在公开城市接口或天气接口中。天气结果携带对应城市，不用单独定位快照的城市名覆盖天气城市，避免城市名与温度错配。IP 定位是网络出口的近似位置，可能受到 VPN、代理和运营商网络影响；开发模式定位的是运行后端电脑的出口，并非 GPS。定位限制见 [IP 城市定位](city-location.md)。

## 天气来源

后端使用 [Open-Meteo Forecast API](https://open-meteo.com/en/docs)，通过 HTTPS 请求：

```text
https://api.open-meteo.com/v1/forecast
  ?latitude=...
  &longitude=...
  &current=temperature_2m,weather_code,relative_humidity_2m,apparent_temperature,wind_speed_10m
  &daily=temperature_2m_max,temperature_2m_min
  &temperature_unit=celsius
  &wind_speed_unit=ms
  &timezone=auto
  &forecast_days=1
```

当前天气来自天气模型数据，不能表述为手表传感器实测。日最高/最低为当地当天预报。天气代码在后端映射为简短英文名称，固件不依赖供应商原始响应。

### 湿度、体感温度和风速

三项指标与原有当前天气一起查询，沿用同一份城市身份、数据时间、15 分钟缓存和失败重试机制，不增加外部请求次数。风速为距地面 10 米高度的模型风速，固定使用 `m/s`；体感温度直接使用供应商结果，不在固件内另算。

| 供应商字段 | 项目接口字段 | 有效标记 | 单位与校验范围 |
| --- | --- | --- | --- |
| `relative_humidity_2m` | `humidity_pct` | `has_humidity` | `%`，0～100 |
| `apparent_temperature` | `feels_like_c` | `has_feels_like` | `°C`，-150～100 |
| `wind_speed_10m` | `wind_speed_ms` | `has_wind` | `m/s`，0～150 |

这些范围是程序的输入校验边界，不代表该位置的典型天气。后端逐项检查数值类型、范围、有限性和供应商单位；布尔值、空值、错误单位等都视为该项不可用。不可用项返回 `null` 和 `has_*=false`，其他指标仍可用，整体 `has_data`/`status` 继续表达核心天气的状态。零湿度、零体感温度、零风速都可作为有效值。

固件也逐项校验标记和范围，缺失或异常只使该项显示 `--`。旧后端没有新增字段时，原有天气仍可显示；新一次成功结果若缺少某项，不从上一份样本沿用该项，以免混合不同时刻的数据。整次刷新失败仍按原有规则保留完整旧快照并标记 `stale`。

天气页使用 `Feels like`、`Hum`、`Wind` 标签，风速保留一位小数。城市名独立一行，超长时显示省略号；指标区采用固定顶部位置，时间简写为 `MM-DD HH:MM local`，适配 240×240 屏幕。完整年份、时区和后端更新时间仍保留在快照/接口中。

免费接口不需要密钥，适用于非商业用途；商业发布需选择相应服务计划，并保留数据署名。额度、授权和可用性以 [官方价格与使用说明](https://open-meteo.com/en/pricing) 为准。本实现没有购买套餐或配置商业密钥，供应商替换入口为 `backend/weather.py` 中的 provider。

## 缓存、状态和失败行为

- 成功缓存 15 分钟，失败后至少间隔 60 秒重试。城市、地区、国家、来源和经纬度共同构成缓存键；同一位置的并发请求只发起一次外部查询。
- 缓存最多 64 项，最多 4 个外部请求并行；单次 HTTPS 超时 5 秒，响应最多 16 KiB。HTTP 处理线程不等待外部服务，状态和按键接口可以继续响应。
- `locating`：尚在定位；`loading`：已定位，正在首次查询天气；`ready`：有有效天气；`failed`：没有可用天气；`stale`：保留的天气已过期、刷新失败或定位已过期。
- 首次失败不会生成假温度。后续天气查询失败保留该城市最后一次成功数据，标记 `stale`。切换到新城市时先返回新城市的等待状态，不挪用旧城市的天气。
- 跨过预报当地日期，或当前天气数据超过 1 小时，结果也标记过期。当地日期使用供应商返回的 UTC 偏移计算，无需安装时区数据库；偏移会随下次成功查询更新。
- 天气页显示供应商的 `observed_at`（当地数据时间），不是后端刚发起请求的时间。过期时仍显示原日期；表盘以 `*` 标记旧数据，详情页以 `stale` 标记。
- 缓存仅在内存中，后端或固件重启后重新查询，没有磁盘/NVS 持久化。

## 固件边界

`Application` 持有 `WeatherService`，注入 `WeatherApp` 和 `SystemUi`；`network/weather_client.*` 只处理 HTTP 和协议。城市与天气共用原有后台任务，所有请求、JSON 校验、日志均在 LVGL 锁外执行，发布和页面通知在锁内完成。隐藏应用重新进入时读取最新快照，刷新不唤醒息屏页面。天气文本相同时不重复设置标签。

等待定位/首次天气时每 5 秒向项目后端轮询，其他状态每 60 秒轮询；这不是每分钟请求外部天气服务，外部请求仍受后端 15 分钟缓存约束。无可用链路时有限等待并标记失败/旧数据，约 5 秒重查链路；成功后的网络断开在下一轮检查时识别。

天气接口复用 `CONFIG_AIWATCH_BACKEND_URL` 的协议、主机和端口，路径固定为 `/api/v1/weather/current`。继续沿用现有开发 HTTP 配置，部署时与其他后端接口一起配置认证和 HTTPS。没有修改按键、导航或息屏规则。

旧 `/api/v1/watch/state` 中的 `weather` 和 `temperature_c` 为兼容协议保留，默认返回 `Unavailable` 和 `-128`，不再生成模拟天气。新固件的天气显示统一读取 `WeatherService`。Python 宿主预览不查询真实天气，缺省显示不可用；状态 fixture 仍可覆盖其演示字段。心率、步数、电量等仍是原有模拟数据。

## 本地运行

```powershell
python backend/server.py --host 0.0.0.0 --port 8080 --location-dev-egress
Invoke-RestMethod http://127.0.0.1:8080/api/v1/weather/current |
    ConvertTo-Json -Depth 6
```

首次请求通常返回定位/加载状态，几秒后重新请求。已有旧后端需要先重启。云端直接接收公网设备请求时不要启用 `--location-dev-egress`；可信反向代理解析尚未实现。

成功结果示例（仅为字段说明）：

```json
{
  "ok": true,
  "data": {
    "city": "Ningbo",
    "region": "Zhejiang Sheng",
    "country_code": "CN",
    "source": "dev_public_egress",
    "provider": "open-meteo",
    "temperature_c": 6.4,
    "humidity_pct": 53.0,
    "has_humidity": true,
    "feels_like_c": 1.5,
    "has_feels_like": true,
    "wind_speed_ms": 4.67,
    "has_wind": true,
    "low_c": 3.4,
    "high_c": 9.7,
    "weather_code": 1,
    "condition": "Clear",
    "observed_at": "2026-12-25T17:45",
    "forecast_date": "2026-12-25",
    "timezone": "Asia/Shanghai",
    "utc_offset_seconds": 28800,
    "updated_at": "2026-12-25T09:45:28+00:00",
    "has_data": true,
    "refreshing": false,
    "status": "ready",
    "error": ""
  }
}
```

HTTP 200、`ok=true` 表示请求被正确处理，天气是否可用以 `status`/`has_data` 为准。无数据时不返回温度字段。

## 验证

```powershell
python -m unittest discover -s tools -p 'test_*.py' -v
python tools/smoke_test.py
. .\scripts\activate-esp-idf.ps1
python tools/verify_firmware.py --expect-city Ningbo --expect-weather
# 同时要求后端和固件均获得三项有效的新指标：
python tools/verify_firmware.py --expect-city Ningbo --expect-weather-extras
```

`--expect-city` 应替换为当前网络实际定位城市，也可以省略；`--expect-weather` 要求正在运行的后端能够连接真实定位与天气服务。`--expect-weather-extras` 包含天气断言，额外校验后端指标范围和固件 `extras=111` 日志，三个标记依次为湿度/体感/风速。离线单测通过 fake provider 覆盖并发去重、缓存失效与重试、首次失败、旧数据保留、城市切换、过期日期/天气时间、响应校验、容量限制、HTTP 隔离，以及新指标缺失/错误单位/越界/零值/布尔值/非有限数和新样本清除旧指标。实际 QEMU 回归还检查四个应用及原有导航、语音、息屏与生命周期规则；截图在 `artifacts/framework-weather.png`。

实体屏幕、真实 Wi-Fi 网络和实际按键/触摸仍需在手表上验收，构建通过不等于已完成真机运行验证。

## 首版天气验证结果（2026-12-25）

- 真实定位与天气 HTTPS 查询、本地后端天气接口均成功。开发出口城市为 Ningbo，数据当地时间为 `2026-12-25T17:30`，晴、6.6°C，最低 3.4°C、最高 9.7°C。这是当次返回值，不是固件默认值。
- 13 项定位/天气离线及本地 HTTP 测试通过，日志为 `artifacts/weather-tests.log`；原有冒烟测试返回 `SMOKE_TEST_OK`。
- QEMU 和真机配置均构建通过，日志分别为 `artifacts/weather-qemu-build.log`、`artifacts/weather-hardware-build.log`。没有烧录实体手表。
- 实际 Espressif QEMU 中天气页面和表盘均显示真实天气；完整回归返回 `FRAMEWORK_QEMU_VERIFY_OK` 和 `WEATHER_QEMU_VERIFY_OK`。固件无崩溃、断言、栈保护或 LVGL 锁超时；运行时记录的最低内部空闲堆为 156,204 字节。

当前截图：[天气应用](../artifacts/framework-weather.png)、[唤醒后的表盘](../artifacts/framework-sleep-home-watch.png)，会被最新回归覆盖。首版完整回归日志为 `artifacts/weather-qemu-verify.log`；`artifacts/framework-qemu-runtime.log` 保留最近一次固件串口日志。本机 8080 后端已启用开发出口定位并保留运行；验证用 QEMU 进程在回归结束后退出。

## 湿度、体感温度和风速扩展验收（2026-12-25）

- 真实 HTTPS 与本地后端均返回三个有效指标：Ningbo、当地数据时间 `2026-12-25T17:45`，湿度 53%、体感温度 1.5°C、风速 4.67 m/s。天气页按一位小数显示风速为 4.7 m/s，数值不是固件写死的默认值。
- 16 项定位/天气测试、原有冒烟测试通过；单测日志为 `artifacts/weather-extras-tests.log`。缺失、错误单位和非法值测试验证各项独立失效，零值与边界值可用，新样本不沿用旧样本缺失项。
- QEMU 与真机配置构建通过，日志为 `artifacts/weather-extras-qemu-build.log`、`artifacts/weather-extras-hardware-build.log`；未烧录真机。
- 实际 QEMU 日志含 `extras=111 humidity=53 feels_like=1.5 wind=4.7`，已查看 240×240 [页面截图](../artifacts/framework-weather.png)，三项指标、城市和页脚排版正常。完整回归返回 `FRAMEWORK_QEMU_VERIFY_OK`、`WEATHER_QEMU_VERIFY_OK`、`WEATHER_EXTRAS_QEMU_VERIFY_OK`，原有导航、语音与息屏规则通过。

扩展回归日志为 `artifacts/weather-extras-qemu-verify.log`，本次运行最低内部空闲堆为 155,728 字节。QEMU 验证结束后退出，本地后端保持运行。
