# 新会话交接：A7R3A 上游同步支线

更新时间：2026-12-29。`main` 未改动；工作已保存在远端分支，可停止本次开发并在新会话继续。

## 1. 仓库与分支

- 本地仓库：`C:\Users\12198\Desktop\A7R3A-拓展菜单`
- 远端：<https://github.com/1219864497a-tech/A7R3A-expanded-menu>
- 支线：<https://github.com/1219864497a-tech/A7R3A-expanded-menu/tree/feat/upstream-sync>
- 支线当前提交：`5c73da25a981d06938073c4f2e6fc82633922ff4`
- `main` 基线：`6109234c6aec22a32e2cbfaf226cf72f7e5afa19`，仍为 V1.82
- `feat/upstream-sync` 已推送到 `origin`，没有合并到 `main`。

详尽的逐步来源、测试与取舍见 [UPSTREAM-SYNC.md](UPSTREAM-SYNC.md)。开始前先读该文件和当前 `git status/log`，不要只依赖聊天记忆。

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
| `ef4a0d6` | 原样导入 V2.10 `a7r3_rt_func/got/plt` 解析器、`rt_map.json`、`carry_map.json`、新版 `offsets_r3a.json`；构建接入字面量解析调用审计，只允许 V2.10 映射内的库/符号组合。 |
| `5cf223e` | EV 长按与物理拨盘屏蔽解耦；短按透传、320ms 判据、LUT 快捷键互斥保留。 |
| `4580bc2` | 机背 LCD 60fps；`rear_lcd60` 配置键；新增运行期符号，安装失败只禁用自己；GOT 仅在自己仍拥有时才恢复。 |
| `4b3c6b5` | V2.10 framebuffer 多槽 overlay/scaled/badge/last-ioctl；实时五档与回放五档示波器；UP 键/触摸拦截、播放焦点/影片查询；显示增强子菜单；保留本地 framebuffer close 不解除映射保护。 |
| `5de1d90` | 实时示波器开启时音频电平条移到 (300,68)，关闭/卸载由 UI 线程恢复原位；新增生命周期位。 |
| `966a857` | 原样导入 V2.10 纯整数 streaming JPEG 编解码器，主机 64×32 编码→SOF0/4:2:2 检查→解码误差测试通过。尚未接入生产构建/菜单。 |
| `28474e5` | 记录双重曝光接入审计与缺口。 |
| `5c73da2` | 记录首轮 A7R3A 实机验证与完整门集合结果。 |

当前显示增强子菜单四项：相册显示焦点、相册示波器五档、机背屏 60fps、实时取景示波器五档。固定五页布局没有增加主页。示波器/机背 60fps 默认关闭，持久化键 `pb_wave`、`lv_wave`、`rear_lcd60`。

回放示波器已按 V2.10 改成独立 DISP 页；本地旧绿色/白色单色亮度项不再单独保留。遮罩仍只有 1:1 / 2.35:1，用户明确确认不因菜单表面差异恢复无效果的 4:3 遮罩；原生 4:3 拍摄属于后续 FL4 能力。

## 4. 已实机确认的范围

测试候选：`C:\dsh workspace\candidates\upstream-sync-audiopos.so`

- 2,535,216 B；SHA-256 `a753fa97c390fe35a8def5a3d97de25f43691ce5abf44f6e5de4ab2729fbbdde`
- 搭配现有 A7R3A FL4 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`，没有更换内核 ABI。
- 用户确认：五项的主菜单正常；EV 屏蔽关时长按 AEL 调 EV、短按透传；机背 60fps 开关/取景/EVF 正常；回放五档、独立页、单击切模式、双击放大退出正常；实时显示/切换/放大/关闭清理/音频条避让正常。
- 第一次测试默认 `-Gates lut` 导致遮罩、校色、LUT 细节灰显；冷启动后 `-Gates lut,grid,lutdetail,fnswipe,dcal` 重注入，日志确认 `SDK_WANT_GRID/DCAL/LUTDETAIL=1`，用户确认三项正常。该灰显是测试命令漏开可选门，不是分支代码回退。
- 两次注入日志均有 `VERDICT: PASS`、`SDK_INSTALL_COMPLETE`，新模块 READY/INSTALLED，无 `SDK_FAULT`；Windows USB 驱动已还原。相机当次仍持有 RAM 模块，彻底清除需冷启动（拔电池约 10 秒）。
- 离线：新功能相关主机测试 81 项通过、生命周期排列测试通过、完整候选构建强未定义符号 0。全量套件受本机 Zig 缓存权限、缺 numpy、被忽略的 persist/build 产物影响，不能称全绿。**未在本轮逐项重新确认的旧功能，不自动算作本轮通过。**

## 5. 关键风险与边界

- 不同来源的 `.so`/`.ko` 不得混用。本地 FL4 ABI3 有 LUT Detail；V2.10 FL4 有 LUT FD_BANK/VIDEO/LEXP/ASPECT 等不同能力。不能只用 V2 `.so` 配本地 FL4 或反过来。
- 当前新功能都是用户态/只读 RAM 映射与已验证 hook，不改 Flash、启动链或固化 loader。测试只使用纯 RAM 注入；首次覆盖稳定件前先保留旧包和哈希。
- framebuffer 使用 V2.10 的多槽机制是新栈；本地保留 `g_ioctl_installed_once` close 保护，未把通用 overlay 接到 VDF pre-flip。旧功能回归仍要逐项测。
- `pb_focus` 的旧 A7R3A 问题仍要谨慎：本地原设计跳过 GetDispType 的污染 GOT；目前只增量加入了 movie/get_point 等查询，分组封面检测仍是已知待改善点。
- `a7r3_v33_compat.c` 目前对未移植的圆盘菜单/浏览器返回未打开、DISP 左栏保守返回存在，是明确适配，不可当作已经移植这些模块。
- 版本文字未整理：README/VERSION 仍是 V1.82 稳定基线，源码 `A7R3A_BUILD_VERSION` 仍为旧的 `V1.80+SA2`。最终合并前要统一版本并更新发布哈希/pins；支线新候选不能用旧哈希冒充。

## 6. 未完成的主要功能

1. **双重曝光**：仅有独立 JPEG codec；状态机未接入。审计显示缺 `a7r3_shutter_sfx_read_sd_file/write_sd_file` 等 SD 文件闭环、输入 dexp 回调/显示切换查询、共享 84 MB DmmCh 单元、对焦包围 MPR 通知；V2.10 的 DEXP 也只启动验证，没有 A7R3A 实际拍摄合成实证。下一步应先把文件闭环与 codec 端到端做好，再接入触发/合成/索引/浏览器，保持默认关闭并逐项上机。
2. **新版对焦包围 + 侧栏**：V2 有更多状态/侧栏、新版张数 5–21；本地有 3–99、线程启动修复和经典模式实测。只能合并而非替换，需保留本地计数/约束，四周方向可能依赖新 LEXP 内核命令，未解决前不能启用。
3. **圆盘快捷菜单**：依赖 DEXP、对焦包围侧栏、实时示波器以及输入回调/快捷键配置冲突，建议最后接；没有的槽位不能假装可用。
4. **新 FL4 能力**：原生 4:3、扩展长曝光、视频增强、新版 LUT 影调/PP。需要合并新 ABI、在真实机冷启动验证；必须保留本地 LUT Detail、ABI3 已有 BULB14/STAPLE/校色、本地快门音效/SA2 等。失败就不合并这部分。
5. **收尾**：本地独有功能和全部旧门控回归、干净未加载/卸载/异常拔线检查、版本号与 README/VERSION/SHA、一键注入默认包和固化 pin 的一致性。全部通过后才合并 `main`；V2 WIP 不得搭车。

## 7. 构建与测试环境

本次工作机可用：

- Python：`py -3` 或 `C:\Espressif\tools\python\python.exe`（本地有 numpy 的版本视环境而定）。
- Zig 0.17.1：解压在 `C:\dsh workspace\tool-deps\zig0171\ziglang\zig.exe`；项目目录没有内置 zig。
- 设 `A7R3A_PYTHON=py`、`ZIG_EXE=<zig.exe>`，Zig 缓存和 TMP/TEMP 指向可写工作区目录。Zig 会因用户 Temp 权限失败。
- 示例：`& .\build.ps1 -Out 'C:\dsh workspace\candidates\<name>.so'`；输出写到仓库 `build` 曾被本机权限拦，写工作区候选路径可成功。
- 相关离线测试：`tests/test_upstream_sync_foundation.py`、`test_ev_hold_independent.py`、`test_scope_suite_port.py`、`test_sw_jpeg_port.py`，另跑 `test_port_integration.py`、`test_kernel_source_guards.py` 等。`tests/test_lifecycle.c` 需要用 Zig C 编译。新会话要再读实际状态，不把历史数字当当前结果。

实机重测时用完整门 `lut,grid,lutdetail,fnswipe,dcal` 和纯 RAM 候选，日志只能证明加载，不代替用户屏幕确认；不正常先停手、必要时拔电池 10 秒冷启动，驱动残留用仓库工具恢复。
