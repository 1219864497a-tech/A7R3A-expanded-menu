# 五仓库拉取审计与 A7R3A 移植开发计划（2026-12-21 晚）

> 本文件是拉取五个参考仓库、检查全部分支后的最新开发计划。
> 本轮只做 `git fetch/pull` 与只读分析，并新增本文档；**未改产品源码、未重建、未连相机**。
> 旧的 [ELSER3A-REUSE-ANALYSIS.md](ELSER3A-REUSE-ANALYSIS.md) 与
> [REMAINING-PORT-PLAN.md](REMAINING-PORT-PLAN.md) 仍可作历史证据，但其中“缺少 A7R3A 库”等状态已被本文件与
> [HANDOFF-2026-12-21.md](HANDOFF-2026-12-21.md) 取代；功能优先级以本文为准。

## 1. 拉取结果

参考仓库根目录：`D:\opencode\elser3a`。五个工作树拉取前后都干净，`pull --ff-only` 均成功。

| 仓库 | 拉取前 HEAD | 拉取后 HEAD | 结果 |
|---|---|---|---|
| `a7r3-ram-extension-menu`（ILCE-7RM3 目标固件 v3.10，仓库版本 v3.2-6） | `1e1b18d` | `2d85a96` | main 前进 1 个提交；**只修 Android/Termux 加载器与机型校验**，无新相机功能 |
| `A7R3A-customized` | `7f5ab71`（v2.1） | `84ca590`（`V1.80-DisplayCal-v2.4.2`） | **本轮唯一有相机新功能的仓库**：v2.2→v2.4.2 共 5 个提交，涉及 A7R3A 实机验证的 LUT 细节、闪烁锐度修正、LUT 自动扫描、SFX 加固 |
| `A7R3A-menu-lut-v2.0` | `a4b6fb1`（v2.0） | 同左 | 已是最新，无变化 |
| `sony-a7r3a-shutter-sound` | `90537f6`（v1.1.0） | 同左 | 已是最新，无变化 |
| `A7R3A-shutter-research` | `5de5a6f` | 同左 | 已是最新，无变化 |

`a7r3-ram-extension-menu` 的新提交 `2d85a96` 是 `mobile/termux/m2_deploy.py` 的
R3 手机构建修复（自动加载 R3 的 `a7r3_fl4.ko`，以及恢复 pyusb 导入失败时的
`SonySenser*` 类）。它不改变相机端功能；当前 A7R3A 工程没有同一台 R3 的 mobile
部署链，**不列入功能移植优先级**。若以后单独维护 Android 注入器，可把“加载器
依赖缺包时不把类置成 None”的思路带过去，但需要按 A7R3A 的 FL4 与路径另写，不能直接
套 R3 的 `a7r3_fl4.ko`。

## 2. 其他分支审计

R3 仓库 `git fetch --all --prune --tags` 后仍是原有五条 remote 分支，没有新分支；
其余四仓库只有 `main`。

| R3 分支 | 相对最新 main | 专属内容 | 结论 |
|---|---:|---|---|
| `origin/feat/native-tab7-a1` | 领先 0 / 落后 2 | 无专属提交，是 main 的旧祖先 | 无新功能可拿 |
| `origin/feat/flash-mods` | 领先 3 / 落后 41 | R3 v3.10 `av-cam.bin` 的 Flash 14-bit BULB 补丁 + ARW 验证器 | **不可移植到当前纯 RAM 项目**；只缺 Flash 路线，且是 R3 地址 |
| `origin/feat/flash-mods-linux` | 领先 13 / 落后 47 | 上述 Flash 工具、Linux 注入脚本、持久日志镜像、4:3/1:1 的 Flash/Backup 写入尝试、固件拉取与逆向工具 | 主体是 Flash/Linux 工具路线；纯 RAM 4:3 的现行实现已在 R3 main。**不作为功能移植来源**；逆向工具思路可参考 |
| `origin/feat/persistent-entry-flash` | 领先 8 / 落后 36 | `nflasha10` / `ld.so.preload` 开机持久入口、SD 卡插件与 FL4 加载、旧 Toast/SD 直方图/手势改动 | 持久入口明确写 Flash，**不接受**；Toast、SD 直方图等纯 RAM 功能在最新 main 已存在（`src/core/a7r3_fb.c` 等），不是该分支专属新能力 |

因此：**没有“只藏在其他分支、还没进 main、又适合当前纯 RAM A7R3A”的新功能**。
以下计划把“本轮新拉到的 A7R3A 实机功能”放在最高优先级；R3 main 中已经存在、但当前
A7R3A 还没有的模块继续作为后续来源。

## 3. 最高优先级：A7R3A-customized 的新功能包

这些改动来自另一份同一机型、同一 fw1.00 的工程（不是 R3 移植估算）。其 2026-12-21
自带日志与用户确认，证据等级高于 R3-only 候选；但当前工程的加固框架、FL4、菜单
ID/生命周期不同，**只能摘取代码重新接入，不能覆盖 `.so/.ko`**。

### P0-1 LUT 细节完整栈（v2.3 → v2.4.1 → v2.4.2）

**是什么**

- 把 Picture Profile 的 PP Detail 七项暴露给 LUT：`Level -7..+7`、`Mode Auto/Manual`、
  `V/H Balance -2..+2`、`B/W Balance Type1..Type5`、`Limit 0..7`、`Crispening 0..7`、
  `Highlight Detail 0..4`。
- 用户态：原生第 7 类第 3 页新增独立「LUT细节」子菜单（第 1 页 4 项、第 2 页 3 项）；
  LUT 浮窗从 7 行扩为 8 行，第 8 行进入 7 行细节页。**不能把细节嵌进现有 LUT 参数
  categorized 子菜单**：上游试过嵌套导致 `SDK_FAULT_MARK=0x21`/SIGSEGV，拆成两页后稳定。
- 内核：FL4 ABI 2→3；新增 `FD_DETAIL 0x7E61`，打包 7 个 4-bit 字段；选中 LUT 时写
  A7R3A PP Detail 状态 `0x64611836..3c` 与两个消费者拷贝，关闭恢复进入 LUT 前基线。
  上游日志：`bits=00002210` 表示 `Level -7 / Manual / VH 0 / Type3 / Limit 0 / Crisp 0 / Hi 0`。
- v2.4.1 语义：**每次实际切换 LUT 都重置到上述默认七元组**；同一 LUT 重选保留手调值；
  A→B、B→A、关闭后重选、切包使当前项变 Off 都 reset。刷新/重扫成功时会把内部
  `g_selected_idx` 置 0 并 reset Detail，但 donor 明确**不声称刷新会关闭 UI 上的 LUT**
  （原生选择可能仍显示旧 LUT，退出重进/重选后才刷新显示）。只是打开列表、滚动、切包
  但当前 LUT 不变不 reset。
- v2.4.2 必要补充：PP=关/Creative Style 下 `Creative Style Sharpness` 仍叠加，必须同时
  保存/清零 CS `0x64611D5A` + 活跃 snapshot B `0x6419F262`，关闭恢复 pre-LUT 基线；
  coord（每 2 次）、preview（每 16 次）、photo（每次）热钩子回读 PP state/copyB 与 CS，
  原生整机 apply 把 PP 写回旧 stock 时重新施加。必须带 donor 的 A7R3A 地址前置签名、
  `generation`/`load_busy` 校验、读失败不写、失败上限 16、部分写回滚。
- **证据**（A7R3A fw1.00，donor 实机）：
  - [v2.3 发布记录](../../elser3a/A7R3A-customized/docs/releases/V1.80-DisplayCal-v2.3.md)：Level +7→−7
    预览锐度明显变化，同参数 JPEG 明显不同，关闭 LUT 恢复基线，0 FAULT；
  - [v2.4.1 发布记录](../../elser3a/A7R3A-customized/docs/releases/V1.80-DisplayCal-v2.4.1.md)：B 方案默认/重置由用户实机确认；
  - [v2.4.2 发布记录](../../elser3a/A7R3A-customized/docs/releases/V1.80-DisplayCal-v2.4.2.md)：CS +3 时 −7 明显变软、+7 明显变锐、关闭恢复 +3；最终 STAT `detail support=1 cs_support=1`、`reasserts=13`、`detail_reasserts=17`、`reassert_fail=0`。
- **当前缺口**：当前工程 `A7R3_FL4_ABI_VERSION` 仍是 **2**；`kmod/fl4/fl4_abi.h`、
  `kmod/fl4/fl4.c`、`local/modules/a7r3_lut.c/.h`、`a7r3_lut_view.c` 和字体、`a7r3_native_tab7.c`
  均没有 `FD_DETAIL`/detail/CS 代码。当前 LUT 浮窗只有 7 行（`LV_ROW_COUNT=7`）。
- **不能直接复制**的原因：当前 `kmod/fl4/fl4.c` 已有自己的加固与其它功能，donor 的
  `expanded-menu/kmod/fl4/fl4.c` 是较旧基线；donor 新 `.ko` 也缺当前工程的加固历史。
  当前 `a7r3_lut.c` 已含 EOL/platform/SD 锁/自动扫描修正，必须 rebase 到本地文件。
  当前 `build/addon_lut.so` 与新 `.ko` 不配对，绝不能混装。

**移植任务**

1. **先做双层 opt-in：用户态 `/tmp_bt/addon_lutdetail` gate（暂定名，默认关）+ FL4
   kernel-side arming（默认未 arm）**。gate 关时用户态不发 `FD_DETAIL`；同时 FL4 只在
   收到显式 arming 控制后才允许保存/写 PP/CS 或启用漂移钩子，未 arm 时 SET/QUERY/RESET
   全拒绝/返回不可用，不把“只有用户态自觉不发”当安全边界。addon 卸载/退出或关开关时
   发 disarm，重注入重新按 gate 决定；等实机 A/B 通过后才讨论是否默认开启。ABI<3 或
   gate 关时原生/浮窗细节行置灰或隐藏。`A7R3_LUT_ABI_CURRENT` 必须同步从 2 bump 到 3。
2. Kernel ABI3：在本地 FL4 ABI 增量加入 `A7R3_FL4_ABI_VERSION=3`、`FD_DETAIL` 与打包/
   范围校验辅助函数；在本地 FL4 的 write dispatcher 加 SET/QUERY/RESET，保留现有
   `FD_SEL..`/BULB14/STAPLE 语义与显式门控。
3. 合入 v2.3 PP Detail 写入/恢复：仅 A7R3A fw1.00 固定地址，writer/packer/状态可读
   签名全通过才启用；基线在每次关闭时重新取样；写失败不把 overridden 当成功。
4. 合入 v2.4.2 CS Sharpness 接管与漂移重写；不要触碰上游已证非 CS 的 `B+0x6E2`；
   不要声称 COPY_A 等于 state/copyB（它是 co-tenant writer 覆盖区，donor 已记录异常）。
5. Userland：本地 `a7r3_lut.c` 加七项 getter/setter/reset、`SDK_LUT_DETAIL`/`RESET`
   日志与 ABI gate；`select/set_pack/rescan/reset/install` 按 donor v2.4.1 的“实际切换才
   reset、同 LUT 重选保留”规则接线；LUT 浮窗增加第 8 行与 7 行详情页，保留 MENU 整体回滚、
   OK 提交语义。
6. 原生菜单：新增独立「LUT细节」二级菜单，两页 4+3，使用独立 PROC_ID/文本合成范围，
   避开与当前 LUT、dcal 已占用的 0x7fxx/字符串 ID 冲突；补齐新中文字模并验无溢出。
7. 回归现有 120 tests + 新单测：detail 打包/范围、ABI 版本门、SET/QUERY/RESET 状态机、
   切换/同项重选/切包/重扫/reset 序列、CS active/restore；full/Core/Release 构建与
   `git diff --check`。测试文件只能描述本地新 gate 的实际行为；同时覆盖未 arm 时
   FD_DETAIL 不得触碰 PP/CS、teardown disarm。

**实机验收（必须逐项记录，不以日志代替可见效果）**

- 冷启后先 FL4（新 ABI）再 addon，确认 `SDK_LUT_ABI=3`、`detail support=1`、
  `cs_support=1`、`SDK_FAULT=0`；未开 gate 时旧 LUT 行为/1:1 遮罩不受影响。
- gate 开、LUT 选中时默认七元组正确；仅改 Level −7↔+7，预览锐度和同参数 JPEG 均有
  可见差异；CS 锐度 +3 时不再压过 LUT Detail；关闭 LUT 后 PP state/CS 恢复到进入 LUT 前基线。
- 切换 LUT 归默认；同 LUT 重选保留手调；关闭再选/切包使当前项 Off 归默认；刷新/重扫
  后 Detail 回默认（只声称 Detail 重置，不声称 UI 的 LUT 显示关闭）；整体取消浮窗恢复
  进入前快照。
- 保留 donor 未证边界声明：不宣称 Auto 下其余六项语义已验证、不宣称 PP=开/PP4/RAW/视频
  路径已验证、不把 COPY_A 当有效回读。若 CS 活跃期间改 Creative Style 值，按 donor 语义
  会被覆盖、关闭回到 pre-LUT 基线，需要在帮助文字写明。还要保留 donor 已列残余风险：
  `sel=0` 恢复写失败时热路径不再自动重试（需再选 LUT 或冷启恢复）；5 个动态 CS
  copy-out 未逐一覆盖；`detail_reassert` 校验→写之间有窄无锁窗口；STAT 遥测非原子。

**价值/代价**：★★★★★ / 规模 L–XL。它直接决定 LUT 的成片锐度，且 donor 是同一
A7R3A 的真实预览/JPEG 证据，是当前最值得先做的移植。风险高于普通 UI：需要写
av-cam PP/CS 内存并挂到 coord/preview/photo 热路径；所以先 gate、再分阶段上机。

### P0-2 LUT 冷启动自动扫描重试（v2.4 / v2.4.2）

- 当前本地 `a7r3_native_tab7.c` 在 popup 打开与显式刷新时调用 `a7r3_lut_rescan_sd_sync()`，
  但没有 donor 新增的 `tab7_mlt_update_hook` 内自动扫描/重试；当前也没有
  `SDK_LUT_AUTOSCAN_TRY/OK/GIVEUP`。冷启动 SD 文件系统未就绪时，第 3 页缓存
  “关闭 + 第一项”的问题需要此修复。
- 移植 donor 的 `g_tab7_lut_autoscan_done/tries`：在 `g_real_mlt_update(self)` **之前**，
  若 LUT ready 且 `a7r3_lut_count() <= 1` 则最多尝试 8 次；只有 `cnt>1` 或 count>1 才
  置 done 并同步 `NODE_LUT_SEL/PACK->count`；空结果不永久 latch；达到 8 次记 GIVEUP。
  明示刷新/select 的旧路径保持可用；不改变 LUT 内容解析与 EOL。
- 价值/代价：★★★★ / 规模 S。与 P0-1 同批最省回归成本；可单独先行，因为低风险且
  修的是用户能直接看到的列表消失。验收：冷启动首次进第 7 类第 3 页即 60 项（以当前
  实际 SD 包为准），无重复包/崩溃；8 次上限日志正确；刷新后正常；显式旧扫描不回归。
  8 次是有限预算：若极慢 SD 或热更新很快耗尽次数仍可能需退出重进或手动刷新（donor
  已知边界，不声称彻底消除）。

## 4. 第二优先级（P1，适合 P0 后的小批次）

| ID | 工作包 | 价值/代价 | 来源与当前缺口 | 具体验收方向 |
|---|---|---|---|---|
| P1-1 | **屏幕校色升级版** | ★★★★ / M | R3 main `src/modules/a7r3_display_cal.c` 是完整 7 轴 + 1/4 屏实时校色浮窗，当前只是旧 fork 的 6 预设/5 参数/无浮窗。当前 A7R3A VPH 通路已经实机验证，可复用现有 0xF3445000 映射，但显示设备判别/UI 要按 A7R3A 适配 | 7 轴（色温/色调/饱和度/色相/RGB 增益）、侧边浮窗、Fn 对比、快捷键/左右位置/S1 退出；与现有 EV/LUT 浮窗快捷键不冲突；关闭恢复 stock；只在 LCD 路径动作、EVF 不误写 |
| P1-2 | **SFX 状态判定加固 v2.2** | ★★★★ / S–M | donor v2.2 实测缺旧逻辑会保留陈旧“电子快门 ON”。当前 `a7r3_shutter_sfx.c` 没有 `SDK_SFX_TRIG_STATE`/`EFCS_VAL`（或同等逐触发重读）。当前 SFX 默认仍禁用 | 触发前重读 `SILENT_SHUTTER 0x01070b2c`，只有 raw==2 才 ON；任何非 2/读失败清旧状态；500→100ms 轮询；模式切换立即刷新；hook 快照 mode/es 给 worker；加独立 EFCS 诊断但不参与判定。保留 SFX 默认 OFF，不宣称 SD WAV/所有触发路径已验证；实测声明的电子/机械边界 |
| P1-3 | **Fn 上下滑手势** | ★★★ / S | R3 main `src/modules/a7r3_gesture.c` 的 `fire_vertical_swipe`/判定在现行 A7R3A 手势模块中没有；当前仅有 Fn 栏打开时上半屏左右滑=后拨轮。当前 14,155 B vs R3 15,925 B | 取景页底部上滑唤出 Fn、下滑关闭 Fn（只在合法 liveview/菜单关闭时）；与已有左右滑拨轮、2×6 点选、触摸返回、EV 长按不冲突；gate 可 bisect |

SFX 加固修改的是当前已有但默认关闭的模块：**它是正确性修复，不算“新功能已成功”**。
R3 的 `feat` 分支没有更新版本，不改变以上 P1 的来源与顺序。

### 其他分支里真正独有的：主机侧小项（不计相机功能）

分支审计没有发现相机端新功能，但 `feat/flash-mods-linux` / `feat/flash-mods`
有三项与刷 Flash 无关、可单独取用的主机侧价值：

- **H1 PMCA ZLP 防护**（`2af5bf1`）：R3 分支的 `tools/vendor/pmca/usb/sony.py`
  在收到空 bulk read（大响应恰为端点整数倍时的 ZLP）时最多重试 8 次再继续解析；
  当前 A7R3A 的 `host/vendor/pmca/usb/sony.py` 仍是未防护的一次读取。可作为
  **低风险主机可靠性补丁**，需补单测；它不改变相机端功能，也不影响注入策略。
- **H2 ARW 14-bit 验证器**（`8bd977c`，`flash_mods/verify_arw_14bit.py`）：纯主机解析
  TIFF/ARW，检查 WhiteLevel 与未压缩中间调 mod-4 分布；不需要其 Flash 写入器。
  **可用来补当前 BULB14 只验证了“开关/日志”而没有实际 14-bit 文件证据的缺口**；
  A7R3A 样本阈值要先按真实 ARW 校准，不把 R3 阈值当定论。
- **H3 静态 RE 小工具**（`2af5bf1`）：`tools/re/avcam_xref.py`（通用 Capstone
  ARM Thumb-2 xref 助手，可指向 A7R3A `av-cam`）与 `tools/re/img_aspect_info.py`
  （离线读 ARW/JPEG TIFF 尺寸/画幅/MakerNote）可加速 P2 长曝/4:3 静态分析；
  `tools/re/cam_peek.py` 硬编码 R3 地址，只参考方法。它们是工具，不是功能。

建议把 H1/H2 作为独立的 host-only 维护批次（不影响相机默认行为）；H3 在 P2
开题时复用，不占相机功能优先级。

## 5. 第三优先级（P2/P3，大功能与长期项）

这些来自 ILCE-7RM3（目标固件 v3.10）的 R3 main（仓库版本 v3.2-6），不是本轮新拉到的
A7R3A 证据。代码/算法可参考，地址、
内存布局与 FL4 站点必须按 A7R3A fw1.00 重新核对。`build/fw_r3a/` 现已包含只读提取的
`viewUnified2.so/libObj.so/libmpr.so/CautionConfig.so/libBizFw.so/libInfraFsys.so/libbackup.so`
与 `viewStlrec.uxc`，所以可先做静态定位，不再只是等待库。

| 优先 | 工作包 | 价值/规模 | R3 来源、当前缺口与建议 |
|---:|---|---|---|
| P2-1 | **LUT v3.2 高级模式** | ★★★★★ / XL | R3 `a7r3_lut.c/.h` + FL4：当前 A7R3A 是 8 包、没有四档影调模式/PP-Log 匹配/177 点相对 gamma/S-Log 包校准，R3 是 16 包且具备这些能力；还需 A7R3A FL4 新 caps。**排在 P0 之后，避免与 ABI3 两次大改**；先做能力差分和 A7R3A 站点清单 |
| P2-2 | **扩展长曝 45–480s** | ★★★★ / XL | R3 `a7r3_long_exp.c`，当前无；需 viewUnified2/libObj 事件结构与 FL4 S2/UIPC 收帘站点。A7R3A 收益大，作为第一大新 RE 工程；先静态定位再决定是否 gate 上机 |
| P2-3 | **包围对焦** | ★★★★ / XL | R3 `a7r3_focus_bracket.c`，当前无；绑定 MPR/对焦/拍摄链，历史失败过。价值高但风险最高之一，仅静态分析和可回滚 gate 小步试 |
| P2-4 | **实时取景示波器** | ★★★☆ / XL | R3 main `a7r3_lv_wave.c` 五模式，拍照 DDR0 6 槽/视频 SRAM；当前无。先找 A7R3A 对应缓存地址/布局，不能套 R3 的 `0x00030700`/`0x80203264` |
| P2-5 | **完整回放示波器** | ★★★ / L–XL | R3 `a7r3_pb_wave.c` 5 模式、独立 DISP、640×320、H/L/P 统计、Sxx 评分；当前只有旧 3 档 256×128 且默认未装/依赖未过 safepath。先把当前简版安全做实，再谈升级 |
| P2-6 | **录制红框** | ★★☆ / M | R3 `a7r3_frame_mask.c` 已集成 `isMovieRecording` + 8px 红框；当前本地遮罩无。**先完成当前 mask gate 收尾与 4:3 几何修复**，否则不要在未稳定 GPU 路径上叠录制状态 |
| P3-1 | 原生 4:3 | ★★★ / XL | R3 `a7r3_aspect43.c` + FL4 用户态/内核。当前只画幅遮罩 4:3 无效（640×480 本身即 4:3），原生 4:3 还没移植；A7R3A CautionConfig/BaseCrop 未闭环，历史有可拍张数变 0 失败。仅静态 RE，不进近期实机队列 |
| P3-2 | 视频增强 | ★★★ / XL | R3 `video_mod/HEVC mux/FL4` 多编码器/NR/DCV/4:2:2；当前无，且 R3 自己也记录 H.265 机内回放问题。需 A7R3A 多站点；暂不投产 |
| P3-3 | WiFi SDIO 聚合 + 高清图传 | ★★☆ / L–XL | R3 `a7r3_wifi5g.c` 增强到 SDIO TXGLOM/RXCHAIN + 1024×680；当前只有六档 NVRAM/信道切换。需 A7R3A bcmdhd/mmcioWrapper 内核模块指纹，未具备；靠后 |
| P3-4 | 机背 LCD60 实装 | ★★ / M–L | R3 `a7r3_rear_lcd60.c` 是完整线路，当前只有 `a7r3_lcd60_probe` 与 2→1 force 探针，用户未看出流畅差异、60fps 未证实。先做客观帧率测量/地址验证，不能因 R3 有实现就启用 force |

P2 顺序不是承诺同时启动：**P0 完成后再做 P1；P2 先单独做静态“可行性 spike”，每个
功能因风险分开批次、各有 opt-in gate。** 如果只能保留一个下一阶段大功能，按价值
排序优先 **P2-1 LUT v3.2 高级模式**（能复用 P0 的 LUT/FL4 ABI 工作，用户收益面更广），
其次 P2-2 扩展长曝。两者都先做静态证据表，不以当前星级替代可行性结论。

## 6. 不建议移植/不进入计划的内容

- `A7R3A-menu-lut-v2.0`：旧 Backup 色彩表引擎，只有 16 个静态风格，写 Backup、
  掉电保持未证、与当前 FL4 运行期 LUT 冲突；当前 LUT 更强，不回搬。
- `sony-a7r3a-shutter-sound`：`.text` 钩子 + Flash 持久替换的路线，不符合当前纯 RAM
  边界；只做研究参考，不并入菜单模块。
- `A7R3A-shutter-research`：历史/失败记录，无直接功能。
- R3 的 `feat/flash-mods*`：刷 Flash 改 av-cam/Backup 的路线，拒绝接入；不把其 14-bit BULB、
  4:3/1:1 Flash 尝试当作可移植功能。
- R3 `feat/persistent-entry-flash`：写 `nflasha10`/`ld.so.preload` 的开机链，拒绝接入；
  其纯 RAM Toast/SD payload/手势已在 main，无需另取。
- A7R3A-customized 的 macOS VM bridge `--recover`：上游 v2.4 App 稳定性修复，只适用于
  Parallels macOS 注入器；当前 Windows 主机没有对应栈，不列入相机功能移植。
- R3 `origin/feat/native-tab7-a1`：只是旧 main 祖先，无任何专属功能。
- 当前已经存在但不该误算“新”的：`pb_focus`、`shutter_sfx`、简版 `pb_wave` 已有源码但
  默认禁/未过关；draw mask 仍需收尾；LCD60 probe 不是 60fps 成功。

## 7. 推荐执行顺序与每批出口条件

1. **先收尾当前主线的画幅遮罩**：把 6 个测试 gate 收敛到正式 `addon_grid` 路径，回归
   1:1 半透明可见、无 FAULT，再处理 4:3 取景几何。此项不是新移植，但不把新功能叠到
   未稳定绘制路径上。
2. **批次 A（P0）**：LUT 冷启动自动扫描重试可先做；随后做 LUT Detail 完整栈（ABI3 +
   PP Detail + CS 锐度接管 + 原生/浮窗 UI），独立 opt-in gate，默认保持旧 LUT 行为。
   出口：离线测试/三构建通过 + 真机 Level A/B 预览/JPEG、CS +3 覆盖/关闭恢复、切换 reset、
   冷启动列表、无 FAULT；更新所有配对 ABI 文档/构建产物哈希。**不要只上用户态或只上
   新 `.ko`，必须成对验证。**
3. **批次 B（P1）**：按 P1-1 校色升级版（高价值用户可见）→ P1-2 SFX 加固（安全正确性）
   → P1-3 Fn 垂直手势（小改动）；每个单独 gate/单独实测，失败可关。
4. **批次 C（P2 先 spike）**：先做 P2-1 LUT 高级模式、P2-2 长曝的静态差分/站点清单，
   再按结论选一个实现（价值优先 P2-1）；P2-3..6 按上表。每个大功能都先输出
   “R3 地址→A7R3A 证据表”、签名门控、
   回滚与实测方案，未过签名门控不写。
5. **批次 D（P3）**：在 P0/P1 稳定且拿到 A7R3A 结构证据后，才开原生 4:3、视频、WiFi、
   LCD60。当前不启动实机改动。

> 依赖/安全底线不变：只写 `/tmp_bt` 或用户显式配置的 SD `A7R3EXT\CONFIG.CFG`；不写
> Flash/Backup/启动链；FL4 必须先于 `.so`；危险旧 `gd0`/旧 griddraw 不启用；
> `pb_focus`/`shutter_sfx`/`pb_wave` 继续默认禁用；所有“本机实测通过”的声明必须区分
> donor 证据与当前加固构建复测。

## 8. 同日并行实施进度（2026-12-21 晚）

经用户“开多个子代理同时做”的授权，第一批并行落地如下（**仅离线；未连接相机**）：

| 计划项 | 状态 | 结果摘要 |
|---|---|---|
| P0-1 LUT Detail 完整栈 | **首轮实机通过** | FL4 ABI3、FD_DETAIL、PP Detail/CS 接管、owner 锁、ARM/DISARM、Detail gate、Tab7 第4页与浮窗 8+7 行；-7/+7 JPEG、CS +3 恢复、MENU 保留/取消均验证。见 [DEVICE-SESSION-2026-12-21-V182.md](DEVICE-SESSION-2026-12-21-V182.md) |
| P0-2 LUT 扫描重试 | **首轮实机通过** | `SDK_LUT_AUTOSCAN_TRY=1 → OK=0x3c`（60 looks）；`tab7_mlt_update_hook` 前最多8次，保留已知8次上限限制 |
| P1-1 屏幕校色升级版 | **续测部分实机通过** | 4页菜单、Apple P3 开关恢复、色相/R/G增益 +30→0 用户确认；实时浮窗基础操作正常。蓝增益单项、Fn对比日志、S1/停靠/快捷键未逐项；颜色未量化 |
| P1-2 SFX v2.2 加固 | **续测部分实机通过** | 隔离 mask 0x77 安装；试听 PLAY、电子快门+静音开 TRIG_STATE=0x20102×2/PLAY×2 用户确认有声；机械模式静音时用户按快门无自定义声（无 TRIG/PLAY；MECH_SKIP日志因skip不wake未刷出）；SD WAV未测 |
| P1-3 Fn 上下滑 | **主路径实机通过，ISO 边界用户接受** | `SDK_GES_FN=1/0` 上/下滑命中；ISO 大向下拖动可能命中关闭规则，用户说“就这样吧，通过”；`/tmp_bt/addon_fnswipe` 现已删除 |
| H1 PMCA ZLP | **已完成离线** | 最多8次空 bulk 重试；7 tests |
| H2 ARW 14-bit 验证器 | **工具完成，待真实样本校准** | `tools/verify_arw14.py`，26 tests + self-test；阈值仍 R3 暂定 |
| H3 RE 工具 | 未复制 | 继续按需参考 R3 分支 `avcam_xref.py`/`img_aspect_info.py` |
| P2/P3 大功能 | 待做 | 未在本轮启动 |

最终离线候选：`build/addon_lut.so` **1,987,060 B**，SHA-256
`E793A3DA78A357A4427936BC6DF51AB68B1A690CD7AF8C88A1189F0B01CA4CE2`；
`build/a7r3_fl4_r3a.ko` **34,620 B**（ABI3），
`B8DC9419048B5939CDC1ADDE2E287E31A3A8589571FDD61BA40F589A665D78D7`；
Core/Release 各 586,288 B。**303 tests OK；full/Core/Release 构建成功；两轮实机完成。**
独立 review 的首轮 P0（armed 热路径与 DISARM 竞态）、userland P1（DISARM 失败被吞/跨实例
残留）及第二轮 P1（普通 LUT 命令非事务性 -5）均已修复到代码/测试层；残余风险、字体许可
和上机验收清单见 [PORT-V1.82-CANDIDATE.md](PORT-V1.82-CANDIDATE.md)。

两轮实机结束后 addon 已干净卸载（`SDK_QUIT_LIVE=0`、`SDK_TEARDOWN_REMAINDER=0`），
控制 gates 已清空；仅 ABI3 FL4 仍在 RAM（冷启动清），相机原生静音拍摄被用户设为 ON。
下一步可按用户指示推进 P2-1/P2-2 静态 spike，或冷启动回到纯原厂。
