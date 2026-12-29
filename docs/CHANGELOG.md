# 版本更新记录（完整历史）

> 适用：**ILCE-7RM3A（A7R3A）**，fw 1.00 / build `37161_01.2021032401`
> 最近几版在 [README](../README.md) 里，这里保留全部历史。

---

## 2026-12-29（触摸/遮罩修复 + 菜单精简，实机回归）

- 修复触摸滑动误触：设置菜单的 tap 判定新增起点/终点位移阈值（单轴 10px）；
  超过阈值只保留竖向 popup 翻页和 gesture 模块的左右/上下滑动，不再合成点击。
  极短触摸的孤立抬起恢复、250ms 同位置去重、顶部标签快速连点、右下返回和 Fn 触摸保持。
- 画幅遮罩只需 `/tmp_bt/addon_grid` 一个门：删除 `addon_griddraw`、`addon_griddraw2`、
  `addon_gd1/gd2/gd3`、`addon_gridnodraw/nohook/size` 等隐藏调试门，绘制路径直接调用
  `lines_set_num / lines_draw / set_color`，不再做门文件 I/O。
- 菜单精简（2026-12-29 实机清单）：
  - 删除直驱对焦包围（旧 opt-in 第 6 页）、4:3 空操作遮罩项、焦点记忆 A/B、
    包围曝光·胶片包围、恢复拍摄辅助默认参数、第 5 页重复的物理 EV 屏蔽；
  - 删除旧独立 opt-in 门 `addon_evdial`/`addon_config`/`addon_focus`（由 SA2 统一安装/卸载）
    和未验证的 LCD60 探针；
  - 定时 B 门 HDR 与 B 门 14-bit RAW 合并为第 4 页「B门选项」二级菜单；
  - EV 长按调曝光移到第 1 页 EV 屏蔽下方，版本信息移到第 5 页，五页标题统一「拓展菜单」。
- 新增 `tests/test_tap_judge.py`（纯逻辑 + host C harness），同步更新菜单/门/生命周期测试。
- 对照远端 issue #4（单卡 LUT 扫卡死锁）补齐剩余项：
  - `try_read_sd_dir()` 在 acquire 失败时返回 `-2`，外层跳过同一盘符的 `ZVC`，不再对无驱动对象的盘符
    二次 `get_drv`；从 A: 起扫、恢复挂载掩码过滤、检查 `get_drv` 返回值均保留；
  - 安装顺序改为 BULB14 / STAPLE / 5GHz 先于 LUT 扫卡，LUT 异常不会再拖死其余模块；
  - `tools/addon_log.py` 新增 `SDK_NEW_LUT_BEFORE` 有而 `SDK_NEW_LUT_AFTER` 缺失的 FAIL 判定，
    以及 `SDK_LUT_TRY` 后无 `SDK_MT_EN` 的 WARN。
- 发布件：`prebuilt/oneclick-a7r3a-20261226/addon_lut.so`，2,298,164 B，
  SHA-256 `FF9B864D08CFFC099B4A3FB2B761EC7F95DEBA3C0DD896BC5906B29700315FC1`；
  FL4 34,652 B / `A54701B4…1DE83978` 不变。实机验证矩阵见
  [DEVICE-VERIFIED.md](DEVICE-VERIFIED.md)。
- 上游核对：Kevin `origin/main` 的 5GHz 新版 `74f2837`（SDIO TXGLOM/RXCHAIN + HD 图传 +
  TCP 调优）未移植；当前 A7R3A 仍是旧版六档信道切换，差异记录在 README 与
  [DEVICE-VERIFIED.md](DEVICE-VERIFIED.md)。

### 2026-12-29 仓库清理与许可更新

- 许可统一为 **GPL-3.0-only**：完整文本见 `LICENSE`，组件/第三方声明见 `README.md` 与
  `LICENSE.md`；项目自有源码、文档和二进制不再标注 MIT。
- 删除过程日志、移植/研究记录和探针过程文档（issue/port/merge/掩码/校色/审计等），
  本地 `build/` 中的构建日志、会话记录和临时脚本一并清理；历史记录保留在 Git 历史中。
- 一键固化说明与脚本删除诱导性、降低风险感知的措辞，在 README、
  `docs/ONE-CLICK-PERSIST.md` 和脚本确认提示中增加**高风险警告**：会写相机 `/etc`
  与 SD 卡，失败可能无法启动/失去保修；只做临时使用应使用纯 RAM 的一键注入。
- 一键注入默认包更新到当前发布件：`test.ps1 -OneClick -Build lut` 优先使用
  `prebuilt\oneclick-a7r3a-20261226\addon_lut.so`（2,298,164 B / `FF9B864D…`），
  一键流程的 FL4 默认改为该 pack 的 `a7r3_fl4_r3a.ko`（34,652 B / `A54701B4…`）；
  新增 `tests/test_oneclick_artifacts.py` 防回退。一键固化脚本的 pin 本来就是这组最新值。
- 仓库核对：当前跟踪内容不包含 Sony 固件源码或固件镜像；本地 `sysroot/*.so` 为从自有相机
  提取的 glibc 副本（`.gitignore` 忽略、不进仓库，亦不随包分发）。

## V1.81（2026-12-19，离线构建）

- 并入 `A7R3A-customized` 的 A7R3A 专用修订：
  - 屏幕校色完整后端（VPH `/dev/mem` CCM A + 3×33 1D LUT；6 预设、5 参数、LCD/EVF 重施）；
    仅完整构建且 `/tmp_bt/addon_dcal` 存在时安装，默认灰显/不生效；
  - dual HUD `WID_HISTOGRAM=0xd9d2f364` + 2380 B A7R3A payload 内嵌回退（runtime 文件仍优先）；
  - LUT `acquire_drive` 所有路径解锁、按 mount mask 扫描、延迟启动扫描、首开包列表自动重扫；
  - `pb_focus` vptr、`shutter_sfx` 6 个 PM 值、`frame_mask` 8 个值 + Thumb 位纠错。
- 保留当前加固：双显槽满/恢复 W0/route mismatch fail-closed，不恢复 `GetDispType` GOT；
  pb_focus/shutter_sfx/pb_wave 仍默认跳过，frame_mask 仍需 `addon_grid`。
- 恢复 `addon_grid` 下的画幅遮罩二级菜单（比率/样式），未安装时灰显。
- 新增 `tests/test_port_integration.py` 静态回归；Python 测试 114 项通过。完整/Core/Release
  离线构建通过，强未定义 0。**新 `.so` 未经相机验证**。

## V1.80（2026-12-13）

**新增：相册显示增强（移植上游 v3.10 `a7r3_pb_wave`）**

- 第 1 页第 3 行由「回放对焦」改成二级菜单 **「相册显示增强」**，内含两项：
  **相册显示焦点位置**（关/小/大，原功能搬进来）+ **相册显示波形图**（关/绿色/白色）。
- 波形：在相册**信息页**（DISP 第一页）上半屏空白处叠加 **256×128 二维亮度波形**，
  横轴=照片列、纵轴=亮度，翻页自动刷新；连拍组封面 / 直方图页 / 无 UI / 菜单 / Fn
  界面一律自动撤掉。
- 数据源：只读映射 `/dev/mem` 的回放平面（UYVY 1920×1080、行距 3840、Y 在奇数字节），
  靠 VPH 块 `+0x500/+0x520`（竖拍优先 `+0x200`）判断当前显示的缓冲；画面宽度优先用
  回放回调给的真实像素尺寸（3:2/16:9/4:3/APS-C/竖拍），取不到才退回内容判断。

**新增基建：帧缓冲持久叠加层**（`local/core/a7r3_fb.c`，上游 174 行）

- `a7r3_fb_overlay_set/hide/pump`：工作线程暂存位图，present ioctl 钩子里应用；
  只写"透明(0) 或本来就属于我们"的像素，原生 UI 画过的地方**一个都不碰**；
  隐藏时也只清自己的像素，不回写旧快照（避免把弹窗/翻页的像素盖回去）。

**偏移** — 本功能**不新增任何库偏移**：只用硬编码物理地址 + 只读映射。
首次上机需确认两处物理地址在本机有效（回放环 `0x3A800000` 起 4 MB、VPH 描述符页
`0xF3441000`）；失效时表现是"波形不显示"，**不会崩**（`pb_buf_from_block` 全部返回
NULL → 一直 `wave_hide`）。

**顺带** — `port_patches.py` 新增 5 条补丁：`pb_focus` 暴露 `a7r3_pb_focus_main_info()`
并把 burst-cover 通知转发给波形；`dual_hud` 的 `GetLayoutMode` 钩子转发 DISP 页号。
`STRICT` 增到 13 条。

**产物** — `addon_lut.so` **710,608 B**（`5e84346d…82e1fd`）、`addon_release.so`
**529,328 B**（`23906315…11b94`，不含本模块 → 该行显示未就绪）、`addon_core.so`
532,076 B；强未定义 0。内核模块未改（22,836 B / `e_flags 0x05000200`）。

**工具链（一键注入）** — 不再要求手动 Zadig：`host/win_usb_driver.py` 新增 `auto-bind`，
用随包的 **libusb-win32 1.2.7.3**（Zadig 2.8 同款，`host/win_driver/drv/` 里）绑 MSC 节点，
注入结束由 `test.ps1` 的 `Restore-DriverIfBound` 删包还原原生 `USBSTOR`；
绑定后用 pyusb 真开一次设备，拦下 libwdi 1.5.1（1.4.0）那种“装得上、打不开”。
Service Mode（0336）仍由 wdi-simple 补绑。首次使用若签名证书未登记，按提示用 Zadig 绑一次即可。

---

## V1.77（2026-12-13，本地累计版，未推送）

**新增：第 2 页「5GHz WiFi」六档**（移植上游 v3.10 `a7r3_wifi5g.c`）

- 关闭 / 自动 / 信道 36 / 44 / 149 / 161；改完**重开 Wi-Fi 传输**生效，免重启、免写盘。
- 实现方式照上游：拦 Wi-Fi 栈自己调用的 `Backup_*` GOT 槽，把 NVRAM 回读虚拟化成
  5GHz 所需的值；再把 `libNetService.so` 里三处频段立即数从 `0x01`（2.4G）改 `0x02`
  （5G）。关闭时三处立即数复位、GOT 槽全部还原。
- 未做持久化：重启/重新注入后回到「关闭」（等 `config` 模块统一做 `CONFIG.CFG`）。

**偏移（全部按 R3A 重解，新增进 `tools/resolve_table.py`）**

| 库 | 项 | R3 | R3A | 结论 |
|---|---|---|---|---|
| libbackup.so | `Backup_read/read_4Byte/write/nread` | `0x1205/0x1235/0x1359/0x169d` | 同 R3 | 该库与 R3 一致 |
| libWlanResource.so | `Backup_read(_4Byte)` GOT | `0x8210/0x8384` | 同 R3 | |
| libInfraNfc.so | `Backup_nread` GOT | `0xe360` | 同 R3 | |
| **libNetService.so** | `Backup_read` GOT | `0xa7228` | **`0xa7288`** | **按符号重解，不能抄 R3** |
| **libNetService.so** | `Backup_write` GOT | `0xa7fb0` | **`0xa8010`** | **同上** |
| libNetService.so | 4 处 `.text` 位点 | — | `0x5da10 / 0x5dc70 / 0x5dcc2 / 0x5dcd2` | 逐字节命中（新增 `kind="bytes"`，`BYTES_OK`） |

**失败闭环** — `install()` 先核对：5 个 GOT 槽可写、4 个 `Backup_*` 可读、anchor
`d3 4a 00 23` 与三处 `01 2x` 立即数逐字节匹配。任一不符 → `ready=0`，菜单行标题照常但
说明行显示「Wi-Fi 模块未就绪」，且**一个字节都不写**。

**产物** — `addon_lut.so` **677,940 B**（`8ccdd657…32179e`）、`addon_release.so`
**516,204 B**（`111d1a40…dd4454`，Release 不含本模块 → 该行显示未就绪）、
`addon_core.so` 518,952 B；强未定义 0。内核模块未改。

---

## V1.76（2026-12-13，本地累计版，未推送）

**去掉「Fn 触摸：已装载/未装载」状态行**

- 第 2 页由 5 行回到 **4 行**：快门音效设置（子菜单）/ STAPLE 增强 / 恢复全部默认 / 插件版本。
  Fn 触摸在 V1.74 已经验收通过，这一行不再需要常驻菜单。
- 「插件版本」状态行同步瘦身为 `内核 ABI x · 菜单触摸开/关`（去掉 Fn 触摸段）。
- 释放 id：procid `0x7f20`、合成串 `0x7f010174`；`PROC_ID_EXT_MAX` 回到 `0x7f1f`。
- **功能本身不变**：Fn 2×6 点选与 A5 上半屏后拨轮都还在，`a7r3_menu_touch_fn_hooked()`
  与 `SDK_FNTOUCH_*` 诊断日志继续保留（排查时仍可用）。
- 产物：三个 `.so` 全部重建（强未定义 0）—— `addon_lut.so` **657,292 B**
  （`9efb293d…7c5d9e`）、`addon_release.so` **510,516 B**（`40fdd880…0eeebb`）、
  `addon_core.so` 513,276 B；内核模块未改（22,836 B / `e_flags 0x05000200`）。

---

## V1.75（2026-12-13，本地累计版，未推送）

**新增：A5 上半屏滑动 = 后拨轮**（移植上游 v3.10 `84d19d1` 的 `gesture.c` 增量）

- 本仓 `vendor/` 基线是 `f3254f5`，早于该提交，所以这段状态机一直是缺的；而
  `a7r3_menu_touch_fn_dial_step()`（V1.72）与 `fn_belt_open()`（V1.74 语义已改为
  「上层面板已打开」）早已实现，缺的只是调用者。
- 触发：Fn 视图有效 + `+0x360 == 2/3` + 落点 `y < 304` + 单指 + 单步 ≥46px +
  冷却 ≥55ms → `fn_dial_step(±1)`；刻度型项（曝光/闪光补偿）方向自动取反。
- 抬指后若已步进过会吞掉该 tap，避免「滑完又点一次」。

**新增日志** — `SDK_GES_FNSTEP=<累计步数>`，每次成功步进一条。

**构建硬化（fail-closed）** — `tools/port_patches.py` 新增 `STRICT` 门：本次移植的
7 个必需标记缺一即返回 2；再加 2 条唯一性断言（同一段补丁被重复应用也返回 2），
`build.ps1` 检查退出码后直接终止。此前补丁锚点失配只会
`!! pattern not found` 然后继续编译，产出一个「能注入、功能静默失效」的 `.so`。

**验证** — 移植后的 `build/src/modules/a7r3_gesture.c` 与上游 `2deb2b4` 逐行比对：
上游行一条不缺，仅多 9 行（2 段注释 + `g_fn_steps` 计数 + 日志）。

**产物** — `addon_lut.so` **658,860 B**（`6c0cf5d4…f3007d`）、`addon_release.so`
**512,096 B**（`374c6f00…1e0744`）、`addon_core.so` 514,840 B（**未变**：Core 不含
gesture，反证改动只落在 gesture 上）；三者强未定义 0。内核模块未改
（`e_flags 0x05000200`、`.bss 330,496 B`、22,836 B）。

---

## V1.74（2026-12-13，本地累计版，未推送）

**修复：Fn 选择栏在屏上却点不动**

实机日志（`test.ps1 -Log`）把范围缩到一处：

```
SDK_FNTOUCH_HOOKED=1   VIEW=0x2808da60   STATE=2   VALID=1
SDK_FNTOUCH_SUB=0x0 / 0x1        ← 从来没有 2/3
```

- 点击分支的闸门原来用 `fn_belt_open()`，它要求对象 `+0x360` 为 `2` 或 `3`。
  但本机 `+0x360 = 1` 才是「选择栏显示中」，`2` 是「上层面板已打开」——
  原生 select 体 `0x1942C6` 在打开上层面板后自己把它写成 `1`，所以那个闸门永远为假，
  每一次点击都被漏掉（`SDK_FNTOUCH_TAP` 一次都没出现，而 `SDK_MTOUCH_TAPS` 正常增长）。
- 改为 `fn_view_valid()`（vptr + `state==2`），与上游 tap 路径完全一致。
  `fn_belt_open()` 保留给 A5 的后拨轮，语义注释改成「上层面板已打开」。

**版本行改为标题可见** —— 实测 exec 行不渲染高亮说明行，所以：

- 第 2 页第 4 行仍是「插件版本 V1.74」（标题）；
- 新增第 5 行 **「Fn 触摸：已装载 / 未装载」**，标题每次渲染现拼，不依赖高亮。

**日志** — `SDK_FNTOUCH_NO_VU4` 只打一次（原来每 250 ms 探测都会打）。

**产物** — `addon_lut.so` / `addon_release.so` / `addon_core.so` 全部重建（强未定义 0）；
内核模块未改（仍 V1.71.2 / 22,836 B）。

---

## V1.73（2026-12-12，本地累计版，未推送）

**新增：菜单里显示插件版本号（第 7 大类 → 第 2 页，第 4 行）**

- 行标题固定显示版本号（本例 **V1.73**）；高亮时的说明行显示运行状态：
  `内核 ABI x · Fn 触摸已装载/未装载 · 菜单触摸开/关`。
- 只读：按下去只在日志留一条 `SDK_TAB7_EXEC=0x7f1f`，不改任何设置（style 4 扩展项走
  `mgr_exec_hook` 的 `default: return 1`）。
- 实现：新合成串 `STR_SYN_VER_T/G = 0x7f010172/173`（避开 LUT 行块 0x100..0x140）、
  新 proc `PROC_ID_EXT_VERSION = 0x7f1f`（`PROC_ID_EXT_MAX` 同步）、
  `DECL_EXEC_ITEM(g_p2_ver, …)`、`g_p2_nodes[4]` / `g_p2_ptrs[4]`、页节点子数 3→4；
  `lookup_synthetic_utf8` 用两个静态缓冲每次重新拼串，版本号来自 `A7R3A_BUILD_VERSION`。

**新增：Fn 触摸诊断日志**（每秒一次；只有"尚未 hook"或"Fn 视图存在"时才输出）

| 日志 | 含义 |
|---|---|
| `SDK_FNTOUCH_VIEW` | Fn 视图指针（一直为 0 ⇒ 事件钩子一次都没进过） |
| `SDK_FNTOUCH_STATE` | 对象 `+0x04` 状态（必须 `=2` 才被认作 Fn 视图） |
| `SDK_FNTOUCH_SUB` | 对象 `+0x360` 子状态（必须 `=2/3` 才接管点选） |
| `SDK_FNTOUCH_VALID` | 综合判定 |

**产物** — `addon_lut.so` / `addon_release.so` / `addon_core.so` 全部重建（强未定义 0）；
内核模块未改（仍 V1.71.2 / 22,836 B）。

---

## V1.72（2026-12-12，本地累计版，未推送）

**新增：取景页 Fn 菜单 2×6 触摸点选**

移植上游 v3.10 `84d19d1`（`src/modules/a7r3_menu_touch.c` +356 行），偏移全部按本机 ELF 重解：

- 取景按 Fn 后，上半屏 12 格（2 行 × 6 列）可直接点选；点中即"选中并收起"；
  点空格（`item_id = -0xe1`）不动作。
- 与菜单触摸共用「菜单触摸控制」总开关：关掉后 Fn 触摸一起失效。
- 设置菜单（7 大类直达 / 左右翻页 / 行项点选 / 二级弹窗 / 右下角返回）**逻辑一行未改**：
  只在"原生设置菜单不是当前视图"时接管点击，点完立刻 `drain_taps()`，不会一次点击走两行。

**偏移解析（16 条，全部 PASS/STRUCT_OK，无 CARRIED）**

| 组 | 值 |
|---|---|
| `VU4_VIEW_FN_VPTR` | `0x00294120`（RTTI 名称 `10ViewFnMenu`，构造器 `0x18B2FC` 交叉验证） |
| 4 个槽 | `0x294140` / `0x294144` / `0x29420C` / `0x294218`（相对重定位 + in-RX + vtable-run + `word[slot] == REAL`） |
| 4 个 REAL | `0x1895F1` / `0x18966D` / `0x18FB61` / `0x19447B`（ACT/EV 还要求带 `TBH` 分派） |
| 4 个匿名函数 | `CHECKER1 0x18BD13` / `UNHLT 0x18BEF5` / `OPEN_UPP 0x192091` / `UPD_ARW 0x18CCF5`（in-RX + Thumb 位 + 同 TU 内确有 BL 调用者） |
| vu2 belt 三个 | `0x554F87` / `0x554FAD` / `0x55569D`（dynsym 精确） |

`tools/resolve_table.py` 为此新增了 `vptr` 与 `code` 两类断言，并把 `vslot` 扩展为
"槽值必须等于给定 REAL"；`gen_header.py` / `include/a7r3a_offsets.h` 增加 `vu4` 分组。

**对象布局**（用原生代码而不是探针确认）——`+0x298` 起 2×6 项表、项距 8 字节、空位 `-0xe1`、
`+0x360` 子状态、`+0x14C` 当前格、`+0x1C4` belt id、`+0x1F1/1F2/1F3` 标志、`+0x130` 管理器、
`+0x148` belt：原生 select 体 `0x1942C6` 用的是同一组偏移，与 R3 同构。

**产物** — `addon_lut.so` **652,348 B**、`addon_release.so` **505,592 B**（两者都含 Fn 触摸）、
`addon_core.so` 509,860 B（回归构建，不随包）；`a7r3_fl4_r3a.ko` 本轮未改（仍 22,836 B）。

**新增日志** — `SDK_FNTOUCH_HOOK` / `_NO_VU4` / `_MISMATCH` / `_TAP` / `_RES` / `_HOOKED` / `_HITS` / `_REMOVED`。

---

## V1.71.2（2026-12-12，本地累计版，未推送）

**修复：强度 >100% 把绝对 look"推出去"了**

V1.71.1 让 110%..200% 真正生效后暴露出来的语义问题：`blend` 是"look 相对原厂的偏移倍率"，
而随包 `.bin`（ZVLOOK01）的矩阵是**绝对**渲染目标，`2M − I` 已经不是那个 look：
`Acros` 在 200% 把红 `(900,200,150)` 渲染成 `(0,605,655)`（出现青绿偏色），
普通胶片 look 因为"去饱和 + 抬黑位"被乘 2，观感是**发灰**而不是风格更浓。
`.zplook`（ZPLOOK01）的矩阵是**差值**，放大差值才是有定义的语义。

**改动（只改内核模块）**

| look 类型 | 矩阵 | 网格 / 色调曲线 / coef |
|---|---|---|
| `.bin` 绝对 look | 锁在 100%（作者原样，不再外推） | 软膝后的系数 |
| `.zplook` 相对 look | 整段差值按强度放大（150% = 1.5×，200% = 2×），钳进 ±4096 | 软膝后的系数 |

软膝 = `1024 + (blend − 1024) × 3/8`：200% 从 2× 降到 1.375×。
`addon_lut.so` **未改动**（SHA 与 V1.71.1 相同），可以只换 `.ko`。

**离线模型实测（60 个 `.bin` + 78 个 `.zplook`，200% 对比 V1.71.1）**

| 指标 | `.bin` 旧 → 新 | `.zplook` 旧 → 新 |
|---|---|---|
| 黑位抬升（中位 / 最大） | +7 / +240 → **+3 / +90** | +10 / +135 → **+4 / +51** |
| 7-bit 网格裁切（中位 / 最大） | 5 / 235 → **0 / 103** | 70 / 279 → **14 / 102** |
| 矩阵彩度变化 | −43%..+19% → **0%（锁定）** | 保持差值外推，最差 −29% |

**产物** — `a7r3_fl4_r3a.ko` 22,836 B（`.bss` 仍 330,496 B）、`a7r3_fl4_r3a_probe.ko` 20,912 B；
`dist/SHA256SUMS.txt` 重算。

**已知取舍** — 绝对 look 里没有 3D 网格的 7 个（`Acros`/`VV2`/`FL`/`IN`/`SH`/`FL2`/`FL3`）在 >100% 时
只剩色调曲线的轻微变化；其余 53 个靠网格差值体现增量。

---

## V1.71.1（2026-12-12，本地累计版，未推送）

**修复：LUT 强度 200% 之前"能调但看不出变化"**

三处根因同时存在，缺一条都过不了验收：

1. **菜单标签越界读（用户态）** — `local/modules/a7r3_native_tab7.c` 的 `lut_str_labels` 只写了 10 条，
   而范围检查与选项表都是 20 条。`.rodata` 里紧跟 `lut_lvl_labels[13]`，所以 10%…100% 之后
   读出的其实是 `-6…+3`。改为 20 条 `10%..200%`，描述文案同步为 `(10%-200%)`。
2. **内核网格缓存每 bank 只有 10 档** — `kmod/fl4/fl4.c` 的 `GridRow[10][405]`。ABI v2 后强度是 1..20，
   第 11..20 档会写进另一个 bank 或直接写出数组外，网格型 look 因此"看不清变化"。
   改为 `GridRow[A7R3_LUT_STRENGTH_MAX][405]`，加 `_Static_assert` 锁住槽数，
   `publish()` 再夹一次 `strength`（坏包也不能越界）。
3. **用户态把强度索引夹到 9（=100%）** — `local/modules/a7r3_lut.c` 的 `current_adjust()` 里
   `else if (ti > 9) ti = 9;`，导致 110%..200% 实际都按 100% 下发。改为按 `lut_strength_max()` 夹取。

**产物（实测）**

| 文件 | 大小 | 备注 |
|---|---|---|
| `a7r3_fl4_r3a.ko` | 22,532 B | `.bss` 330,496 B（+32,400 = 2×20×405×4），强未定义 0 |
| `a7r3_fl4_r3a_probe.ko` | 20,608 B | 只读探针同步重建 |
| `addon_lut.so` | 635,864 B | 强未定义 0；`.rodata` 内含 20 条标签指针与 `(10%-200%)` |

**其它** — `dist/SHA256SUMS.txt` 重算；200% FAQ 改为真实根因；
网格型 look 的 200% 视觉增量小于纯矩阵型（`scale_s7` 的 7-bit ±64 钳位是硬件边界，不是 bug）。
本轮只做本地提交，未推送远端。

---

## V1.71（2026-12-09）STAPLE 追踪 AF + 菜单三页 + 驱动政策调整

**新增：STAPLE 增强（第 2 页）**
- 把主体跟踪从固件的 Bayes Tracker 换成 STAPLE（纯内存补丁，10 处代码 + 16 B 钩子（与上游同构））。
- 人像与动物两条路径都切换；实机计数 `human / animal` 可查（`STAT` 里的 `staple=` 与 `hits=`）。
- 关闭即逐字节还原，不需要断电。
- 站点表、证据与排查见 [docs/STAPLE-R3A.md](STAPLE-R3A.md)。

**菜单改成三页**
- 第 1 页：EV 拨盘屏蔽 · 双显 · 回放对焦框 · 菜单触摸 · UI 60fps · B门 14-bit RAW（不变）
- 第 2 页：**快门音效设置 · STAPLE 增强 · 恢复全部默认**
- 第 3 页：**LUT 参数与浮窗 · SD 卡 LUT 包 · LUT 风格 · 刷新 SD 卡 LUT 包**

**驱动政策调整（重要）**
- 一键注入**不再自动安装 USB 驱动**。项目自带的 libusb-win32 1.4.0 在部分机器上会让
  `libusb_open` 返回 Access denied（表现为"相机没反应 / 检测不到"）。
- 改为：随包附带 **Zadig 2.8**（`host/win_driver/zadig-2.8.exe`，Akeo Consulting 签名，
  FileVersion 2.8.782），**首次使用由用户手动绑定一次**，之后一键注入只做检查。
- **不再在结束自动还驱动**：相机绑定后不会作为磁盘出现；要读卡时运行 `test.ps1 -Restore`
  （会删掉驱动包，下次注入前再跑一次 Zadig）。
- Service Mode 节点（`054C:0336`）仍由注入器在等待时自动补绑。

**补丁（2026-12-10）：外部 issue 处理**

> 起因：一位 V1.32 用户的「触摸完全失效」报告。核对过程见 Git 历史。本次只动脚本与文档，**未改 `.so` 源码**。

- **`-Quit` 自动清标记**：`host/r3a_inject.py` 的 `--quit` 结尾会删
  `/tmp_bt/addon_live`、`addon_quit`、`addon_off`。以前卸载完还得拔电池（软关机不清 RAM），
  现在卸载完可以直接再注入。
- **便携版 Python 自动补 `_pth`**：`test.ps1` 解析到带 `python*._pth` 的解释器时，
  把 `.toolchain` / `host` / `host\vendor` 写进 `_pth`（幂等，留 `.bak`）。
  修掉「`PYTHONPATH` 被 `_pth` 忽略 → `ModuleNotFoundError: No module named 'usb'`」。
- **`test.ps1 -Build`**：`lut` / `all` / `release` / `core` / `v11-lut` 按名字选模块，
  `-So` / `-Kmod` / `-Gates` 显式参数不再被 `-OneClick` 覆盖。换 `.so` 不必再手动覆盖 `build\`。
- **`prebuilt\addon_lut_v1.1.so`** 入库（529,676 B，SHA256 `D8C721818FA6AB63…`）：
  `-Build v11-lut` 一条命令回退到已知可用的 V1.1 LUT 版。
- **型号门不放宽**：报告建议把临时驱动名当作"读不到型号"放行，但注入器在线校验只要求
  `ILCE-7RM3`（A7R3 也满足），PnP 名是唯一能区分 A7R3 / A7R3A 的环节，故仍保持严格门禁，
  只把失败提示改成"以管理员身份重绑一次"。
- 文档：README / FAQ 的卸载与换构建说明。

---

## V1.70（2026-12-09）一键注入稳定化

- `一键注入.cmd` 自提权（全程一次 UAC），`test.ps1 -OneClick` 在同一提权进程里绑/还驱动，
  注入器把 `on_wait_senser` 接进等待循环 —— 相机换驱动后自己翻成 Service Mode（`0x0336`）的
  瞬间就补绑，不再出现 `No devices found`；枚举不到设备时先补绑再重试 6×1.5 s。
- 驱动/型号修正：临时 INF 名补上型号，旧占位名会被识别并按正确名字重绑；
  **型号门禁保持严格**（必须 `ILCE-7RM3A`）。
- live 模块探针不再触发 MSC→Service 切换，前两步从 10~30 s 降到 < 1 s。
- **原生 4:3 实验下线**：实机确认「能选到 4:3 尺寸、但可拍张数变 0」，根因在 R3A 尺寸/容量链
  （`GetStillSize` 表里没有 4:3 行），不在菜单层。

## V1.50（2026-12-09）

- **实时 LUT 浮窗**：取景页长按 Fn/MENU/C1~C4 弹出 168×416 侧边浮窗，一屏 7 行调
  「风格 + 强度/对比度/饱和度/高光/阴影/褪色」；OK 确认、MENU 取消并还原快照、
  半按 S1 可退出且对焦透传、可左右停靠；默认唤出键 = 长按 Fn。
- **LUT 内核增强（ABI v2）**：PP(S-Log/HLG) 自动旁路；强度 10%–200%（20 档）；
  `.zplook`（ZPLOOK01）相对矩阵；两种容器可混放，旧 `.bin` 完全不变。
- **画幅站点定位**：4:3 主站点与 B门 14-bit 补丁区已用原始字节序列精确定位，
  但按 fail-closed 原则本轮不进菜单。
- **UI 60fps 加速改为默认开**（第 1 页可关，`quit` 可卸载）。

## V1.40（2026-12-08）

- **UI 60fps 加速**（第 1 页开关，默认关、可卸载）。
- **LUT 高光 / 阴影**；对比度/饱和度/高光/阴影统一 **-6..+6 十三档**。
- **单色 look 保护**（饱和度自动归零）。
- **EV 拨盘去重**（修一次点击走两行）。
- 「恢复全部默认设置」改为**二次确认弹窗**（防误触）。

## V1.32

- 修复二级菜单下滑在列表末尾回绕（末尾几条选不到）：下滑前先读列表条数，到末尾停住。

## V1.31

- 支持**同时导入多个 LUT 包**：相机端扫描 `LUT\` / `ZVC\` 下所有 `*.bin` 合并成一个目录
  （上限 64 个 look / 8 个包），第 2 页新增「SD 卡 LUT 包」选择器。
- 内核目录上限 18 → 64，并新增强制重载指令（丢 digest 也能刷新）。
- 随包附 **6 个 LUT 包**（`lut/`，共 60 个 look，GPL-3.0）。

## V1.3

- 移除画幅遮罩两项（只有菜单、没有可用钩子，属死项）；列入待开发（TOBE）。
- 第 1 页现为 4 项。

## V1.2

- 新增 **2 个原生二级菜单**（快门音效设置 / LUT 参数调整）+ 触摸点选、
  上下滑动整页翻 6 行、右下角触摸返回，均已实机验证。

## V1.1

- 新增 **FL4 内核模块**（`prebuilt/a7r3_fl4_r3a.ko`）—— LUT 真正作用于画面。
- 内核侧见 [docs/FL4-R3A.md](FL4-R3A.md)，使用与制作见 [docs/LUT-GUIDE.md](LUT-GUIDE.md)。

## V1.00

- 把 [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu)
  （A7R3 v3.10）移植到 A7R3A：第 7 大类拓展菜单，纯 RAM 注入。
