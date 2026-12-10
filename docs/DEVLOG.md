# 开发日志

> 只记录开发过程与遗留项；使用说明见 [README](../README.md)，完整版本史见 [CHANGELOG](CHANGELOG.md)。

---

## 2026-12-09 · STAPLE 追踪 AF 移植（P0–P4，功能已验证）

### 背景

上游 Kevin 的 STAPLE 实现在 `a7r3-ram-extension-menu` 的 **`feat/native-tab7-a1`** 分支
（commit `0a9cf284`），只针对 A7R3 v3.10。本机是 A7R3A（fw1.00），需要重新定位站点。

### 阶段与结果

| 阶段 | 内容 | 结果 |
|---|---|---|
| P0 | 离线把 13 个站点从 R3 换算到 R3A（代码区 **+0xEF54**），逐字节校验 | ✅ 9 个代码站点 + 1 个数据表项 + 16B 钩子全部命中 |
| P1 | 只读探针上机，核对运行镜像与离线镜像 | ✅ `sites orig=9 patch=0 other=0` |
| P2 | 启用/还原模块（`stop_machine` + 字节门 + 回读 + 回滚） | ✅ 11 处落地并回读，`rmmod` 干净还原 |
| P3 | 行为验证（人像 ⇄ 动物切换） | ✅ `human=70 animal=1216`，不崩 |
| P4 | 并入 FL4（`FD_STAPLE=0x7E63`）+ 菜单三页开关 | ✅ 菜单开关 → `staple=1 hits=12171,2178` |

### 关键地址（R3A，已实机验证）

| 项 | 值 |
|---|---|
| 代码站点 | `63B13858` / `63B157B2` / `63B16288` / `63B1BD6C` / `63B1BDCE` / `63B1346E` / `63B1B662` / `63B1660A` / `63B1C688` |
| API 表项 | `64715200`（`63B16061` BT → `63B15F81` STAPLE） |
| 16B 功能钩子 | `63B12B24`，恢复点 `63B12B35` |
| 宿主对象（固件静态） | guard `643C87F8` / face `643C8820` / animal `643C882C` |
| face ctor | `63B125F9`（Thumb） |

细节与证据见 [STAPLE-R3A.md](STAPLE-R3A.md)。

### 期间的两次返工

1. **宿主对象改错**：一开始把宿主编成 `0x643CA81C`（按数据段 delta 推算），实测那片是固件的
   `0x1C` 步长数组；随后改用 `__kmalloc` 自建对象 → **切到动物时相机崩溃**。
   最终确认固件本来就有静态对象（`guard/face/animal = 643C87F8/643C8820/643C882C`，
   间距与 Kevin 的 R3 布局完全一致），改回 Kevin 的结构后正常。
2. **USB 驱动**：项目自带 `wdi-simple` 装的 libusb-win32 **1.4.0** 在本机 `libusb_open` 一直
   Access denied（`\\.\libusb0-*` 符号链接不存在）；改用 **Zadig 2.8** 手动绑一次后正常。
   据此本轮改了驱动政策（见下）。

### 第二次返工：两个"上游没有"的改动导致开关失效

实机反馈：STAPLE 开一段时间后**菜单卡在「开」**；拔电池重新注入后**开不了**。
把 Kevin 的分支拉下来逐行比对后，发现是我加的两处上游根本没有的东西：

| 我的改动 | 上游 | 后果 |
|---|---|---|
| 改 API 表行 `0x64715200` | **改 BT 派发序言 `0x63B16060`**（`F0B5`→`8EE7`） | 表在 `.data`，**休眠恢复会被固件重置回 BT**，代码站点仍是补丁 → 混合态 → 拒绝切换 |
| `hosts_ready()` 要求 animal vptr 已就绪 | **没有这道检查** | 冷启动后 animal vptr 是 0 → 永远拒绝 → 开不了 |

修正（已对齐上游）：

- 站点 2 从"改 API 表"改成"改 `0x63B16060` 的序言"（`b 0x63B15F80`，编码 `8EE7` 与 R3 版相同，
  `verify.py` 解码断言）；
- 删除 `hosts_ready()` 及动物分支的空 vptr 跳过逻辑；
- 字节门只看 **10 个代码站点 + 16 B 钩子**（与上游 `probe_live` 一致，不再看 API 表）；
- 用户态：查询失败时不再保留旧值（原来会卡在「开」）。

**结果**：改回上游结构后实机确认正常 —— 冷启动可开关、休眠唤醒后仍可控制、人/动物切换不崩。
STAPLE 这一项闭环。

### 本轮改动清单

**内核**
- `kmod/fl4/fl4.c`：新增 STAPLE 段（站点表、trampoline、`stop_machine` 原子切换、回读/回滚），
  `STAT` 行追加 `staple=` 与 `hits=`；fd 放行范围扩到 `0x7E63`。
- `kmod/fl4/fl4_abi.h`：新增 `A7R3_LUT_FD_STAPLE (0x7E63)` 与 `CMD_OFF/ON/QUERY/HITS`。
- `kmod/fl4/a7r3_staple_data.h`：**新增**，站点表与安全逻辑（由离线工具生成）。

**用户态**
- `local/modules/a7r3_staple_track.c/.h`：**新增**，开关（与 `a7r3_bulb14.c` 同构）。
- `local/modules/a7r3_native_tab7.c`：菜单改三页；第 2 页加「STAPLE 增强」；`NODE_LUT_*` 指向第 3 页。
- `local/a7r3a_entry.c`：注入时登记 STAPLE 状态、`quit` 路径还原。
- `local/a7r3a_stubs.c`：加 STAPLE 弱桩。
- `build.ps1`：编译列表加入 `a7r3_staple_track.c`。

**驱动/脚本**
- `host/win_driver/zadig-2.8.exe`：**新增**，随包分发（Akeo 签名，见 README 许可）。
- `host/win_usb_driver.py`：`check-camera` 只检查不安装；MSC 未绑定时给 Zadig 指引；
  `zadig-path` 自检。
  （**没有**动 `A7R3_MSC_PID`：它本来就是 A7R3 的 `0x0BFF`，A7R3A 的 `0x0D99` 不参与选择逻辑，
  设备是按 class/service 匹配的。曾一度误改，已撤回。）
- `test.ps1`：`-OneClick` 改为「检查驱动」，不再自动装/还；`-Arm` 改为拉起随包 Zadig。

### 遗留 / 下一步

| 项 | 状态 | 说明 |
|---|---|---|
| **STAPLE 追踪 AF（含开关/休眠唤醒）** | ✅ 已验证 | 2026-12-09 用户实机确认正常；站点表见 [STAPLE-R3A.md](STAPLE-R3A.md) |
| STAPLE 主观对比（开/关跟踪稳定性） | ⏳ 可选 | 代码路径已确认在跑（`hits` 增长），是否"更稳"由实拍决定 |
| 画幅遮罩 / 原生 4:3 / GetDispType | ❌ 待返工 | 见下方"历史移植失败项复盘"的返工顺序 |
| 站点 11–13（AlgStaple，视频 work buffer） | ⬜ **待新会话从头研究** | 上一轮的研究记录已按要求全部删除；此处不留任何结论、地址或推测，避免误导下一次分析 |
| 手机端（`a7r3-toolkit`） | ⏳ 不同步 | 等再加几个新功能后一起对齐 |
| 两个仓库推送 | ⏳ 不推 | 本次全部改动只在本地 |
| `check-camera` 成功路径 | ⏳ 待验 | 验证时相机未连接，只验证了"未连接→返回 2" |

### 环境备忘

- 相机接入：USB 大容量存储在 **Zadig 2.8 绑定 libusb-win32** 后可用；
  Service Mode（`0336`）由注入器自动补绑（这条路仍用项目自带的 wdi-simple，实测可用）。
- 本次调试用的临时工具在 `C:\dsh workspace\staple\`（离线站点表、验证脚本、探针/启用模块），
  **未并入本仓库**，以后要复用可直接编译。

---

## 2026-12-09 · 历史"移植失败"项复盘

起因：STAPLE 的两次故障查明是"我加了上游没有的东西"。于是把此前标记为"失败/下线/未定位"
的项目逐个与上游（`Kevin2651486613/a7r3-ram-extension-menu`，已 clone 到本地对比）核对。

| 项目 | 上游 | 我们 | 性质 |
|---|---|---|---|
| **STAPLE** | 13 站点；改 `.text` 序言（`0x63b0710c` `f0b5`→`8ee7`）；**无**宿主校验 | 加了 `hosts_ready()`；把 `.data` API 表当补丁点 | **偏离上游结构**（已修） |
| **原生 4:3** | `a7r3_aspect43.c` 28,519 B，20+ 个 GOT / 节点树 / 尺寸表偏移 | **从未移植该文件**（`build/src/modules` 无、`build.ps1` 不编译）；自写用户态菜单 + 猜内核数据地址 → V1.70 下线 | **没移植上游实现** |
| **画幅遮罩** | `a7r3_frame_mask.c` 18,634 B，完整 | 已编译、实机钩子**确认被调用**（`SDK_MASK_HITS` 增长），且已解出 `Pas_Grid` 在 `self+0x1BC`、GW/GH 在 `+0x1C8/+0x1CC` | **半途而废**，非地址不可解 |
| **回放对焦框 GetDispType** | 表给出 `GOT 0x008CC9D4` / `REAL 0x003CDC45`（Thumb） | rebase 表判 `VU2_GET_DISP_TYPE_GOT` = **REJECT**、`REAL` = **CARRIED** 且注"mid-function"，用 `-DA7R3A_PB_NO_DISPTYPE` 关闭 | **偏移未按语义重解** |

### 结论

1. **没有一项是"固件结构不同"导致的**。对象布局、成员偏移、调用约定与 R3 一致。
2. 失败集中在两类：
   - **自己发明上游没有的中间层/校验**（结构偏离）；
   - **用 delta 代替语义定位**，解不出就放弃（偏移未按 R3A 重解）。
   不代表结构不同。
4. 规则已写进 [LESSONS.md](LESSONS.md) §三：结构照上游、偏移按 R3A 语义重解、
   delta 只用于验证、解不出就标未定位。

### 建议返工顺序

1. **画幅遮罩**（最接近完成：钩子已通、结构已解，只差绘制链最后一环）；
2. **4:3**（整份搬 `a7r3_aspect43.c`，按语义 rebase 20+ 个偏移）；
3. **GetDispType**（从 R3A 的 `ViewSinglePb` vtable 反查真实入口，弃用 CARRIED）；

