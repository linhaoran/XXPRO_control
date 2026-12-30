# 心率转发模块（HR Relay）需求与设计文档

> **文档状态**：设计初稿（待代码实现与实机验收）  
> **适用基线**：ESP32-S3 / ESP32-C3（ESP-IDF 5.5 + NimBLE C）· 固件 `v3.8.3` → 目标 **`v3.9.0`** · Web Bluetooth PWA 控制台  
> **关联文档**：[DESIGN.md](DESIGN.md) · [CHANGELOG.md](CHANGELOG.md) · [README.md](README.md)

---

## 1. 背景与模块定位

### 1.1 现状与痛点
1. **单连接心率源无法多端共享**：常见蓝牙心率带与运动手表（如 Garmin Forerunner 255、Fenix 等心率广播模式）通常只能同时服务有限的 BLE 接收端，难以兼顾骑行台 App（MyWhoosh / Zwift）、智骑 App、码表与数据记录。
2. **复用骑行台端点引发 0 bpm 冲突**：在 `v3.7`–`v3.8.1` 演进中，在 `EP1 (XXPRO-CTRL)` 上同时暴露 `0x1826`（FTMS）与 `0x180D`（HRS）曾导致 MyWhoosh 将骑行台端点误识别为 `0 bpm` 心率带，因此 `v3.8.1` 暂时移除了固件侧的独立 `0x180D` GATT 服务与广播声明，仅保留 FTMS `0x2AD2` 内嵌心率传输。
3. **缺少独立的双通道选择能力**：当用户希望把真实心率带或手表广播转发给只认标准 BLE 心率带（`0x180D`）的 App / 码表，或按需同时注入骑行台信号时，需要一个**独立、隔离、可自由组合**的「心率转发」模块。

### 1.2 模块定位
新增独立的 **「心率转发（HR Relay）」模块**，实现：
- **上行接入**：以 BLE Central 连接心率带或运动手表的标准蓝牙心率广播（`0x180D / 0x2A37`），并兼容无骑行台在线时独立工作。
- **下行双通道独立可选**：用户可自由勾选以下任意组合（单选 ①、单选 ②、①+② 双开、或全关）：
  - **通道 ①：模拟单独的蓝牙心率广播（`EP3: XXPRO-HR`）** —— 独立 MAC、独立广播实例、独立 `0x180D` 服务，与 `EP0 / EP1` 彻底隔离。
  - **通道 ②：将心率数据加入下行骑行台模拟信号（FTMS `0x2AD2`）** —— 在骑行台数据帧中按需嵌入心率字段，支持按 `EP0 / EP1` 细分作用域。
- **测试模拟源兼容**：保留 `50–220 bpm` 模拟心率开关，便于无心率带/手表时联调两种下行通道。

---

## 2. 需求功能点清单

| 编号 | 分域 | 功能点 | 优先级 | 详细要求与验收口径 |
|---|---|---|---|---|
| HR-01 | 上行接入 | 标准 HRS 采集解析 | P0 | 作为 BLE Central 连接并订阅 `0x180D / 0x2A37`（Notification），完整支持 8-bit 与 16-bit 心率值格式解析。 |
| HR-02 | 上行接入 | 心率带与运动手表兼容 | P0 | 兼容胸带/臂带（Polar、迈金、高驰、迪卡侬等）与运动手表心率广播（Garmin Forerunner 255 / Fenix 等）；支持 RPA（可解析随机地址）连接及 Scan Response 中的设备名识别。 |
| HR-03 | 上行接入 | 共享扫描与通配符匹配 | P0 | 复用共享 BLE 扫描器（`CMD 0x07`，`ADV_SVC_HRS = 0x02`）；支持扫描结果筛选、一键选定目标、精确名与 `*` / `?` 通配符匹配（`hr_name="*"` 自动连接信号最强的 HRS 设备）。 |
| HR-04 | 上行接入 | 按需重连与异常恢复 | P0 | 支持自动重连、连接初始化超时（12 s）回收；新增 `CMD 0x09` 手动立即重连心率源；**5 s** 未收到新心率包判定为 stale 并清零当前有效值，绝不向下游推送虚假 `0 bpm`。 |
| HR-05 | 上行接入 | 无骑行台独立工作 | P1 | 即使真实骑行台离线且未开启骑行台离线模拟，只要启用心率转发并配置了上行目标，即可独立完成心率源扫描、连接与通道 ① 广播转发。 |
| HR-06 | 来源仲裁 | 心率来源优先级 | P0 | 优先级顺序：**① 模拟心率（开关开启且处于 50–220 bpm） > ② 上行真实心率源（心率带/手表，`hr_client_bpm() > 0`） > ③ 骑行台自带心率（`0x2AD2` 兜底，仅对通道 ② 有效）**。 |
| HR-07 | 下行通道 ① | 独立蓝牙心率广播 `EP3` | P0 | 新增第 4 套 Legacy 扩展广播实例（Instance 3）与独立随机静态 MAC；默认广播名 `XXPRO-HR`（支持自定义，最长 19 字符）；广播包仅声明 `0x180D`、设备名与 Appearance（`0x0340` 通用心率传感器 / `0x0341` 胸带）。 |
| HR-08 | 下行通道 ① | 标准 `0x180D` GATT 与角色隔离 | P0 | 暴露 `0x2A37`（Heart Rate Measurement，1 Hz Notify）与 `0x2A38`（Body Sensor Location，Read）；`hrs_access_cb()` 与订阅回调**严格校验 `role(conn) == HR_EP (3)`**，非 EP3 连接拒绝读写/订阅且不推送 `0x2A37`。 |
| HR-09 | 下行通道 ① | 通道 ① 启停与防 0 bpm 保护 | P0 | `EP0 / EP1` 广播包绝不声明 `0x180D`。通道 ① 关闭时停止 `EP3` 广播、断开现有 `EP3` 连接并隐藏 `0x180D`。当有效心率 `hr_bpm == 0` 时不发送 `0 bpm` 通知，并支持可选「无心率时暂停 EP3 广播」。 |
| HR-10 | 下行通道 ② | FTMS `0x2AD2` 内嵌心率 | P0 | 在 `transform_bike_data()` 中按通道 ② 开关及端点作用域（`EP0 智骑` / `EP1 MyWhoosh`）将有效心率写入 `0x2AD2` Bit 9（Flags `0x0244`，9 字节包）。 |
| HR-11 | 下行通道 ② | 关闭/无效回退 8 字节包 | P0 | 当通道 ② 未启用、目标端点不在作用域内或有效心率值为 `0` 时，自动回退为标准 8 字节无心率包（Flags `0x0044`），防止下游 App 记录异常 `0 bpm`。 |
| HR-12 | 控制台 UI | 「心率转发」配置卡片 | P0 | 在 Web 控制台「下行管理」页签（或独立卡片）提供：上行心率源状态（连接态/设备名/RSSI/实时原始 bpm/扫描筛选选定/重连按钮）、下行通道 ① 独立广播开关与自定义名、下行通道 ② 嵌入 FTMS 开关与 EP0/EP1 作用域勾选、50–220 bpm 心率模拟子区（明确提示覆盖真实心率源）。 |
| HR-13 | 控制台 UI | 仪表盘 `EP3` 遥测状态 | P1 | 仪表盘「连接拓扑与信号强度」新增 `EP3 XXPRO-HR` 广播/连接/订阅状态与实时 RSSI 展示。 |
| HR-14 | 持久化与兼容 | 配置迁移与防呆策略 | P0 | NVS 持久化心率转发配置（`ADMIN_CONFIG_LEN` 从 `124 B` 扩至 `144 B`，保留既有 `ep0_name[24]`），启动自动兼容迁移旧 `76 B / 100 B / 124 B` 配置；遵循默认 `persist_sim = 0` 断电清零模拟心率（`synth_hr_bpm = 0`）的防呆规则。 |
| HR-15 | 控制台 UI | 独立「状态」总览页面 | P0 | 新增「状态」页签（位于「仪表盘」之后），一页内全面汇总系统总览条、信号流向速览、全部上行信号（骑行台 + 心率源 + 处理策略）与全部下行信号（EP0 / EP1 / EP2 / EP3）的启停/广播/连接/订阅/RSSI/帧计数与控阻/心率通道状态。 |

---

## 3. 架构设计与核心流程图（Mermaid）

### 3.1 6 路 BLE 并发拓扑架构（新增 `EP3: XXPRO-HR`）

```mermaid
flowchart LR
    subgraph UP["上行真实设备 (BLE Central × 2)"]
        T["智骑 XX-Pro / 标准 FTMS 骑行台<br/>(0x1826)"]
        HR["心率带 / 运动手表心率广播<br/>(0x180D / 0x2A37, 含 RPA)"]
    end

    subgraph ESP["ESP32-S3 / ESP32-C3 (ESP-IDF 5.5 + NimBLE, 零 Wi-Fi)"]
        direction TB
        SCAN["共享 BLE 扫描器<br/>(CMD 0x07 · FTMS=0x01 / HRS=0x02)"]
        TC["trainer.c<br/>骑行台客户端"]
        HRC["hr_client.c<br/>心率源客户端 (5s stale)"]

        subgraph HRE["心率转发与仿真引擎 (control.c + main.c)"]
            ARB_HR["心率来源仲裁<br/>模拟(50-220) > 真实心率源 > 真机兜底"]
            TB["transform_bike_data()<br/>按 EP0/EP1 决定是否嵌入 0x2AD2 Bit9"]
            HRO["EP3 1Hz 心率发送器<br/>hr_bpm=0 时静默不推送"]
        end

        CFG["NVS 配置 (144B)<br/>兼容 76B / 100B / 124B"]
    end

    subgraph DOWN["下行客户端 (BLE Peripheral × 4, 独立随机静态 MAC)"]
        EP0["EP0: VIEW (镜像名 / XXPRO-VIEW)<br/>FTMS + CPS + CSC + DIS<br/>(不含 0x180D)"]
        EP1["EP1: CONTROL (XXPRO-CTRL)<br/>FTMS + CPS + CSC + DIS<br/>(不含 0x180D)"]
        EP2["EP2: ADMIN (XXPRO-CFG)<br/>私有 Admin GATT<br/>(144B Cfg / 76B State / CMD 0x09)"]
        EP3["EP3: HR_EP (XXPRO-HR)<br/>仅 0x180D (2A37 / 2A38)<br/>独立 MAC 与广播实例 3"]
    end

    T <-->|"FTMS 数据 / 控阻"| TC
    HR -->|"2A37 Notify"| HRC
    SCAN -.->|"按需发现/匹配"| TC
    SCAN -.->|"独立扫描调度"| HRC

    TC --> TB
    HRC --> ARB_HR
    ARB_HR -->|"通道 ② (可选 EP0/EP1)"| TB
    ARB_HR -->|"通道 ① (1Hz Notify)"| HRO

    TB -->|"0x2AD2 (8B 或 9B)"| EP0
    TB -->|"0x2AD2 (8B 或 9B)"| EP1
    HRO -->|"仅 role==HR_EP"| EP3
    EP2 <-->|"配置 / 状态 / CMD"| HRE
    HRE <--> CFG
```

---

### 3.2 上行采集、优先级仲裁与双通道下行分发流程

```mermaid
flowchart TD
    TICK(["心率更新 / 采样触发"]) --> CHECK_SIM{"模拟心率开关开启<br/>且 50 <= synth_hr_bpm <= 220?"}

    CHECK_SIM -->|"是"| SRC_SIM["心率值 = synth_hr_bpm<br/>(覆盖真实心率源)"]
    CHECK_SIM -->|"否"| CHECK_LIVE{"hr_client 在线且<br/>距上次包 <= 5s?"}

    CHECK_LIVE -->|"是"| SRC_REAL["心率值 = hr_client_bpm()"]
    CHECK_LIVE -->|"否"| CHECK_STALE{"是否刚超过 5s<br/>stale 超时?"}
    CHECK_STALE -->|"是"| DO_STALE["清零 hr_bpm 并断开重连"] --> SRC_NONE
    CHECK_STALE -->|"否"| SRC_NONE["无有效上行心率 (hr_up = 0)"]

    SRC_SIM --> ROUTE_CH1
    SRC_REAL --> ROUTE_CH1
    SRC_NONE --> ROUTE_CH1

    subgraph CH1["通道 ①：独立蓝牙心率广播 (EP3: XXPRO-HR)"]
        ROUTE_CH1{"HR_OUT_BLE_ADV 开启?"}
        ROUTE_CH1 -->|"否"| CH1_OFF["停止 EP3 广播 / 断开 EP3<br/>隐藏 0x180D"]
        ROUTE_CH1 -->|"是"| CH1_VAL{"有效心率 > 0?"}
        CH1_VAL -->|"否"| CH1_ZERO["静默不发 0 bpm Notify<br/>(若勾选暂停选项则停播 EP3)"]
        CH1_VAL -->|"是"| CH1_ADV["确保 EP3 广播运行<br/>1Hz 向已订阅 EP3 推送 0x2A37"]
    end

    SRC_SIM --> ROUTE_CH2
    SRC_REAL --> ROUTE_CH2
    SRC_NONE --> FALLBACK{"骑行台 0x2AD2<br/>自带心率 > 0?"}
    FALLBACK -->|"是"| SRC_TRAINER["兜底值 = raw.hr_bpm"] --> ROUTE_CH2
    FALLBACK -->|"否"| SRC_ZERO["通道 ② 心率 = 0"] --> ROUTE_CH2

    subgraph CH2["通道 ②：嵌入下行骑行台信号 (FTMS 0x2AD2)"]
        ROUTE_CH2{"对应端点 (EP0 / EP1)<br/>开启了 FTMS 心率嵌入?"}
        ROUTE_CH2 -->|"否"| PKT8["打包 8B 0x2AD2<br/>(Flags = 0x0044, 无心率)"]
        ROUTE_CH2 -->|"是"| CH2_VAL{"通道 ② 心率 > 0?"}
        CH2_VAL -->|"否"| PKT8
        CH2_VAL -->|"是"| PKT9["打包 9B 0x2AD2<br/>(Flags = 0x0244, Bit 9 含心率)"]
    end
```

---

### 3.3 `EP3` GATT 角色隔离与状态迁移（避免 MyWhoosh 0 bpm 冲突）

```mermaid
stateDiagram-v2
    [*] --> Disabled: 默认/通道①关闭

    Disabled --> Advertising: 开启 HR_OUT_BLE_ADV
    Advertising --> Connected: 手机/App/码表连接 EP3 (独立 MAC)
    Connected --> Streaming: 客户端订阅 0x2A37 & 有效心率 > 0
    Streaming --> WaitingHR: 上行心率超时 (>5s) 或断开 (不发 0 bpm)
    WaitingHR --> Streaming: 上行心率恢复 (>0 bpm)
    Connected --> Advertising: 客户端断开 EP3
    Streaming --> Advertising: 客户端断开 EP3
    WaitingHR --> Advertising: 客户端断开 EP3

    Advertising --> Disabled: 关闭 HR_OUT_BLE_ADV (停播)
    Connected --> Disabled: 关闭 HR_OUT_BLE_ADV (断连+停播)
    Streaming --> Disabled: 关闭 HR_OUT_BLE_ADV (断连+停播)
    WaitingHR --> Disabled: 关闭 HR_OUT_BLE_ADV (断连+停播)

    note right of Connected
        隔离约束:
        1. EP0 / EP1 广播不包含 0x180D
        2. hrs_access_cb 仅允许 role(conn) == HR_EP (3)
        3. 非 EP3 请求读写/订阅 0x180D 一律拒绝
    end note
```

---

## 4. 固件资源、协议与数据结构变更设计

### 4.1 NimBLE 资源上限调整（`native/sdkconfig.defaults`）

| 配置项 | 当前值（v3.8.1） | 目标值 | 说明 |
|---|---:|---:|---|
| `CONFIG_BT_NIMBLE_MAX_CONNECTIONS` | `5` | **`6`** | 2 Central（骑行台 + 心率源）+ 4 Peripheral（EP0 + EP1 + EP2 + EP3） |
| `CONFIG_BT_NIMBLE_MAX_EXT_ADV_INSTANCES` | `3` | **`4`** | Instance 0（EP0）、1（EP1）、2（EP2）、3（EP3） |
| `CONFIG_BT_CTRL_BLE_MAX_ACT` | `10` | **`10`** | ESP32-C3 / S3 控制器 Kconfig 合法范围为 `[1, 10]`（设为 12 会被忽略并回退默认值 `6`）；从机连接成功后即停播，10 槽足以支撑 6 路连接 + 并发广播/扫描 |

> **资源提醒**：ESP32-C3 与 ESP32-S3 单核/双核 SRAM 余量不同，6 路并发开启后需在实机上重点观测 `free_heap`、`min_heap` 及射频调度稳定性（尤其是开启 `BLE_GAP_DISC` 扫描与 4 路广播同时运行时）。

### 4.2 数据结构与 Admin GATT 协议扩展

#### 1. `control.h` 枚举与标志位新增

```c
enum endpoint { VIEW = 0, CONTROL = 1, ADMIN = 2, HR_EP = 3, UNKNOWN = 4 };

#define HR_ADV_NAME_MAX 20

/* hr_out_flags 位定义 */
#define HR_OUT_BLE_ADV        0x01u  /* 通道 ①：开启独立蓝牙心率广播 (EP3) */
#define HR_OUT_FTMS_EP0       0x02u  /* 通道 ②：将心率嵌入 EP0 智骑 0x2AD2 */
#define HR_OUT_FTMS_EP1       0x04u  /* 通道 ②：将心率嵌入 EP1 MyWhoosh 0x2AD2 */
#define HR_OUT_PAUSE_WHEN_ZERO 0x08u /* 可选：无有效心率时暂停 EP3 广播 */
```

#### 2. `ADMIN_CONFIG` 帧布局扩展（`124 B → 144 B`，`ver = 1`）

前 `124` 字节保持完全兼容（offset `0..123` 不变，保留 `ep0_name[24]`），在末尾追加 `20` 字节：

| 偏移 | 类型 | 字段 | 默认值 | 说明 |
|---:|---|---|---|---|
| `0..99` | — | 原有字段 | 不变 | 含 `trainer_name[24]`、`ctrl_name[20]`、`hr_name[24]` |
| `100..123` | `char[24]` | `ep0_name` | `""` | EP0 自定义广播名（留空自动跟随上行目标） |
| `124` | `u8` | `hr_out_flags` | `0x00` | 见上表 `HR_OUT_*`（默认关闭，按需勾选 ①/②） |
| `125..143` | `char[19]` | `hr_adv_name` | `"XXPRO-HR"` | EP3 独立蓝牙心率广播名（以 `\0` 结尾，最多 18/19 可见字符） |

> **向后兼容策略**：
> - `admin_access_cb()` 写入 `ADMIN_CONFIG` 时同时兼容 `76 B`（v3.7）、`100 B`（v3.8）、`124 B`（v3.8.3）与 `144 B`（v3.9.0）；写入旧长度时自动保留已有尾部字段不丢失。
> - `config_load_nvs()` 读取 NVS blob 时兼容 `76 B / 100 B / 124 B / 144 B` 自动升级迁移。
> - 当迁移自包含旧 `SYS_FLAG_EXPOSE_HRS (0x08)` 的旧长度（`< 144 B`）配置时，自动映射为 `hr_out_flags |= (HR_OUT_FTMS_EP0 | HR_OUT_FTMS_EP1)`（保持既有内嵌行为，不擅自开启 `EP3`）。
> - `config_sanitize()` 默认 `persist_sim = 0` 时，断电重启仍将 `synth_hr_bpm` 清零。

#### 3. `ADMIN_STATE` 帧布局复用（保持 `76 B` 不变，零破坏兼容）

复用 `offset 72`（`flags3`）与 `offset 75`（原预留字节），无需扩大状态包长度：

| 偏移 | 类型 | 字段 | 说明 |
|---:|---|---|---|
| `72` | `u8` | `flags3` | `b0: hr_live` · `b1: hr_joining` · **`b2: ep3_adv`** · **`b3: ep3_conn`** · **`b4: ep3_sub`** · **`b5: ep0_adv`** · **`b6: ep1_adv`** · **`b7: hr_stale`** |
| `73` | `i8` | `hr_rssi` | 上行心率源 RSSI（dBm，`-127` 表示无连接） |
| `74` | `u8` | `raw_hr_bpm` | 上行心率源原始心率（bpm，0 表示无/超时） |
| `75` | `i8` | `ep3_rssi` | 下行 `EP3 (XXPRO-HR)` 连接 RSSI（dBm，`-127` 表示无连接） |

#### 4. `ADMIN_CMD` 新增指令

| Cmd | 载荷 | 说明 |
|---:|---|---|
| `0x09` | 无 | **立即重连上行心率源**（断开当前心率连接并立即触发扫描重连，回包 `[0x80, 0x09, rc]`） |

### 4.3 代码模块改动清单

| 文件 | 改动摘要 |
|---|---|
| `native/sdkconfig.defaults` | `MAX_CONNECTIONS=6`、`MAX_EXT_ADV_INSTANCES=4`、`BLE_MAX_ACT=10`（C3/S3 硬件上限 `[1, 10]`） |
| `native/main/control.h` / `control.c` | 新增 `HR_EP = 3`、`HR_OUT_*`、`hr_out_flags`、`hr_adv_name`；`ADMIN_CONFIG_LEN` 扩至 `144`（保留 `ep0_name`）；支持 `76B/100B/124B/144B` 迁移解码；`transform_bike_data()` 按端点判断 `HR_OUT_FTMS_EP0` / `HR_OUT_FTMS_EP1` |
| `native/main/hr_client.c` | 支持运动手表 RPA 随机地址连接参数（按广播地址类型 `addr->type` 发起连接）；stale 超时收紧为 `5000 ms` 并清零 `hr_bpm`，上报 `hr_client_is_stale()` |
| `native/main/trainer.c` | 支持 `hr_name="*"` 通配符匹配并额外校验 `ADV_SVC_HRS` 服务标志；当骑行台离线且启用心率转发时，允许独立调度 HRS 扫描（不依赖 `trainer_is_live()`） |
| `native/main/main.c` | `ep[3]` 扩展为 `ep[4]`；为 `EP3` 分配独立随机静态 MAC 掩码（`0x91`）；新增 `configure(3)`（仅广播 `0x180D` + 名称 + Appearance）；恢复 `0x180D` 服务（`0x2A37` + `0x2A38`）并由 `hrs_access_cb()` 严格限定 `role(conn) == HR_EP`；新增 1 Hz `EP3` 通知逻辑（`hr_bpm == 0` 静默）；实现 `CMD 0x09`；`ADMIN_STATE[72]`/`[75]` 填充 `EP0/EP1/EP3` 广播态、`hr_stale` 与 `EP3` RSSI |
| `docs/index.html` / `docs/style.css` / `docs/app.js` / `docs/sw.js` | 配置编解码升级至 `144 B`（兼容读取旧包）；新增独立 **「状态」** 页签全面汇总上行与下行状态；「下行管理」重整「心率转发」双通道独立开关与广播名；「上行设定」补充 `CMD 0x09` 重连心率源 |

---

## 5. 状态总览页面（Status Page）设计

在 Web 控制台新增独立 **「状态」** 页签（`data-tab="status"`，紧邻「仪表盘」之后），在一屏内全面展示上行信号、处理引擎与四路下行信号：

1. **系统总览条**：芯片型号（S3/C3）、固件版本（`v3.9.0`）、运行时长、在线态（真机在线 / 离线模拟 / 待机）、控阻归属（EP1 / EP0 / WEB / 无）、堆内存（当前 / 最低）。
2. **信号流向速览条**：可视化展示 `上行骑行台 / 上行心率源` → `处理与仲裁引擎` → `EP0 / EP1 / EP2 / EP3` 的实时通路状态（通 / 暂停 / 关闭）。
3. **上行信号状态区**（3 张卡片）：
   - **上行骑行台 (`0x1826`)**：连接/断流态、匹配规则、RSSI、原始功率/踏频/速度/自带心率、收包计数 `rx` / 掉线次数、能力位（ERG/SIM/RES）与功率范围、FTMS Granted 与最近 RTT。
   - **上行心率源 (`0x180D`)**：连接/初始化/5s 超时态、匹配规则、RSSI、原始心率 bpm、当前生效心率来源（模拟 / 真实心率带或手表 / 真机兜底 / 无）、快捷按钮「立即重连心率源（`CMD 0x09`）」。
   - **数据处理策略**：当前模式（直通 / 缩放 / 纯模拟）、功率倍率/偏置/平滑窗口、控制权仲裁模式与安全限幅策略。
4. **下行信号状态区**（4 张卡片）：
   - **EP0（镜像观察端 · 智骑 / Garmin）**：启停/广播/连接/订阅徽章、生效广播名、RSSI、转发帧数 `tx0`、控阻权限、心率通道 ② 嵌入状态。
   - **EP1（控阻端 · `XXPRO-CTRL`）**：启停/广播/连接/订阅徽章、生效广播名、RSSI、转发帧数 `tx1`、控阻权限、心率通道 ② 嵌入状态。
   - **EP2（管理端 · `XXPRO-CFG`）**：常驻在线态、当前网页连接态、日志/配置/指令通道状态。
   - **EP3（独立心率广播 · `XXPRO-HR`）**：通道 ① 启停/广播/连接/订阅徽章、生效广播名、RSSI、当前推送心率与静默保护态。

---

## 6. 关键风险、边界条件与验证计划

### 6.1 关键风险与应对

| 风险 | 影响 | 应对措施 |
|---|---|---|
| 6 路并发导致 ESP32-C3 堆内存紧张或射频冲突 | 丢包、断连或重启 | 仅在开启 `HR_OUT_BLE_ADV` 时启动 `EP3` 广播；关闭扫描空闲窗口；实机长跑监控 `min_heap` 与 `drops` |
| 运动手表（Garmin 等）使用 RPA 地址与 Scan Response 名字 | 连接失败或找不到手表名 | `hr_client_connect()` 保留原始 `ble_addr_t`（含 `type`）连接；主动扫描解析 Scan Response 设备名 |
| 下游 App 缓存旧版 `EP1` GATT 表仍看到 `0x180D` | 误识 0 bpm 心率带 | 保持 `EP1` 无 `0x180D`；`EP3` 独立 MAC；必要时在实机验收说明中提示重配 `XXPRO-CTRL` |
| 心率带脱落 / 手表退出广播后发出 0 bpm | 训练记录异常拉低均值 | 上行 `5 s` stale 清零；通道 ① 静默不发 `0x2A37`；通道 ② 自动回退 8 字节无心率 `0x2AD2` |
| 缓存旧版 PWA 写入 `76 B` / `100 B` / `124 B` 配置 | 覆盖丢失新增字段 | 固件 `admin_access_cb()` 按写入长度保留尾部 `hr_name` / `ep0_name` / `hr_out_flags` / `hr_adv_name`；`sw.js` 保持 Network-First |

### 6.2 三阶段验证计划

> **验收口径区分**：严格区分「离线单测」「固件编译」「实机验收」，未完成实机测试前不勾选实机项。

1. **离线模拟验证（`node native/tests/run_tests.cjs`）**
   - `config_encode` / `config_decode` 覆盖 `144 B` 往返与 `76 B / 100 B / 124 B → 144 B` 兼容迁移；
   - `hr_out_flags` 四种组合矩阵（全关 / 仅 ① / 仅 ② / ①+② 双开）与 `EP0/EP1` 作用域隔离；
   - `hr_bpm == 0` 静默保护（`0x2AD2` 回退 8 字节、不发 `0x2A37`）；
   - 心率优先级（模拟 50–220 bpm > 真实心率带 > 骑行台自带兜底）；
   - `riscv32-esp-elf-gcc -std=c11 -Wall -Wextra -Werror` 严格零警告编译与 `esp-clang` `static_assert`；
   - 纯 Node Mock WebBLE UI 冒烟测试覆盖新卡片开关、通道名与 `EP3` 状态渲染。
2. **双芯片固件构建**
   - 分别编译 `esp32c3 bridge` 与 `esp32s3 bridge`，核对 Flash 分区余量（C3 须在 `1.5 MB` `factory` 分区内）及静态内存占用。
3. **实机验收清单（待上板确认）**
   - [ ] **上行兼容**：分别连接真实胸带/臂带心率带与运动手表（如 Garmin Forerunner 255 心率广播），稳定显示原始 bpm 与 RSSI；
   - [ ] **通道 ① 独立广播**：仅开启通道 ① 时，MyWhoosh / 码表心率列表中仅出现 `XXPRO-HR` 且数值正确，**`XXPRO-CTRL` 不再出现 `0 bpm`**；
   - [ ] **通道 ② FTMS 嵌入**：仅开启通道 ② 时，`XXPRO-CTRL` / `EP0` 的 `0x2AD2` 正常带心率，独立心率广播不出现；
   - [ ] **双通道同开 & 6 路并发**：骑行台 + 心率源 + EP0 + EP1 + EP2 + EP3 同时在线运行 ≥ 30 分钟，确认无断线、`min_heap` 余量充足、RTT 与丢包率正常；
   - [ ] **断流保护**：摘下心率带或关闭手表心率广播，5 秒后不再向下游推送 `0 bpm`；重新打开后自动重连恢复；
   - [ ] **无骑行台独立转发**：断开骑行台且关闭骑行台模拟时，仍可独立完成心率源连接与 `XXPRO-HR` 广播输出。
