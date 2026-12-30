# XX PRO BLE 中继桥 & Web Bluetooth 控制台设计文档（v3.6）

本文档定义智骑 XX-Pro 骑行台控制器（ESP32-S3 / ESP32-C3，ESP-IDF 5.5 + NimBLE）升级版的整体架构、蓝牙 GATT 管理协议、控制权仲裁策略、双向数据模拟机制以及 GitHub Pages Web Bluetooth PWA 控制台设计。

---

## 1. 设计目标与架构选型

### 1.1 为什么选择「GitHub Pages + Web Bluetooth」而非板载 Wi-Fi Web
- **零 Wi-Fi/BLE 共存干扰**：ESP32-C3 / S3 均为单 2.4 GHz 射频链路，全程关闭 Wi-Fi 可把 100% 射频时间片与 ~120 KB SRAM 留给多路 BLE。
- **骑行中手机不断网**：MyWhoosh / Tacx 等 App 需要手机保持联网；Web Bluetooth 无需切换 Wi-Fi 热点。
- **支持桌面无真机联调**：新增独立 `ADMIN` 广播实例，开机即上线，不连真机也可进入网页调整配置或开启纯模拟发射。
- **跨平台可演进**：网页端通过标准 Web Bluetooth API 通信（支持 Android Chrome/Edge、Windows Chrome/Edge），配合 PWA Service Worker 支持离线秒开；未来若迁移至 nRF52840 等无 Wi-Fi 芯片，控制台仍可完全复用。

### 1.2 系统拓扑

```
                ┌────────────────────────────────────────────┐
                │        ESP32-C3 / ESP32-S3 (NimBLE)        │
┌────────────┐  │                                            │  ┌──────────────────────┐
│ 智骑 XX-Pro │◄─┼─ Central (1) ──► 采集 0x2AD2/0x2ADA       │  │ 智骑 App（只读端）    │
│ 真机 FTMS   │  │                  下发 0x2AD9 控制点        ├─►│ EP0: Think XX01-...  │
└────────────┘  │                                            │  └──────────────────────┘
                │  ┌──────────────────────────────────────┐  │  ┌──────────────────────┐
                │  │  策略与仿真引擎 (control.c / NVS)     │  ├─►│ MyWhoosh（可控端）   │
                │  │  • 主控仲裁 (EP1 / AUTO / WEB / LOCK)│  │  │ EP1: XXPRO-CTRL      │
                │  │  • 限幅校验 (Reject / Clamp)          │  │  └──────────────────────┘
                │  │  • 下行转换 (直通 / 缩放 / 纯模拟)     │  │  ┌──────────────────────┐
                │  │  • 上行直控 + 断连看门狗              │  ├─►│ GitHub Pages PWA     │
                │  └──────────────────────────────────────┘  │  │ EP2: XXPRO-CFG (BLE) │
                └────────────────────────────────────────────┘  └──────────────────────┘
```

### 1.3 BLE 连接与广播资源分配（`sdkconfig.defaults`）

| 参数 | 原 v3.0 | 升级 v3.1 | 说明 |
|---|---:|---:|---|
| `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` | 3 | **4** | 1 Central（真机）+ 3 Peripheral（EP0 智骑 + EP1 MyWhoosh + EP2 控制台） |
| `CONFIG_BT_NIMBLE_MAX_EXT_ADV_INSTANCES` | 2 | **3** | 3 套独立 Legacy 扩展广播与 3 个独立随机静态地址 |
| `CONFIG_BT_CTRL_BLE_MAX_ACT` | 8 | **10** | 满足 1 主 + 3 从 + 广播/扫描并发活动槽 |
| `CONFIG_BT_NIMBLE_ATT_PREFERRED_MTU` | 256 | **256** | 保证 64/76 字节管理包单帧收发 |

| 广播实例 | 角色 | 默认广播名 | 上线时机 | 权限与能力 |
|---|---|---|---|---|
| Instance 0 | `VIEW`（智骑） | `Think XX01-1004014`（可配置） | 真机上线或离线模拟开启 | 永远只读；镜像真机 31+25 字节 ADV/RSP（兼容智骑发现） |
| Instance 1 | `CONTROL`（MyWhoosh） | `XXPRO-CTRL`（可配置） | 真机上线或离线模拟开启 | 标准 FTMS `0x1826` + 可选 HRS `0x180D`；受主控策略仲裁 |
| Instance 2 | `ADMIN`（Web 控制台） | `XXPRO-CFG` | **开机立即上线** | 暴露私有 Admin GATT 服务 `...0000`；不抢占骑行 App 连接 |

---

## 2. 控制权仲裁与安全过滤策略

### 2.1 控制权模式（`ctrl_mode`）
- `0 = EP1`（默认）：仅端点 1（`XXPRO-CTRL`，MyWhoosh）可申请并持有阻力控制权，端点 0（智骑）只读。
- `1 = AUTO`：双端动态先到先得仲裁模式。EP0 与 EP1 均暴露 FTMS 控制能力；先请求控制权（`0x00`）者成为当前主控（`policy.owner`），另一端写入返回 FTMS `0x05 Control Not Permitted`，主控释放（`0x01`）或断开后自动归还控制权。
- `2 = WEB`：网页手动接管模式。锁定真机控制权给控制台，暂时拒绝所有骑行 App 写入 `0x2AD9`（回复 FTMS `0x05 Control Not Permitted`），防止网页与 App 同时调阻冲突。
- `3 = LOCKED`：全只读锁定模式，所有下游 App 均仅接收运动数据，不转发任何控制写入。
- `4 = EP0`：仅端点 0（智骑 App）可控阻，端点 1（MyWhoosh）变为只读。

### 2.2 安全限幅与超限动作（`limit_action`）
- **功率范围**：`power_max`（默认 `500 W`，可调范围 `50 ~ 2000 W`，同时受真机读取的 `0x2AD8` 上限约束）。
- **坡度范围**：`grade_limit`（默认 `±3.00%` 即 `300`，可调范围 `±0.50% ~ ±20.00%`）。
- **超限策略**：
  - `0 = REJECT`：直接拒绝，本地回复 FTMS 错误码 `0x03`（Invalid Parameter），记录 `REJECT` 日志。
  - `1 = CLAMP`：自动钳位到 `[lo, min(hi, power_max)]` 或 `[-grade_limit, +grade_limit]` 后转发真机，记录 `CLAMP` 日志。解决 MyWhoosh 坡度超过 3% 时连续拒写导致阻力卡在旧值的问题。

### 2.3 上行直控与断连安全看门狗
- 控制台下发 ERG（`0x05`）、SIM（`0x11`）、基础阻力（`0x04`，按真机 `0x2ACC` 位 2 自动探测）或启停/复位（`0x00/0x01/0x07/0x08`）前，若固件尚未取得真机 `granted`，会自动补发一次 `0x00 Request Control` 再顺序执行目标指令。
- **一键急停/卸阻（`0x1F`）**：立即清空待发队列，依次向真机发送 `0x08 0x01`（Stop）与 `0x01`（Reset），并释放网页接管状态。
- **断连看门狗**：当处于 `CTRL_MODE_WEB` 且曾向真机下发过阻力指令时，网页每 2 秒发送一次保活心跳；若 `ADMIN` 连接意外断开或心跳超时（> 6 秒），固件自动向真机发送 `0x01`（Reset）卸阻，并将模式安全回退至 `EP1`。

---

## 3. 双向数据模拟引擎设计

### 3.1 下行数据模拟与转换（对 App）
所有发送给下游 `0x2AD2`（Indoor Bike Data）的数据均统一经过纯 C 函数 `transform_bike_data()`：

| 模式 | 值 | 行为说明 |
|---|---:|---|
| `SIM_PASSTHROUGH` | `0` | 原样转发真机速度/踏频/功率；若 `synth_hr_bpm > 0` 可叠加心率注入 |
| `SIM_SCALE` | `1` | 按 `power_scale_pct`（25%~300%）+ `power_offset_w`（±200 W）、`cadence_scale_pct`、`speed_scale_pct` 变换真机数据 |
| `SIM_SYNTHETIC` | `2` | 4 Hz 定时生成合成数据（功率、踏频、速度、心率）；勾选 `offline_allow` 时无需连接真机即可拉起 EP0/EP1 广播 |

**关键细节**：
- **作用范围（`sim_scope`）**：按位控制（`bit0 = EP0 智骑`、`bit1 = EP1 MyWhoosh`），支持全局一致或单端对比测试。
- **自然波动（`jitter`）**：纯模拟模式下叠加轻量伪随机波动（功率 ±3 W、踏频 ±2 rpm），防止 App 判定传感器冻结。
- **速度自动估算（`auto_speed`）**：在纯模拟或缩放模式下，可按简化平路空气动力学模型由目标功率实时估算合理速度，避免“200 W 但 0 km/h”异常。
- **ERG 反向折算（`erg_reverse_scale`）**：在 `SIM_SCALE` 模式下可选启用，将 App 下发的 ERG 目标功率按缩放倍率反向折算后再发给真机（默认关闭，仅缩放上报）。
- **双通道心率兼容**：
  - 当 `out_hr_bpm == 0`：保持原车 8 字节 `0x2AD2`（Flags = `0x0044`），与历史完全一致；
  - 当 `out_hr_bpm > 0`：`0x2AD2` Flags 置位 Bit 9（`0x0244`，9 字节含心率），**同时**通过标准 BLE 心率服务 `0x180D` / `0x2A37` 以 1 Hz 推送（兼容单独配对心率传感器的 App 如 MyWhoosh）。
- **防呆持久化**：默认 `persist_sim = 0`，断电重启自动恢复 `SIM_PASSTHROUGH` 直通，避免日常训练忘关模拟导致数据失真；用户显式勾选后才写入 NVS。

---

## 4. 私有 BLE 管理服务协议（Admin GATT Service）

采用固定字节序（Little-Endian）紧凑二进制协议，零 JSON 解析堆开销，方便 C 固件与前端 `DataView` 严格对齐。

- **Service UUID**: `f0debc9a-7856-3412-7856-341278560000`
- **Characteristics**:
  - `...0001` **`ADMIN_STATE`** (`READ | NOTIFY`)：实时状态与遥测快照（64 字节，订阅后 2 Hz 推送）
  - `...0002` **`ADMIN_CONFIG`** (`READ | WRITE`)：完整系统与模拟配置（76 字节，写入立即生效于 RAM）
  - `...0003` **`ADMIN_CMD`** (`WRITE | NOTIFY`)：系统操作与上行手动控台指令，通知回包 `[0x80, cmd_id, rc]`
  - `...0004` **`ADMIN_LOG`** (`NOTIFY`)：实时 UTF-8 协议/事件日志行（最长 96 字节，如 `TX 05 c800`、`RX 800501 ok`、`DISC ep=1 r=531`）

### 4.1 `ADMIN_STATE` 帧布局（72 字节，Version = 1，向后兼容 64 / 68 字节）

| 偏移 | 类型 | 字段 | 说明 |
|---:|---|---|---|
| 0 | `u8` | `ver` | 协议版本 `1` |
| 1 | `u8` | `chip` | `1=ESP32-S3`, `2=ESP32-C3` |
| 2 | `u8` | `flags` | `b0:online b1:trainer_live b2:joining b3:granted b4:ep0_conn b5:ep0_sub b6:ep1_conn b7:ep1_sub` |
| 3 | `u8` | `flags2` | `b0:offline_sim b1:web_manual b2:stale b3:cap_erg b4:cap_sim b5:cap_res b6:hrs_sub b7:cps_sub` |
| 4..7 | `u32` | `uptime_s` | 开机秒数 |
| 8..13 | `u16/u16/i16` | `raw_speed100, raw_rpm2, raw_watts` | 真机原始运动数据 |
| 14..19 | `u16/u16/i16` | `out_speed100, out_rpm2, out_watts` | 变换/模拟后下发数据（EP1 视图） |
| 20 | `u8` | `out_hr_bpm` | 当前输出心率（0 表示关闭） |
| 21 | `u8` | `active_mode` | 最近生效模式：`0=无, 4=RES, 5=ERG, 17=SIM` |
| 22..25 | `u16/i16` | `active_erg_w, active_grade100` | 最近目标功率(W) / 坡度(0.01%) |
| 26 | `u8` | `active_res_level` | 最近阻力等级(0.1 单位) |
| 27 | `u8` | `ctrl_owner` | 当前控制归属：`0=无, 1=EP1 (MyWhoosh), 2=WEB, 3=EP0 (智骑)` |
| 28..39 | `u32 × 3` | `rx_frames, tx_ep0, tx_ep1` | 接收与双端转发帧计数 |
| 40..49 | `u16 × 5` | `drops, ok, req, errors, merged` | 统计计数（与串口 `STAT` 对齐） |
| 50..51 | `u8, u8` | `queue_len, disconnects` | 队列深度、真机断线次数 |
| 52..59 | `u32 × 2` | `free_heap, min_heap` | 当前与历史最低空闲堆（字节） |
| 60..63 | `u16 × 2` | `trainer_lo, trainer_hi` | 真机上报的功率范围下限/上限（W） |
| 64..66 | `i8 × 3` | `trainer_rssi, ep0_rssi, ep1_rssi` | 上游真机、EP0、EP1 实时 RSSI（dBm，`-127` 表示无连接） |
| 67 | `u8` | `fw_minor` | 固件次版本号（v3.6 为 `6`） |
| 68..69 | `u16` | `last_ctrl_rtt_ms` | 最近一次真机控制指令往返延迟（ms） |
| 70 | `u8` | `reset_reason` | 上次复位原因（`esp_reset_reason()`） |
| 71 | `u8` | `btn_events` | 板载 BOOT 物理按键累计触发次数 |

### 4.2 `ADMIN_CONFIG` 帧布局（169 字节，Version = 1，兼容 76/100/124/144/166B 旧版）

| 偏移 | 类型 | 字段 | 默认值 |
|---:|---|---|---|
| 0 | `u8` | `ver` | `1` |
| 1 | `u8` | `ctrl_mode` | `0` (`PRIO` 按 `ctrl_prio` 仲裁) |
| 2 | `u8` | `limit_action` | `0` (`REJECT`) |
| 3 | `u8` | `sys_flags` | `0x03`（`b0:auto_reconnect b1:merge_dups b2:persist_sim b3:expose_hrs b4:ep1_disable b5:ep2_disable b6:debug_log`；`debug_log` 仅运行期生效不落盘 NVS，默认关闭仅记录控阻端日志，开启后记录全部端点并对 `CTRL PRE_REJ` / `FEC REJ` 按端点 3s 节流且附 `sup=`，控制台入口位于「工具与日志」页，顶部栏同步显示 `DEBUG` 徽标） |
| 4..5 | `u16` | `power_max` | `500` |
| 6..7 | `u16` | `grade_limit` | `300` (±3.00%) |
| 8..9 | `u16` | `stale_timeout_ms` | `5000` |
| 10 | `u8` | `led_level` | `26` |
| 11 | `u8` | `sim_mode` | `0` (`PASSTHROUGH`) |
| 12 | `u8` | `sim_scope` | `0x07` (`EP1 | EP2 | EP3`) |
| 13 | `u8` | `sim_flags` | `0x02` (`b0:jitter b1:auto_speed b2:erg_rev b3:offline_allow`) |
| 14..15 | `u16` | `synth_power_w` | `150` |
| 16..17 | `u16` | `synth_cadence_rpm` | `85` |
| 18..19 | `u16` | `synth_speed_100` | `3000` (30.00 km/h) |
| 20..21 | `u8, u8` | `synth_hr_bpm, power_smooth_s` | `0, 0`（功率平滑窗口 `0..10` 秒，4 Hz 移动均值） |
| 22..29 | `u16/i16/u16/u16` | `power_scale_pct, power_offset_w, cadence_scale_pct, speed_scale_pct` | `100, 0, 100, 100` |
| 30..53 | `char[24]` | `trainer_name` | `"Think XX01-1004014"` |
| 54..73 | `char[20]` | `ctrl_name` | `"XXPRO-CTRL"` |
| 74..75 | `u16` | `reserved` | `0` |
| 76..99 | `char[24]` | `hr_name` | `""`（首选心率带名，支持通配符） |
| 100..123 | `char[24]` | `ep0_name` | `""`（EP1 智骑自定义广播名，空则跟随真机） |
| 124 | `u8` | `hr_out_flags` | `0x08`（`b0:BLE_ADV b1:FTMS_EP1 b2:FTMS_EP2 b3:PAUSE_WHEN_ZERO` 默认开） |
| 125..143 | `char[19]` | `hr_adv_name` | `"XXPRO-HR"` |
| 144 | `u8` | `tacx_flags` | `0x00`（`b0:ENABLE b1:EMBED_HR`；`EP3` 开启时全局暴露 `6E40FEC1`） |
| 145 | `u8` | `tacx_model` | `0` (`NEO 2T`) |
| 146..165 | `char[20]` | `tacx_name` | `"Tacx Neo 2T 04014"` |
| 166..168 | `u8[3]` | `ctrl_prio` | `{2, 3, 1}`（`EP2 > EP3 > EP1`） |

### 4.3 `ADMIN_CMD` 指令表

| Cmd | 载荷 | 说明 |
|---:|---|---|
| `0x01` | 无 | 将当前内存配置持久化到 NVS（命名空间 `xxpro`） |
| `0x02` | 无 | 清除 NVS 并恢复出厂默认配置 |
| `0x03` | 无 | 300 ms 后重启芯片 |
| `0x04` | 无 | 主动断开下游 EP0/EP1，迫使骑行 App 重新发现 `0x2ACC` |
| `0x05` | 无 | 立即重连上游真机 |
| `0x06` | 无 | 回放固件 24 条环形日志缓存（每 40 ms 推送 1 条 `HIST ...` 到 `ADMIN_LOG`） |
| `0x07` | 无 | 启动 5 秒附近蓝牙设备扫描，通过 `ADMIN_LOG` 上报 `SCAN <rssi> <ftms> <name>` 与 `SCAN DONE <n>` |
| `0x08` | 无 | 清零固件运行期收发与错误统计计数（`rx/tx/drop/ok/req/err/merged/lost/rtt/btn`），无需重启 |
| `0x10` | 无 | 手动控台保活心跳（每 2 s 发送） |
| `0x11` | `u16 watts` | 向真机下发手动 ERG 目标功率 |
| `0x12` | `i16 wind, i16 grade, u8 crr, u8 cw` | 向真机下发手动 SIM 坡度模拟 |
| `0x13` | `u8 level` | 向真机下发手动基础阻力（0.1 单位，需真机支持 `0x04`） |
| `0x14` | `u8 op [, u8 param]` | 向真机下发基础控制指令（`0x00/0x01/0x07/0x08`） |
| `0x1F` | 无 | **紧急卸阻/急停**：清队列 + Stop + Reset + 释放手动接管 |

---

## 5. GitHub Pages PWA 控制台结构（`docs/`）

GitHub Pages 可直接配置为从仓库 `main` 分支的 `/docs` 目录部署：

- [docs/index.html](file:///c:/Users/linha/Codex/XXPRO_control/docs/index.html)：移动端优先响应式控制台（单页 5 标签：仪表盘 / 控阻与策略 / App 模拟 / 骑行台直控 / 日志与设备）
- [docs/style.css](file:///c:/Users/linha/Codex/XXPRO_control/docs/style.css)：暗色骑行仪表风格，大号数字与防误触急停按钮
- [docs/app.js](file:///c:/Users/linha/Codex/XXPRO_control/docs/app.js)：Web Bluetooth 协议编解码、2 Hz 实时刷新、心跳看门狗、日志过滤、JSON/CSV 导出以及**离线演示模式**（无硬件时也能在浏览器完整预览和自测 UI）
- [docs/manifest.json](file:///c:/Users/linha/Codex/XXPRO_control/docs/manifest.json) & [docs/sw.js](file:///c:/Users/linha/Codex/XXPRO_control/docs/sw.js) & [docs/icon.svg](file:///c:/Users/linha/Codex/XXPRO_control/docs/icon.svg)：PWA 离线缓存，支持安卓 Chrome「添加到主屏幕」

---

## 6. 验证计划与边界

1. **本机离线单测**：扩展 [policy_test.c](file:///c:/Users/linha/Codex/XXPRO_control/native/tests/policy_test.c) 覆盖 `REJECT/CLAMP` 限幅、控制权模式、下行缩放/纯模拟打包（含/不含心率）、配置序列化反序列化边界校验；保留 [light_test.c](file:///c:/Users/linha/Codex/XXPRO_control/native/tests/light_test.c)、[adv_test.cjs](file:///c:/Users/linha/Codex/XXPRO_control/native/tests/adv_test.cjs) 回归测试。
2. **双芯片固件编译验证**：分别编译 `esp32c3 bridge` 与 `esp32s3 bridge`（以及 `radio`），确认链接、Flash 占用与无警告。
3. **实机验收（待上板确认）**：
   - 手机 Chrome 打开控制台连接 `XXPRO-CFG`，验证开机无真机时读写配置、离线模拟发射到智骑/MyWhoosh；
   - 真机在线时验证 4 路并发稳定度、缩放转发、网页手动 ERG/SIM 控阻、紧急卸阻与断连看门狗；
   - 验证 NVS 持久化及断电后默认恢复直通防呆逻辑。
