# XX PRO · ESP-IDF / NimBLE 原生版

固件源码为 C，板上无需 MicroPython。构建和串口工具仍使用 ESP-IDF 自带的 Python 环境。目标为单块 ESP32-S3 或 ESP32-C3，不使用 PSRAM。旧版程序保存在项目根目录的 legacy-v2，实测日志保存在 results。

## 先验证广播

使用 ESP-IDF 5.5.2 环境，在 native 目录执行以下命令。每种模式与芯片各自使用独立的 sdkconfig 和输出目录。

```powershell
.\build.cmd esp32s3 radio
.\build.cmd esp32s3 bridge
.\build.cmd esp32c3 radio
.\build.cmd esp32c3 bridge
```

项目根目录 Build-Native.cmd 只构建两款芯片的桥接版。构建不会写入设备。若使用 ESP Clang，需在 ESP-IDF 终端配置对应的 Clang 和 GNU 工具目录，并在首次构建前设置 IDF_TOOLCHAIN=clang。IDF 默认使用 GCC。

首次烧录会覆盖原 MicroPython 固件和分区表。不要把 S3 和 C3 的镜像混用。以下仅为已知 16 MB S3 在 COM11 的示例。

```powershell
.\build.cmd esp32s3 radio flash COM11
```

radio 仅启动两个广播。不连接真机，不发送虚假运动数据，拒绝控制写入。用 nRF Connect 检查两个设备地址不同，分别保持连接，再交换连接顺序。记录 ADV、LINK、DISCONNECT 日志。控制端也要在 radio 模式拒绝写入。若出现配置失败或两设备无法同时连接，请保留错误码。此阶段不涉及实际阻力。

## 桥接模式

在确认双连接之后，使用 bridge 构建及烧录。上电后自动扫描 Think XX01-1004014，发现 FTMS 和对应 CCCD，读取真实能力和功率范围。收到原车 44 00 开头的 8 字节数据后才启动两个广播。

| 广播名 | 端点 | 能力 |
|---|---|---|
| Think XX01-1004014 | 0 | 只读，拒绝控制写入，目标能力为零 |
| XXPRO-CTRL | 1 | 申请控制权后可转发训练指令 |

两个端点共享 GATT 服务表。控制点可能在只读端可见，写入会被拒绝。端点权限由本地广播实例区分，不能识别手机 App 身份。先关闭其他自动连接软件，指定 MyWhoosh 连接 XXPRO-CTRL。任何连接到此端点的客户端都有机会申请控制权。两端均提供 FTMS，不声明并未实现的 CPS、CSC 或私有服务。智骑识别和双应用共存待验收。

- 先在空载时核对两个连接的日志，再低负荷测试实际训练。保留 V2.4 的 500 W 和 ±3% 指令过滤，超限会拒绝，旧目标可能保持。
- 控制请求按序处理，最多缓存 8 条，合并相邻的重复 ERG 或 SIM 请求。超时后断开，重新扫描；这不保证真机会自动清除上一目标。控制端带控制权断开时会一并重建真机和只读链路。
- 真机断流 5 秒后尝试断开重连，期间不会重复发送旧数据。测试中先停止训练和踩踏再退出。不要把断开连接当作阻力复位。
- 日志中 speed100 除以 100 得 km/h，rpm2 除以 2 得踏频。TRAINER REPLY 是真机回复，不等于实测阻力。
- 本版尚未迁移 Windows 分阶段测试、ZIP 报告和管理页面。可使用串口监视器保存日志。

## 控制策略测试

使用带标准库的本机 C 编译器，在 native 目录执行 `cc -std=c11 -Imain main/control.c tests/policy_test.c -o policy-test` 后运行生成的程序。覆盖名称筛选、未授权请求、只读限制、功率和坡度边界、异常长度、能力检查。协议栈和硬件需另做实机测试。


## 本次交付的预编译固件

使用 ESP-IDF 5.5.2、ESP Clang 19.1.2 构建。S3 和 C3 的 radio、bridge 镜像已按型号和用途分目录。每组均包括 bootloader.bin、partition-table.bin 与 xxpro_native.bin，对应偏移 0x0、0x8000、0x10000。采用 DIO、80 MHz、4 MB 分区配置，S3 N16R8 只使用低 4 MB。C3 到货后先核对实际 Flash 容量和板型。不要将单个应用镜像写入 0x0。

当前电脑可以从项目根目录运行 .\native\Flash-S3.cmd，默认写入 radio，传入 bridge 参数才选桥接版。该脚本仅适用原 COM11 开发板，调用本机 esptool 5 和串口工具。脚本校验板卡身份后只确认一次，直接写入，不再自动备份。请保留已有备份。写入后如未看到串口启动信息，可按一次板上的 RESET 键。脚本及硬件行为尚未上板验收。
## 桥接版串口摘要 v1

运行 .\native\Flash-S3.cmd bridge 写入 S3。串口 115200。启动标记 XXPRO summary v1 / 30s。真机上线后每 30 秒打印 STAT，上游掉线时补打一条。单独的 radio 镜像沿用原版。日志只输出到串口，不写 Flash，断电后计数清零。

- up 为开机秒数，live 为真机在线标志。sub 按智骑、MyWhoosh 顺序表示数据订阅，1/1 表示两端已订阅。
- rx 为收到的有效运动帧总数，tx 为两端成功提交的运动通知总数，不代表手机已经显示。drop 包含运动和状态通知提交失败。lost 为上线后真机断开次数。
- speed100 除以 100 得 km/h，rpm2 除以 2 得 rpm，W 为最近一帧功率。
- mode 为最近成功设置的模式，05 看 ergW，11 看 grade100（除以 100 得坡度百分数）。这些是历史目标，不能据此判断控制权仍然有效。
- ok/req 是真机成功回复数及写入尝试数，等待回复时可能相差 1。err 统计控制异常事件，merged 为合并重复请求数，q 为队列长度。
- heap、min 是当前空闲堆和开机以来最低空闲堆，单位为字节。比较负载相近时的 heap 趋势，min 单独下降不能证明内存泄漏。
- 上板先观察 60 秒，核对两条摘要和两端数据。随后独立供电骑行，记录两端是否掉线、结束记录和积分。独立供电且未接串口时无法追溯历史日志。

## S3 板载 RGB 状态灯

从项目根目录运行 .\native\Flash-S3.cmd bridge 48 或 .\native\Flash-S3.cmd bridge 38。先确认对应 GPIO 没接其他外设。原命令 .\native\Flash-S3.cmd bridge 使用保留的无灯预编译版。关闭串口工具再烧录。启动串口显示 LED GPIO 和亮度。固定电源灯不参与状态显示。

SPI 灯光版开机白、红、绿、蓝依次点亮，各约半秒。蓝色慢闪搜索、快闪连接、常亮代表已收到真机数据。仅智骑订阅为紫色，仅控制端订阅为黄色，双端订阅为绿色。双订阅且有速度、踏频或正功率时绿色呼吸，GPIO48 spi-v4 周期 2.4 秒，亮度 1 至 26，GPIO38 spi-v3 周期四秒。订阅不能证明手机界面持续刷新。

ERG 新目标确认后白闪，SIM 首次及相对上次提示累计变化至少 0.5 个百分点后青闪，约 150 毫秒。控制或通知错误红闪约一秒，数据超过 1.5 秒未更新红闪。真机掉线重连橙色慢闪。蓝牙主机复位或广播配置失败时尝试显示红色，固件死机或断电无法保证灯态。

源码使用 SPI2 的 MOSI 驱动 GRB 单灯，无外接时钟。light_driver.h 的 LIGHT_PIN 可设为 48、38 或 -1 关闭，LIGHT_LEVEL 为 0 至 255，默认 26。C3 因板型待定默认关闭。重新编译 S3 默认使用 48，不会自动覆盖预编译镜像。灯效测试位于 tests/light_test.c。
启动串口标志为 LED GPIO48 level=26 spi-v4 或 GPIO38 spi-v3 对应行。GPIO48 串口 LED BREATH ON/OFF 表示呼吸模式开始或结束，双订阅且仍有速度时滑行也触发呼吸。发送使用独立缓冲区与非阻塞队列。若出现 LED SPI init、queue failed 或 completion failed，灯效未正常运行，此时灯色不能判断连接状态。对照 SUB 和 STAT 日志确认订阅。

## v3.6 完整传感器栈（FTMS/CPS/CSC/HRS/DIS）、防息屏自动重连与串口 QA 工具

完整架构与二进制协议见根目录 `DESIGN.md`，静态 PWA 网页位于根目录 `docs/`（可直接通过 GitHub Pages 选择 `main` 分支 `/docs` 目录部署）。

- 蓝牙服务与通用 FTMS：4 路并发连接、3 套独立扩展广播实例（`EP0` 智骑、`EP1` MyWhoosh 且支持 `0x180D` 动态心率广播、`EP2` `XXPRO-CFG` 管理端开机即上线）；支持**五档控阻模式（`EP1 / EP0 / AUTO 先到先得 / WEB / LOCKED`）**；上游支持**标准 FTMS `0x2AD2` 全标志位解析**与可选 `0x2AD8` 兜底，配合 **5 秒附近骑行台扫描（`CMD 0x07`）** 可兼容多品牌 FTMS 骑行台；对外完整提供 **FTMS (`0x1826`) + CPS (`0x1818`) + CSC (`0x1816` 轮速+踏频积分，原生适配 Garmin 手表/码表) + HRS (`0x180D`) + DIS (`0x180A`)** 五大标准 BLE 服务。
- 稳定性与物理按键：NimBLE 主机任务接入 10 秒硬件 Task WDT 自动重启，启动记录复位原因；支持 `CMD 0x08` 一键清零收发统计计数；控制队列支持 ERG/SIM 智能覆盖合并与 3 秒过期指令丢弃，并测量真机控制往返 RTT；支持 1–10 秒可配置功率滚动平滑；板载 BOOT 键（S3 `GPIO0` / C3 `GPIO9`）支持短按切换锁阻、双击紧急卸阻并重连、长按 5 秒恢复出厂默认。
- 控制台与 QA 工具：FTP 功率区间实时色标（Z1–Z7）、防息屏常亮（Screen Wake Lock）、蓝牙意外断线自动重连、全屏 HUD（`F`/`Esc` 快捷键）、90 秒实时趋势曲线、蓝牙 RSSI、骑行会话统计（平均/最大功率、30s NP、IF/TSS、做功 kJ、累计距离、丢包率、控制 RTT）及 **Garmin `.tcx`（可上传 Strava/Garmin）+ 1 Hz CSV 导出**、自定义多段 ERG 间歇训练（支持 **`.zwo` 课表导入**、IF/TSS/kJ 预估、分区柱状图与 3-2-1 提示音）、配置 JSON 备份/导入、24 条历史回放、10 项实机验收向导与 Markdown 报告导出，以及命令行串口日志分析工具 `native/tools/analyze_serial_log.py`。
- 预编译变体：ESP32-S3 同时提供 GPIO48（默认 `xxpro_native.bin` / `led48.bin`）与 GPIO38（`led38.bin`，通过 `.\Flash-S3-v3.1.cmd --led38` 刷入）；ESP32-C3 提供 SuperMini GPIO8 蓝灯镜像。
- 防呆说明：默认断电重启恢复“真实直通（1.0x）”，仅在网页显式勾选“断电保留模拟/缩放设置”并保存至 NVS 时才持久保留。
- 离线回归测试：根目录运行 `node native\tests\run_tests.cjs`（含端到端 Mock WebBLE 集成测试 `web_ui_smoke.cjs`）。

### 统一刷机脚本（ESP32-S3 / ESP32-C3）

项目根目录提供一键刷机脚本，底层调用 `native/flash_v31.py`，自动校验 `bootloader.bin`（`0x0`）、`partition-table.bin`（`0x8000`）、`xxpro_native.bin`（或 S3 `--led38` 时的 `led38.bin`，偏移 `0x10000`）的 SHA-256 与内嵌版本号，自动识别原板 USB 序列号（不再写死 COM 号），并自动兼容 esptool v4 / v5，烧录完成后自动打开 115200 串口监视器（按 `Ctrl+]` 退出）：

```powershell
# ESP32-S3（默认 GPIO48 RGB；S3-DevKitC-1 v1.1 可加 --led38）
.\Flash-S3-v3.1.cmd
.\Flash-S3-v3.1.cmd --led38

# ESP32-C3（SuperMini GPIO8 蓝灯）
.\Flash-C3-v3.1.cmd

# 可选参数（S3 / C3 均支持）
.\Flash-C3-v3.1.cmd --backup          # 烧录前先整片备份原 Flash 到 native\backups\
.\Flash-S3-v3.1.cmd --port COM11      # 手动指定串口
.\Flash-S3-v3.1.cmd --no-monitor      # 烧录完成后不自动打开串口监视器
.\Flash-S3-v3.1.cmd --check           # 仅离线校验镜像版本与 SHA-256，不连接板卡
```

刷完上电后，串口出现 `BOOT v3.6.0` 与 `ADV 2 XXPRO-CFG rc=0` 即表示就绪。


