# 更新日志（CHANGELOG）

本项目记录智骑 XX-Pro 骑行台控制器（ESP32-S3 / ESP32-C3，ESP-IDF 5.5 + NimBLE C + GitHub Pages Web Bluetooth PWA）的完整版本演进。

---

## [v3.6.0] - 2026-12-29

### 新增
- **固件标准 BLE 速度与踏频服务 CSC（`0x1816 / 0x2A5B / 0x2A5C / 0x2A5D`）**：新增定点积分 `pack_csc_measurement()`（11 字节，700×25c 轮周 2105 mm 轮圈积分 + `1/1024 s` 曲柄积分），补齐 `EP0` 镜像广播中 `0x1816` 声明，原生适配 Garmin Forerunner 255 / 码表 / 智骑。
- **固件标准 BLE 设备信息服务 DIS（`0x180A`）**：提供制造商（`ThinkRider / XXPRO`）、型号（`XXPRO-S3` / `XXPRO-C3`）与固件版本（`3.6.0`）。
- **固件运行期统计清零指令（`CMD 0x08`）**：在线清零 `rx / tx / drop / ok / req / err / merged / lost / rtt / btn` 计数，无需重启芯片。
- **Web 控制台防息屏常亮（Screen Wake Lock）**：仪表盘一键开启屏幕常亮，把立全屏骑行不断屏。
- **Web 控制台蓝牙断线自动重连**：非手动断开时按退避间隔（2s→4s→6s，最多 5 次）无感重连 `XXPRO-CFG`。
- **骑行与 `.zwo` 课表 IF / TSS 评估**：会话统计栏与多段 ERG 课表柱状图下方实时计算总时长、均功、预估 NP、IF、TSS 与做功 kJ。
- **控制台快捷键**：`F` 切换全屏 HUD、`Esc` 退出 HUD、`[` / `]` 微调手动 ERG ±5W。
- **串口 QA 日志分析工具**：新增 [native/tools/analyze_serial_log.py](native/tools/analyze_serial_log.py)，一键汇总 `BOOT / STAT / RX RTT / CLAMP / REJECT / DISC / WARN / ERR` 并输出堆内存最低值、丢包率、RTT 分布与 `PASS / WARN` 结论（支持 `--json`）。

### 测试与构建
- 扩展 [native/tests/run_tests.cjs](native/tests/run_tests.cjs) 至 **8 组离线回归测试**（新增 CSC 11B 定点积分、IF/TSS 计算、`CMD 0x08` 与串口 QA 脚本自测），本地与 GitHub Actions CI 全部零警告通过。
- 重新编译并校验三组预编译镜像（ESP32-S3 GPIO48 `530,208 B`、ESP32-S3 GPIO38 `530,208 B`、ESP32-C3 GPIO8 `507,040 B`）。

---

## [v3.5.0] - 2026-12-29

### 新增
- **通用标准 FTMS `0x2AD2` 全标志位解析器**：在 `control.c` 新增 `parse_ftms_bike_data()`，按 Bluetooth FTMS v1.0 规范解析速度、踏频、距离、阻力、功率、能量、真机自带心率与时长；为缺少 `0x2AD8` 的第三方骑行台提供安全兜底。
- **五档灵活控阻仲裁**：新增 `CTRL_MODE_EP0 (4)`（仅智骑 App 控阻）并真正落地 `CTRL_MODE_AUTO (1)` 双端先到先得动态仲裁（`policy.owner` 归属追踪与断开自动释放），`ADMIN_STATE[27]` 上报 `0=无 / 1=EP1 / 2=WEB / 3=EP0`。
- **ESP32-S3 GPIO38 RGB 变体镜像**：新增 `XXPRO_LIGHT_PIN` 编译参数、`led38.bin` 预编译镜像及刷机脚本 `--led38` 选项（适配 S3-DevKitC-1 v1.1）。
- **FTP 功率区间色标（Z1–Z7）**：仪表盘与全屏 HUD 按用户设定的本机 FTP 实时显示功率区间与 `%FTP`。
- **Garmin 标准 `.tcx` 骑行记录导出**：骑行会话支持直接导出 `.tcx` 上传 Strava / Garmin Connect / Intervals.icu。
- **Zwift / MyWhoosh `.zwo` 间歇课表导入 + 分区柱状图**：零依赖解析 `<Warmup>` / `<SteadyState>` / `<IntervalsT>` / `<Cooldown>` 并按 FTP 自动换算多段 ERG 计划与可视化柱状图。

---

## [v3.4.0] - 2026-12-29

### 新增
- **5 秒附近 BLE 骑行台按需扫描（`CMD 0x07`）**：固件扫描周围广播并识别 FTMS `0x1826` 设备，通过 `ADMIN_LOG` 上报 `SCAN <rssi> <ftms> <name>`，控制台支持一键“设为目标”。
- **输出功率滚动平滑（1–10 s）**：`ADMIN_CONFIG[21]` 支持 4 Hz 滑动平均窗口平滑功率跳变。
- **把立全屏大字 HUD 与 1 Hz 骑行 CSV 导出**：仪表盘支持高对比度全屏模式与逐秒骑行数据 CSV 导出。
- **ERG 间歇训练 3-2-1 音频提示**：切段前 3 秒播放 Web Audio 倒计时提示音。
- **交互式「实机验收」页签**：内置 10 项硬件验收检查表（自动抓拍堆内存 / RSSI / 丢包 / RTT 快照、`localStorage` 持久化）并支持一键导出 Markdown 验收报告。
- **纯 Node 端到端 Mock WebBLE 集成测试**：新增 [native/tests/web_ui_smoke.cjs](native/tests/web_ui_smoke.cjs) 替代弹窗浏览器冒烟验证。

---

## [v3.3.0] - 2026-12-29

### 新增
- **硬件级稳定性**：NimBLE 主机任务接入 10 秒硬件 Task WDT（看门狗超时自动重启），`ADMIN_STATE[70]` 上报 `esp_reset_reason()` 复位原因。
- **脱离电脑独立运行与板载 BOOT 物理按键**：S3 `GPIO0` / C3 `GPIO9` 防抖状态机支持短按切换锁阻、双击紧急卸阻并重连真机、长按 5 秒清除 NVS 恢复出厂并重启。
- **标准 BLE Cycling Power Service（`0x1818 / 0x2A63`）**：1 Hz 推送功率与 `1/1024 s` 曲柄踏频积分。
- **控制队列智能覆盖与超时治理**：相邻 ERG/SIM 指令自动覆盖合并、超过 3 秒的过期指令自动丢弃，实测真机控制往返 RTT（`ADMIN_STATE[68..69]`）。
- **控制台训练与备份能力**：骑行会话 30s Coggan NP / 做功 kJ / 里程 / 丢包率统计、自定义多段 ERG 间歇训练播放器、配置 JSON 备份/导入。

---

## [v3.2.0] - 2026-12-29

### 修复与新增
- **修复安全卸阻边界**：修复非 `CTRL_MODE_WEB` 模式下管理员紧急卸载（`0x00 / 0x01 / 0x08`）被误拒的问题，以及下游 Indication 异常导致状态残留问题。
- **开机历史日志回放（`CMD 0x06`）**：固件维护 24 条带运行时间戳的环形日志缓存，控制台连接后自动按 40 ms 节拍回放。
- **三路蓝牙 RSSI 遥测（`ADMIN_STATE` 68B）**：每 2 秒轮询上游真机、EP0、EP1 信号强度并实时着色显示。
- **EP1 动态 `0x180D` 心率广播**：开启心率模拟时自动在 EP1 广播中声明标准 BLE 心率服务。
- **Web 控制台增强**：90 秒实时双轨趋势 Canvas 曲线、GATT 串行操作队列（避免 Chrome 并发写入报错）、手动控阻「调整即刻下发」与迷你遥测栏、本机快捷场景方案。
- **自动化回归测试与 CI**：新增 [native/tests/run_tests.cjs](native/tests/run_tests.cjs)、[web_protocol_test.cjs](native/tests/web_protocol_test.cjs) 与 [.github/workflows/test.yml](.github/workflows/test.yml)；[native/flash_v31.py](native/flash_v31.py) 支持动态读取固件内嵌版本号。

---

## [v3.1.0] - 2026-12-28（`v3.1.0` Tag 基线）

### 新增
- **GitHub Pages + Web Bluetooth PWA 管理控制台（`docs/`）**：采用零 Wi-Fi 干扰架构，开机即广播独立管理端点 `EP2`（`XXPRO-CFG`），支持 4 路并发 BLE、3 套独立扩展广播与 NVS 配置持久化。
- **双向数据模拟引擎**：
  - 对 App：支持真实直通、按倍率/偏置缩放转发（含可选 ERG 反向折算）、纯模拟 4 Hz 发射（含无真机离线广播、自然波动、自动车速估算与心率 `0x2AD2` + `0x180D` 双通道注入），默认断电恢复直通防呆；
  - 对骑行台：支持网页手动下发 ERG / SIM / 基础阻力 / 启停复位，配备置顶一键卸阻与断连 6 秒看门狗。
- **控制权策略与安全限幅**：支持 `EP1 / AUTO / WEB / LOCKED` 模式与功率/坡度超限 `Reject / Clamp` 策略。
- **双芯片统一刷机脚本与设计文档**：新增 [DESIGN.md](DESIGN.md)、[Flash-S3-v3.1.cmd](Flash-S3-v3.1.cmd)、[Flash-C3-v3.1.cmd](Flash-C3-v3.1.cmd) 与 [native/flash_v31.py](native/flash_v31.py)，并建立公开 GitHub 仓库与 `.gitignore`。

---

## 历史归档版本
- **v3.0（ESP-IDF + NimBLE C 原生重构）**：从 MicroPython 迁移至 ESP-IDF 5.5 + NimBLE C，双广播地址隔离、S3 GPIO48 SPI 灯效（归档于 `results/XXPRO-S3-spi-v4-20261216.zip`）。
- **v1.2 / v2.4（MicroPython 早期原型）**：归档于 `legacy-v2/`，完成初版只读转发与 ERG 控制探索。
