# 新会话交接：A7R3A 上游同步支线

更新时间：2026-12-31。`main` 未改动；工作已保存在远端分支，可停止本次开发并在新会话继续。

> **2026-12-31 当前状态**：用户决定**恢复机内双重曝光**，门控失败问题**暂缓/忽略**，先继续实验性验证。DEXP 已恢复到 `feat/upstream-sync`（默认关闭、实验性，门控代码未修复）；`research/double-exposure` 保留 2026-12-30 研究归档。门控风险、使用边界与后续修复提示见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)，实机记录见 [DEXP-RESEARCH.md](DEXP-RESEARCH.md)。`main` 仍为 `6109234`；本阶段未实机通过、不进入发布。
>
> **2026-12-31 阶段 A 进度**：A1.1 回放删除确认框保护、A1.2 双显 EVF 路径保护、A2 圆盘快捷菜单（含长按多选择器中央）、A3 V2 对焦包围 + 侧栏（启用圆盘槽位 4）均已按 V2 固定参考移植，并经用户明确实机确认通过。A1.1 使用 `i1..i7` 以安装默认跳过的 `pb_focus`；A1.2/A2/A3 使用标准完整五门。A3 起一键注入驱动流程改为“固定干净基线 → 随包 Zadig 2.8 手动绑定 → 只读校验 → 注入 → 自动还原原生 USBSTOR”，不再要求重启 Windows。A2 起结构冲突优先采用 V2.22 结构；A3 按用户要求用 V2 对焦包围/侧栏替换经典版（张数 5–21、around 不开放、分组默认关），并启用圆盘槽位 4。**阶段 A 是否整体签收、是否进入 Kevin B0 由用户明确决定**；未进入 B0。详见 [DEVICE-VERIFIED.md](DEVICE-VERIFIED.md) 与 [UPSTREAM-SYNC.md](UPSTREAM-SYNC.md)。

## 1. 仓库与分支

- 本地仓库：`C:\Users\12198\Desktop\A7R3A-拓展菜单`
- 远端：<https://github.com/1219864497a-tech/A7R3A-expanded-menu>
- 支线：<https://github.com/1219864497a-tech/A7R3A-expanded-menu/tree/feat/upstream-sync>
- 支线最新代码提交：以当前 `git log -1` 为准（A1.1、A1.2、A2、A3 已实机确认并记录于本文档与 `docs/DEVICE-VERIFIED.md`；下方 `84a2d8e` 为 SD/双重曝光阶段历史记录）
- `main` 基线：`6109234c6aec22a32e2cbfaf226cf72f7e5afa19`，仍为 V1.82
- `feat/upstream-sync` 已推送到 `origin`，没有合并到 `main`。

逐步来源、测试与取舍见 [UPSTREAM-SYNC.md](UPSTREAM-SYNC.md)。开始前先读该文件和当前 `git status/log`，不要只依赖聊天记忆。

## 2. 分支目标与来源固定

目标：在支线上分阶段同步 V2.10 已证实适用于 A7R3A 的功能，保留本地实测优势，每个阶段构建和实机验证；全部满足计划门槛后再合并 `main`。

- 稳定功能来源：V2 发布 tag `V2.10`，commit `48ea637f06a491c958b2825aab83631fdef39ee0`。
- 其上游：Kevin v3.3 `8edba593eebd1e2dd37880c0605f53574af8b410`。
- 只读参考源码此前检出在 `C:\dsh workspace\upstream-refs\v2-10`；不是构建依赖，新机器可从 tag 重新获取。
- **排除**：V2 当前 main 的 v3.4 WIP、WB、USB RAW、LIRO、陀螺仪日志、完整 5GHz SDIO/高清图传等尚无 A7R3A 完整验收的能力。不得把 WIP 当稳定版。

## 3. 已完成提交与功能

按提交顺序：

| 提交 | 内容 |
|---|---|
| `ef4a0d6` | 原样导入 V2.10 `a7r3_rt_func/got/plt` 解析器、`rt_map.json`、`carry_map.json`、新版 `offsets_r3a.json`；构建接入字面量解析调用审计。 |
| `5cf223e` | EV 长按与物理拨盘屏蔽解耦；短按透传、320ms 判据、LUT 快捷键互斥保留。 |
| `4580bc2` | 机背 LCD 60fps；`rear_lcd60` 配置键；安装失败只禁用自己；GOT 仅在自己仍拥有时才恢复。 |
| `4b3c6b5` | V2.10 framebuffer 多槽 overlay/scaled/badge/last-ioctl；实时五档与回放五档示波器；UP 键/触摸拦截、播放焦点/影片查询；显示增强子菜单；保留本地 framebuffer close 不解除映射保护。 |
| `5de1d90` | 实时示波器开启时音频电平条移到 (300,68)，关闭/卸载由 UI 线程恢复原位；新增生命周期位。 |
| `966a857` | 原样导入 V2.10 纯整数 streaming JPEG 编解码器；主机 64×32 往返测试通过。 |
| `28474e5` | 记录双重曝光接入审计与缺口。 |
| `5c73da2` | 记录首轮 A7R3A 实机验证与完整门集合结果。 |
| `3a3c1ac` | 新增 `local/modules/a7r3_sd_file.c/.h`：从 V2.10 read/write 助手与流式用法抽取 SD 读写闭环，严格 `/dev/mmc`、路径校验、锁配对、双卡/锚点/可写卡回退、PrFILE2+TNTFS 流式读写/seek/mkdir/fsync；本地 34 WAV/别名/63 槽快门音效未替换；新增主机 harness 与 ELF 偏移验证器。 |
| `84a2d8e` | 接入 V2.10 `a7r3_double_exp.c/.h` 与 `a7r3_sw_jpeg.c`：默认关闭、安装失败只禁用自身；全部 SD 读写走 SD 层（索引/流/扫描/PrFILE2+TNTFS 浏览器）；修正 A7R3A `DmmCh::open` 第 4 个 flags 参数的 ABI；输入 key/touch 回调、焦点包围 MPR 通知、菜单第 4 页子菜单、五页不变、生命周期位 25/弱桩/拆卸顺序；新增存储+编解码主机闭环与静态契约测试。 |

当前显示增强子菜单四项：相册显示焦点、相册示波器五档、机背屏 60fps、实时取景示波器五档。固定五页布局没有增加主页。示波器/机背 60fps 默认关闭，持久化键 `pb_wave`、`lv_wave`、`rear_lcd60`。双重曝光不写 CONFIG，固定默认关闭。

回放示波器已按 V2.10 改成独立 DISP 页；本地旧绿色/白色单色亮度项不再单独保留。遮罩仍只有 1:1 / 2.35:1，用户明确确认不因菜单表面差异恢复无效果的 4:3 遮罩；原生 4:3 拍摄属于后续 FL4 能力。

## 4. 已实机确认的范围（历史记录）

**阶段 A 实机确认（2026-12-31）**：A1.1（`e9206ba`）、A1.2（`9fd5aae`）、A2（`d6101cd`）、A3（本次提交）均已由用户实机确认通过；候选、SHA-256、注入门与实机现象见 [DEVICE-VERIFIED.md](DEVICE-VERIFIED.md)。A2 候选为 `C:\dsh workspace\candidates\upstream-sync-a2-radial.so`（2,974,148 B，SHA-256 `9D4AEB73…B7CF7`），标准五门无 `i1..i7`；仅启用 LUT/校色/示波器槽位，焦点包围侧栏当时灰显禁用（A3 已接入真实侧栏并启用槽位 4），无 DEXP 槽位与槽位编辑。A3 候选为 `C:\dsh workspace\candidates\upstream-sync-a3-focusbracket.so`（3,038,016 B，SHA-256 `06A15569…A90718CB`），标准五门；用户确认 A3 实机通过；新驱动流程的基线/手动 Zadig/只读校验/注入/还原日志见 `inject-log.txt`（2026-12-31 13:47）。A2 的自动绑定失败、非管理员注入尝试与 Windows 待重启提示记录见 `candidates\a2-driver-bind-incident-20261231.txt`。以下为更早阶段历史记录：

测试候选：`C:\dsh workspace\candidates\upstream-sync-audiopos.so`

- 2,535,216 B；SHA-256 `a753fa97c390fe35a8def5a3d97de25f43691ce5abf44f6e5de4ab2729fbbdde`
- 搭配现有 A7R3A FL4 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`，没有更换内核 ABI。
- 用户确认：五项的主菜单正常；EV 屏蔽关时长按 AEL 调 EV、短按透传；机背 60fps 开关/取景/EVF 正常；回放五档、独立页、单击切模式、双击放大退出正常；实时显示/切换/放大/关闭清理/音频条避让正常。
- 第一次测试默认 `-Gates lut` 导致遮罩、校色、LUT 细节灰显；冷启动后 `-Gates lut,grid,lutdetail,fnswipe,dcal` 重注入，日志确认 `SDK_WANT_GRID/DCAL/LUTDETAIL=1`，用户确认三项正常。该灰显是测试命令漏开可选门，不是分支代码回退。
- 两次注入日志均有 `VERDICT: PASS`、`SDK_INSTALL_COMPLETE`，新模块 READY/INSTALLED，无 `SDK_FAULT`；Windows USB 驱动已还原。相机当次仍持有 RAM 模块，彻底清除需冷启动（拔电池约 10 秒）。

**重要：以上历史验收不包含 `3a3c1ac` 与 `84a2d8e` 的 SD 写入与机内双重曝光。后者只完成了构建、静态契约和主机闭环测试，没有任何 A7R3A 实机通过记录。**

## 5. 当前候选与离线验证

### A3（2026-12-31，已实机确认）

- 候选 `C:\dsh workspace\candidates\upstream-sync-a3-focusbracket.so`：3,038,016 B，SHA-256
  `06A15569875CBF6859C151B10714DA4D03CDAF54141C365455866D50A90718CB`；强未定义符号 0，
  `runtime-offset gate: PASS`，`-Core` 构建强未定义符号 0。
- 新增 `tests/test_focus_bracket_port.py` 23 项；`test_radial_menu_port.py` 槽位 4 场景
  改为 engine+view 双 ready；新增 4 项驱动流程测试（`test_offline.py`、
  `test_oneclick_artifacts.py`）；相关回归 21 模块 330 项通过；`tests/test_lifecycle.c`、
  `tools/check_release_hashes.py` 通过。
- 实机：管理员 PowerShell 运行 A3 helper；`test.ps1 -OneClick` 新驱动流程日志显示
  `pin-baseline` OK、`check-binding`: `0x054C:0x0D99 libusb0 (bus 1 / addr 20)`、
  `FL4_READY_5_OF_5`、候选 sha256 `06A15569875CBF68...`、`SDK_FOCUS_INSTALLED=1`、
  `SDK_FB_READY=1`、`SDK_FB_THREAD_RUNNING=1`、`SDK_FBVIEW_READY=1`、
  `SDK_FBVIEW_INSTALLED=1`、`SDK_FB_GRP_HOOK=15 (0xF)`、`SDK_RADIAL_READY=1`、
  `SDK_RADIAL_INSTALLED=1`、`SDK_INSTALL_COMPLETE`、`VERDICT: PASS`，无 `SDK_FAULT`；
  结束后 `test.ps1 -Status` 为干净原生 USBSTOR、无 Sony libusb 包，`build/driver_backup.json`
  已清理。用户明确确认 A3 实机通过（未另行逐项记录屏幕现象，以用户确认为准）。

### A2（2026-12-31，已实机确认）

- 候选 `C:\dsh workspace\candidates\upstream-sync-a2-radial.so`：2,974,148 B，SHA-256
  `9D4AEB738DDC351B90A5504D738F334D863C3859A2C9F26E7091D623108B7CF7`；强未定义符号 0，
  `runtime-offset gate: PASS`，`-Core` 构建强未定义符号 0。
- 新增 `tests/test_radial_menu_port.py` 7 项；相关回归 20 模块 303 项通过；
  `tests/test_lifecycle.c` 通过；`test_dcal_upgrade` 主机 harness 改遵循 `A7R3A_HOST_TMP`
  （ASCII 缓存）后实际运行通过；`tools/check_release_hashes.py` 通过。
- 全量 discovery 仍有与 A2 无关的既有环境阻塞（persist 构建的 Zig 缓存中文路径
  AccessDenied、缺 numpy、SD 探测缺构建产物），未计入通过。
- 实机注入日志确认 `FL4_READY_5_OF_5`、`SDK_RADIAL_READY=1`、`SDK_RADIAL_INSTALLED=1`、
  `SDK_INSTALL_COMPLETE`、`VERDICT: PASS`，驱动已还原原生 USBSTOR；用户确认 A2 清单全部正常。

### 历史候选（2026-12-30 DEXP）

- 完整 ARM 候选：`C:\dsh workspace\candidates\upstream-sync-dexp.so`
  - 2,933,376 B；SHA-256 `92278e709d775fe0595e8739fadc8acce6d60f8e1eb57e37ce5058483ac75bd6`
  - 强未定义符号 0；`rt_map` 运行期调用审计通过；`tests/test_lifecycle.c` 通过。
- `-Core` 弱桩路径候选：`C:\dsh workspace\candidates\upstream-sync-dexp-core.so`，763,208 B，强未定义符号 0（验证非完整构建能链接）。
- `-Release` 本次未产出：本机 `build\addon_release.so` 输出路径 Permission denied（既有 build 目录环境问题，与代码无关）；后续可在可写输出目录重试。
- 本轮相关离线模块 156 项中，除 `test_dcal_upgrade` 的 C harness 因 `build/agent-dcal` 下 Zig 缓存创建失败（既有环境阻塞）外全部通过：
  - `test_sd_file_port`（8 项，含 184 项主机断言）
  - `test_double_exp_port`（9 项，含 `test_dexp_storage_host.c`：编码→SD 流写/fsync→SD 流读→解码 + 索引读写）
  - `test_scope_suite_port`、`test_ev_hold_independent`、`test_rear_lcd60_port`、`test_sw_jpeg_port`、`test_upstream_sync_foundation`、`test_sfx_v22`、`test_tap_judge`、`test_port_integration`、`test_lut_detail_userland`、`test_dcal_upgrade` 静态部分
  - `tools/verify_sd_file_offsets.py` 对 A7R3A fw1.00 ELF 的 27 项 SD 偏移逐项通过
  - `test_offline`、`test_kernel_source_guards`、`test_oneclick_artifacts`、`test_gesture_vertical`、`test_pmca_zlp` 通过
- 全量套件仍受本机缺 numpy、Zig 缓存权限、忽略的 persist/build 产物影响；`test_convert_cube_luts` 与 `test_nf10_backup_a7r3a` 的主机测试失败属于既有环境缺失，不代表本轮改动回归。不要把这些环境失败或主机测试称为实机通过。
- `tools/check_release_hashes.py` 通过，稳定发布件哈希未变。

## 6. 关键风险与边界

- 不同来源的 `.so`/`.ko` 不得混用。本地 FL4 ABI3 有 LUT Detail；V2.10 FL4 有 LUT FD_BANK/VIDEO/LEXP/ASPECT 等不同能力。不能只用 V2 `.so` 配本地 FL4 或反过来。
- 当前新功能都是用户态/只读 RAM 映射与已验证 hook，不改 Flash、启动链或固化 loader。测试只使用纯 RAM 注入；首次覆盖稳定件前先保留旧包和哈希。
- 本机 Windows 驱动绑定（2026-12-31 A3 起）：`test.ps1 -OneClick` 不再 `auto-bind`（A2 的 `pnputil` 曾因证书不受信任 `0x800B0109` 或 A1.2 的 PnP 0x5B4 挂起失败）。新流程：固定干净基线（要求原生 USBSTOR、无 Sony libusb 包）→ 自动打开随包 Zadig 2.8 手动绑定 libusb-win32 1.2.7.3 → 只读 `check-binding`（libusb0/OK + fresh libusb 探测）→ 注入 → `finally` 按基线还原原生 USBSTOR。**注入 helper 必须从管理员 PowerShell 运行**；非管理员 `-OneClick` 现在直接 exit 4（fail-closed）。`keep-driver.txt` 对新一键流程不生效。**不再要求重启 Windows**（用户 2026-12-31 指示）；异常/绑定失败时不要盲目重试，先 `test.ps1 -Restore`，并按 A2 事故记录（`candidates\a2-driver-bind-incident-20261231.txt`）恢复。
- A3 焦点包围边界：“围绕焦点”因依赖 V2 LEXP 内核 S2 阻断（ABI3 无此命令）未开放，只提供近→远/远→近；照片分组默认关闭，开启后的 MPR 行为未验证；张数 5–21 替代经典 3–99；用户已确认 A3 实机通过，未逐项记录屏幕现象。
- framebuffer 使用 V2.10 的多槽机制是新栈；本地保留 `g_ioctl_installed_once` close 保护，未把通用 overlay 接到 VDF pre-flip。旧功能回归仍要逐项测。
- `pb_focus` 的旧 A7R3A 问题仍要谨慎：本地原设计跳过 GetDispType 的污染 GOT；目前只增量加入了 movie/get_point 等查询，分组封面检测仍是已知待改善点。
- 双重曝光尚未实机验证的高风险点：DMM 84 MB 单元 `0x1bf` 与 24 MB ENC 缓冲分配、PHYC 映射/cache 模式、MPF 重影、42MP 解码/编码耗时、真实 SD 写入/持久化索引、浏览器触摸/按键、MPR 触发时序。`DmmCh::open` 第 4 个 flags 参数已按 A7R3A `libBizFw.so` 反汇编修正；未调用且无证据的 MPR 槽位死代码已删除。
- 双重曝光默认关闭、不写 CONFIG；安装失败只禁用自身；首次上机务必按 `UPSTREAM-SYNC.md` 的实机清单逐项确认，异常即停手/冷启动。未获用户确认前不得标记实机通过。
- 版本文字未整理：README/VERSION 仍是 V1.82 稳定基线，源码 `A7R3A_BUILD_VERSION` 仍为旧的 `V1.80+SA2`。最终合并前要统一版本并更新发布哈希/pins；支线新候选不能用旧哈希冒充。

## 7. 未完成的主要功能

1. **双重曝光实机验证（门控暂缓）**：DEXP 已恢复到 `feat/upstream-sync`；纯 RAW 门控失败暂缓/忽略，未通过前不得合并 `main`。风险边界与修复提示见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)，初测记录见 [DEXP-RESEARCH.md](DEXP-RESEARCH.md)。
2. **新版对焦包围 + 侧栏（A3 已完成并实机确认）**：V2.22 对焦包围引擎/侧栏替换经典版；张数采用 V2 的 5–21（9 档，默认 9 张），方向只保留近→远/远→近（around 依赖 LEXP 未开放），分组默认关闭，本地线程启动修复/单行首张提示/400 ms 防误触/DEXP 联动保留；菜单两页、配置 `fb.*`、生命周期位 27、圆盘槽位 4 已接入并由用户确认实机通过。
3. **圆盘快捷菜单（A2 已完成并实机确认；A3 启用槽位 4）**：已接入 V2.10 圆盘核心与长按多选择器中央；A3 后槽位 4 由真实对焦包围侧栏驱动（engine+view 双 ready），槽位 0/2/6 保持 A2 行为；仍不提供 DEXP 槽位与 v3.4 槽位编辑。后续若要接入 DEXP 槽位，需另行批准并重新实机验收。
4. **新 FL4 能力**：原生 4:3、扩展长曝光、视频增强、新版 LUT 影调/PP。需要合并新 ABI、在真实机冷启动验证；必须保留本地 LUT Detail、ABI3 已有 BULB14/STAPLE/校色、本地快门音效/SA2 等。失败就不合并这部分。
5. **收尾**：本地独有功能和全部旧门控回归、干净未加载/卸载/异常拔线检查、版本号与 README/VERSION/SHA、一键注入默认包和固化 pin 的一致性。全部通过后才合并 `main`；V2 WIP 不得搭车。

## 8. 构建与测试环境

本次工作机可用：

- Python：`py -3`。本机缺 numpy 时 `test_convert_cube_luts` 会失败。
- Zig 0.17.1：`C:\dsh workspace\tool-deps\zig0171\ziglang\zig.exe`；项目目录没有内置 zig。
- 设 `A7R3A_PYTHON=py`、`ZIG_EXE=<zig.exe>`，`TMP/TEMP`、`ZIG_GLOBAL_CACHE_DIR`、`ZIG_LOCAL_CACHE_DIR`、`A7R3_HOST_TMP` 指向可写工作区（如 `C:\dsh workspace\temp\...`）。Zig 会因用户 Temp / 仓库 build 权限失败。
- 示例：`& .\build.ps1 -Out 'C:\dsh workspace\candidates\<name>.so'`；输出写到仓库 `build` 在本机可能 Permission denied，写工作区候选路径可成功。`-Release` 目前硬编码输出到 `build\addon_release.so`，需先解决环境或改到可写路径。
- A7R3A 固件库证据：`C:\dsh workspace\a7r3-fw\rootfs_n15\lib`；`A7R3A_LIB_DIR` 指向它可跑 `tools/verify_sd_file_offsets.py`。
- 相关离线测试：`tests/test_focus_bracket_port.py`、`tests/test_radial_menu_port.py`、`tests/test_sd_file_port.py`、`tests/test_double_exp_port.py`、`test_upstream_sync_foundation.py`、`test_ev_hold_independent.py`、`test_scope_suite_port.py`、`test_sw_jpeg_port.py`、`test_rear_lcd60_port.py`、`test_port_integration.py`、`test_sfx_v22.py`、`test_kernel_source_guards.py`、`test_offline.py`、`test_oneclick_artifacts.py` 等；`tests/test_lifecycle.c` 用 Zig C 编译。`test_dcal_upgrade` 的主机 harness 现遵循 `A7R3A_HOST_TMP`（原来固定写入仓库中文路径导致 Zig 缓存 AccessDenied）。新会话要再读实际状态，不把历史数字当当前结果。

实机重测时用完整门 `lut,grid,lutdetail,fnswipe,dcal` 和纯 RAM 候选，日志只能证明加载，不代替用户屏幕确认；不正常先停手、必要时拔电池 10 秒冷启动，驱动残留用仓库工具恢复。
