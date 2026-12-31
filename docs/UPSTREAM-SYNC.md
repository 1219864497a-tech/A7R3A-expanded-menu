# 上游同步支线（feat/upstream-sync）

> 状态（2026-12-31 更新）：双重曝光已恢复到 `feat/upstream-sync`（默认关闭、实验性）。2026-12-30 实机初测发现单拍 + 纯 RAW 门控失败；用户决定**暂缓/忽略门控问题**先继续功能验证，门控修复提示见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)。
> 研究详情与证据见 [DEXP-RESEARCH.md](DEXP-RESEARCH.md)。`main` 仍为 `6109234`，未合并、未替换稳定发布件；`prebuilt`/`dist` 未改，仍未实机通过门控。
>
> **阶段 A 进度（2026-12-31）**：A1.1 回放删除确认框保护、A1.2 双显 EVF 路径保护、A2 圆盘快捷菜单（含长按多选择器中央）、A3 V2 对焦包围 + 侧栏（启用圆盘槽位 4）均已按 V2 固定参考移植，并经用户实机确认通过；详见下文与 [DEVICE-VERIFIED.md](DEVICE-VERIFIED.md)。A3 同时把一键注入驱动流程改为“固定干净基线 → 随包 Zadig 手动绑定 → 只读校验 → 注入 → 自动还原原生 USBSTOR”（无需重启 Windows）。A2 起按用户指示对结构冲突优先采用 V2.22 结构。阶段 A 是否整体签收及是否进入 Kevin B0 由用户明确决定；未进入 B0，未合并 `main`。

## 固定来源

| 来源 | 提交 | 用途 |
|---|---|---|
| V2 发布 tag `V2.10` | `48ea637f06a491c958b2825aab83631fdef39ee0` | 先前同步的 A7R3A 已验证基线 |
| V2 `V2.22fix` 固定参考 | `782a94716180e4b265662dd375366b34ce529b10` | 阶段 A 固定参考；只按用户批准范围移植提交，不整体纳入 |
| Kevin `v3.3`（V2.10 所记录的上游） | `8edba593eebd1e2dd37880c0605f53574af8b410` | 功能来源与署名 |
| V2 `main` / v3.4 WIP | 不整体纳入 | WB、USB RAW、LIRO 等仍排除在本轮之外 |

对照源码只放在工作区的 `upstream-refs/v2-10` 与 `upstream-refs/v2-latest`，不是构建依赖，也不会被注入。
许可仍是 GPL-3.0-only；V2 移植代码保留上游署名与来源。

## 支线规则

- 从本地 `main@6109234` 开出；每个阶段独立提交、构建和测试，失败不进入 `main`。
- 候选只放在 `build`/候选目录，不覆盖当前 `prebuilt`、`dist` 或固化 pin。
- 新移植模块才调用 V2 的运行期偏移解析器；旧模块继续使用已实机验证的静态偏移，
  不因引入基础层而更换现有实现。
- 运行期解析只按 A7R3A 自己的 ELF 符号名、GOT、PLT 查表；失败返回 0。内核
  地址和内核能力只采用 V2.10 已证实的 A7R3A 实现，不在运行期猜地址。
- 旧/新 `.so` 与 `.ko` 不交叉配对。引入新 FL4 后，候选测试一律冷启动并显式注入
  同阶段的成对产物，不通过固化加载器。

## 已接入：V2.10 偏移基础层

| 文件 | SHA-256 | 说明 |
|---|---|---|
| `local/core/a7r3_rt.c` | `6c9384e0…a96d7` | V2.10 原样解析器：导出函数、GOT 和 PLT，256 项缓存，未命中记录 `SDK_RT_MISS` 并返回 0 |
| `local/core/a7r3_rt.h` | `1accb16a…5ab8` | `a7r3_rt_func/got/plt` 接口 |
| `tools/rt_map.json` | `63e362b9…f372` | V2.10 已验证的运行期符号解析表 |
| `tools/carry_map.json` | `f55f0027…e30c` | V2.10 已由旧移植/研究证实的固定值 |
| `tools/offsets_r3a.json` | `c2da13e3…262b` | 采用 V2.10 表和勘误，替代支线旧表 |

`build.ps1` 将解析器编入非 Minimal 构建，并强制包含其头文件。当前现有模块尚未调用它，
因此这一步不改变菜单或钩子行为。`tools/check_runtime_offsets.py` 检查生成的源码里
每个字面量 `a7r3_rt_*` 调用是否都在已固定映射中，并接入构建；未验证的符号/库组合
直接失败。`tests/test_upstream_sync_foundation.py` 固定这些文件来自 V2.10 tag。

### 当前离线检查点

- `tests.test_upstream_sync_foundation`：4 项通过。
- `tests.test_port_integration`：38 项通过，1 项因没有生成的构建树按原测试设计跳过。
- `tools/check_release_hashes.py`：当前稳定发布件哈希通过；支线没有替换它们。
- 使用 Zig 0.17.1 完成本地完整构建，偏移闸门通过，强未定义符号 0。候选为
  `upstream-sync-foundation.so`，2,309,416 B，SHA-256
  `e2bc21cbc9df88e81040cd68be26dd9d1d09bdd3d887117eece25b845fa4e8e1`。
  这是主机离线候选，尚未注入相机，不能当作实机验收结果。

### 已完成的后续检查点

- **EV 长按独立于物理拨轮屏蔽**：去除长按路径对屏蔽状态的采集/应用门槛，选键也不再
  隐式打开屏蔽；保留短按透传、320ms 判据、LUT 快捷键互斥和独立开关。新增真实模块的
  主机回调/定时器测试与静态契约测试；支线完整构建通过，强未定义符号 0。
- **机背屏 60fps 取景**：导入 V2.10 的 A7R3A 重定位实现，使用 `rt_map` 中已证实的
  `Bkup_Read`、`setCameraDispResolutionEEFrameRateNoAdapter` 符号；显示增强菜单新增
  开关，配置键 `rear_lcd60` 持久化，默认关闭。分支在 V2 实现上补了未解析不装钩子、
  物理页映射失败检查与只在仍是自身钩子时恢复 GOT。已写入生命周期位 20，主机接口测试
  和构建通过；实机开关、机背取景及 EVF 保持正常见下。
- **实时/回放示波器**：采用 V2.10 的只读 `/dev/mem` 采集、五模式渲染和 present-hook
  叠加实现，并采用其多槽 framebuffer 后端（`overlay_set_scaled`、badge、last-ioctl）。
  通用浮窗没有接入 VDF pre-flip；保留本地“安装过 ioctl 钩子后 close 不解除映射”的
  保护。按本地旧核心的实际接口补了只读播放点/电影回调查询、UP 键和触摸拦截回调。
  尚未移植的圆盘菜单/双重曝光对应检测明确返回未打开，DISP 左栏暂时保守按存在处理。
- **显示增强菜单**改为四项：相册显示焦点、相册示波器五档、机背 60fps、实时取景示波器
  五档；仍为固定五页，不新增主页。`pb_wave`/`lv_wave` 写入统一配置，默认关闭。
  回放示波器按 V2.10 改为相册 DISP 的独立示波器页；旧的“绿色/白色亮度波形”两项不再
  单独保留，亮度显示统一为上游的亮度波形。
- **音频电平条避让**：导入 V2.10 的 ACT_AudioLevelMeter 槽位 80 钩子和
  `Widget::getLocalPos/setLocalPos` 运行期解析；只在实时示波器开启时移动，关闭时由 UI
  线程原位恢复。补了运行期函数缺失不挂钩子、只在仍是自身钩子时恢复。没有新菜单项。

### 阶段 A：A1.1 回放删除确认框保护（实机确认）

- 来源：V2 提交 `2c4e0826b4b460f90ac6d635cae5a53288277975`
  `fix(playback): keep UP key for native delete confirmation`。本地已有 V2.10 的
  `a7r3_fb_pb_box_suppress()`/`a7r3_fb_pb_box_is_suppressed()` 与 `pb_focus` 非导航键
  回调；本次仅在 `local/modules/a7r3_pb_wave.c` 补齐两处保护：删除确认框抑制期间
  不消费首个 UP 键，且 `a7r3_pb_wave_tick()` 立即隐藏示波器叠加。
- 离线验证：新增 `tests/test_playback_delete_guard.py` 4 项契约测试通过；主回归 211 项
  通过（另 1 项在补设 `A7R3A_LIB_DIR` 后通过）；相关 SD/LUT 测试通过；生命周期 C 检查
  通过；`check_release_hashes.py` 通过。`test_dcal_upgrade` 静态项通过，主机 harness 仍受
  本机既有 `build/agent-dcal` Zig 缓存权限阻塞，不计作通过。
- 候选：`C:\dsh workspace\candidates\upstream-sync-a11-deleteguard.so`，2,933,524 B，
  SHA-256 `6F84539F84FFAA79E9D3C1F0284A1689FD06AC0AE772534D1464E707B4FE1737`；
  强未定义符号 0，固定 `rt_map` 审计通过。
- 实机：用户明确确认 A1.1 验收清单全部正常（见 [DEVICE-VERIFIED.md](DEVICE-VERIFIED.md)）。
  因本地入口默认跳过 `pb_focus`（仅五门时日志 `SDK_PB_SKIPPED_DEFAULT`），本次经用户
  明确选择 A，额外使用 `i1..i7` 门使其安装；测试门为
  `lut,grid,lutdetail,fnswipe,dcal,i1,i2,i3,i4,i5,i6,i7`。仍使用现有 A7R3A FL4 ABI3
  `A54701B4…`，纯 RAM，不刷写、不固化。

### 阶段 A：A1.2 双显 EVF 路径保护（实机确认）

- 来源：V2 提交 `67b40844cd3b4d6340e677806cf15e5631807c1b` 中导入 Kevin `0a4579b` 的
  `a7r3_dual_hud.c` EVF 路径保护；只移植设备隔离逻辑，不带入 WB/PTP RAW/LIRO/DMA 等
  其它 v3.4 改动，保留本地 A7R3A V1 双显载荷（2380 B）。
- 适配：`vendor/upstream-src/modules/a7r3_dual_hud.c` 增加 `g_cur_dev`（0=LCD、1=EVF、
  2=PB），仅在 `VU2_SWITCH_RAW_RET`/`VU2_SWITCH_PICK_RET` 调用点更新；只允许 LCD 做
  Level 载荷替换、原始直方图重定向与 Gate1；插件自己的 `WID_NEW_MASTER -> WID_ROOT_MASTER`
  始终映射。`tools/recovered_p5/offsets.h` 增加 A7R3A 调用点偏移 `VU2_SWITCH_RAW_RET`
  `0x001B1F76`、`VU2_SWITCH_PICK_RET` `0x001B1F94`（R3 +0x70），来源为
  `tools/carry_map.json` 中的 `r3a-libs 2026-12-23` 证据。
- 离线验证：新增 `tests/test_dual_hud_evf_guard.py` 6 项（源/偏移契约 + 真实路由主机
  harness）通过；相关回归 213 项通过；`check_release_hashes.py` 通过。候选
  `C:\dsh workspace\candidates\upstream-sync-a12-evfguard.so`，2,933,744 B，SHA-256
  `3EC5E2CC46FA578B49ECFEEADB3DE02F97C9D2716C66510F8EDC53AD7799717A`，强未定义符号 0，
  `runtime-offset gate: PASS`。
- 实机：使用标准完整五门 `lut,grid,lutdetail,fnswipe,dcal`（A1.2 不需 `i1..i7`），现有
  FL4 ABI3 `A54701B4…`，纯 RAM。本机 Windows 自动绑定曾两次卡在 PnP 设备重启（SetupAPI
  `0x000005B4`，均发生在注入前、相机 RAM 未动）；经用户明确同意改用仓库 `test.ps1 -Arm`
  启动随包 Zadig 2.8 手动绑定，先保存干净原生驱动基线并只读探测 `LIBUSB_OK`，再执行
  `test.ps1 -OneClick` 完成注入与自动还原。日志确认 `FL4_READY_5_OF_5`、
  `SDK_DUAL_HOOKS=1`、`SDK_DUAL_PAYLOAD_OK=1`、`SDK_INSTALL_COMPLETE`、`VERDICT: PASS`，
  无 `SDK_FAULT`；结束后驱动回到干净原生 USBSTOR。用户明确确认 A1.2 实机验收清单全部
  正常（详见 [DEVICE-VERIFIED.md](DEVICE-VERIFIED.md)）。

### 阶段 A：A2 圆盘快捷菜单（含长按多选择器中央，实机确认）

- 来源：V2.10 `48ea637` 的 `a7r3_radial_menu.c/.h` 与圆盘字模（该版已含长按多选择器
  中央 `0x70F8`）。圆盘核心按 A2 批准范围裁剪：不导入 V3.4 槽位编辑/动作表，不提供
  DEXP 槽位，焦点包围侧栏未接入故保持灰显禁用（A3 已接入真实侧栏并启用槽位 4，见下文
  A3 节）。用户新增优先级：自 A2 起，遇到与
  V2.22 的结构冲突优先采用 V2.22 结构；输入回调顺序（`shortcut -> radial_raw ->
  ev_hold -> dexp -> radial`）、多选择器键码/共享标签与配置顺序已与其对齐，A2 固定
  范围不变。固定五页、新入口仅在**第 2 页第 6 行**、8 个快捷键选项（含“长按多选择器
  中央”）、不因圆盘改动 DEXP 门控/默认关闭。
- 实现：
  - 新增 `local/modules/a7r3_radial_menu.{c,h}`、`a7r3_radial_menu_font.h`、
    `local/core/a7r3_features.h`、`a7r3_focus_bracket_view.h`（仅接口头，无实现，由
    弱桩提供 `is_ready()=0` 等）；输入新增 `A7R3_KEY_MULTI_SELECTOR_ENTER 0x70f8`、
    mode 7 匹配与 `a7r3_input_set_radial_key_cb`/`a7r3_input_set_radial_raw_cb`。
  - 圆盘仅启用槽位 0（LUT 侧栏）、2（屏幕校色侧栏）、4（焦点包围侧栏，弱桩禁用）、
    6（实时示波器开关）；`radial_sector_selectable()` 只允许 active 且 ready 的槽位，
    不可用槽位记录 `SDK_RADIAL_UNAVAILABLE=` 且不执行。保留 V2.10 450 ms 长按与
    “长按呼出 → 松开中央保持 → 推摇杆选择/松开执行”；中心再按无高亮关闭。
  - 菜单新增 `PROC_ID_EXT_RADIAL_SHORTCUT 0x7f7c`（`PROC_ID_EXT_MAX=0x7f7c`）、
    `STR_SYN_RADIAL_SHORTCUT_T/G = 0x7f0104e0/0x7f0104e1`；共享
    `STR_SYN_LUTVIEW_KEY_BASE + 7 = "长按多选择器中央"`；第 2 页 `g_p2_nodes[6]`、
    `g_p2_ptrs[6]`，第 6 行 `g_p2_radial_key` 指向 8 项选项表；getter/setter/两处
    grayout/`do_reset_all` 均已接入。
  - 配置：`radial.shortcut`（0..7，`r_radial` 门控）位于 `dcal.shortcut` 之后，与
    LUT/校色/EV hold 的 1..6 共享键互斥；post-load 冲突修复同样只比较 1..6，EV hold
    的 AEL(7)/REC(8) 不会误清圆盘“中央长按(7)”。自动保存沿用 live 轮询 + 1.5 s 防抖。
  - 生命周期：`A7R3A_LIFE_RADIAL = 1u << 26`、`A7R3A_LIFE_ALL = 0x7ffffffu`；
    full_features 在 DEXP 之后安装圆盘，失败只撤销自身；tick 由
    `live & A7R3A_LIFE_RADIAL` 门控；teardown 顺序 `TAB7 -> RADIAL -> DEXP -> INPUT/FB_HOOK`。
  - Core/Release 走 `local/a7r3a_stubs.c` 圆盘/焦点包围侧栏弱桩；`a7r3_v33_compat`
    不再伪造 `a7r3_radial_menu_is_open`，`a7r3_lv_wave.c` 包含真实头。
- 离线验证：新增 `tests/test_radial_menu_port.py` 7 项通过（V2.10/A2 范围契约、输入回调
  顺序、菜单/配置/生命周期接线、字符串唯一性，以及真实回调/tick 主机 harness：Fn
  450 ms/短按回放、中央长按松开保持/摇杆松开执行/无选择中心点击关闭/控制轮预选、
  控制轮跳过空槽与禁用槽、不可用槽位 no-op、阻塞条件、remove 清理）。相关回归 20 个
  模块 303 项全部通过；`tests/test_lifecycle.c` 编译运行 `lifecycle: ok`；
  `test_dcal_upgrade` 主机 harness 改遵循 `A7R3A_HOST_TMP`（ASCII 缓存）后实际运行通过；
  `tools/check_release_hashes.py` 通过。候选
  `C:\dsh workspace\candidates\upstream-sync-a2-radial.so`，2,974,148 B，SHA-256
  `9D4AEB738DDC351B90A5504D738F334D863C3859A2C9F26E7091D623108B7CF7`；强未定义符号 0，
  `runtime-offset gate: PASS`；`-Core` 构建强未定义符号 0。
- 实机注入：标准完整五门 `lut,grid,lutdetail,fnswipe,dcal`，现有 A7R3A FL4 ABI3
  `A54701B4…`，纯 RAM。Windows 自动绑定再次因证书不受信任（`pnputil` exit
  `2148204809 = 0x800B0109`）在注入前失败，未注入任何模块；按用户同意改用
  `test.ps1 -Arm` + 随包 Zadig 2.8 手动绑定，保存干净原生基线、只读 `LIBUSB_OK` 后，
  在**管理员 PowerShell** 运行 helper 成功：`FL4_READY_5_OF_5`、`SDK_RADIAL_READY=1`、
  `SDK_RADIAL_INSTALLED=1`、`SDK_DUAL_HOOKS=1`、`SDK_DUAL_PAYLOAD_OK=1`、
  `SDK_INSTALL_MASK=0x7f`、`SDK_INSTALL_COMPLETE`、`VERDICT: PASS`，无 `SDK_FAULT`；
  结束后驱动自动还原为干净原生 USBSTOR。
- 驱动事故与“重启提示”结论：第一次注入尝试从非管理员会话运行，相机进入 Service Mode
  (`054C:0336`) 后无法绑定 libusb0，FL4 准入失败（rc=1），未加载 FL4/.so、相机 RAM
  未动；拔电池冷启动相机后在管理员 PowerShell 重试成功。SetupAPI 在 13:07:09 记录
  `Driver 'libusb0' required reboot: Driver did not unload` / `Reboot needed to complete
  driver update`：注入器给 Service Mode 安装临时 libusb-win32 包时试图覆盖正被 MSC
  (`0D99`) 占用的 `libusb0.sys`，Windows 无法卸载而标记待重启。相同记录在 A1.2 成功
  注入（12:45:31）及更早多次尝试中已存在，并非 A2 新增；可能与反复绑定后的 PnP 不稳定
  有关，A2 当时建议每次注入/验收后重启 Windows 清理待处理驱动文件，并始终从管理员上下文
  运行 helper（A3 起改为无需重启的新流程，见下文 A3 节）。事故记录：
  `C:\dsh workspace\candidates\a2-driver-bind-incident-20261231.txt`。
- 实机确认：用户明确确认 A2 验收清单全部正常（固定五页/第 2 页第 6 行/8 选项含长按
  多选择器中央、Fn 普通长按、中央长按松开保持→摇杆选择/松开执行、控制轮仅切可用槽位、
  无 DEXP 槽位、底部焦点包围灰显禁用、顶部 LUT/右侧校色/左侧示波器可用、无槽位编辑、
  旧功能回归正常）。结论：A2 实机确认通过（当时阶段 A 未整体签收；A3 见下文）；未合并
  `main`，未进入 Kevin B0。报告：`C:\dsh workspace\candidates\upstream-sync-a2-radial-report.md`。

- **纯整数 JPEG 编解码器（双重曝光前置件）**：原文导入 V2.10 的
  `a7r3_sw_jpeg.c/.h`（SHA-256 `3b4d1d65…b4afb3` / `8af23ab9…3da64`），
  使用 64×32 平面 YCbCr 4:2:2 样本完成编码→SOI/SOF0/EOI 检查→解码往返，
  主机误差检查通过。当前尚未被菜单或生产构建链接；下一阶段接入双重曝光时还必须
  补齐输入回调、SD 读写助手及拍摄状态机，不能把“编解码往返通过”当作相机合成成功。
- **SD 文件读写闭环（双重曝光前置件）**：从 V2.10 的 `a7r3_shutter_sfx.c`
  read/write 文件助手与 `a7r3_double_exp.c` 流式读写用法抽取为独立模块
  `local/modules/a7r3_sd_file.c/.h`，本地 `a7r3_shutter_sfx.c` 的 34 个 WAV、
  9 个中文别名和 63 槽扫描逻辑保持原样，未用 V2 整套替换。
  - 生产路径走 `libInfraFsys.so` 的 PrFILE2 与 `libInfraMediaCommon.so` 的
    TNTFS，支持整文件读/写（双卡已有文件优先、`A7R3EXT` 锚点卡优先、首个可写
    SD 回退）、流式 open/read/write/seek/close、建目录与 fsync。
  - 安全边界：只接受设备名以 `/dev/mmc` 开头的 SD 卡，拒绝内部 nflash；拒绝绝对
    路径、盘符、`..` 与非法字符；每次驱动打开都配对解锁。
  - 偏移来源为 A7R3A fw1.00 的 `/lib/libInfraFsys.so` 与
    `/lib/libInfraMediaCommon.so`（SHA-256 `0cc7cd1f…3e77c9` /
    `b0268758…79f1`），`tools/verify_sd_file_offsets.py` 对 dynsym/GOT 的 27 项
    常量逐项核对通过。
  - 离线验证：`tests/test_sd_file_host.c` 通过可注入假文件系统驱动真实模块代码，
    覆盖读卡选择、nflash 跳过、截断、双卡已有文件更新、锚点卡、只读卡回退、短写
    失败、建目录失败、路径拒绝、流式 seek/读写、PrFILE2/TNTFS 路径与打开模式、
    锁配对；`tests/test_sd_file_port.py` 8 项通过（主机 harness 184 项检查）。
  - 完整 ARM 候选 `upstream-sync-sdfile.so`：2,557,476 B，SHA-256
    `785c4da253ed8d656b38f66a076dcb68199bb5a73cc89bb9953cb76caf4e7f7c`，
    强未定义符号 0；`tests/test_lifecycle.c` 通过。该提交只提供并编译 SD 闭环，
    尚未接入双重曝光菜单/状态机，未在相机上写入验证；相机 SD 实测需等下一阶段
    暴露可选开关后进行。

### 阶段 A：A3 V2 对焦包围 + 侧栏（含圆盘槽位 4，实机确认）

- 来源：V2.22 `782a947` 的 `a7r3_focus_bracket.c/.h`、`a7r3_focus_bracket_view.c/.h`、
  `a7r3_focus_bracket_font.h`；菜单/侧栏按 V2 结构替换经典 R3 v3.1 单页，A7R3A 适配如下。
- 范围与取舍：
  - 张数采用 V2 表 **5–21（9 档，默认 9 张）**、步幅 1–10 步；经典 3–99 档位退场。
  - **“围绕焦点”不开放**：V2 around 依赖 `a7r3_long_exp_set_s2_on_block` → FL4 LEXP
    内核 S2 阻断（FD 0x7E64），A7R3A ABI3 无此命令；`A7R3_FB_DIR_COUNT=2`、`set_dir`
    对值 clamp、菜单不出现 around；around 源码保留但分支不可达，
    `a7r3_long_exp_set_s2_on_block` 由 `a7r3a_stubs.c` weak no-op 提供。
  - 照片分组默认关闭（V2 默认 1），直到 MPR 分组结构在 A7R3A 实机验证；HUD/回原点默认开。
  - 保留经典实机修复：install 500 ms 线程就绪等待；首张单行提示 + 400 ms 防误触；
    DEXP `note_prereg`/`on_write_still` 通知保留；新增 SA busy 拒绝启动（覆盖侧栏 START）。
  - A7R3A 偏移：VU2 9 项、libObj GOT 5 项（含 `ENC_STILL`/`MAKE_WSI`）与 PLT0 0xFC450、
    libmpr 5 项；均按历史逆向证据与 ELF 核对值固定。
- 实现：
  - 菜单：proc `0x7f7d..0x7f7f`、`PROC_ID_EXT_MAX=0x7f7f`；新字符串 `0x4e2..0x4e7`，
    shots/step 基点移至 `0x540/0x550`；两页（6+3 行）；getter/setter/exec/grayout/reset；
    快捷键双向互斥；第 4 页入口位置与固定五页不变。
  - 引擎/侧栏：V2 view 接入 `a7r3_input_set_fbview_cb`（DEXP→FB→radial）、auto-review
    临时关闭/恢复走本地 manager 桥接；配置 `fb.*` 与 `mark_dirty`；自动保存避让运行/侧栏。
  - 生命周期：`A7R3A_LIFE_FB_VIEW = 1u << 27`、`A7R3A_LIFE_ALL = 0xfffffffu`；view 仅在
    engine ready 后安装，失败只撤销自身；tick 在 radial 后；teardown
    `SHOOT → FB_VIEW → FOCUS_BRACKET → … → INPUT → FB_HOOK → FB_OPEN`。
  - 圆盘槽位 4：ready = `A7R3_FEAT_FOCUS_BRACKET && engine ready && view ready`；
    `lv_wave` 在侧栏打开时隐藏；Core/Release 弱桩补齐 view 全套与 long_exp no-op。
  - 一键注入驱动流程（用户 2026-12-31 追加指示）：`test.ps1 -OneClick` 不再 auto-bind；
    固定干净基线（`pin-baseline`）→ 启动随包 Zadig 2.8 手动绑定 → `check-binding`
    只读校验 → 注入 → `finally` 还原原生 USBSTOR；非管理员 exit 4；`keep-driver.txt`
    对该流程不生效；README/FAQ/一键注入.cmd 同步更新。
- 离线验证：新增 `tests/test_focus_bracket_port.py` 23 项；`test_radial_menu_port.py`
  更新槽位 4 场景；相关回归 **21 模块 330 项**全部通过（A7R3A_LIB_DIR 下无 skip）；
  `tests/test_lifecycle.c` 通过；`tools/check_release_hashes.py` 通过；候选
  `C:\dsh workspace\candidates\upstream-sync-a3-focusbracket.so`，3,038,016 B，SHA-256
  `06A15569875CBF6859C151B10714DA4D03CDAF54141C365455866D50A90718CB`；强未定义符号 0、
  `runtime-offset gate: PASS`、`-Core` 强未定义符号 0；新增 4 项驱动流程测试。
- 实机注入与确认：
  - 管理员 PowerShell 运行 A3 helper；OneClick 新流程日志：`pin-baseline` OK →
    `check-binding`: `0x054C:0x0D99 libusb0 (bus 1 / addr 20)` → `FL4_READY_5_OF_5` →
    候选 sha256 `06A15569875CBF68...` → `SDK_FOCUS_INSTALLED=1`、`SDK_FB_READY=1`、
    `SDK_FB_THREAD_RUNNING=1`、`SDK_FBVIEW_READY=1`、`SDK_FBVIEW_INSTALLED=1`、
    `SDK_FB_GRP_HOOK=15 (0xF)`、`SDK_RADIAL_READY=1`、`SDK_RADIAL_INSTALLED=1`、
    `SDK_INSTALL_COMPLETE`、`VERDICT: PASS`，无 `SDK_FAULT`（`inject-log.txt`，13:47）。
  - 注入结束驱动还原原生 USBSTOR；`test.ps1 -Status` 为干净原生状态、无 Sony libusb 包，
    `build/driver_backup.json` 已清理。
  - 用户明确确认 A3 实机通过（2026-12-31）；未另行逐项记录屏幕现象，以用户确认为准。
    报告：`C:\dsh workspace\candidates\upstream-sync-a3-focusbracket-report.md`。
- 结论：A3 实机确认通过；阶段 A 的 A1.1/A1.2/A2/A3 均已完成并实机确认；是否整体签收及
  是否进入 Kevin B0 由用户明确决定；未合并 `main`。

### 双重曝光状态机接入（默认关闭，实验性；门控暂缓）

> 2026-12-31：双重曝光已恢复到 `feat/upstream-sync`；单拍 + 纯 RAW 门控仍失败且暂缓/忽略修复，门控代码未改。详细实机证据见 [DEXP-RESEARCH.md](DEXP-RESEARCH.md)，后续修复提示见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)。未实机通过，不进入发布。

- 来源：V2.10 tag 48ea637 的 `a7r3_double_exp.c/.h` 与 `a7r3_sw_jpeg.c/.h`，
  保留上游署名；本分支把 `a7r3_sw_jpeg.c` 与 `a7r3_double_exp.c` 正式接入完整构建。
- **SD 访问全部走 `a7r3_sd_file.c`**：`DEXP_IDX.TXT` 整文件读写、MPF/预览/合成长流读写
  均不再直接调用 PrFILE2/TNTFS 文件函数；DCIM 扫描同样只接受 `/dev/mmc` 并跳过
  A: 内部 flash；浏览器扫描同时覆盖 PrFILE2 与 TNTFS（TNTFS 分支取自 V2.10
  `find_latest_jpg`）。
- **A7R3A ABI 修正**：反汇编 `libBizFw.so` 确认
  `DmmCh::open(dmm_comp_open_unit*, uint16, uint16, uint32)` 需要第 4 个 `flags`
  参数（r4）；V2.10 头文件漏掉了它。本地改为与已实机使用的快门音效一致的
  `open(handle, 0, 0)` 五参数调用（含 this）。删除了未调用且无 A7R3A 符号证据的
  `MPR_SLOT_MEDIA_ID` 与 MPR load/unload 死指针。
- **默认关闭与失败隔离**：`g_enabled` 初始为 0，不写 CONFIG；缺少模块、运行期符号
  或 SD 层时 `a7r3_dexp_install()` 返回失败，入口只记录并调用 `a7r3_dexp_remove()`，
  不会 `abort_init` 其它模块；菜单在未就绪时灰显；开启仍要求单拍且非纯 RAW。
- **输入/触发**：新增 `a7r3_input_is_display_switch` 与双重曝光 key/touch 回调；
  key 回调位于 EV hold 之后、导航判定之前，touch 回调位于 `swallow_touch` 之前。
  焦点包围 MPR `PreregisterDcf` / `WriteStill` 钩子通知双重曝光；
  `captureStatus` 下降沿作为回退触发。
- **菜单**：固定五页不变；第 4 页新增「机内双重曝光」子菜单（开关、混合模式、重影
  透明度、画质、长按隐藏键、清除第 1 张、查看合成图），proc id `0x7f74..0x7f7b`，
  字符串 `0x7f010500..0x7f01053f`；全局重置会关闭双重曝光。
- **生命周期**：新增 `A7R3A_LIFE_DEXP = 1u << 25`，拆除顺序在 TAB7 之后、
  INPUT/FB_HOOK 之前；Core/Release 增加弱桩；`a7r3_v33_compat.c` 不再伪造
  `a7r3_dexp_browser_is_open()`，由真实模块提供。
- **离线验证**：`tests/test_double_exp_port.py` 9 项通过（含
  `tests/test_dexp_storage_host.c`：64×32 编码→SD 流写入/fsync→SD 流读回→解码，
  以及 `DEXP_IDX.TXT` 读写闭环）；`tests/test_sd_file_port.py` 8 项通过；
  `tests/test_lifecycle.c` 通过；完整 ARM 候选 `upstream-sync-dexp.so`：
  2,933,376 B，SHA-256
  `92278e709d775fe0595e8739fadc8acce6d60f8e1eb57e37ce5058483ac75bd6`，
  强未定义符号 0；`-Core` 候选 763,208 B、强未定义符号 0，验证弱桩路径。
  既有相关回归模块（端口集成、显示增强、EV hold、SFX、LUT 细节、DCAL 静态等）通过；
  `test_dcal_upgrade` 的 C harness 因本机 `build/agent-dcal` Zig 缓存 ACL 报错，
  属于既有环境阻塞，不是本轮断言失败。
- **尚未实机验证**：84 MB `DmmCh` 单元 `0x1bf` 分配/映射、MPF 重影、42MP 解码/
  SWAR 混合/软编码耗时与结果、真实 SD 写文件/索引、浏览器与触摸/按键拦截、
  MPR 触发时点、默认关闭/失败隔离均未在 A7R3A 上确认；不能把主机闭环与构建通过
  当作相机合成成功。

### 双重曝光实机验证清单（初测门控失败，门控暂缓）

> 2026-12-30 实机结论：固定 5 页/子菜单、默认关闭、连拍拒绝经用户确认；单拍 + 纯 RAW 未被拒绝（门控失败）；后续浏览器、多档位与完整回归未完成，本阶段未通过。2026-12-31 用户决定恢复 DEXP 并暂缓/忽略门控问题，继续实验性验证；门控修复提示见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)。

前置：冷启动，确认相机连接、当前 RAM 模块与 Windows USB 驱动状态；候选
`upstream-sync-dexp.so` 纯 RAM 注入，使用完整门 `lut,grid,lutdetail,fnswipe,dcal`
并搭配现有 A7R3A FL4 ABI3（`A54701B4…`）；不刷写、不固化；异常立即停止并冷启动，
结束用仓库工具还原 USBSTOR。

1. 安装：日志 `VERDICT: PASS`、`SDK_INSTALL_COMPLETE`、`SDK_DEXP_INSTALLED=1`、
   `SDK_SD_READY`，无 `SDK_FAULT`；五页菜单及旧功能项仍正常显示。
2. 默认关闭：未开启时无双重曝光浮窗/重影，菜单开关为「关闭」，不产生 SD 写入。
3. 门控：连拍或纯 RAW 下开启被拒绝并提示；切到单拍 + JPEG 后可开启。
4. 第 1 张：拍摄后出现浮窗/重影（至少一张 SD 卡）；长按 C4 可隐藏、松开恢复；
   「清除第 1 张」可释放缓存并重新开始。
5. 第 2 张：合成提示完成；SD 的 DCIM 出现 `DXP_XXXX.JPG`，原 `_DSC` 文件未被
   覆盖；`A7R3EXT\DEXP_IDX.TXT` 记录路径；单独浏览器/相册可读取。
6. 浏览器：浮窗或菜单进入，左右切换、关闭按钮、触摸滑动、S1/S2 退出回取景正常；
   五档混合、四档重影、三档画质、隐藏键切换生效且无花屏/死机。
7. 回归：EV 长按与短按透传、显示增强四项、示波器、快门音 34 个 WAV/9 个中文别名、
   1:1/2.35:1 遮罩、LUT、对焦包围、菜单触摸逐项确认。
8. 清理：退出/卸载只清理自身；冷启动后无残留；USB 驱动恢复原生状态。

### 当前支线检查结果

- A3 最新候选 `upstream-sync-a3-focusbracket.so`：3,038,016 B，SHA-256
  `06A15569875CBF6859C151B10714DA4D03CDAF54141C365455866D50A90718CB`，强未定义符号 0，
  `runtime-offset gate: PASS`，Core 构建强未定义符号 0；新增 23 项焦点包围测试、
  相关回归 330 项通过；实机注入日志 `VERDICT: PASS`，焦点包围/侧栏/圆盘槽位 4 就绪，
  驱动按新流程还原原生 USBSTOR；用户确认实机通过。
- A2 最新候选 `upstream-sync-a2-radial.so`：2,974,148 B，SHA-256
  `9D4AEB738DDC351B90A5504D738F334D863C3859A2C9F26E7091D623108B7CF7`，强未定义符号 0，
  `runtime-offset gate: PASS`，Core 构建强未定义符号 0；新增 7 项圆盘测试、相关回归
  303 项通过；实机 5/5 FL4 准入与 A2 注入通过并已由用户验收确认。
- 历史 DEXP 候选 `upstream-sync-dexp.so`：2,933,376 B，SHA-256
  `92278e709d775fe0595e8739fadc8acce6d60f8e1eb57e37ce5058483ac75bd6`，强未定义符号 0，
  固定 `rt_map` 的调用审计通过，`tests/test_lifecycle.c` 通过。
- 本轮相关离线测试 156 项中，除 `test_dcal_upgrade` 的 C harness 因本机 Zig 缓存
  ACL 无法编译外全部通过（含新增 SD/双重曝光主机闭环）；全量套件仍受本机缺失
  numpy、Zig 缓存权限与忽略的 persist/build 产物影响，环境失败不作为通过依据，
  也不用来声称实机成功。

### A7R3A 实机验收（2026-12-29，用户操作确认）

测试对象为 `upstream-sync-audiopos.so`（SHA-256
`a753fa97c390fe35a8def5a3d97de25f43691ce5abf44f6e5de4ab2729fbbdde`），
使用现有 A7R3A FL4（`A54701B4…`），每次均为纯 RAM 注入。

- 首次注入日志 `VERDICT: PASS`、`SDK_INSTALL_COMPLETE`，新模块均为 READY/INSTALLED，
  无 `SDK_FAULT`，结束后还原 Windows 原生 USBSTOR。
- 用户确认：第 7 类菜单和「显示增强」四项正常显示；EV 屏蔽关时长按 AEL 可调 EV，
  短按仍透传；机背 60fps 能开关与正常取景、无可见异常；回放示波器五档、独立页、
  单击切模式、双击放大/退出正常；实时示波器显示、切换、放大/退出、关闭清理及
  音频条避让正常。
- 第一次一键注入沿用默认 `-Gates lut`，因此遮罩/校色/LUT 细节按设计灰显；冷启动后改为
  `-Gates lut,grid,lutdetail,fnswipe,dcal` 重新注入。日志 `SDK_WANT_GRID/DCAL/LUTDETAIL=1`
  且对应模块安装，用户确认三项恢复可用、工作正常。这个灰显是测试门参数遗漏，不是代码回退。
- 画幅遮罩仍只有 1:1 / 2.35:1；4:3 在 4:3 屏幕上不产生遮罩效果，用户确认保持当前精简。
  原生 4:3 拍摄仍属于后续新 FL4 阶段。
- 未在本次重新逐项确认的旧功能仍按旧验收记录为历史结果，不写成“本轮全部通过”。

## 后续检查点（尚未完成）

1. 检查显示实机反馈中的小问题，并继续只读/显示相关的上游适配。
2. 机内双重曝光已恢复到 `feat/upstream-sync`（默认关闭、实验性）；单拍 + 纯 RAW 门控失败暂缓/忽略，后续按 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md) 调研修复；未通过门控前不得合并 `main`。
3. 合并新 FL4 能力（原生 4:3、扩展长曝、视频、新版 LUT）并回归本地独有能力。
4. 全部实机验收后再提升发布与合并 `main`。
5. 阶段 A 的 A1.1/A1.2/A2/A3 均已实机确认；阶段 A 是否整体签收及是否进入 Kevin B0
   由用户明确决定。未获明确签收前不得进入 Kevin B0，不得合并 `main`。

本文件只记录支线新增验证范围；其余未列出的功能不默认算作本轮通过，整体仍未完成合并。
