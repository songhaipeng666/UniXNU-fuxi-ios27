# 蜂窝数据：现网方案接入、硬阻塞修复与板级移植清单

更新时间：2026-12-19 21:25
适用设备：Xiaomi 13 (fuxi, SM8550) / iOS 27.0.1 (24A446, iPhone18,3 V57AP)

## 一、现网方案依据

| 项 | 内容 |
| --- | --- |
| 官方组件 | `UniXNU/QcomSdx70Baseband` @ `d9af5fa67daa0610aaed5bac454368c83d170ce0` |
| 来源 | `breezeczz/unixnu-xigua`（一加 Ace 2 Pro PJA110 / OP5943L1，同为 SM8550） |
| 目标 OS | iOS 27.0.1 (`24A446`)，与本仓库 `ios-27.0.1-24A446-v57ap` profile 一致 |
| 官方文档 | unixnu.com/zh/drivers/qcom-sdx70-baseband、unixnu.com/zh/porting/baseband |
| 核心能力 | SM8550 MPSS 经 PAS/SMEM/SMP2P 启动、GLINK/QRTR QMI 控制通道、双卡 CBD `0x4f`、QMI NAS `0x0044 -> 0x0040` 运营商名称桥接、AP-IMS、IPA v5.5 / GSI QMAPv5 `pdp_ip0..3` |

xigua 主线实机记录（README，2026-12-06 主线）：修复 CBD TLV `0x4f` 遗漏与 NAS 名称转发后，
锁屏/状态栏稳定显示运营商 + 5G 信号格；`coachz_bb_data.h` 完成 DPM/WDA/WDS 绑定，
`pdp_ip` 蜂窝 IPv4 网页加载通过；IPv6、APN 编辑、长连接待验收。

xigua 的 `board/board.toml [components].include` 里**也没有** baseband 组件，官方 README 明确
「Device builds integrate `owner/` and `wds-bridge/baseband/` into the SM8550 XNU kernel target
alongside vendor MPSS firmware and NV/EFS partitions listed in the device repository's
`proprietary-files.txt`」——即蜂窝栈是直接编进 XNU kernel target，不是通过 UniXNU component 系统。

## 二、组件源码验证（本轮新增，实机之外的硬证据）

下载组件全部 39 个 blob（468090 B）到工作区 `QcomSdx70Baseband/`，按官方 README 的双命令编译运行：

```
clang   -std=c11   -Wall -Wextra -Werror -fsanitize=address,undefined \
        -I wds-bridge/baseband -I owner tests/test_sdx70_baseband.c -o /tmp/test_sdx70_c
clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
        -I wds-bridge/baseband -I owner -x c++ tests/test_sdx70_baseband.c -o /tmp/test_sdx70_cpp
```

C11 与 C++17 均 5/5 PASS（ASan + UBSan 无报错）：
`XiguaBasebandControlContext`（64-bit monotonic ms）、`XiguaBasebandQueueBounds`、
`coachz_bb_data`（dual-SIM & format readiness）、`XiguaNasPlmnName`（0x0044 -> 0x0040）、
`XiguaNasImsPref`（AP-IMS/VoNR/UAC/WDS fail/DAD）。结论：协议层源码是活的、可复用的，
缺的是板级集成与固件，不是代码本身。

## 三、本机串口实证（为什么现在没有蜂窝）

`serial9.log`（boot-cool3.img 内存启动）里的相关原始行：

- `[fuxi-qrtr] st 3 in 19 data 7 ... loc 7/7 node 5 svcs 11 up 1 down 0 unrouted 0
  "2b:1402 f:2001 42:4a01 33:501 18:101 f:2101 33:901 301:1 f:2"`
  → QRTR 已起、11 个服务，但全是 ADSP 服务定位条目，**没有 QMI NAS / WDS / UIM，也没有 IPA 端点**。
- `[fuxi-adsp] ... "open: pcie_drv mhi_sat sleepmonglink-apps-adsp LOOPBACK_CTL_LPASS PMIC_LOGS_ADSP"`
  → PCIe/MHI 通道在 ADSP 侧已就绪，蜂窝走 PCIe/MHI 与 `qcom-usb-debug=1` 独占的 DWC3 不冲突。
- 全量日志中 `rmnet` / `pdp_ip` / `sahara` / `ICCID` / `IMSI` / `CommCenter` 命中数为 0。

与早前 `rmnet=0` / `QMI_WDS=0` 的诊断一致：**modem 没被 PAS 冷启动、没有 SIM 身份、
没有数据面接口**。这不是 boot-arg 能打开的开关。

## 四、本仓库现状与硬约束

1. `board.toml [components].include` 含 `Ath12kWifi`、`AppleKeyStoreState`、`QcaBluetooth` 等，
   无任何 baseband 组件；`feeds.toml` 已有 7 个 source，其中 `QcomSdx70Baseband` 是
   `kind = "refer"`（只声明来源、不参与编译）。
2. **cmdline 只剩 4 字节**：`board.toml kernel_args` 约 970 B，`usb_debug=true` 替换后
   996 B / workflow 上限 1000 B。任何新增 boot-arg（`enable-jobs=...`、`cellular=1` 等）
   都会触发 "kernel_args too long with usb_debug" 失败 → 后续改动必须走**源码默认值或编译期开关**。
3. `qcom-usb-debug=1` 独占唯一 DWC3 端口（CDC 串口日志），与蜂窝 PCIe/MHI 不冲突；
   冲突的是 CarPlay（现网无 iAP2/MFi 方案，仍不可用）。
4. 专有固件必须来自本机：`modem_a` 里的 MBA/MPSS、原厂 FSG/EFS/NV，
   需在 `proprietary-files.txt` 记录来源、哈希与打包路径。**本轮未取用任何专有固件。**
5. `board.toml` 的 dyld patch 注释提到 "disabled CommCenter"（`UIDictationController` 强制走
   return-nil 规避 `_UIDictationTelephonyMonitor` 风暴）。启用 CommCenter 后该 patch 仍安全，
   但蜂窝构建必须同时具备 baseband 内核栈，否则 CommCenter 空转、无 modem 可用。

## 五、板级移植清单（官方 5 步 + 本仓库约束）

### 1. 平台内存与 DMA
modem 电源、复位、时钟、互连投票、中断、固件保留内存、SMMU stream、EFS/NV 存储；
按地址转换模式提供 DMA 地址与缓存维护。参考 `owner/QcomGlink.c`、`owner/XiguaMpssBoot.cpp`。

### 2. 启动 modem 并建立 QMI
加载板级 MBA/MPSS 固件 + 本机原厂 FSG/EFS/NV；确认 SMP2P 就绪；建 GLINK/QRTR，
跟踪 QMI 服务发布/移除；IPA/GSI 端点在 `ipa-setup-ready` 后建立，QMI 完成
INIT_DRIVER / INIT_COMPLETE。

### 3. iOS 桥接层
发布 `AppleBaseband`、`AppleBasebandPCIControl` 与每通道 `AppleBasebandPCIInterface`，
匹配 `pbl`/`sahara`/`qmux1`/`qmux2`；`coachz_baseband_configure(send, del_client)` 转发
QRTR 服务变化，传输线程 `coachz_baseband_poll`；CTL 分配 QMI 客户端与本地 QRTR 端口；
BSP 0xb001 返回芯片 ID/序列号；CommCenter 的 EF_ICCID/EF_IMSI 转 BCD，经激活
TLV `0x42`/`0x43` 供运营商匹配。参考 `wds-bridge/baseband/coachz_baseband.cpp` 及
`CommCenter*.inc` 系列（16 个 inc）。

### 4. ADT 节点与产品身份
加入蜂窝 ADT 节点与产品属性，让 launchd 选蜂窝版 CommCenter。官方示例为
`/chosen/coachz-baseband`、`/baseband`、`baseband-chipset = mav16`、
根节点 `compatible = J121AP`；**需按 fuxi + V57AP 的 IPSW/基带 ABI 重新适配**，
保持显示身份属性不变。

### 5. 数据通路
`coachz_bb_data.h`：第一个 WDS 客户端绑定前经 DPM 打开 IPA 硬件端口，配置 WDA
raw IP/QMAP，将苹果 PCIe 端点 `{3,4}` 转 embedded `{4,1}`，WDS 会话绑 QMAP mux；
`coachz_bb_pdp.cpp` 为 mux 1..4 注册 `pdp_ip0..3`（MTU 1492），注册 PF_INET 与
PF_INET6 的 protocol plumber。地址/路由/DNS/MTU 接到 `pdp_ip`。

### 6. CommCenter 策略（本轮已修，见第六节）
`lite=1` 时 `package/BootWatchdogPolicy.c` 把 `com.apple.CommCenter` 写进
`/private/var/db/com.apple.xpc.launchd/disabled.plist`。蜂窝必须让 launchd 启动它。
源码虽支持 `enable-jobs` boot-arg，但受第四节第 2 条限制**不能走 cmdline**。

### 7. 打包与记录
`components.toml` 与主仓 `drivers/QcomSdx70Baseband` submodule 固定同一提交；
苹果固件打包挂载到 ABM/BBUpdater 读取位置；`porting.toml` 的 `cellular` area 记录
modem 启动、QMI、SIM 身份、网络注册、数据、复位、eSIM。

## 六、本轮已落地的修复（不改当前构建行为）

### 6.1 `package/BootWatchdogPolicy.c` 编译期门控
在 `lite_jobs` 首行把 `com.apple.CommCenter,` 独立到 `#ifndef FUXI_CELLULAR_BRINGUP` 中：

```c
static const char lite_jobs[] =
 "com.apple.locationd,"
#ifndef FUXI_CELLULAR_BRINGUP
 /* ... comment ... */
 "com.apple.CommCenter,"
#endif
 "com.apple.photoanalysisd,..."
```

- **默认构建（不定义宏）**：用 clang host harness 实测 `lite_jobs` 为 837 B，与原文件
  **逐字节一致** → 所有现有 boot 镜像 / 正在跑的 Wi-Fi 构建行为完全不变。
- **蜂窝构建（`-DFUXI_CELLULAR_BRINGUP=1`）**：`lite_jobs` 816 B，只少
  `com.apple.CommCenter,`（21 B），launchd 会启动 CommCenter。
- **零 boot-arg / cmdline 开销**，绕开 1000 B 上限。补丁留档 `cellular_bringup.patch`
  （`git apply --check` 通过），也可直接在 kernel target 的编译参数里加宏。

### 6.2 `porting.toml`
新增第 15 个 `[[area]] id = "cellular"`（`status = "planned"`），含 8 条无冲突的 `paths`、
7 个必需字段与 2 条 source evidence（官方组件仓库 + 本文档），把 QRTR 11 服务无 NAS/WDS、
`pcie_drv`/`mhi_sat` 就绪、kernel_args 4 B 余量等实测结论写入结构化记录；
同时在 `diagnostics` findings 追加门控修复的说明，满足 porting-record CI 的同提交更新要求。
用官方 `scripts/porting-record.py` 的 `validate()` 校验通过。

### 6.3 没有动的东西
**未**把组件加入 `board.toml include`、**未**改 kernel_args / patches / workflow / feeds.toml、
**未**取专有固件、**未**触发或取消任何 Actions run、**未** flash/erase/format、**未**重启手机。
正在跑的 Wi-Fi 修复构建 `50490453249`（head `37f070d9`）不受影响。

## 七、为什么这轮不能"直接让蜂窝数据可用"

完整蜂窝需要同时满足：把 39 个文件 / 468 KB 的 `owner/` + `wds-bridge/baseband/` 编进
SM8550 XNU kernel target（改主仓构建脚本）、提取本机专有 modem 固件与 NV/EFS、加 ADT 节点、
启用 CommCenter、注册 `pdp_ip` 网络栈。任何一步单独做都不会产生蜂窝数据，而提前 include
会直接搞坏 `package.yml` 构建。因此本轮选择把所有**本仓库侧可修的前置阻塞**修掉并把
组件验证到可复用状态，把剩余工作收敛成一条可执行的构建路径。

## 八、验证顺序（后续蜂窝构建，全程 fastboot boot 内存启动，不写分区）

1. 串口确认 modem 冷启动 / QRTR 服务发布 / QMI 回复（对照第三节基线：现在只有 11 个 ADSP 服务）；
2. CommCenter 读到 EF_ICCID、EF_IMSI 与设备身份；
3. 状态栏出现运营商与信号格（NAS `0x0044 -> 0x0040` 桥接生效）；
4. `pdp_ip0` 获得地址、路由、DNS、MTU 1492，IPv4 网页加载；
5. 依次验证发送/接收/断开/飞行模式/modem 复位；IPv6 与 eSIM 另计。
