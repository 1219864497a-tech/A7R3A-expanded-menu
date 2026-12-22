# 剩余全量移植的阻塞条件（2026-12-19）

> **已被 2026-12-21 晚的拉取审计更新**：五仓库已拉取，A7R3A-customized 到 v2.4.2，
> 且 A7R3A 固件库已提取到 `build/fw_r3a/`。最新优先级与可执行计划见
> [PORT-DEV-PLAN-2026-12-21.md](PORT-DEV-PLAN-2026-12-21.md)；本文保留为 12-19 快照。

## 已完成的可用部分

- 屏幕校色（opt-in `/tmp_bt/addon_dcal`）
- Dual HUD A7R3A WID / payload
- LUT 锁、扫描、首开自动扫描修复
- pb_focus / shutter_sfx / frame_mask 偏移纠错
- 画幅遮罩二级菜单（`addon_grid` opt-in）

## 剩余功能需要的 A7R3A 证据

当前本地只有相机提取的 glibc（`sysroot/libc/dl/pthread` 与 `libcompiler_rt_pic.a`）。
下列 **A7R3A fw1.00** 固件库/数据不在工作区，也不在 `elser3a`：

- `/lib/viewUnified2.so`
- `/lib/libObj.so`
- `/lib/libmpr.so`
- `/lib/libBizFw.so`
- `/usr/lib/libbackup.so`（SD 配置写路径；旧的 `Backup_write` 路线不能冒充纯 RAM）
- `/usr/lib/libInfraFsys.so`（SD 配置读写的 Fsys 入口；当前只能看到部分读入口）
- `/usr/share/app/viewStlrec.uxc`（Dual HUD runtime payload 可重新生成）
- `av-cam` 固件/内核目标字节（视频、长曝、4:3、STAPLE 之外的 FL4 新站点）

| 剩余功能 | 最小缺口 |
|---|---|
| SD 配置持久化 | `libInfraFsys.so` 的 PF2/TNTFS **write/fsync/mkdir** 入口与参数 ABI；当前只有 read 入口和 R3 旧常量 |
| EV 长按按键+波轮调曝光 | `viewUnified2.so` 的 `Set/GetExposureBias`、step 函数地址；输入层只有屏蔽，没有 hold 原始事件测试 |
| 机背 LCD 60fps | 4 个 `viewUnified2/libObj` 地址、Backup id、VPH 页指纹 |
| 包围对焦 | `viewUnified2` 11 个对焦/拍摄函数、libmpr 写入、MPR 结构布局 |
| 扩展长曝 45–480s | 13 个 `viewUnified2/libObj` 事件/结构 + FL4 收帘 S2/UIPC 站点 |
| 原生 4:3 | `CautionConfig`/BaseCrop/still-format 表与容量链（已有失败记录：可拍张数为 0） |
| 实时取景示波器 | R3A 拍照 DDR 环/视频 SRAM 物理地址与缓冲布局 |
| 视频增强 | R3A FL4 多组编码器/Imola/DM/NR 站点；HEVC 所需 7 个 libmpr 符号 |
| WiFi SDIO 聚合/高清图传 | R3A `bcmdhd.ko`/`mmcioWrapper.ko` 指纹、补丁字节和绑定路径 |
| 回放示波器完整版 | R3A 回放 PA/VPH 映射（当前仅简化版，默认未启用） |
| 画幅遮罩完整验证 | 现在只完成偏移修正与菜单接线；4:3 逻辑在 fork 中可能无 bar，1:1/2.35:1 和样式未逐项确认 |

## 为什么不直接复制 R3 文件

`a7r3-ram-extension-menu` 的完整模块地址和物理页都是 ILCE-7RM3 v3.10 的。
例如 R3 的 `ioctl` GOT `0x0121CAD0` 在 A7R3A 是 `0x0121CBEC`；R3 的 WID
`0xc96d8ddc` 在 A7R3A 是 `0xd9d2f364`。直接把这些值装进 A7R3A 的
FL4/RTOS/内存，轻则模块静默不生效，重则崩溃、需要冷启动；不能凭
“纯 RAM”就证明绝不会变砖。项目已确认不能简单以 R3 值替代 A7R3A 值。

## 解锁下一步需要什么

从已连接的 A7R3A（fw1.00）**只读**提取上列库/资源，或提供对应文件的合法本地副本。
拿到 `viewUnified2.so/libObj.so/libmpr.so/libBizFw.so/libInfraFsys.so` 与
`av-cam` 字节后，才能逐项找首指令/符号/结构并以显式 gate 接入。
不需要联系原作者；相机自身就是这些库的来源。

## 已做过的“不安全”决策记录

- 不把 `Backup_write` 的旧机内色彩表方案作为主 LUT；
- 不启用 `sony-a7r3a-shutter-sound` 的 `.text`/Flash 持久化路线；
- 不把 R3-only 的视频、包围对焦、长曝、4:3、LCD60、实时示波器直接上默认；
- `frame_mask` 仍为 `addon_grid` opt-in，画幅遮罩菜单在未安装时灰显。
