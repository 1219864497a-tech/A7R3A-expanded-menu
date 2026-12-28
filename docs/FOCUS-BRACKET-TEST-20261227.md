# 包围对焦 实机测试记录 — 2026-12-27

> 状态：测试插件已写入 SD 备用槽 A(seq7)，等待用户冷启动 + 一键固化入口触发加载。
> 无 `/etc` 写入、无 Flash 写入；原正常槽 B(seq6) 保留作回滚。

## 0. 起点

- 相机 USB = 大容量存储（Windows 原生 USBSTOR，`054C:0D99`），SD 为 `F:`。
- SD `A7R3EXT\PERSIST` 原先：`STATE.BIN` = OK / slot B / seq 6；
  - B 槽 `PLUGIN_B.SO` = 2,132,592 B，SHA-256 `5c80f41a…c8aaea`
    （= `prebuilt/oneclick-a7r3a-20261226/addon_lut_zh_label.so`，含
    标签改名 + 相册手势修复 + 包围对焦代码，**但 focus 门默认关**）。
  - A 槽旧插件 `PLUGIN_A.SO` = 2,132,428 B，`2b2b6b22…7a97e6`。
- 源码：主分支 `feat-r3a固化` 在 `06bbf15` 回退后不包含 focus bracket 源文件；
  包围对焦移植只在 `5eaae44`（`build/addon-label-work` 独立 worktree）。
  该 worktree 还带两处未提交改动（label rid 改名、pb_focus 回放上下文修复），
  即为当前 `5c80…` 插件的来源。

## 1. 为什么需要一个“测试构建”

`5eaae44` 的入口把 focus 安装设为
`want_focus = full_features && a7r3_file_exists("/tmp_bt/addon_focus")`。
持久化 loader 只创建 `/tmp_bt/addon_arm`，不会创建 `addon_focus`，
所以自动加载（默认配置）**永远无法启用 focus 门**。

同时，验收代码路径后确认：

- focus 的逐张拍摄检测依赖 `a7r3_shutter_sfx_get_shot_seq()`；
- 该计数器只在 `shutter_sfx` 的 `parse_reccnt_hook` 中自增；
- 但默认配置(无 iN 门)下入口刻意 `SDK_SFX_SKIPPED_DEFAULT`（历史崩溃记录）。
- 显式 i1..i7(0x7f) 会安装 `pb_focus`（历史 VSPB 钩子“开菜单/回放必崩”，从未
  在修复后实机复测），作为首次 focus 测试的前置风险太大；
  而 0x77(i4 缺失) 会让 `full_features=0`，focus 根本不会安装。

因此做了**仅本次测试用**的构建（`build/addon-label-work` worktree）：

- `local/a7r3a_entry.c` 顶部 `#define A7R3A_FOCUS_TEST_BUILD 1`（临时）；
- `want_focus = full_features;`（该测试构建里默认启用，不需要门文件）；
- 在默认配置下额外安装 `shutter_sfx` 的 parse 钩子来提供 shot 计数
  （`g_sfx_mode` 初值不变 = OFF，所以只计数、不出声不发声）；
- 另外 `addon_nosfx` 门存在时仍跳过。

没有把该宏带入任何发布产物；正式源码/默认门未改。

## 2. 产物与验证

| 项 | 值 |
|---|---|
| 测试插件 | `build/addon_focus_test1.so` |
| 大小 | 2,132,552 B |
| SHA-256 | `D800661B224BDFE3A6B06F1C1FAC634B53AD30CA31464CC6E9C68204351C1A10` |
| 构建日志 | `build/focus_test1_build.log`（强未定义 0，弱引用 3） |
| 定向测试 | `tests.test_focus_bracket_port` + `test_sfx_v22` + `test_kernel_source_guards` + `test_port_integration` → 81 OK |
| 全量测试 | 656 跑完，21 项失败均为此前 worktree 已有缺口（持久化 probe 产物缺失、gesture 测试未跟随 gesturefix）；与本补丁无关 |

构建命令（cwd=`build/addon-label-work`，Windows PowerShell 执行策略绕过）：

```powershell
$env:ZIG_EXE='C:\Users\yu610\AppData\Local\uv\cache\archive-v0\sFdt7f6NnP4xAwvn\ziglang\zig.exe'
$env:ZIG_GLOBAL_CACHE_DIR='D:\opencode\A7R3A-expanded-menu\build\zig-full-global'
$env:ZIG_LOCAL_CACHE_DIR='D:\opencode\A7R3A-expanded-menu\build\zig-full-local'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 `
  -Out D:\opencode\A7R3A-expanded-menu\build\addon_focus_test1.so
```

备份/记录：`build/focus-test-20261227/`（`a7r3a_entry.c.orig`、SD 原 PERSIST 全部文件、
`sd_update.log`）。

## 3. SD 更新（只写 SD）

`host/oneclick_persist_a7r3a.py --sd F:\ --plugin build\addon_focus_test1.so
--skip-camera --yes`

- 结果：新包写入非当前槽 **A，seq=7**，manifest digest `e33ebb9d681707e7`；
- `PLUGIN_A.SO` 2,132,552 B / SHA-256 `D800…1A10` 与测试插件一致；
- `SLOT_B.MF`(seq6) / `PLUGIN_B.SO`(5c80…) / `STATE.BIN`(OK, B, seq6) 未动；
- 未连接/未改 `/etc`；`rsync`后 STATE 仍指向旧 B，下一次冷启动由 loader 验证 A。

## 4. 待做（本记录继续更新）

1. 用户拔 USB → 拔电池 10s 冷启动 → 进 `MENU → 设置最后一页（一键固化）` 执行一次 →
   等加载 → `MENU → 扩展菜单 → 第 4 页第 2 行“包围对焦设置”`。
2. 观察：菜单是否出现/可进入；子菜单项与默认值
   （张数 10、步幅 2、近→远、回原点 ON、组 OFF）；**先不要开始拍摄**。
3. 确认基础 UI 后，再做 3 张 / 最小步幅 / 勿开组 的首次小序列；
   观察日志标记：`SDK_FB_READY` `SDK_WANT_FOCUS` `SDK_FOCUS_INSTALLED`
   `SDK_FOCUS_TEST_SFX` `SDK_FB_GRP_HOOK` `SDK_FB_START_CFG` `SDK_FB_START_DIST`
   `SDK_FB_MODE_AFTER_MF` `SDK_FB_STEP_DIST` `SDK_FB_TRIG_METHOD` `SDK_FB_SHOT`
   `SDK_FB_FINISH` / `SDK_FAULT`。
4. 回滚：SD 保留 B 槽 seq6；未验证成功前不要再写新的槽。

## 5. 已知未验证/风险

- A7R3A 上尚未实机跑过：7 个 viewUnified2 对焦/拍摄指针、WPH 步进
  （`setFocusWaterHousing`）、`getFocusDistance` 语义、MPR grouping
  （本次 group 默认 OFF，不建议首轮开）。
- 首次测试把镜头设为 MF、对准有前后景的物体，用 3 张最小步幅；
  `MENU` 可在序列中作为取消。
- 安装 SFX parse 钩子在默认配置下是新组合（V1.82 已在隔离 mask 0x77 验证过
  SFX 安装与触发）；若安装失败入口会 abort 并记录 `SDK_SFX_INSTALL_ERR=`。

## 6. 第一轮实机（test1，A 槽 seq7）— 菜单灰色，定位竞态

- 用户确认：第 7 类有扩展菜单，`包围对焦设置` 可见但**灰色**。
- 首次读日志失败发现：uptime 1072s，相机从 13:53 起未重启；所读 addon.log 是旧 B 槽
  插件（`SDK_WANT_FOCUS=0`、`SDK_SFX_SKIPPED_DEFAULT`）。即用户当时并未真正拔电池。
- 重新冷启动 + 一键固化后 STATE 变为 OK/slot A/seq7，新 test1 插件加载；
  但 `包围对焦设置` 仍灰。读日志（`build/focus-test-20261227/diag_camera.out.txt`）：

```
SDK_WANT_FOCUS=0x1
SDK_SFX_SKIPPED_DEFAULT
SDK_SFX_INSTALL_OK
SDK_FOCUS_TEST_SFX=0x1
SDK_FB_GRP_HOOK=0x3
SDK_FB_READY=0x1
SDK_FOCUS_INSTALL_ERR=0x0
SDK_FB_REMOVED=0x1
SDK_FOCUS_DISABLED
SDK_INSTALL_COMPLETE
```

根因：`a7r3_focus_bracket_install()` 里 `pthread_create` 成功后立刻返回，入口下一行
`a7r3_focus_bracket_is_ready()` 要求 `g_fb_thread_running`（worker 线程一开始才置位）。
新线程还没来得及调度 → `is_ready()` 为 0 → 入口误判失败并调 `remove()`。
没有 `SDK_FB_THREAD_ERR`，说明创建本身成功。

修法（`local/modules/a7r3_focus_bracket.c` install）：pcreate 成功后最多等 100×5ms = 500ms
直到 `g_fb_thread_running`；pcreate 为空打印 `SDK_FB_NO_PTHREAD`；收尾打印
`SDK_FB_THREAD_RUNNING=`。worktree 另外保留 A7R3A_FOCUS_TEST_BUILD 测试宏（见 §1）。

## 7. 第二轮实机（test2，B 槽 seq8）— 子菜单可进入，3 张拍摄成功

| 项 | 值 |
|---|---|
| 测试插件 | `build/addon_focus_test2.so` |
| 大小 / SHA-256 | 2,132,864 B / `420B5F302973597A5205ECC538186C100C89990C9D6E5AD801A25E2477FD2196` |
| 构建日志 | `build/focus_test2_build.log` |
| 定向测试 | 81 OK（focus/sfx/kernel guard/port integration） |
| SD 更新 log | `build/focus-test-20261227/sd_update2.log`；写 B seq8，A seq7 保留 |

- 用户冷启动 → 一键固化后：`STATE.BIN` = OK / slot B / seq 8；用户确认
  **成功进入「包围对焦设置」子菜单**。
- 第一次实拍（用户执行）：参数 3 张 / 1 步 / 近→远 / 回原点 ON / 组显示 OFF，镜头 MF。
  用户报告「**成功拍了三张，但是看不出来对焦点在哪**」。
- 拍完后相机自动休眠（Windows 只看到 054C:0994 充电 HID，F: 消失）；日志还没读。
- 待办：唤醒相机 → 读 addon.log 的 `SDK_FB_*` 确认步进/触发/完成；查看 SD 新照片
  并比较三张焦点。

### 7.1 唤醒后读到的日志（`diag_camera.out.txt`，为 test2 启动的那次运行）

安装成功：
```
SDK_FB_GRP_HOOK=0x3
SDK_FB_THREAD_RUNNING=0x1
SDK_FB_READY=0x1
SDK_FOCUS_INSTALLED=0x1
SDK_INSTALL_COMPLETE
```

`SDK_FB_*` 事件序列：1 次取消（`SDK_FB_CANCEL_KEY` → `SDK_FB_FINISH=0x1`），
之后 **3 次完整流程**（每组都是）：

```
SDK_FB_EXEC_REQ=0x110
SDK_FB_MENU_EXIT=0x100
SDK_FB_SHOT1_OK=0x1
SDK_FB_START_CFG=0x3010001   ; 3 张, 1 步, dir=0, orig_mode=1(MF)
SDK_FB_START_DIST=0x33f
SDK_FB_STEP_DIST=0x33f
SDK_FB_SHOT=0x1111100        ; shot_idx=1, method=1, saw_seq=1, busy=1, delta=1
SDK_FB_TRIG_METHOD=0x1       ; REMOTE_S1/S2 注入触发成功
SDK_FB_POST_DIST=0x33f
SDK_FB_STEP_DIST=0x33f
SDK_FB_SHOT=0x2111100        ; shot_idx=2 ...
SDK_FB_POST_DIST=0x33f
SDK_FB_FINISH=0x3000200      ; shots_done=3, steps_moved=2, flags=0 (无错误)
```

- 触发/计数/快门状态链路是通的：3 张 × 3 次都按预期走完，`TRIG_METHOD=1`。
- **但 `getFocusDistance()` 读回值始终 0x33f**：START/STEP/POST 都一样；
  没有 `SDK_FB_LIMIT_DIST`，因为 `dist_ever_changed` 一直为 0。
- 相机回放能看到 3 张新照片（用户确认）；用户随后把照片删了。
  我们在 14:34 restore 驱动后用 Python 扫整个 SD 没找到新文件（当时可能已被删）。
- 待定：1 步（idx0 → spd=2, 1 pulse）可能只是移动太小、读回值/图片都看不出；
  下一步用最大步幅 10 步，保留照片，做对比。

## 8. 第二轮实拍（用户称“步幅 10 步”）— 实际设置仍是 1 步；照片留存

- 用户确认：`FB DONE 3/3`，回放看三张清晰位置“明显不同”；照片没有删除。
- 新照片（相机时钟慢一天，mtime 显示 12/26 14:49）：
  `F:\DCIM\11561226\DSC01112.JPG / DSC01113.JPG / DSC01114.JPG`，
  17.4/17.3/19.4 MB；已复制到 `build/focus-test-20261227/photos-step10/`。
- EXIF：三张 7952×5304、FE 24-105mm F4 G OSS @33mm、F4、ISO100、Orientation=8。
  112/113: 曝光 0.25s、CompressedBitsPerPixel=3.0；114: 1/6s、CBP=4.0
  → 114 的曝光/压缩不同，直接比清晰度有混淆。
- 图像量化（Laplacian 方差，旋转后全分辨率 crop）：**每个区域都是 114 最高**
  （face 11.0→10.8→14.2；mouse 6.4→6.2→10.1；door 9.4→8.6→14.0 等），
  112≈113。不是“近处变清楚/远处变糊”那种焦平面移动，更像 114 整体更清楚（曝光更短、
  抖动更小/压缩变化）。不能据此认定位移。
- 读回日志（同一 boot，uptime 连续）只有一次新运行：

```
7061 SDK_FB_EXEC_REQ=0x110
7063 SDK_FB_MENU_EXIT=0x100
7177 SDK_FB_SHOT1_OK=0x1
7178 SDK_FB_START_CFG=0x3010001   ; total=3, steps_per_shot=1, dir=0, orig_mode=1
7179 SDK_FB_START_DIST=0x3e80000
7180 SDK_FB_STEP_DIST=0x3e80000
7188 SDK_FB_SHOT=0x1111100
7189 SDK_FB_TRIG_METHOD=0x1
7190 SDK_FB_POST_DIST=0x3e80000
7198 SDK_FB_STEP_DIST=0x3e80000
7206 SDK_FB_SHOT=0x2111100
7207 SDK_FB_POST_DIST=0x3e80000
7208 SDK_FB_FINISH=0x3000200
```

  关键：`START_CFG` 的 `steps_per_shot` 仍是 **1** → 菜单里“10 步”没有生效
  （默认 2 步→上一轮改成 1 步是生效的，机制没坏）；`START_DIST` 从 0x33f 变成
  0x3e80000（≥0x1000000，代码视为无效/限位区），所以读回值也无法用来判断位移。
- 下一步：请用户确认子菜单里“对焦步幅”实际显示值，并重新设到 10 步；
  起点选在中间/一端（不要停在全远），再做一次 3 张，看 STEP_DIST 是否变化。
- 备注：拍完后相机多次自动休眠（054C:0994），诊断/读日志要用 `diag3.cmd`
  （auto-bind）并在用户刚唤醒后立刻进行；唤醒后 `readonly_cmd` 可直接用。

## 9. 第三次实拍：10 步真正生效（用户确认菜单改为 10 步）

日志（addon.log 行号）：

```
10823 SDK_FB_EXEC_REQ=0x110
10825 SDK_FB_MENU_EXIT=0x100
10957 SDK_FB_SHOT1_OK=0x1
10958 SDK_FB_START_CFG=0x30a0001   ; total=3, steps_per_shot=10, dir=0, orig_mode=1
10959 SDK_FB_START_DIST=0x639
10978 SDK_FB_STEP_DIST=0x639
10979 SDK_FB_SHOT=0x1111100
10986 SDK_FB_TRIG_METHOD=0x1
10987 SDK_FB_POST_DIST=0x639
11000 SDK_FB_STEP_DIST=0x639
11007 SDK_FB_SHOT=0x2111100
11008 SDK_FB_POST_DIST=0x639
11027 SDK_FB_FINISH=0x3000800       ; shots_done=3, steps_moved=8, flags=0
```

- 配置这次正确：steps_per_shot=10（`START_CFG` 的中间字节 0x0a），4 pulses × 2 = 8 pulses。
- 读回 `getFocusDistance()` 仍是全程 `0x639` 不变；没有 `SDK_FB_LIMIT_DIST`。
- 新照片 3 张：`F:\DCIM\11561226\DSC01115.JPG / DSC01116.JPG / DSC01117.JPG`
  （复制在 `build/focus-test-20261227/photos-run3/`；mtime 是相机时钟 12/26 14:59）。
  三张都是 7952×5304、Orientation=1（画面已横向），F4、ISO100、曝光 0.25s，
  CBP 都是 4.0，曝光条件一致（可比性比上一组好）。
- 图像量化（旋转不改变横构图；16×12 网格 + 全分辨率裁切，Laplacian/梯度能量）：
  - 顶部（远处门/窗）**115 最清楚**（top row 均值 7.4 vs 117 4.6）；
  - 底部（近处桌面/织物）**117 最清楚**（row4 均值 15.5→33.2；
    near_fabric 裁切 25.9→33.2，+28%）；
  - 中间 116 总体最糊（overall 17.6 / 10.5 / 20.6）——像 0.25s 手持抖动；
  - 也就是说：按拍摄顺序 115→116→117，清晰平面从**远处移向近处**，
    而设置写的是「近 -> 远」。**方向疑似与标签相反**（需再确认；也可能用户
    起点在中间/判读有误）。用户也说“三张清晰位置明显不同”。
- 10 步那轮之后日志里还有一轮 `START_CFG=0x3010001`（step=1）的完整 3 张
  （11426…11504，START_DIST=0x395），另 SD 里新增了 118..122 5 张照片
  （对应日志尾部还没完全读）。

### 结论/遗留

- **核心链路已通**：菜单、张数/步幅设置生效、按快门后自动步进+自动触发第2/3张、
  FB DONE，10 步时照片清晰区域发生改变（焦点真的动了）。
- **`getFocusDistance()` 一路不变**（0x33f/0x639 等）→ 读回值不能用来判断步进；
  导致 `hit_limit`（依赖 `dist_ever_changed`）永远不会因限位触发。
- 方向的标签语义疑似相反（近→远 时清晰面反而由远近移动），未最终确认。
- 1 步时读回值不变，照片差异也不明显；10 步时明显。
- 持久槽目前仍是 test2（B seq8，focus 默认开+SFX 计数）；稳定版
  `prebuilt/oneclick-a7r3a-20261226/addon_lut_zh_label.so`(5c80…) 是上一槽 A seq7(test1)。
  测试结束应把稳定版写回另一槽（seq9）供下次冷启动回滚。

## 10. 用户反馈：“优化一下菜单描述，看不懂” → test3 文案改写

用户在确认 10 步可用后提出菜单描述看不懂。改 `local/modules/a7r3_native_tab7.c`
的 STR_SYN_FB_* 文案（标题只改一项：拍完回原点→拍完回到起点）：

| 项 | 新帮助文字 |
|---|---|
| 包围对焦设置 | 连拍多张并逐张移动焦点，方便挑出全清晰的一张。先设好参数，再选 开始包围对焦 |
| 开始包围对焦 | 对好焦按一下快门：第 1 张由你按，之后相机自动移焦并拍完。拍摄中按 MENU 可停止 |
| 拍摄张数 | 这一组一共拍几张（含你按快门拍的第 1 张）。张数越多，覆盖的清晰范围越大 |
| 对焦步幅 | 每拍一张焦点移动多少：数字越大跳得越远，数字小更细密 |
| 步进方向 | 焦点从近处往远处移，还是从远处往近处移（请先对好起始焦点） |
| 拍完回到起点 | 开：拍完自动回到开始时的焦点；关：停在最后一张的焦点 |
| 照片以组显示 | 开：这组照片在回放时显示为一个连拍组（需开启连拍组显示）；关：逐张分开 |

- 标题：“拍完回原点”→“拍完回到起点”；其余标题不变。方向选项仍是 `近 -> 远` / `远 -> 近`。
- 构建：`build/addon_focus_test3.so`，2,133,032 B，
  SHA-256 `9DA0859E3179E653454F2E563F7ABF548D89F65FF0ACE6394A6C94EE532FC49E`；
  `build/focus_test3_build.log`；定向 81 测试 OK；新文字已确认在二进制中。
- SD：test3 写入 A 槽 seq=9（manifest 1cb5c26559ad5e9d），B seq8(test2) 保留；
  STATE 仍 B seq8，待下次冷启动切换。`build/focus-test-20261227/sd_update3.log`。

### 10.1 test4：用户仍问“对焦步幅是什么意思” → 再改名

- 用户反馈“想明细知道每档的区别”。把「对焦步幅」再改名为「**每张移焦幅度**」，
  选项「1 步…10 步」→「**1 档…10 档**」，「步进方向」→「**移焦方向**」；
  STEP 帮助：“每拍一张，焦点挪多少（1-10 档）：数字越大相邻两张焦点相差越远，数字小更细密”。
- 构建 `build/addon_focus_test4.so` 2,133,120 B
  SHA-256 `16F29E28546316EB9263033CBBBE05CB5B8FC215F652BAEBAA814A43BE86A1B8`；
  81 项定向测试 OK。**还没写入 SD**（当时相机没连 USB，用户说先不管连接）。

## 11. “每档的区别” — 源码里的固定移焦表（用户问）

`a7r3_focus_bracket.c` 的 3 张表（下标=档位-1）：
`g_wph_spd_table={2,3,4,4,5,5,6,6,6,6}`、
`g_wph_pulse_table={1,1,1,2,1,2,1,2,3,4}`、
`g_wph_gap_table={180,180,180,180,240,240,320,320,320,320}`(仅回原点每脉冲间隔 ms)。

| 档 | 速度参数 spd | 每张之间调用脉冲数 | 单脉冲最长等 ms | 两张之间最长约 |
|---|---:|---:|---:|---:|
| 1 | 2 | 1 | 260 | 0.26 s |
| 2 | 3 | 1 | 260 | 0.26 s |
| 3 | 4 | 1 | 260 | 0.26 s |
| 4 | 4 | 2 | 260 | 0.52 s |
| 5 | 5 | 1 | 360 | 0.36 s |
| 6 | 5 | 2 | 360 | 0.72 s |
| 7 | 6 | 1 | 550 | 0.55 s |
| 8 | 6 | 2 | 550 | 1.10 s |
| 9 | 6 | 3 | 550 | 1.65 s |
| 10 | 6 | 4 | 550 | 2.20 s |

- 单脉冲最长等 ms：spd≤4→260，spd5→360，spd≥6→550（`max_ms`）；
  代码在距离读数变化后提前结束；A7R3A 上读回一直不变，所以基本跑满。
- `steps_per_shot = idx+1` 只写进 START_CFG 日志；实际每次拍前驱动次数 = `g_wph_pulse_table`。
  所以旧名「X 步」并不等于实际脉冲数；「档位」更准确。
- 实际每档移动多少毫米：代码里没有，取决于镜头；固定表就是每档的全部区别。
- 实测只有 1 档（3 张几乎无差别）与 10 档（清晰位置明显改变）。4-9 档未单独实测。
- 使用建议：想 3-5 张就看明显焦点变化用大档（7-10，实测 10 成功）；
  精细景深合成用小档（1-3）+ 多张，覆盖连贯但需要更多张。

## 12. 用户要「每次拍的时候标出对焦点」→ 逐张 toast 显示 SHOT / FOCUS 序号

- 用户先问“能每次拍的时候标出对焦点吗”；确认选项 A：每次自动拍前屏幕上大字显示
  「第几张 / 焦点序号」。MF 下相机没有原生 AF 对焦点，改变的是清晰平面的远近。
- toast 用 ASCII 5x7 点阵字（`a7r3_fb.c` 的 `a7r3_draw_text_ascii`，不支持中文）。
- 改动 `a7r3_focus_bracket.c`：
  - `fmt_shot_toast()` 输出两行：`SHOT 2/3  FOCUS #2` / `MENU = STOP`
    （原来只有一行 `FB 2/3 [MENU STOP]`）。
  - `wait_user_first_shot()` 增加 `total_shots` 参数；等待快门时显示
    `SHOT 1/3  FOCUS #1` / `PRESS SHUTTER; MENU=CANCEL`（原提示不含序号）。
  - 自动拍第 2/3… 张前仍是 1200ms toast；第 1 张等待提示 60s。
- 构建 `build/addon_focus_test5.so` 2,133,648 B
  SHA-256 `BEE3E27413D52F19116628BBE915DC1882114E58F141AC7B4168CDDE33627328`
  （含 test4 的菜单改名/文案 + 本 toast）。`build/focus_test5_build.log`；定向 81 tests OK。
  注意：`SHOT ` 字面量被编译器内联/合并，二进制里直接搜不到，但 `FOCUS #`、
  `PRESS SHUTTER; MENU=CANCEL`、`MENU = STOP` 都在。
- **还没写入 SD**：当时相机没有连 USB（用户说先不管连接）。
  目前 SD 有效槽仍是 B seq8(test2)；A seq9(test3) 待机；test4/test5 未写。

## 13. “还是没有提示”的根因：A7R3A 构建把 toast 编译关了 → test7 成功显示

- test5（两行 toast）写入 B seq10、冷启动加载成功（STATE B10）；用户实拍 3张/10档
  成功（`FINISH=0x3000800`）但反馈“没有显示提示”。之后 test6（单行 toast、2200ms、
  日志标记 `SDK_FB_TOAST_*`）写入 A seq11，用户仍反馈无提示。
- **根因**：`local/core/a7r3_fb.c` 里
  ```
  #ifndef A7R3_FB_ENABLE_TOAST
  #define A7R3_FB_ENABLE_TOAST 0
  #endif
  ```
  → `a7r3_fb_toast_show()` 是空函数；`docs/LUT-VIEW.md` 也写过“A7R3A 本轮不编译
  Toast（省 136 KB BSS）”。所以包括旧的 `FB 2/3`/`FB DONE` 在内，A7R3A 上从来
  没显示过 toast；之前“看到 FB ...”的回答不可靠。
- 修法（测试构建）：把 `A7R3_FB_ENABLE_TOAST` 默认改 1（`local/core/a7r3_fb.c`）。
  仅 focus bracket 调用 `a7r3_fb_toast_show`，其它模块不受影响。
- 期间用户自己跑过默认一键固化，把稳定版写进 SD 的 B 槽 seq12；一键脚本因此
  拒绝写 test7（“另一槽有待验证的新版内容”）。按流程冷启动完成 B seq12 后，
  STATE=B12 OK；再写 test7 到 A seq13（manifest c24fcd3cbff76315）。
- **test7**：`build/addon_focus_test7.so`，2,143,936 B，
  SHA-256 `A8D76A22467341E6E8011EB0E5E8BDE3818F7811556DCCEFAC505F1232CE73BE`
  （test6 单行 toast/日志/400ms 防残留 + `A7R3_FB_ENABLE_TOAST=1` + test4 菜单文案）。
  `build/focus_test7_build.log`；定向 81 tests OK。
- **用户冷启动 test7 后确认：能看到 `SHOT / FOCUS` 提示**（选项：“看到了！SHOT/FOCUS
  提示正常显示”）。toast 在 A7R3A 上首次实机验证可见。
- 当前 SD：STATE OK / slot A / seq13(test7) 生效；B 槽 seq12 = 稳定版
  `5c80…`（21,325,92B）作回滚，但 seq12 < 13，下次冷启动仍会加载 test7。
  若要回稳定版需要把稳定版写到 B 槽更高 seq（如14）再冷启动。

## 14. 用户：“快门声音默认是关闭的，改成默认开启” → test8

- test7 里为了 focus 的 shot 计数安装的 SFX 仍是默认 `A7R3_SFX_MODE_OFF`（只计数不出声）。
- 用户要求默认开启。改 `local/modules/a7r3_shutter_sfx.c`：
  - `static volatile int g_sfx_mode = A7R3_SFX_MODE_BOTH;`（原来是 `;`=0=OFF）
    → 默认“均启用”（机械快门与电子快门都触发，模 3）；
  - `a7r3_shutter_sfx_reset()` 也改为 `A7R3_SFX_MODE_BOTH`（“恢复默认”后也是开）；
  - 卸载仍 `g_sfx_mode = OFF`；`set_mode` 的非法值回退 OFF；菜单仍可手动关闭。
  - 更新 `tests/test_sfx_v22.py::test_default_mode_is_both_enabled`（原
    `test_default_mode_stays_off` 断言静态零初始化+reset OFF，已随需求改）。
- 定向 81 tests OK（改测试后）。
- 构建 `build/addon_focus_test8.so`，2,143,944 B，
  SHA-256 `884D6C27C7AF514842022A23039B25523E94D7CDD419EE0A8CF6A108C2FC869C`；
  `build/focus_test8_build.log`。（= test7 的 toast 开启 + 本 SFX 默认开启）
- SD 写入 **B seq=14**（manifest 2c8c6ff6e95be1f7），A seq13(test7) 保留；
  `build/focus-test-20261227/sd_update8.log`。STATE 仍 A13，待下次冷启动切到 test8。
- 待用户冷启动验证：菜单「快门音效设置」模式默认是否显示“均启用”，快门是否有声。
