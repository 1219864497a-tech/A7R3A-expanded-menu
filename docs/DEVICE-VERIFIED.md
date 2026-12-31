# 实机验证记录（A7R3A / ILCE-7RM3A，fw 1.00 build 37161_01.2021032401）

> **状态：2026-12-29 最终构建已实机验证。**
> 本文件是实机验证状态的唯一事实来源。只有“屏幕/声音/镜头动作”被用户确认，
> 或对应日志/文件证据被明确读取并记录，才算已验证；日志标记不能替代视觉/听觉确认。
>
> **阶段 A 进度（2026-12-31）**：A1.1 回放删除确认框保护、A1.2 双显 EVF 路径保护、
> A2 圆盘快捷菜单（含长按多选择器中央）、A3 V2 对焦包围 + 侧栏（启用圆盘槽位 4）
> 均已由用户实机确认通过；A3 同时把一键注入驱动流程改为“固定干净基线 → 随包 Zadig
> 手动绑定 → 只读校验 → 注入 → 自动还原原生 USBSTOR”（无需重启 Windows）。A2 起结构
> 冲突优先采用 V2.22 结构。阶段 A 是否整体签收及是否进入 Kevin B0 由用户明确决定；
> 未合并 `main`，未进入 Kevin B0。

## 构建与测试对象

| 项 | 值 |
|---|---|
| 测试日期 | 2026-12-29 |
| 最终 addon | `prebuilt/oneclick-a7r3a-20261226/addon_lut.so`，2,298,164 B，SHA-256 `FF9B864D08CFFC099B4A3FB2B761EC7F95DEBA3C0DD896BC5906B29700315FC1` |
| FL4 | `prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，ABI 3，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`（冷启动 5/5 加载成功） |
| 自动 loader | `prebuilt/oneclick-a7r3a-20261226/a7r3_auto_preload_cn.so`，225,952 B，SHA-256 `DD718A0EEFB5E8FEEC99C1EE43AC68D7982FB24192FC09E1231988B4F9D50B14` |
| 注入配置 | `-Gates lut,grid,lutdetail,fnswipe,dcal`，FL4 5/5，`SDK_INSTALL_MASK=0x7f`，`SDK_INSTALL_COMPLETE`，`SDK_MT_EN=0x1` |
| 证据来源 | 相机 `/tmp_bt/addon.log` 有界读取 + 用户对屏幕/声音/镜头动作的确认；本轮未从 PC 读取 SD 卡文件 |

> 说明：B1–B5 和大部分功能的端到端实机确认在中间构建 `2,312,844 B / A7407D02…` 上完成
> （功能代码与最终构建一致，之后只做菜单精简/移动和 issue #4 扫卡修复）。最终菜单布局与
> B门选项由用户确认（菜单代码自 15B137FB 起未变），LUT 列表在最终构建上确认，并完成注入/
> 自动扫描日志验证；**未在最终构建上重新端到端
> 复测 B1/B4/B5**（B2/B3 已按用户要求从菜单删除）。不把未做的项写成通过。

## 菜单与核心功能（最终布局）

| 项目 | 结果 | 证据 |
|---|---|---|
| 固定 5 页、五页标题统一「拓展菜单」 | 已验证 | 用户在最终菜单布局构建上逐项确认；第 1 页 EV 长按调曝光在 EV 屏蔽下方，第 5 页为 参数自动保存 / 立即保存 / 插件版本 |
| 第 4 页：经典对焦包围 / B门选项 / 延时摄影间隔定时 / 拍摄进度小窗 / 停止当前拍摄任务 | 已验证 | 用户确认全部正常；「B门选项」二级菜单同时包含 B门 14-bit RAW 与 定时 B 门 HDR，两项均可进入/切换 |
| 已删除项确实不在菜单 | 已验证 | 用户确认无焦点记忆 A/B、包围曝光·胶片包围、恢复拍摄辅助默认参数、第 5 页重复 EV 屏蔽、直驱对焦包围第 6 页、4:3 遮罩项 |
| 触摸滑动不误触 | 已验证 | 用户在触控修复构建上确认：滑页正常、轻点/进入/返回/Fn 触摸正常；最终构建保留同一 10px 位移阈值代码（`local/modules/a7r3_touch_judge.h`） |
| 画幅遮罩（只开 `addon_grid`） | 已验证 | 用户确认无 4:3 选项，1:1 / 2.35:1 与半透明/纯黑/仅框线可实际显示并可关闭，无冻结；最终构建仍只需 `/tmp_bt/addon_grid` |
| LUT 细节（opt-in） | 已验证 | 用户确认正常；需先选中 LUT look 才会从灰显变可用 |
| 屏幕校色（dcal，opt-in） | 已验证 | 用户确认菜单/9 轴/蓝增益/Fn 对比等正常（未逐项记录数值） |
| Fn 上下滑（opt-in） | 已验证 | 门开启时用户确认正常 |
| 经典对焦包围 | 已验证 | 实拍 3 张并回到起点；用户确认成功 |
| 定时 B 门 HDR | 已验证 | 用户确认正常（最终构建并入 B门选项） |
| 快门音效 | 已验证 | SD 识别 34 个 WAV；用户确认列表/中文别名/试听/快门播放正常；日志 `SDK_SFX_SD_CNT=0x22` |
| 相册显示增强 / STAPLE / 5GHz WiFi / UI60 / 双显 / EV 屏蔽 | 已验证 | 菜单与原有功能正常（用户最终布局确认）；5GHz 为旧版六档选择器，见下方“上游 5G 差异” |
| B1 EV Hold | 已验证（中间构建） | 用户按 B1 清单确认正常；最终布局移到第 1 页 EV 屏蔽下方并由用户确认菜单正常，未再端到端复测 |
| B2 EV 包围 | 已验证后按用户要求删除 | 中间构建用户确认正常；随后从菜单删除（最终构建不再提供） |
| B3 LUT 包围 | 已验证后按用户要求删除 | 中间构建用户确认正常；随后从菜单删除（最终构建不再提供） |
| B4 延时摄影间隔定时 | 已验证（中间构建） | 用户确认正常；最终布局保留在第 4 页并由用户确认菜单正常，未再端到端复测 |
| B5 SD 参数记忆 | 已验证（中间构建，用户确认） | 用户确认自动保存/立即保存正常；**未从 PC 读取 `A7R3EXT\CONFIG.CFG` 文件复核**，最终构建未再端到端复测 |
| 国行自动 loader / 一键固化 | 沿用 2026-12-28 历史用户确认 | 本轮未重新执行一键固化 |

## 远端 issue #4（单卡 LUT 扫卡死锁）验证

最终构建已包含并实机验证 issue #4 的剩余修复：

- 扫描从 A: 开始并遵循挂载掩码；`try_read_sd_dir()` 在 acquire 失败时返回 `-2`，外层打印
  `SDK_LUT_DRIVE_SKIP` 并跳过同一盘符的第二个目录，不再对无驱动对象的盘符二次 `get_drv`；
- 安装顺序改为 BULB14 / STAPLE / 5GHz 先于 LUT 扫卡；
- `tools/addon_log.py` 增加 LUT 安装未返回的 FAIL 判定和 worker 未启动的 WARN。

本轮实机日志（最终构建，卡片在 B:、A: 不可用；打开第 7 类触发自动扫描）：

```
SDK_LUT_DRIVES=0x3
SDK_LUT_TRY=0x41004c
SDK_LUT_DRV=0x41000001
SDK_LUT_MUT=0x410004
SDK_LUT_TRY_RET=0x414cfffe
SDK_LUT_DRIVE_SKIP=0x41
SDK_LUT_TRY=0x42004c
SDK_LUT_DRV=0x42000001
SDK_LUT_MUT=0x420003
SDK_LUT_PACK=0xc40
SDK_LUT_TRY_RET=0x424c0040
SDK_LUT_TRY=0x42005a
SDK_LUT_TRY_RET=0x425affff
SDK_LUT_LOADED=0x40cf565e
SDK_LUT_PACKNUM=0x2
SDK_LUT_AUTOSCAN_OK=0x40
SDK_MT_EN=0x1
```

同时存在 `SDK_NEW_LUT_BEFORE`/`SDK_NEW_LUT_AFTER`、`SDK_BULB14_READY=0x10000`、
`SDK_STAPLE_READY=0x10000`、`SDK_WIFI5G_READY=0x10000`，无 `SDK_FAULT`。用户在相机屏幕上确认
**LUT 列表正常显示、不是整页置灰**。本轮未单独测试“完全无卡”和“双卡”场景。

## 机内双重曝光实机初测（2026-12-30；门控失败，2026-12-31 恢复且门控暂缓）

- 原候选 `upstream-sync-dexp.so`（2,933,376 B，SHA-256 `92278E70…`）纯 RAM 注入日志通过；用户确认固定 5 页菜单、第 4 页子菜单、默认关闭与普通拍摄正常，连拍时开启被拒绝。
- **门控失败**：单拍 + 纯 RAW 未被拒绝，用户确认相机接入前置为纯 RAW；日志 `DEXP_DRV=0x0`、`DEXP_QUAL=0x3`、`DEXP_ARMED`。随后试验性白名单修复候选 `upstream-sync-dexp-gatefix.so`（2,933,360 B，`006BFD8D…`）仍复现纯 RAW 可开启，说明当时的 `0x376` 判据不能区分 RAW 与 JPEG。
- 原候选在单拍 + JPEG/RAW+JPEG 下完成一次合成：生成有效 `DXP_0001.JPG`（7952×5304）和 `DEXP_IDX.TXT`（`F:\DCIM\100MSDCF\DXP_0001.JPG`），900 个基线原文件未被修改；长按隐藏、清除第 1 张、浏览器、多档位切换与完整旧功能回归均未确认。
- 2026-12-31 用户决定**恢复该功能**并暂缓/忽略门控问题，DEXP 已恢复到 `feat/upstream-sync`（默认关闭、实验性），门控代码未修复；门控风险、使用边界和后续修复提示见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)，证据见 [DEXP-RESEARCH.md](DEXP-RESEARCH.md)。仍不得将门控或整阶段记为实机通过，不进入发布。

## 阶段 A / A1.1 回放删除确认框保护（2026-12-31，用户确认通过）

| 项 | 值 |
|---|---|
| 测试候选 | `C:\dsh workspace\candidates\upstream-sync-a11-deleteguard.so`，2,933,524 B，SHA-256 `6F84539F84FFAA79E9D3C1F0284A1689FD06AC0AE772534D1464E707B4FE1737` |
| FL4 | 现有 A7R3A FL4 ABI3 `prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`（未更换 ABI） |
| 注入门 | `lut,grid,lutdetail,fnswipe,dcal,i1,i2,i3,i4,i5,i6,i7` |
| 方式 | 纯 RAM；仓库 `test.ps1 -OneClick` 临时绑定并自动还原 Windows 驱动；未刷写、未固化、未动 `/etc` 或启动链 |
| 日志证据 | `SDK_INSTALL_MASK=0x7f`、`SDK_FULL_DEFAULT=1`、`SDK_PB_HOOKS=1`、`SDK_PBWAVE_INSTALLED=1`、`SDK_INSTALL_COMPLETE`、`VERDICT: PASS`；无 `SDK_PB_SKIPPED_DEFAULT`、无 `SDK_FAULT` |
| 实机确认 | 用户明确确认 A1.1 实际验收清单全部正常 |

- 门控说明：当前入口在仅五门配置下跳过 `pb_focus`（`SDK_PB_SKIPPED_DEFAULT`），而
  `a7r3_fb_pb_box_suppress()` 只由 `pb_focus` 调用。经用户明确选择 A，本次额外加入
  `addon_i1..i7`，使 `mask=0x7f`、`default_config=0` 并安装 `pb_focus`；否则 A1.1 的
  新增分支不会被触发。该变化只相对默认配置启用 `pb_focus`，未改默认关闭/DEXP 门控。
- 用户确认的实际现象：固定五页与「显示增强」正常；相册焦点标记与示波器独立页正常；
  C4 打开原生删除确认框时焦点框/示波器不叠画；确认框打开时按 UP 由原生确认框正常接收，
  不切入示波器页、不出现叠加层；取消后照片未被删除/改动，焦点恢复，再按 UP 可正常
  进入/退出示波器页；无死机、花屏、异常声音、SD 写入或原图被改。
- 结论：A1.1 实机确认通过。阶段 A 整体签收状态见文末 A2/A3 节；未合并 `main`。

## 阶段 A / A1.2 双显 EVF 路径保护（2026-12-31，用户确认通过）

| 项 | 值 |
|---|---|
| 测试候选 | `C:\dsh workspace\candidates\upstream-sync-a12-evfguard.so`，2,933,744 B，SHA-256 `3EC5E2CC46FA578B49ECFEEADB3DE02F97C9D2716C66510F8EDC53AD7799717A` |
| FL4 | 现有 A7R3A FL4 ABI3 `prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`（未更换 ABI） |
| 注入门 | `lut,grid,lutdetail,fnswipe,dcal`（标准完整五门，不需 `i1..i7`） |
| 方式 | 纯 RAM；仓库 `test.ps1 -OneClick` 注入并自动还原 Windows 驱动；未刷写、未固化、未动 `/etc` 或启动链 |
| 日志证据 | `FL4_READY_5_OF_5`、`SDK_DUAL_HOOKS=1`、`SDK_DUAL_PAYLOAD_OK=1`、`SDK_INSTALL_COMPLETE`、`VERDICT: PASS`；无 `SDK_FAULT` |
| 实机确认 | 用户明确确认 A1.2 实际验收清单全部正常 |

- 实现：仅移植 V2 `67b4084`（导入 Kevin `0a4579b`）的 dual_hud EVF 路径保护到现有
  A7R3A V1 双显载荷；载荷替换、原始直方图路由与 Gate1 限定 LCD，EVF 保留原厂路由。
  A7R3A `switchLcdDisp` 偏移 `0x1B1F76 / 0x1B1F94` 已由 `recovered_p5` 带入生成树并
  核对；未移植 WB/PTP RAW/LIRO/DMA 等其它 v3.4 内容。
- 驱动过程说明：本机 Windows 自动绑定连续两次在 `pnputil` 阶段因设备重启超时挂起
  （SetupAPI `Query-remove/Start ... Device install process timeout exceeded 0x000005B4`；
  两次均在 FL4/.so 注入前中止，相机 RAM 未被改动）。经用户明确同意，改用仓库
  `test.ps1 -Arm` 启动随包 Zadig 2.8 手动绑定 `libusb-win32 1.2.7.3`，并在绑定前保存
  干净原生驱动所有权基线；只读探测 `LIBUSB_OK bus 1 / addr 8` 后，`test.ps1 -OneClick`
  正常完成注入与还原。事故与恢复记录见工作区
  `candidates\a12-driver-bind-incident-20261231.txt`。
- 用户确认的实际现象：开启「水平仪与直方图同显」后 LCD 双显正常；切到 EVF 后显示保持
  原厂行为、无黑屏/错位/花屏/卡死；切回 LCD 双显仍正常；LCD/EVF 多次往返稳定；关闭再
  开启仍正常；无异常声音、SD 写入或原图异常，结束后冷启动并确认原生 USBSTOR。
- 结论：A1.2 实机确认通过。阶段 A 整体签收状态见文末 A2/A3 节；未合并 `main`。

## 阶段 A / A2 圆盘快捷菜单（含长按多选择器中央，2026-12-31，用户确认通过）

| 项 | 值 |
|---|---|
| 测试候选 | `C:\dsh workspace\candidates\upstream-sync-a2-radial.so`，2,974,148 B，SHA-256 `9D4AEB738DDC351B90A5504D738F334D863C3859A2C9F26E7091D623108B7CF7` |
| FL4 | 现有 A7R3A FL4 ABI3 `prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`（未更换 ABI） |
| 注入门 | `lut,grid,lutdetail,fnswipe,dcal`（标准完整五门，不需 `i1..i7`） |
| 方式 | 纯 RAM；仓库 `test.ps1 -OneClick` 注入并自动还原 Windows 驱动；未刷写、未固化、未动 `/etc` 或启动链 |
| 日志证据 | `FL4_READY_5_OF_5`、`SDK_RADIAL_READY=1`、`SDK_RADIAL_INSTALLED=1`、`SDK_DUAL_HOOKS=1`、`SDK_DUAL_PAYLOAD_OK=1`、`SDK_INSTALL_MASK=0x7f`、`SDK_INSTALL_COMPLETE`、`VERDICT: PASS`；无 `SDK_FAULT` |
| 实机确认 | 用户明确确认 A2 实际验收清单全部正常 |

- 来源与范围：V2.10 `48ea637` 圆盘本体（已含长按多选择器中央 `0x70F8`）按 A2 固定范围
  裁剪。自 A2 起按用户指示，结构冲突优先采用 V2.22 结构（输入回调顺序、共享键码/标签、
  配置顺序对齐）；固定五页、新入口仅第 2 页第 6 行、8 个选项含“长按多选择器中央”、
不提供 DEXP 槽位且不改 DEXP 门控/默认关闭、不导入 v3.4 槽位编辑、焦点包围侧栏未接入
故保持灰显禁用（A3 已接入真实侧栏并启用槽位 4，见 A3 节）。仅启用 0=LUT 侧栏、
2=屏幕校色侧栏、4=焦点包围（禁用）、6=实时示波器开关。
- 实现：新增圆盘模块/字模/特性头/焦点包围侧栏接口头；输入 mode 7 + radial_raw/key 回调
  与移除清理；菜单 proc `0x7f7c`、`STR_SYN_RADIAL_SHORTCUT_T/G 0x7f0104e0/e1`、共享
  `STR_SYN_LUTVIEW_KEY_BASE+7`；配置 `radial.shortcut` 0..7 与 LUT/校色/EV hold 1..6 互斥
  （AEL(7)/REC(8) 不与中央长按(7) 误冲突）；生命周期位 26 及 `TAB7 -> RADIAL -> DEXP` 拆卸顺序。
- 离线验证：`tests/test_radial_menu_port.py` 7 项（静态契约 + 真实回调/tick 主机）通过；
  相关回归 20 模块 303 项通过；`tests/test_lifecycle.c` 通过；`test_dcal_upgrade` 主机
  harness 改为遵循 `A7R3A_HOST_TMP` 后实际运行通过；`tools/check_release_hashes.py` 通过；
  候选强未定义符号 0、`runtime-offset gate: PASS`，`-Core` 构建强未定义符号 0。
- 驱动过程说明：
  - 自动绑定 `pnputil` 在注入前因证书不受信任失败（exit `2148204809 = 0x800B0109`），
    未注入任何模块；经用户同意用 `test.ps1 -Arm` + 随包 Zadig 2.8 手动绑定，保存干净
    原生基线并只读探测 `LIBUSB_OK`（bus 1 / addr 13）。
  - 第一次注入从非管理员会话运行，相机进入 Service Mode(`054C:0336`) 后无法绑定 libusb0，
    FL4 准入失败（rc=1、launcher exit 6）；未加载 FL4/.so、相机 RAM 未动。拔电池冷启动
    相机后在**管理员 PowerShell** 重试成功；结束后驱动自动还原干净原生 USBSTOR。
  - SetupAPI 在 13:07:09 记录 `Driver 'libusb0' required reboot: Driver did not unload` /
    `Reboot needed to complete driver update`：注入器给 Service Mode 安装临时 libusb-win32
    包时试图覆盖被 MSC(`0D99`) 占用的 `libusb0.sys`（Access denied），Windows 标记待重启。
    相同记录在 A1.2 成功注入（12:45:31）及更早尝试中已存在，并不是 A2 新增；可能与重复
    绑定后的 PnP 不稳定有关。A2 当时建议每次注入验证后重启 Windows 清理驱动临时文件，
    并始终在管理员上下文运行 helper（A3 起一键注入改为手动 Zadig 新流程，不再要求重启
    Windows，见 A3 节）。事故记录：`candidates\a2-driver-bind-incident-20261231.txt`。
- 用户确认的实际现象：第 2 页第 6 行“圆盘菜单快捷键”8 个选项（含“长按多选择器中央”）；
  Fn 普通长按呼出/松开执行、短按透传；中央长按呼出后松开保持圆盘，推摇杆选择并松开执行，
  无选择时再按中央关闭；控制轮只切换可用槽位；无 DEXP 槽位、无槽位编辑；底部焦点包围
  灰显不可选不可执行；顶部 LUT 侧栏、右侧屏幕校色侧栏、左侧实时示波器开关正常；旧功能
  回归正常，无异常声音/死机/驱动残留。
- 结论：A2 实机确认通过（当时阶段 A 未整体签收；A3 随后完成并实机确认，见下节）。
  未合并 `main`，未进入 Kevin B0。

## 阶段 A / A3 V2 对焦包围 + 侧栏（含圆盘槽位 4，2026-12-31，用户确认通过）

| 项 | 值 |
|---|---|
| 测试候选 | `C:\dsh workspace\candidates\upstream-sync-a3-focusbracket.so`，3,038,016 B，SHA-256 `06A15569875CBF6859C151B10714DA4D03CDAF54141C365455866D50A90718CB` |
| FL4 | 现有 A7R3A FL4 ABI3 `prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`（未更换 ABI） |
| 注入门 | `lut,grid,lutdetail,fnswipe,dcal`（标准完整五门，不需 `i1..i7`） |
| 方式 | 管理员 PowerShell 运行 A3 helper → `test.ps1 -OneClick`：固定干净驱动基线 → 自动打开随包 Zadig 2.8 手动绑定 libusb-win32 1.2.7.3 → 只读校验 → 注入 → 结束时还原原生 USBSTOR；纯 RAM，未刷写、未固化、未动 `/etc` 或启动链 |
| 日志证据 | `pin-baseline` OK；`check-binding`: `0x054C:0x0D99 libusb0 (bus 1 / addr 20)`；`FL4_READY_5_OF_5`；`SDK_FOCUS_INSTALLED=1`、`SDK_FB_READY=1`、`SDK_FB_THREAD_RUNNING=1`、`SDK_FBVIEW_READY=1`、`SDK_FBVIEW_INSTALLED=1`、`SDK_FB_GRP_HOOK=15 (0xF)`、`SDK_RADIAL_READY=1`、`SDK_RADIAL_INSTALLED=1`、`SDK_INSTALL_COMPLETE`、`VERDICT: PASS`；无 `SDK_FAULT`；候选 sha256 前缀 `06A15569875CBF68...`（`inject-log.txt`，2026-12-31 13:47） |
| 实机确认 | 用户明确确认 A3 实机通过（2026-12-31）；未另行逐项记录屏幕现象，以用户确认为准 |

- 来源与范围：V2.22 `782a947` 的 `a7r3_focus_bracket.c/.h`、`a7r3_focus_bracket_view.c/.h`、
  `a7r3_focus_bracket_font.h`；菜单由经典单页替换为 V2 两页（开始/张数/步幅/方向/分组/回位
  + HUD/快捷键/打开浮窗）。
- A7R3A 取舍：张数采用 V2 表 **5–21（9 档，默认 9 张）**，经典 3–99 退场；步幅 10 档
  1–10 步；“围绕焦点”不开放（依赖 V2 LEXP 内核 S2 阻断，ABI3 无此命令），只保留
  近→远/远→近；照片分组默认关闭（MPR 偏移未验证），HUD/回原点默认开。
- 保留本地修复：install 500 ms 线程启动等待；首张单行提示与 400 ms 防误触；DEXP
  `note_prereg`/`on_write_still` 联动；SA busy 互锁（含侧栏 START）。
- 实现：新增 V2 侧栏与字模；引擎采用已核实 A7R3A 偏移（VU2 +0x120 / libObj GOT +0x118 /
  libmpr -0xF498 / PLT0 0xFC450）并保留 ENC/MAKE_WSI 探针；菜单 proc `0x7f7d..0x7f7f`、
  新合成字符串 `0x4e2..0x4e7`、shots/step 基点 `0x540/0x550`、`PROC_ID_EXT_MAX=0x7f7f`；
  配置 `fb.*` 与快捷键双向互斥及加载冲突清理；输入 `fbview` 回调（DEXP→FB→radial）；
  生命周期位 27 与 `SHOOT→FB_VIEW→FOCUS_BRACKET→…→INPUT→FB_HOOK` 拆卸顺序；圆盘槽位 4
  由 engine+view 双 ready 驱动；实时波形在侧栏打开时隐藏。
- 离线验证：新增 `tests/test_focus_bracket_port.py` 23 项；相关回归 **21 模块 330 项**全部
  通过（`A7R3A_LIB_DIR` 下固件库测试实际执行，无 skip）；`tests/test_lifecycle.c` 通过；
  `tools/check_release_hashes.py` 通过；候选强未定义 0（弱引用 5），`runtime-offset gate:
  PASS`，`-Core` 强未定义 0。报告：`C:\dsh workspace\candidates\upstream-sync-a3-focusbracket-report.md`。
- 一键注入驱动流程（用户 2026-12-31 指示）：`test.ps1 -OneClick` 不再 auto-bind，改为
  固定干净基线（`pin-baseline`）→ 自动打开随包 Zadig 2.8 手动绑定 → 只读 `check-binding`
  → 注入 → finally 还原原生 USBSTOR；非管理员 exit 4；旧 `keep-driver.txt` 对该流程不生效。
  README/FAQ/一键注入.cmd 已同步；无需重启 Windows。A3 实机运行后 `test.ps1 -Status`
  为干净原生 USBSTOR、无 Sony libusb 包，`build/driver_backup.json` 已清理。
- 结论：A3 实机确认通过。阶段 A 的 A1.1/A1.2/A2/A3 均已完成并实机确认；是否整体签收及
  是否进入 Kevin B0 由用户明确决定。未合并 `main`，未进入 Kevin B0。

## 已知限制 / 未验证项

- A3：未开放“围绕焦点”；照片分组在 A7R3A 默认关闭且开启后的 MPR 行为未验证；
  经典 3–99 张档位已按 V2 替换为 5–21。
- 未从 PC 读取 SD 卡：照片数量、`A7R3EXT\CONFIG.CFG`、`SHUTTER_SFX` 文件未做文件级复核。
- 一键固化/自动 loader 未在本轮重新实机验证，沿用历史确认。
- 5GHz WiFi 仍是旧版六档选择器：上游 Kevin `origin/main` 的新版 `74f2837` 还包含
  SDIO TXGLOM/RXCHAIN、1024×680@30fps HD 图传、TCP 调优，需要 A7R3A 专属
  `libInfraStreamingServer` 偏移与 kmod 二进制补丁；本仓库**尚未移植**。
- 离线测试（2026-12-29 最终树）：611 项，15 failures / 5 errors / 1 skipped。
  - 5 个失败缺 `numpy`（`test_convert_cube_luts`）。
  - 其余为缺 gitignored 的 `build/` 探测/冒烟产物或 Windows 平台差异，和修复前基线同类，
    不是本轮代码回归；新增的触摸/菜单/issue #4 测试均通过。
  - C 生命周期 `tests/test_lifecycle.c` 通过；`tools/check_release_hashes.py` 通过；
    `test.ps1`/`build.ps1` PowerShell 语法解析 0 error；完整 addon 构建强未定义符号 0。
  - `kmod/fl4/fl4.c` 的 Windows MinGW `_Static_assert` 布局检查仍受环境限制（Ubuntu CI 才可）。
