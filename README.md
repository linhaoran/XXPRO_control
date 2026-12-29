# XX PRO 骑行台蓝牙分流控制器（ESP32-S3 / ESP32-C3）

使用单块 **ESP32-S3** 或 **ESP32-C3**（ESP-IDF 5.5 + NimBLE 原生 C 固件）作为 BLE 中继桥：连接智骑 XX-Pro 骑行台后，通过独立随机静态地址同时对外分出多路蓝牙信号，分别供 **智骑 App（只读记录）**、**MyWhoosh（FTMS 控阻）** 与 **GitHub Pages Web Bluetooth 控制台（`XXPRO-CFG`）** 使用。

---

## 目录结构

| 路径 | 说明 |
|---|---|
| `native/` | ESP-IDF / NimBLE 原生 C 固件源码、构建脚本、单测与预编译镜像（详见 `native/README.md`） |
| `docs/` | GitHub Pages 静态 PWA Web Bluetooth 控制台（支持离线缓存与无板演示模式） |
| `DESIGN.md` | v3.6 完整架构、控制权仲裁、双向模拟与私有 Admin GATT 二进制协议设计文档 |
| `CHANGELOG.md` | 完整版本修改日志（`v3.1.0` → `v3.6.0`） |
| `Flash-S3-v3.1.cmd` | ESP32-S3 一键刷机脚本（自动校验当前预编译版本，默认 GPIO48 RGB，支持 `--led38` 切 GPIO38） |
| `Flash-C3-v3.1.cmd` | ESP32-C3 一键刷机脚本（自动校验当前预编译版本，SuperMini GPIO8 蓝灯） |
| `Build-Native.cmd` | 一键构建 S3 与 C3 桥接版固件（需在 ESP-IDF 终端运行） |
| `legacy-v2/` | 早期 MicroPython 版本与批量验证工具归档 |
| `results/` | 历史实测日志、真机广播抓包与固件归档 |

---

## 快速刷机（ESP32-S3 / ESP32-C3，当前预编译 v3.6.0）

根目录的 `Flash-S3-v3.1.cmd` 与 `Flash-C3-v3.1.cmd` 调用 `native/flash_v31.py`，会自动完成：
1. 校验 `bootloader.bin`（`0x0`）、`partition-table.bin`（`0x8000`）、`xxpro_native.bin`（或 S3 `--led38` 时的 `led38.bin`，偏移 `0x10000`）的 SHA-256 及镜像内嵌版本号；
2. 优先按原板 USB 序列号自动匹配串口（S3: `5D01004109`，C3: `00:FB:4A:50:6E:44`），未匹配时列出串口供手动选择；
3. 自动兼容 esptool v4 / v5，并由 `--chip` 防止 S3 / C3 镜像混刷；
4. 烧录完成后自动打开 `115200` 串口监视器（按 `Ctrl+]` 退出）。

```powershell
# 刷入 ESP32-S3（默认 GPIO48 RGB 灯；如为 S3-DevKitC-1 v1.1 请加 --led38）
.\Flash-S3-v3.1.cmd
.\Flash-S3-v3.1.cmd --led38

# 刷入 ESP32-C3（SuperMini GPIO8 蓝灯）
.\Flash-C3-v3.1.cmd

# 常用可选参数（两个脚本均支持）
.\Flash-C3-v3.1.cmd --backup          # 烧录前先整片备份原 Flash 到 native\backups\
.\Flash-S3-v3.1.cmd --port COM11      # 手动指定串口
.\Flash-S3-v3.1.cmd --no-monitor      # 烧录完成后不打开串口监视器
.\Flash-S3-v3.1.cmd --check           # 仅离线校验镜像与 SHA-256，不连接板卡
```

刷完上电后，串口输出 `BOOT v3.6.0` 与 `ADV 2 XXPRO-CFG rc=0` 即表示启动正常。可使用 `python native\tools\analyze_serial_log.py <log文件>` 一键生成串口 QA 体检报告。

---

## Web Bluetooth 控制台（GitHub Pages）

1. 将仓库推送到 GitHub 后，进入仓库 **Settings → Pages → Build and deployment**，选择 **Deploy from a branch**，分支选 `main`、目录选 `/docs`。
2. 使用 **Android（如小米 15）或 Windows 的 Chrome / Edge** 打开 GitHub Pages 地址，点击 **「连接 XXPRO-CFG」** 即可无线管理（支持添加到主屏幕与 Service Worker 离线缓存）。
3. 支持的核心功能：
   - **仪表盘**：双轨实时显示（转发输出 vs 真机原始功率/踏频/速度/心率）、**FTP 功率区间实时色标（Z1–Z7）**、**屏幕防息屏（Wake Lock）与蓝牙断线自动重连**、**全屏骑行仪表 HUD 模式（快捷键 `F` / `Esc`）**、**90 秒实时趋势曲线**、**蓝牙信号强度（RSSI dBm）**、**骑行会话统计（平均/最大功率、30s NP、IF/TSS、做功 kJ、累计距离、丢包率、控制 RTT 延迟）**、**一键清零固件统计（`CMD 0x08`）** 以及 **标准 Garmin `.tcx`（可直传 Strava / Garmin Connect）与 1 Hz CSV 导出**；
   - **控阻与策略**：五档控制权仲裁（`EP1 MyWhoosh / EP0 智骑 / Auto 双端先到先得 / 网页手动接管 / 全只读`）、功率与坡度硬上限、`Reject / Clamp` 超限策略、自动重连、过期指令丢弃与智能合并；
   - **对 App 模拟与标准传感器服务**：兼容**任意标准 FTMS `0x2AD2` 骑行台**（自动解析全标志位并保留真机心率），同时对外暴露标准 **BLE CPS (`0x1818`)**、**BLE CSC (`0x1816` 轮速+曲柄踏频积分，原生适配 Garmin Forerunner 255/码表)**、**BLE HRS (`0x180D`)** 与 **BLE DIS (`0x180A`)**；支持纯模拟发射（含无真机离线广播、微幅波动与倒计时阶梯测试）、真机数据缩放/偏置与 **1–10 秒功率滚动平滑**；默认断电恢复直通；
   - **对骑行台直控**：内置迷你实时遥测栏、可选「调整即刻下发」（支持 `[` / `]` 键盘微调 ±5W）、**自定义多段 ERG 间歇训练播放器（支持导入 Zwift/MyWhoosh `.zwo` 课表、实时计算总时长/IF/TSS/kJ、FTP 分区柱状图可视化与 3-2-1 倒计时提示音）**、手动下发 ERG / SIM / 基础阻力与启停复位，提供置顶 **一键卸阻** 与 **6 秒断连自动卸阻看门狗**；
   - **日志与设备**：**一键扫描附近蓝牙骑行台（5s）并点击设为目标**、开机/事件 **24 条环形缓存历史回放**、实时协议事件流筛选、JSON / CSV 导出、本机快捷场景方案、**配置 JSON 导入/导出备份**、设备名/LED 亮度配置、NVS 保存与恢复出厂默认；
   - **实机验收向导**：内置 10 项全流程硬件验收清单（自动抓拍现场堆内存/RSSI/RTT/丢包快照）并支持**一键导出 Markdown 验收报告**；
   - **脱离电脑独立运行与板载 BOOT 物理按键**（S3 `GPIO0` / C3 `GPIO9` + 10 秒硬件 WDT 自动重启）：短按 1 次切换「可控 / 全只读锁定」、双击触发「紧急卸阻 + 重连真机」、长按 5 秒清除 NVS 恢复出厂并重启。

---

## 自动化回归测试

```powershell
node native\tests\run_tests.cjs
```

自动运行：C/JS 协议常量对齐与 64B/68B/76B 编解码单测、GATT 串行队列测试、`riscv32-esp-elf-gcc -std=c11 -Wall -Wextra -Werror` 严格编译检查，以及基于 `esp-clang` `static_assert` 的 C 逻辑实测（LED SPI 编帧、灯效状态机、控制策略/钳位/模拟、3 路广播字节校验）。

---

## 本地重新编译

打开 ESP-IDF 5.5 终端，在项目根目录运行：

```powershell
.\Build-Native.cmd
```

或进入 `native` 目录按目标芯片与模式单独编译：

```powershell
cd native
.\build.cmd esp32s3 bridge
.\build.cmd esp32c3 bridge
```

更多串口摘要字段、板载 RGB / 单色状态灯含义及历史说明请见 `native/README.md` 与 `DESIGN.md`。
