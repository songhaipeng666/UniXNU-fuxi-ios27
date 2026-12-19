# 蜂窝数据：现网方案接入与板级移植清单

生成时间：2026-12-19 20:10:36
适用设备：Xiaomi 13 (fuxi, SM8550) / iOS 27.0.1 (24A446, iPhone18,3 V57AP)

## 一、现网方案依据

| 项 | 内容 |
| --- | --- |
| 官方组件 | `UniXNU/QcomSdx70Baseband` @ `d9af5fa67daa0610aaed5bac454368c83d170ce0` |
| 来源 | `breezeczz/unixnu-xigua`（一加 Ace 2 Pro PJA110 / OP5943L1，同为 SM8550） |
| 目标 OS | iOS 27.0.1 (`24A446`)，与本仓库 `ios-27.0.1-24A446-v57ap` profile 一致 |
| 官方文档 | unixnu.com/zh/drivers/qcom-sdx70-baseband、unixnu.com/zh/porting/baseband |
| 核心能力 | SM8550 MPSS 经 PAS/SMEM/SMP2P 启动、GLINK/QRTR QMI 控制通道、双卡 CBD `0x4f`、QMI NAS `0x0044 -> 0x0040` 运营商名称桥接、AP-IMS、Skywalk `pdp_ip` |

xigua 主线实机记录（README，2026-12-06 主线）：修复 CBD TLV `0x4f` 遗漏与 NAS 名称转发后，
锁屏/状态栏稳定显示运营商 + 5G 信号格；`coachz_bb_data.h` 完成 DPM/WDA/WDS 绑定，
`pdp_ip` 蜂窝 IPv4 网页加载通过；IPv6、APN 编辑、长连接待验收。

## 二、本次接入内容（安全边界）

- `feeds.toml` 新增 `QcomSdx70Baseband` 的 `kind = "refer"` 源，pin 到上面的提交。
  **refer 源只声明来源、不参与编译**，因此不会改变当前任何构建产物。
- **刻意没有**把它加入 `board.toml [components].include`：组件需要板级传输、固件、
  ADT 节点与 CommCenter 策略配套，提前 include 会让 `package.yml` 构建失败。
- **刻意没有**：改 kernel_args / patches / workflow / 分区 / 触发新 Actions run。
  当前 run 50480836884 的 head 仍是 `0bd6fde2b7`，本提交不影响它。

## 三、本仓库现状与硬约束

1. `board.toml` include 已含 `Ath12kWifi`、`AppleKeyStoreState`、`QcaBluetooth` 等，
   无任何 baseband 组件；`feeds.toml` 之前只有 sm8550 / ShengUfs / QcomXnuUsbDebug /
   FuxiFtsTouch / ShengHidInput / QcomDwc3 六个源。
2. **cmdline 只剩 4 字节**：`board.toml kernel_args` 约 970 B，`usb_debug=true` 替换后
   996 B / workflow 上限 1000 B。任何新增 boot-arg（如 `enable-jobs=...`）都会触发
   "kernel_args too long with usb_debug" 失败 → 后续改动必须走源码默认值，而非加参数。
3. **`lite=1` 禁用了 CommCenter**：`package/BootWatchdogPolicy.c` 的 `lite_jobs` 含
   `com.apple.CommCenter`，而蜂窝必须由 CommCenter 驱动。源码虽支持 `enable-jobs`，
   但受上一条限制无法通过 cmdline 传入。
4. `qcom-usb-debug=1` 独占唯一 DWC3 端口（CDC 串口日志）。蜂窝走 PCIe/MHI，
   与此不冲突；冲突的是 CarPlay（现网无 iAP2/MFi 方案，仍不可用）。
5. 专有固件必须来自本机：`modem_a` FAT 里的 MBA/MPSS、原厂 FSG/EFS/NV，
   需在 `proprietary-files.txt` 记录来源、哈希与打包路径。

## 四、板级移植清单（按官方 5 步 + 本仓库约束）

### 1. 平台内存与 DMA
modem 电源、复位、时钟、互连投票、中断、固件保留内存、SMMU stream、EFS/NV 存储；
按地址转换模式提供 DMA 地址与缓存维护。参考 xigua `kernel/modem/owner/QcomGlink.c`、
`XiguaMpssBoot.cpp`。

### 2. 启动 modem 并建立 QMI
加载板级 MBA/MPSS 固件 + 本机原厂 FSG/EFS/NV；确认 SMP2P 就绪；建 GLINK/QRTR，
跟踪 QMI 服务发布/移除；IPA/GSI 端点在 `ipa-setup-ready` 后建立，QMI 完成
INIT_DRIVER / INIT_COMPLETE。参考 `UniXNU/QcomSdx70Baseband/owner/`。

### 3. iOS 桥接层
发布 `AppleBaseband`、`AppleBasebandPCIControl` 与每通道 `AppleBasebandPCIInterface`，
匹配 `pbl`/`sahara`/`qmux1`/`qmux2`；`coachz_baseband_configure(send, del_client)` 转发
QRTR 服务变化，传输线程 `coachz_baseband_poll`；CTL 分配 QMI 客户端与本地 QRTR 端口；
BSP 0xb001 返回芯片 ID/序列号；CommCenter 的 EF_ICCID/EF_IMSI 转 BCD，经激活
TLV `0x42`/`0x43` 供运营商匹配。参考 `wds-bridge/baseband/coachz_baseband.cpp` 及
`CommCenter*.inc` 系列。

### 4. ADT 节点与产品身份
加入蜂窝 ADT 节点与产品属性，让 launchd 选蜂窝版 CommCenter。官方示例为
`/chosen/coachz-baseband`、`/baseband`、`baseband-chipset = mav16`、
根节点 `compatible = J121AP`；**需按 fuxi + V57AP 的 IPSW/基带 ABI 重新适配**，
保持显示身份属性不变。

### 5. 数据通路
`coachz_bb_data.h`：第一个 WDS 客户端绑定前经 DPM 打开 IPA 硬件端口，配置 WDA
raw IP/QMAPv4，将苹果 PCIe 端点 `{3,4}` 转 embedded `{4,1}`，WDS 会话绑 QMAP mux；
`coachz_bb_pdp.cpp` 为 mux 1..4 注册 `pdp_ip0..3`（MTU 1492），注册 PF_INET 与
PF_INET6 的 protocol plumber。地址/路由/DNS/MTU 接到 `pdp_ip`。

### 6. CommCenter 策略（本仓库特有）
- 方案 A（推荐，零 cmdline 开销）：从 `BootWatchdogPolicy.c` 的 `lite_jobs` 移除
  `com.apple.CommCenter`，仅在基带就绪后一起启用。
- 方案 B：在 kernel_args 里腾出字节后用 `enable-jobs=com.apple.CommCenter`。
- 若 CommCenter 因缺 Apple postponement ticket 阻塞 Internet 上下文，用
  `coachz_cellular_compat.py`（官方 QcomBaseband README）生成哈希核对的补丁副本、
  签名与 trust cache，并让固件归档、ADT 摘要和 trust cache 集合携带它们。

### 7. 打包与记录
`components.toml` 与主仓 `drivers/QcomSdx70Baseband` submodule 固定同一提交；
苹果固件打包挂载到 ABM/BBUpdater 读取位置；`porting.toml` 分别记录 modem 启动、
QMI、SIM 身份、网络注册、数据、复位、eSIM。

## 五、验证顺序（全程 fastboot boot 内存启动，不写分区）

1. 串口确认 modem 启动 / QRTR 服务 / QMI 回复；
2. CommCenter 读到 EF_ICCID、EF_IMSI 与设备身份；
3. 状态栏出现运营商与信号格（NAS `0x0044 -> 0x0040` 桥接生效）；
4. `pdp_ip` 获得地址、路由、DNS，IPv4 网页加载；
5. 依次验证发送/接收/断开/飞行模式/modem 复位；IPv6 与 eSIM 另计。

## 六、本次未做的事（如实）

未把组件加入 include；未改 kernel_args、patches、workflow；未触发/取消任何 Actions run；
未取用任何专有固件；未 flash/erase/format；未重启手机。手机当前在安卓正常开机。
