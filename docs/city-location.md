# IP 城市定位

当前实现通过网络出口 IP 推测城市。Weather 和表盘已接入 [天气查询](weather-query.md)，天气接口使用定位得到的近似经纬度。城市定位仍有独立接口和缓存；经纬度仅保留在后端，公开城市接口不返回坐标。

## 数据链路

```text
手表后台定位任务
  → 项目后端 /api/v1/location/city
  → 后端异步查询 ipwho.is，缓存结果
  → 固件 LocationService
  → 后端天气服务使用经纬度查询天气，Weather 页面显示天气所属城市
```

后端采用 [ipwho.is HTTPS 接口](https://ipwhois.io/documentation)，无需 API 密钥。接口额度、可用性和服务条款以服务商当前公布为准；服务商替换入口为 `backend/location.py` 中的 provider，固件不依赖其原始 JSON 格式。当前使用英文城市/地区名称，适配固件现有字体。

IP 定位反映上网出口，可能受 VPN、代理、运营商网络影响，不能保证城市与设备实际位置一致。界面明确显示 `IP location`，不将它当作 GPS 定位。

## 开发与部署模式

默认模式使用请求连接的来源公网 IP。不会采信任意客户端发送的 `X-Forwarded-For` 或其他转发头，也没有接受任意 IP 查询的公开参数。若来源是内网/回环地址，返回 `non_public_client`，不会默认为云服务器自身定位。

本地 QEMU 的请求通过电脑到达后端，来源通常为回环/内网地址。因此开发时显式开启：

```powershell
python backend/server.py --host 0.0.0.0 --port 8080 --location-dev-egress
```

已有后端进程需要重启才能加载新接口和选项。`--location-dev-egress` 允许内网/回环客户端使用后端电脑的公网出口查询，结果标记为 `dev_public_egress`；公网请求仍按其来源 IP 查询。电脑与实际手表不在同一上网网络时，这个开发结果不能代表手表城市。

云端部署不要启用此开发选项。当前支持公网客户端直接连接；如果通过反向代理部署，需要另行配置可信代理的真实客户端 IP 解析，不能直接将所有转发头当作可信来源。当前版本尚未实现这部分。

固件的城市接口复用 `CONFIG_AIWATCH_BACKEND_URL` 的协议、主机和端口，路径固定为 `/api/v1/location/city`。例如原状态接口为 `http://10.0.2.2:8080/api/v1/watch/state`，定位接口就是 `http://10.0.2.2:8080/api/v1/location/city`。沿用现有本地 HTTP 传输配置；生产环境后端认证和固件 HTTPS 证书校验需要在部署阶段统一配置，本次不新增该能力。

## 接口与状态

请求：`GET /api/v1/location/city`。HTTP 200 和 `ok=true` 表示后端成功处理请求，实际定位是否成功以 `data.status` 和 `data.has_data` 为准。

成功响应示例（城市仅作字段示意）：

```json
{
  "ok": true,
  "data": {
    "city": "Shanghai",
    "region": "Shanghai",
    "country_code": "CN",
    "updated_at": "2026-12-25T08:00:00+00:00",
    "status": "ready",
    "has_data": true,
    "stale": false,
    "refreshing": false,
    "source": "dev_public_egress",
    "provider": "ipwho.is",
    "error": ""
  }
}
```

| 状态 | 接口含义 |
| --- | --- |
| `locating` | 首次异步查询中，没有历史结果 |
| `ready` | 已获取有效城市、地区、国家代码和 UTC 更新时间 |
| `failed` | 没有有效城市且查询失败/来源不可定位，后台继续按间隔尝试 |
| `stale` | 有历史城市，但已过期或刷新失败，保留城市 |

`source=client_ip` 表示定位请求来源公网 IP，`dev_public_egress` 表示显式开发模式下定位后端电脑出口。响应不返回公网 IP。无城市、服务商返回错误或响应格式不合法，都不会发布伪造城市或替换成功缓存。

## 缓存、并发与生命周期

- 后端成功结果默认缓存六小时；过期后的首次请求触发异步刷新，并立即返回旧结果及过期标记。
- 失败默认等待至少 60 秒再尝试；同一目标同时只发起一次查询，上游超时为 5 秒。定位 HTTP 接口不等待外部服务，避免影响状态接口、虚拟按键或其他请求。
- 后端最多保留 64 项缓存，同时最多执行四次上游查询；开发出口共用一项缓存。上述参数由 `LocationService` 构造参数集中管理。
- 固件使用独立后台任务，城市和天气共用该任务；单次请求后端超时 3 秒。定位/天气查询中每 5 秒检查一次，其他状态每 60 秒检查一次。网络出口变化会在后续检查中根据新来源查询，不会实时跟踪移动。
- 后端和固件都在内存中保留上次成功城市，重启后重新定位；本次未增加磁盘/NVS 持久化。
- 网络请求和 JSON 解析在 LVGL 锁外进行；结果在锁内发布给共享服务，再通知当前活跃应用。Weather 页面读取天气快照中的城市，隐藏页面再次进入时读取最新快照。
- 定位更新不跳转页面、不唤醒息屏。Home/Back/Voice 规则保持 [交互约定](interaction-spec.md)。

## 代码位置

| 文件 | 职责 |
| --- | --- |
| `backend/location.py` | HTTPS 服务商适配、来源选择、异步缓存与重试 |
| `backend/server.py` | 城市接口与开发模式开关 |
| `main/framework/model/location.hpp` | 固件城市快照及状态 |
| `main/framework/services/location_service.*` | 共享 UI 状态、失败保留 |
| `main/network/location_client.*` | 请求和严格解析项目后端接口 |
| `main/application.*` | 组装依赖，运行后台定位任务并通知前台 |
| `main/apps/weather/` | 显示天气所属城市、温度等，不发起网络请求 |

## 验证

无需外网的定位测试，使用注入的假服务商，不消耗真实接口额度：

```powershell
python tools/test_location.py
python tools/smoke_test.py
```

覆盖异步单次查询、缓存命中、过期失败保留与恢复、首次失败、开发开关、伪造转发头无效、响应校验、并发和容量限制，以及定位等待期间状态接口仍可响应。

构建后运行真实 QEMU 完整交互回归，启动后端时按上述命令开启开发定位：

```powershell
. .\scripts\activate-esp-idf.ps1
python tools/verify_firmware.py
```

如果还需要断言固件获得了某个实际城市，可传 `--expect-city`，例如 `python tools/verify_firmware.py --expect-city Ningbo`。应先通过城市接口确认本次实际返回的英文名称；此参数不是设置或伪造城市。成功后的 Weather 截图位于 `artifacts/framework-weather.png`。

固件仅在定位状态或城市变化时输出 `aiwatch.location` 摘要，状态数字 `0/1/2/3` 分别为查询中/成功/失败/过期。真实接口不可用时，应显示失败或历史城市，不能将离线测试通过表述为成功获取实际位置。

## 本次验证结果

最初城市定位验收时，真实 HTTPS 查询及本地开发接口均返回 `Ningbo / Zhejiang Sheng / CN`，来源为 `dev_public_egress`，代表本机网络出口的估算城市。真实 QEMU 中日志出现 `aiwatch.location: status=1 city=Ningbo`。当前 [Weather 页面](../artifacts/framework-weather.png) 已进一步显示真实天气和数据当地时间，见 [天气查询](weather-query.md)。

六项离线/本地 HTTP 定位测试、原有 `SMOKE_TEST_OK` 冒烟测试、带 `--expect-city Ningbo` 的完整 `FRAMEWORK_QEMU_VERIFY_OK` 回归均通过。QEMU 与真机配置均编译通过；实体手表尚未测试。测试时固件历史最低内部空闲堆为 153,344 字节，无崩溃、断言或显示锁超时。

原城市定位交互回归日志为 `artifacts/location-qemu-verify.log`；`artifacts/framework-qemu-runtime.log` 和页面截图会被后续回归覆盖。本机 8080 开发后端已重新启动并开启 `--location-dev-egress`，保留供后续 QEMU 操作。
