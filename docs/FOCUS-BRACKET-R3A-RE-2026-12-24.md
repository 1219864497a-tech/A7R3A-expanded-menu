# A7R3A 包围对焦（focus bracket）只读逆向定位 — 2026-12-24

> 仅做本地 ELF 只读查询（`git show` + pyelftools），没有运行/注入/写卡。固件库来自
> `build/fw_r3a/`：`viewUnified2.so`、`libObj.so`、`libmpr.so`（A7R3A fw1.00）。
> 复现：`PYTHONPATH=build/pydeps_re python tools/verify_focus_bracket_r3a_offsets.py`
> → 9+5+5 项全部 PASS。`pyelftools` 装在 worktree `build/pydeps_re`（未改系统环境）。

参考源：R3 `origin/main` `0903ddd` 的 `src/modules/a7r3_focus_bracket.c`（1518 行）。
R3 的地址定义在文件顶部 14–24 行，安装时实际赋了 7 个 viewUnified2 函数指针
（`a7r3_focus_bracket.c:1509-1515`）；另外的 `STEP_FOCUS_NEAR/FAR` 只有 define、主代码没有引用，
且不是 A7R3A dynsym 的导出符号，本轮不强行猜。`startStillCapture`/`sircsCapture` 虽未赋指针，
也找到了同名导出符号可留作后备。

## 1. A7R3A 地址映射（全部由 dynsym 精确符号名 / 重定位核对）

### viewUnified2.so（R3 偏移 + 0x120 = A7R3A）

| 用途 | R3 0x | A7R3A 0x | A7R3A 大小 | 符号（mangled） |
|---|---:|---:|---:|---|
| WPH 对焦驱动 | 0x002e8ded | **0x002e8f0d** | 108 | `_ZN34CmnViewModelWrpCameraWPHFocusDrive20setFocusWaterHousingEai` |
| getFocusMode | 0x003d19ad | **0x003d1acd** | 80 | `_ZN26CmnViewModelWrpCameraFocus12getFocusModeEv` |
| setFocusMode | 0x003d190d | **0x003d1a2d** | 80 | `_ZN26CmnViewModelWrpCameraFocus12setFocusModeEi` |
| getFocusDistance | 0x003d1c25 | **0x003d1d45** | 80 | `_ZN26CmnViewModelWrpCameraFocus16getFocusDistanceEv` |
| startStillCapture（备用） | 0x003ce3f1 | **0x003ce511** | 78 | `_ZN28CmnViewModelWrpStlRecCapture17startStillCaptureEi` |
| sircsCapture（备用） | 0x003ce43f | **0x003ce55f** | 102 | `_ZN28CmnViewModelWrpStlRecCapture12sircsCaptureEv` |
| stopCapture | 0x003ce579 | **0x003ce699** | 104 | `_ZN28CmnViewModelWrpStlRecCapture11stopCaptureEi` |
| captureStatus | 0x003ce6e1 | **0x003ce801** | 80 | `_ZN28CmnViewModelWrpStlRecCapture13captureStatusEv` |
| StartStillCaptureFromUMRem | 0x003ce731 | **0x003ce851** | 102 | `_ZN28CmnViewModelWrpStlRecCapture26StartStillCaptureFromUMRemEv` |

九个导出符号的 R3A↔R3 差值全部一致为 **+0x120**，且名字逐字匹配，不是按邻近猜测。

### libObj.so GOT（R3 + 0x118 = A7R3A；每个槽的原始 addend 都是 PLT0 0xfc450）

| 导入符号（MprIf） | R3 槽 | A7R3A 槽 |
|---|---|---:|
| PreRegisterDcfContentSync（带 CategoryType 的重载） | 0x0121b5a8 | **0x0121b6c0** |
| EndContentGrouping | 0x0121bc9c | **0x0121bdb4** |
| WriteStill | 0x0121c1dc | **0x0121c2f4** |
| EncodeStill | 0x0121a6e0 | **0x0121a7f8** |
| MakeWriteStillImage | 0x0121c3b8 | **0x0121c4d0** |

PLT0：R3 `0x000fc3dc` → A7R3A **`0x000fc450`**（本地 `include/a7r3a_offsets.h`
已有 `LIBOBJ_PLT0_OFF 0x000FC450u`；每个槽的文件内初始 addend 均等于 0xfc450）。
R3 install 的 `cur==plt0 || cur==exp` 写槽前校验可原样保留。

### libmpr.so（R3 − 0xF498 = A7R3A；全部是导出 STT_FUNC）

| 函数 | R3 | A7R3A | 大小 |
|---|---:|---:|---:|
| PreRegisterDcfContentSync（**CategoryType 重载**） | 0x00882059 | **0x00872bc1** | 124 |
| EndContentGrouping | 0x0087caa1 | **0x0086d609** | 32 |
| WriteStill | 0x0087ca03 | **0x0086d56b** | 48 |
| EncodeStill | 0x0087c985 | **0x0086d4ed** | 30 |
| MakeWriteStillImage | 0x0087cadd | **0x0086d645** | 56 |

注意 libmpr 有两个 `PreRegisterDcfContentSync` 重载：A7R3A 里
0x00872c3d 的重载**没有** `CategoryType,unsigned long`，不要选错；R3 钩子签名带
`group_type`（CategoryType）和 `group_id`（ulong），对应 **0x00872bc1**。
`libObj.so` 的导入符号也是带 `CategoryType` 的完整名字。
`MakeWriteStillImage` 在 libmpr 有多个同名重载，应取带 `(WriteStillImageParam*, StillInfo*)`
的 0x0086d645（与 libObj 的 GOT 导入符号匹配）。

## 2. 地址之外：R3 代码依赖的本地缺口

把 R3 `a7r3_focus_bracket.c` 除自身/地址外引用的 `a7r3_*` 函数与本地源码比对，以下当前
A7R3A 构建没有实现（或函数签名/机制不同），移植时必须先适配/加门控，不能直接编译：

| R3 依赖 | 本地状态 | 适配方向 |
|---|---|---|
| `a7r3_dexp_note_prereg` / `a7r3_dexp_on_write_still` | `double_exp` 未移植 | 非包围核心；先做 no-op stub 或删除调用 |
| `a7r3_long_exp_set_s2_on_block` | `long_exp` 未移植 | 同上，no-op stub（避免与未实现的长曝交互） |
| `a7r3_native_tab7_get_native_value` / `set_native_value` | 本地没有导出（`g_real_get_value/set_value` 已有） | 记录最后一次 mgr 指针并导出两个 wrapper；用于自动检视 proc 0x44 |
| `a7r3_shutter_sfx_get_shot_seq` | 本地 shutter_sfx 只有 gated 的 g_trigger_seq，没有无条件 g_shot_event_seq | 在触发 hook 里先无条件 `g_shot_event_seq++`，导出 getter（这是 R3 源码做法） |
| `a7r3_fb_panel_pump` | 本地有 `a7r3_fb_overlay_pump`，没有同名函数 | 按本地 fb API 适配/改名 |
| `a7r3_config_mark_dirty` | 本地 config 是轮询 + 1500ms 防抖，无 mark_dirty | 去掉调用，沿用本地轮询 |
| `a7r3_input_set_fbview_cb` | 本地 input 没这个槽/callback | 若要侧栏快捷开关，需新增 input 回调（或第一版先不做快捷键） |
| `a7r3_input_is_passive_sensor` | 本地没有 | 快捷键匹配时可删除/替换为本地判断 |
| worker/futex | 本地 `a7r3_futex_wait/wake` 已有；R3 的 focus bracket 自建 pthread worker | 可保留，但更符合本地架构的是挂到现有 worker tick（需改状态机） |

R3 `a7r3_focus_bracket_view.c` 还依赖本地已有的 `a7r3_fb_panel_set/hide/is_active`、
`a7r3_draw_*_s`、`a7r3_lut_view_is_open`、`a7r3_display_cal_is_view_open`、`a7r3_menu_exit_*`
等；这些名字在本地能找到。字体 `a7r3_focus_bracket_font.h` 可直接移植（R3 生成物）。

## 3. 结论与下一步

- **地址层已打通**：7 个必需 viewUnified2 指针、5 个 libmpr 钩子 + 5 个 libObj GOT 槽、PLT0
  均逐一可用，且有可重复的只读校验脚本 `tools/verify_focus_bracket_r3a_offsets.py`。
- **仍未证明**：这些符号在 A7R3A 的实际运行参数/结构是否与 R3 一致（尤其 MPR grouping 的
  结构偏移 0x0c/0x10/0x14，当前只是沿用 R3 源码中的假设）；需要先做 read-only probe 或
  默认关闭的实机小步验证，不能直接宣称可用。
- 建议第一版：新增默认关闭门（如 `/tmp_bt/addon_focus`），先只做“获取对焦模式/距离→步进→
  回原焦点”的简版（不钩 MPR、不做分组、不做侧栏），验证 WPH 调用和拍照链；再把 MPR 钩子
  隔离为可选。任何实机运行需另行明确授权；本轮没有任何相机/SD 写入。

## 4. 第一轮离线移植进展（仍在进行）

已落地并编译通过的**离线核心移植**（未来实机还需你明确授权）：

- `local/modules/a7r3_focus_bracket.c/.h`：从 R3 **v3.1**（较简单的核心版，1142 行原始）
  复制并改为 A7R3A 常量。v3.1 不依赖 double_exp/long_exp/native get/set/view 等新接口；
  它保留 WPH 步进、MF 切换、拍照触发、回原焦点、MPR 分组。
- 偏移已全部替换为上面验证过的 A7R3A 值；删除了未用的 `VU2_STEP_FOCUS_NEAR/FAR` 定义。
- `local/modules/a7r3_shutter_sfx.c`：在 `parse_reccnt_hook()` 识别 shot-start（0x1003）
  时先无条件 `g_shot_event_seq++`，再走原 SFX 模式门控；导出
  `a7r3_shutter_sfx_get_shot_seq()`（新增本地 `local/modules/a7r3_shutter_sfx.h` 覆盖头）。
- `local/a7r3a_entry.c`：新 gate `/tmp_bt/addon_focus`（默认没有 => 不安装），
  `want_focus = full_features && a7r3_file_exists(GATE_FOCUS)`；安装失败只清理 focus bracket。
  新 lifecycle bit `A7R3A_LIFE_FOCUS_BRACKET = 1u << 21`（ALL 0x3fffff），teardown 首位调用 remove；
  `local/a7r3a_stubs.c` 补齐全部 focus bracket API weak stub。
- `build.ps1`：full 构建加入 `a7r3_focus_bracket.c`。
- `local/modules/a7r3_native_tab7.c`：已把 R3 v3.1 的「包围对焦设置」二级菜单接到
  **Tab7 第 4 页第 2 行**（第 1 行仍是 LUT 细节；第 4 页 count 1→2）：
  - 新 proc `0x7f4a..0x7f50`（FB_SUBMENU/START/SHOTS/STEP/DIR/RETURN/GROUP），MAX=0x7f50；
  - 新合成字符串占用空闲 `0x7f0101d4..0x1f5`（不与 LUT/dcal/EV 冲突）；
  - 菜单项：开始包围对焦（执行）、拍摄张数（3/5/10/15/20/30/50/99）、对焦步幅（1..10）、
    步进方向（近→远/远→近）、拍完回原点（ON/OFF）、照片以组显示（ON/OFF）；
  - 全部 get/set/exec 接线 + 就绪灰度（模块未安装时灰显）；加入「恢复全部默认」reset 调用。
- 新增 `tests/test_focus_bracket_port.py`（7 项）：偏移、无旧 R3 地址、默认关闭 gate、
  lifecycle、weak stub、无条件 shot seq、Tab7 菜单接线等。全量 **706 项通过**。
- 离线开发构建 `build/addon_focus_dev.so`：**2,129,948 字节**，
  SHA-256 `AC7C9D0D905D75BD48436BCF2AFAD3A3A0982E0C9853340223E60A03837E1887`
  （包含此前的默认持久名称保存代码；比正式 `build/addon_lut_zh_persist.so` 多出 focus 代码）。
  **未上机，未写 SD。**

### 尚未做 / 下一步

- 菜单和模块已编译，但**完全没有实机验证**；不能声称包围对焦可用。
- 尚未验证 MPR 分组结构偏移（0x0c/0x10/0x14）在 A7R3A 是否成立；A7R3A 端已把
  `g_cfg_group_photos` 默认改为 **0（关闭）**，reset 也回 0；MPR GOT 钩子仍按 R3 v3.1
  安装但在 inactive 时纯透传原函数。可在基本步进验证后再手动打开分组。
- R3 v3.1 之后的 main 改进（自动检视、更多张数、浮窗、成片计数、long_exp/double_exp 交互）
  尚未迁；先验证这个核心版，再决定是否升级到 main。
- 真正实机运行需用户明确授权，且应只开 `/tmp_bt/addon_focus` 单项、冷启动清 RAM。
