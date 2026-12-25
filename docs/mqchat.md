# MQChat

目标是让 ESP32-S3 手表拥有独立的 MQChat 身份，并与现有 Android 客户端互通。
实现通信、存储和手表应用页面。Android 工程保持只读。
实现和验证以项目内置 ESP-IDF v6.1.1 为准。

## 模块

| 模块 | 职责 |
| --- | --- |
| `main/framework/services/mqchat_service.hpp` | 与 UI 无关的服务接口、可跨任务复制的快照、异步命令 |
| `main/network/mqchat/protocol.*` | 兼容 `PeerProtocol.java` 的主题、二进制信封、身份和消息加密 |
| `main/network/mqchat/transport.*` | 乐鑫官方 ESP-MQTT、MQTT 3.1.1/QoS 1、TLS 验证和分片组包 |
| `main/network/mqchat/session.*` | 后台会话任务、好友申请/接受/拒绝、重连订阅、消息和回执 |
| `main/storage/mqchat/store.*` | 独立 NVS 分区中的版本化身份和联系人记录 |
| `main/apps/mqchat/` | LVGL 页面、内部导航、好友码输入和快捷回复，只依赖服务接口 |
| `main/network/mqchat/probe.cpp` | 仅在专用测试配置中编译的互通探针 |

`Application` 持有 `Session` 和 `MqChatApp`，MQChat 页面只依赖 `MqChatService&`。
服务不访问 LVGL，也不包含应用页面；快照通过服务自己的互斥锁复制，网络回调只投递事件。
网络、RSA、存储写入全部在 MQChat 后台任务中执行。

## 协议兼容

沿用 Android 项目的 `mqchat/p2p/v2/` 主题结构、UUID、13 位展示码、`MQP2` 信封、
大端整数和 Java `DataOutputStream.writeUTF()` 的 modified UTF-8。
签名沿用 SHA256withRSA/PKCS#1 v1.5；聊天正文沿用 RSA-2048 OAEP SHA-256/MGF1 SHA-256
包装 AES-128 密钥，再使用 12 字节 nonce 和 128 位标签的 AES-GCM。
这些操作使用 SDK 内的 Mbed TLS/PSA 实现。

每个联系人首次记录的公钥被固定，收到同 UUID、不同公钥的消息不会更新联系人。
接收消息前验证签名、收件人、对应主题和好友状态；聊天不接受 retained 数据。
单信封最多 16384 字节，正文最多 2000 个 Unicode 码点（最多 8000 个 UTF-8 字节）。
接收资料中的头像字段受长度限制，但本阶段不显示或保存头像。

## 持久化与资源边界

分区表新增 `mqchat` NVS 分区，偏移 `0x210000`、大小 256 KiB，位于原 2 MiB 应用分区之后。
初始化或读取错误不会自动清空这个分区；身份错误会停止会话，避免静默生成另一个身份。
首次启动生成 RSA 身份，此后从分区恢复。当前存储不新增静态数据加密；消息端到端加密不等于
设备上的身份私钥和接收文本已经加密存储，量产需结合设备存储保护另行设计。

当前最多 4 个联系人（包括申请中和已拒绝记录，尚无删除联系人入口），每人最多一条尚未收到送达回执的出站聊天。
满额时新发送操作失败，不覆盖未送达的数据。每个联系人持久保存最近一条入站文本及
8 个消息 ID，用于有界重复消息去重。
待发消息、好友控制消息和回执随联系人记录原子更新，保存成功后才发送。

第二阶段新增独立 `mqhistory` NVS 分区，偏移 `0x250000`、大小 512 KiB，不移动原身份分区。
每位联系人保存最近 8 条完整收发消息，最早记录循环淘汰；没有无限历史或云端恢复功能。
单条原文仍受 2000 码点/8000 UTF-8 字节限制。界面一次请求一条消息，按最多 512 字节的
UTF-8 完整字符分段展示，可通过上段/下段读取全文。历史写入在后台执行；界面不直接读取 NVS。
历史与待发联系人记录位于不同分区，跨分区写入不构成原子事务。接收先保存历史、再保存
去重 ID/回执，崩溃重试按消息 ID 幂等追加。发送先保存历史、再保存待发队列；如果中途失败，
历史显示“未入队，请重发”，不伪装成已送达。待发队列决定等待/服务器确认状态。
第一阶段已有的身份、好友、待发数据保持兼容；升级前的历史没有凭空补全。

MQTT PUBACK 只标记“Broker 已确认”，不会删除待发送聊天；只有验证通过的对方
`DELIVERED` 回执才能清理对应待发送内容。断线和固件重启后恢复待发送记录，
重连会重新订阅 inbox、好友状态与聊天主题。没有送达回执的聊天周期重试。
重复收到聊天时仍回送回执，在去重窗口内不重复计入收到的消息数量。

事件队列、命令队列、MQTT outbox、分片组包均有容量上限。队列溢出会记录错误并停止
会话处理，当前不承诺恶意持续流量下自动恢复。后续扩容应先测量堆内存和栈余量。
收发大消息前还会检查堆余量；余量不足的发送操作失败，入站消息暂不处理且不生成送达回执。

## 配置与服务调用

默认 `CONFIG_AIWATCH_MQCHAT_ENABLE` 关闭，因此原来的表盘、天气和 QEMU 启动方式不变。
启用时设置明确的 `CONFIG_AIWATCH_MQCHAT_BROKER_URI="mqtts://<host>:<port>"`。
普通构建使用系统 CA 证书包，检查服务端证书及主机名；不支持退回明文 MQTT。
首次连接前需要系统 UTC 有效，尚未校时时启动 SNTP 并等待；同步不可达时不会绕过证书检查。

`snapshot()` 返回副本；`addFriend(code_or_uuid)`、`accept(uuid)`、`decline(uuid)`、
`send(uuid, utf8)` 只投递后台命令。返回 `true` 表示命令入队，不表示已持久化或已送达。
第一阶段命令结果通过快照和串口日志观察，后续 UI 阶段再提供逐条操作结果。
展示码使用大写；UUID 使用标准小写带连字符格式。

## 本地互通验证

测试不接触真实 Android 数据库，也不连接公共 Broker。测试身份、私钥、证书和 JVM
编译结果只生成到被忽略的 `.tmp/mqchat/`，不得随普通固件发布。
宿主测试使用 Android 工程的原始 `PeerProtocol.java`、`PeerMqtt.java` 和 `MqttClient.java`；
只为宿主编译提供不处理头像的 Android 类型桩。它验证协议与 MQTT 客户端互通，
不代表已经在 Android 实机上运行了 UI/SQLite/`PeerSession`。

准备测试文件与独立构建配置：

```powershell
. .\scripts\activate-esp-idf.ps1
python tools/test_mqchat.py prepare --android-project D:\AndroidStudioProjects\MQChat
idf.py -B build-mqchat "-DSDKCONFIG=$PWD/build-mqchat/sdkconfig" build
python tools/test_mqchat.py verify
```

可通过 `--jdk` 指定 JDK 根目录，默认使用本机 Android Studio 的 JBR。
`prepare` 会重建测试身份和覆盖专用 `build-mqchat/sdkconfig`，应在测试构建前运行，
不能在构建与验证之间再次生成测试向量。

测试 Broker 只监听本机 `127.0.0.1:18883`，通过 QEMU `10.0.2.2` 访问。
使用本地 CA 签名证书并执行 TLS 证书验证，没有关闭主机名或证书检查。
探针仅为测试设置系统时间，并在自己的构建中嵌入测试 CA 和身份向量。

验收包含 Java 生成信封的 C++ 验证/解密、相同字段重新编码后的逐字节一致性、
损坏签名拒绝、添加好友、双向中文与 emoji 私聊、送达回执及重复消息去重。
Java 回复的明文长 1525 字节，对应加密信封超过 1 KiB MQTT 接收缓冲区，验证分片重组后全文一致。
宿主先阻止 Java 端发出送达回执，确认 PUBACK 没有清除手表待发消息，再通过
QEMU `system_reset` 重启固件，检查身份保持和待发消息恢复，最后放行回执。
随后退出并重新启动 QEMU，使用 `--preserve-mqchat` 再验证身份保持和收发。

普通 QEMU 启动器每次重新合并 Flash，默认不保留数据。需要跨进程保留 MQChat 身份时使用：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1 -BuildDir build-mqchat -Graphics -PreserveMqchat
```

该选项保留 MQChat 身份分区和已存在的历史分区，并检查对应新旧分区布局一致；不一致时停止。
从第一阶段首次升级时允许新增历史分区，保留原身份。默认不带此选项仍会重新合并 Flash。
测试构建仍会自动发送探针消息，日常使用应另建关闭 `AIWATCH_MQCHAT_PROBE` 的配置。

日志位于 `artifacts/mqchat-java-interop.log`、`artifacts/mqchat-qemu-interop.log`。
成功标记为 `JAVA_PROTOCOL_VECTORS_OK`、`MQCHAT_INTEROP_OK`、`MQCHAT_QEMU_VERIFY_OK`。
探针同时记录堆空闲量、历史最小堆和探针任务栈余量；真机的 TLS、耗时、存储和功耗仍需验证。

### 第一阶段验证结果（2026-12-25）

真实 QEMU 与一个本机 Java 测试联系人互通通过，成功标记为 `MQCHAT_QEMU_VERIFY_OK`。
验证了签名/编码、TLS、好友申请与接受、中文/emoji、分片、重复去重、PUBACK 与送达的区别、
重启时待发恢复，以及新 QEMU 进程中的身份、接收记录保留和再次收发。
重连队列已按四个联系人可能产生的 SUBACK/PUBACK 事件突发预留容量。

本次跨进程收发测试最低空闲堆为 55104 字节，MQChat 工作任务栈最低余量为 7372 字节。
这些数字包含测试探针的额外开销，不是四联系人满额或最大消息压力测试结果。
首次 RSA 身份生成在不同测试运行中约耗时 11–50 秒，保留身份后无需重新生成。

专用 MQChat 探针、普通 QEMU 和真机默认配置均已编译通过。后两者保持 MQChat 默认关闭；
真机没有刷写，也尚未验证实际设备上的聊天通信。专用 QEMU 的表盘 framebuffer 已检查。

## 手表应用与交互

启用 MQChat 后，应用列表显示 `MQCHAT`（稳定 ID 为 5）。首页分为消息、联系人、我的。
消息/联系人选择好友后可查看申请状态、接受/拒绝申请，以及进入聊天；添加好友使用 13 位
大写好友码。我的页面显示只读昵称、好友码和连接状态。首次生成身份可能需要数十秒。
聊天页每次展示一条完整记录的一个文字分段；更早/更新切换记录，上段/下段读取长消息。
聊天页的“写消息”进入自由文字草稿页，支持中文、英文、数字、表情和换行；本阶段每条最多
512 字节 UTF-8（约 170 个常用汉字），超限拒绝，不截断。QEMU 通过网页输入并同步草稿，
核对手表显示的内容后再发送。屏幕输入框支持展示和滚动，尚无屏幕键盘、中文输入法、录音或语音识别。
原有四条快捷回复仍可通过开发面板使用。
消息状态区分等待发送/重试、服务器接收、对方已送达；命令入队仅表示待处理，最终结果由
底部状态栏反馈。每位好友有未送达消息时暂时不能再发，保护持久化待发数据。

Back 短按：写消息/回复列表→聊天→好友详情→联系人；添加好友→联系人；首页返回系统应用列表。
Back 长按不由 MQChat 消费，交给系统回表盘。Home 返回应用列表；Voice 沿用全局语音页，
短按 Back 可恢复 MQChat 子页面。好友码和各好友的消息草稿在取消、Back、Home/Voice 临时离开期间保留。
消息草稿仅保存在运行内存中，尚不跨重启保存。发送入队后仍保留草稿，后台确认历史与待发消息均写入
NVS 后才清空已提交的原草稿；发送失败或后续编辑过的草稿不会被清空。对方送达回执仍独立显示。
后台消息不切换页面、不唤醒屏幕。息屏下调试命令无效，先用 Home/Voice 按约定唤醒。
详细系统规则见 [交互约定](interaction-spec.md)。

界面固定用字由 `fonts/mqchat_font.cpp` 中的 16px 小字库覆盖，回退到 LVGL 自带 CJK 字库。
补充字形来自 ZCOOL XiaoWei（Fontsource 5.3.1，SIL OFL 1.1），许可证随源码保留；
由 `tools/generate_mqchat_font.py` 和 `lv_font_conv@1.5.3` 生成，普通构建无需 Node 或下载字体。
没有全量中文/emoji 字库；缺字显示占位符，存储和传输不改写原文。

## 普通 MQChat QEMU 构建

互通探针构建会自动发送测试消息，不作为日常使用固件。创建关闭探针的独立目录：

```powershell
. .\scripts\activate-esp-idf.ps1
idf.py -B build-mqchat-app "-DSDKCONFIG=$PWD/build-mqchat-app/sdkconfig" "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.qemu.defaults;sdkconfig.mqchat.defaults" menuconfig
# 在 AIWatch configuration 中设置实际 MQTT TLS Broker URI，然后保存。
idf.py -B build-mqchat-app "-DSDKCONFIG=$PWD/build-mqchat-app/sdkconfig" build
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\run-qemu.ps1 -BuildDir build-mqchat-app -Graphics -PreserveMqchat
```

真实设备选择硬件配置而不是 `sdkconfig.qemu.defaults`，并配置 Wi-Fi、屏幕、触摸及 Broker；
首次升级还需写入包含 `mqhistory` 的新分区表，不能只运行 `app-flash`；已有身份数据应先备份。
本次不自动刷写真实设备。

## QEMU 调试面板

运行更新后的 `backend/server.py`，浏览器打开 `/panel`。先 Home 唤醒，再打开 MQChat。
面板提供消息/联系人/我的、好友选择、申请处理、历史翻页、文字分段和快捷回复操作。
处理好友申请时先点“联系人”，再点对应的“好友 1～4”核对申请人详情，最后点“接受申请”或“拒绝申请”。
未选择联系人时会进入联系人页，并提示先选择申请人；所选联系人没有待处理申请时会明确提示，不会发送接受或拒绝指令。
添加好友时先进入添加页面，再填写并“填入”好友码，最后发送申请。
自由文字发送：联系人→好友 1～4→查看聊天→写消息；在网页“消息内容”输入文字并点“同步草稿到手表”，
核对手表上的收件人和内容，再点网页“发送消息”或真机触摸“发送”。同步草稿不会自动发送，网页显示入队
仅表示后端接受操作，实际结果以手表为准；息屏时先 Home 唤醒并重新打开 MQChat。
`compose`、`draft:<UTF-8 文本>`、`send_message`、`cancel_message` 均沿用前台输入队列；
大草稿按响应字节数分页，确保输入轮询不超过固件的 4096 字节缓冲区。
QEMU 窗口本身仍没有鼠标触摸输入；真机页面使用已配置的触摸驱动。

面板通过现有输入队列投递 `app_command`，不是直接调用通信服务；只有 MQChat 位于前台
且屏幕亮起时才处理。调试接口沿用现有开发后端的使用范围。示例：

```json
{"action":"app_command","phase":"short","app":"mqchat","command":"contacts"}
```

命令包括 `messages/contacts/me/add/back`、`peer0` 到 `peer3`、`code:<好友码>`、
`submit/accept/decline/chat/replies`、`reply0` 到 `reply3`、`older/newer/prev/next`，以及
`scroll_up/scroll_down`（滚动当前文字段；真机用触摸滚动）。
好友编号对应当前联系人列表顺序，不等同于 UUID。输入轮询每批最多 8 条，游标仅推进到
实际返回事件，防止面板操作积压时超出固件 HTTP 接收上限。

## 第二阶段验证结果（2026-12-25）

最终 MQChat QEMU 构建通过，镜像 1155392 字节，仍位于原 2 MiB 应用分区。
默认 QEMU 和默认真机配置（两者均关闭 MQChat）也编译通过，没有刷写真实设备。
`artifacts/mqchat-ui-verify.log` 中成功标记为 `MQCHAT_QEMU_VERIFY_OK`，包含
`history_chunks=ok quick_reply=ok ui_smoke=ok`。

除第一阶段通信验收外，还验证了 1525 字节回复的持久化全文、UTF-8 分段连续性、
下段后上段准确返回原起点、两个中文快捷回复、历史 8 条循环上限，以及整个 QEMU
进程退出后身份、历史和收发继续有效。Java 测试端保留原回复信封并定时重试，直到
收到手表送达回执，覆盖 QEMU 丢帧/重连或固件因堆不足而暂缓接收的情况。

UI 探针通过固件输入队列覆盖消息/联系人/我的、好友码输入、好友详情、聊天、快捷回复、
正文滚动及 Home/Back/Voice/息屏路径；保存并检查了六种页面的 framebuffer。
最终聊天截图为 `artifacts/mqchat-chat-final.png`，页面截图为 `artifacts/mqchat-page-*.png`。
这是队列驱动的 QEMU 页面回归，不是浏览器自动化或真实触摸验证。
开发面板命令校验和输入积压分页另由 `python tools/test_mqchat_panel.py` 检查。
原天气/定位 16 项测试、后端预览 smoke test、Python 语法与 Git whitespace 检查通过。

本轮最低空闲堆 26736 字节，MQChat 工作任务最低栈余量 6352 字节，测试探针最低栈余量
2496 字节。测试包含额外的 12 KiB 探针任务，仅使用一个联系人和小消息/1525 字节回复；
不能推算为四联系人、最大消息或真机 Wi-Fi 的资源保证。测试过程中出现过 QEMU 丢帧、
重连和暂缓接收，最终通过应用回执及重试完成收发；没有关闭 TLS 或绕过资源保护。

## 自由文字输入验收（2026-12-25）

`build-qemu` 日常固件已启用 MQChat，关闭探针，配置为经用户确认的
`mqtts://broker.emqx.io:8883`。日常启动继续使用原目录，并建议保留聊天数据：

```powershell
.\scripts\run-qemu.ps1 -BuildDir build-qemu -Graphics -PreserveMqchat
```

日常固件镜像 1148080 字节，专用测试固件 1158320 字节，均构建通过。
`artifacts/mqchat-free-text-verify.log` 的 `MQCHAT_QEMU_VERIFY_OK` 包含
`free_text=ok draft_lifecycle=ok`：Java 测试联系人完整解密中文、英文、引号、表情和换行，
手表持久化历史及送达状态一致；取消、Home、Voice 后草稿保留，保存成功后草稿清空，
QEMU 软复位及跨进程重启回归通过。该测试使用本机 Java 测试联系人，不等于真实 Android UI 验收。
扩展后的探针使用 16 KiB 栈，测试最低栈余量 3712 字节，最低空闲堆 17252 字节；仍仅覆盖一个联系人，
不作为四联系人或最大协议消息的资源保证。日常构建不包含该探针任务。

更新后的网页响应已实际检查，自由输入相关 4 项面板测试和 JavaScript 语法检查通过。
日常 QEMU 中另验证了 512 字节远程草稿、取消/Home 保留、空消息拒绝及中文多行显示；
没有向手机联系人发送测试消息。示例截图为 `artifacts/mqchat-free-text-compose.png`。
长草稿在 QEMU 中排版可能需要数秒，同步后应等手表显示完整内容再发送。
