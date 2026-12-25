# R3 上游最新状态与 A7R3A 移植差距（2026-12-24 核查）

参考仓库：`D:\opencode\elser3a\a7r3-ram-extension-menu`（`origin` = Kevin2651486613/a7r3-ram-extension-menu）。
本轮只做了 git 只读检查/`fetch`，没有运行任何 R3 代码或工具。

## 1. 包围对焦在 R3 哪里

**不是只藏在未合并实验分支里**：

- `origin/main` = `0903ddd60c4840e73203c3d82b86caa23758313c`（2026-12-24）
- `origin/feat/native-tab7-a1`（v3.3 分支）也包含
- tags `v3.1`、`v3.2`、`v3.3` 都包含
- `origin/feat/flash-mods`、`origin/feat/flash-mods-linux`、`origin/feat/persistent-entry-flash`
  **不包含**它对焦部分（持久分支是另一条线）。

相关提交：

| 提交 | 日期 | 内容 |
|---|---|---|
| `2d4f483` | 2026-12-06 | 首次加入 focus bracket（`a7r3_focus_bracket.c` 1278 行）+ display cal + LUT 侧栏 + video/hevc + UI 60fps |
| `24aa9a2` | 之后 | 包围对焦 side-bar 浮窗 `a7r3_focus_bracket_view.c` 和字模，扩展设置/计数 |
| `f112bea` | 之后 | double_exp 大改时又调整过 focus bracket（+135 行），main/v3.3 是最终形态 |

文件（`origin/main`）：`src/modules/a7r3_focus_bracket.c`（1518 行）、`.h`、`a7r3_focus_bracket_view.c/.h`、`a7r3_focus_bracket_font.h`。
注意：`docs/ARCHITECTURE.md` 写张数 3~99，但当前源码 `a7r3_focus_bracket.h` 的 `A7R3_FB_SHOTS_COUNT 9` / 表 {5,7,9,11,13,15,17,19,21}，README 也是 5~21；以源码为准仍有文档不一致。

### 它做什么

- 设置拍摄张数、对焦步幅（1~10 步）、方向：近→远 / 远→近 / 围绕焦点；
- 自动切 MF，用 `viewUnified2.so` 的对焦驱动逐张步进并触发拍摄；
- 拍完回原点、照片按组显示（连拍组）；
- 侧栏浮窗 4 行：开始/停止、张数、步幅、方向；拍摄后缩成已完成/总张数计数窗；
- 第 2 页设置：拍摄时状态常驻 / 浮窗快捷键（关/Fn/MENU/C1~C4）/ 打开包围对焦浮窗。

### 对 A7R3A 的移植依赖（为什么不能直接复制）

R3 源码硬编码的是 **A7R3 v3.10** 地址：

- `viewUnified2.so` 的 11 个函数（步进近/远、WPH 对焦驱动、focus mode get/set、对焦距离、
  startStillCapture/sircsCapture/stopCapture/captureStatus/StartStillCaptureFromUMRem）；
- `libObj.so` 的 5 个 MPR GOT 槽 + `libmpr.so` 的 5 个 Thumb 入口，用于照片分组；
- 原生设置读写（自动检视 proc 0x44 的读取/临时关闭/恢复）；
- worker 用 `pthread_create`（R3 那套线程/生命周期与我们的单 worker＋lifecycle 不同）。

这些函数在 A7R3A fw1.00 的 `viewUnified2.so` / `libObj.so` / `libmpr.so` 的对应地址和行为
**还没有逐项重新解析/验证**（历史尝试失败已 revert）。因此不能把 R3 的 `a7r3_focus_bracket.c`
直接放进本地构建；只能先做 A7R3A 固件只读反汇编、确认调用/结构，再用默认关闭的门控小步实验。

## 2. R3 main 的功能清单 vs 当前 A7R3A 移植

R3 `origin/main:tools/features_manifest.json` 当前有 **24 个功能**。A7R3A 不是全量移植，
而且部分功能是“有源码/入口但默认关、风险未验收”，另有部分是 A7R3A 自己的实现（不是 R3 原样）：

| R3 功能 id | 说明 | A7R3A 当前 |
|---|---|---|
| `pb_focus` | 回放焦点框/取景状态 | 有源码/菜单，**默认关闭、风险未验收** |
| `menu_touch` | 原生菜单触摸 | 已移植并默认开 |
| `disp_state` | DISP 左侧栏状态检测 | 没有对应独立模块 |
| `dual_hud` | 水平仪+直方图同显 | 已移植（A7R3A WID/payload） |
| `pb_wave` | 回放示波器/伪色 | 只有简版亮度波形（相册 256×128），默认关；R3 的多模式未全迁 |
| `lv_wave` | 实时取景波形/伪色 | **未移植** |
| `audio_pos` | 音频电平条自动避让 | **未移植** |
| `frame_mask` | 画幅遮罩/录影红框 | 部分（遮罩已做，仅 1:1 半透明实机确认；4:3 几何未完成；红框未迁） |
| `gesture` | 触摸手势 | 已移植（Fn 竖滑为 opt-in 门） |
| `radial_menu` | 环形快捷菜单 | **未移植**（R3 v3.3 新功能） |
| `double_exp` | 机内 JPEG 双重曝光 | **未移植**（R3 v3.3 新功能） |
| `focus_bracket` | 对焦包围拍摄 | **未移植（即本问题）** |
| `bulb14` | B门 14-bit RAW | 已移植 |
| `aspect43` | 原生 4:3 画幅 | **未移植**（历史尝试张数为 0） |
| `long_exp` | 扩展长曝档位 | **未移植** |
| `ev_dial` | EV 拨盘屏蔽+长按调曝光 | 已移植 |
| `staple_track` | 锁定跟踪增强 | 已移植 |
| `rear_lcd60` | 机背屏 60fps | **未完成**：只有 lcd60probe/force 实验，观感无差异，效果未证 |
| `lut` | 自定义 LUT/侧栏 | 已移植并有本地扩展（FL4 ABI3、LUT Detail、中文名称）；与 R3 最新版并非逐功能等价 |
| `display_cal` | 屏幕校色 | 已移植（采用 A7R3A-customized 的 9 轴版，不是 R3 参数表） |
| `video_mod` | 视频码率/编码/降噪增强 | **未移植** |
| `wifi5g` | 5GHz 热点+传输增强 | 仅移植六档信道选择；SDIO 聚合/高清图传未迁 |
| `perf_fix` | UI 60fps | 已移植，默认开 |
| `ai_bridge` | 外部桥接接口 | **未移植** |

结论：**没有全量移植**。用户可感知的主要缺口至少包括：包围对焦、实时取景示波器、
扩展长曝、原生 4:3、机背 LCD60（未证）、视频增强/HEVC、双重曝光、环形菜单、完整 WiFi 聚合和 AI 桥接。
另有 `pb_focus`/`pb_wave`/`shutter_sfx` 等“有代码但默认关闭/未验收”的旧风险项。

## 3. 若要继续做包围对焦

1. 先对 A7R3A fw1.00 的 `viewUnified2.so`、`libObj.so`、`libmpr.so` 做只读反汇编/符号定位，
   逐项找上表 11+5+5 个调用/结构；不要改 R3 源码地址硬跑。
2. 先验证最小只读对焦驱动/状态获取，不安装 MPR 分组钩子；再做简版拍摄（张数/步幅/方向）。
3. 作为默认关闭的独立模块/门控接入；MPR 分组失败可退回普通连拍，不阻断原厂拍照；
   需要实机多轮确认，失败的 boot 用冷启动清除。
