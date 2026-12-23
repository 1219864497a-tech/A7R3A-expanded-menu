# A7R3A EXEC 持久加载：踩坑与诊断复盘

日期：2026-12-23。适用：本目录 A7R3A 固件的 `feat` EXEC 持久加载工作。
最终成功 pin：`d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1`
(223,436 B，md5 `f496f6272c87cd4eb4499449824aab4d`)；成功提交 `cefbad7`。
最终机上证据：`build/device_persist_drivescan_successverify.log`，详见
`docs/PERSISTENCE-FEASIBILITY.md` §22.13。

## 0. 最终正确模型（以后先看这一节）

1. `/etc/ld.so.preload` 指向 `/etc/A7R3PRE.SO`。必须是真的冷启动（WBI 快照失效）才
   会进入 `im.elf` 的加载器。
2. 开机后 worker 只找 `viewUnified2.so`，把 `CertificationLogo` vtable 的 DIS/EXEC
   槽改成 RAM 钩子。**EXEC 前不访问 Fsys/SD/FL4/addon。**
3. “认证标识”原生菜单项的中央确认就是 EXEC（不是独立的物理 EXEC 键）。DIS 钩子让
   这项变为可用。用户按中后 `EXEC_HIT=1`。
4. EXEC 后纯 nanosleep 1.5 秒（不碰 Fsys），然后**只尝试一次**：
   - `get_mount_drives()` 取已挂载盘符 mask；
   - 按 A..Z 每个 set bit 查 `get_drv`/设备名/fs_type/state/ctx；
   - **不是 `/dev/mmc*` 或不是 FAT 0x03 的候选 unlock 跳过，绝不做文件 I/O**；
   - 第一个通过的 SD 才 selected，后续 PERSIST 路径用它真实的 mount letter 和 PF；
   - PF 按 R3 规则取对象 `drv+0x0a` 的 A-Z 字符，否则回退到所选盘符。
5. init 失败：`ARMED_RC=18`，一次性行为结束；不重试、不主动 mount、不写 STATE、
   不加载 FL4/addon。成功则继续原来的 STATE/槽位校验、FL4、addon 加载。

最终实机成功：`SCAN_MASK=3`、A 槽是 nflash 被排除、`SELECTED_LETTER=66 ('B')`、
`SELECTED_PF=68 ('D')`、`ACQ_FS_TYPE=3`、`INIT_ATTEMPTS=1`、`INIT_MS=80`、
`ARMED_RC=0`、FL4 loaded、`SDK_INSTALL_COMPLETE`、`SDK_LUT_READY=0x10000`、addon
maps 7。用户亲眼确认无 USB 下扩展菜单出现。

## 1. 最大的坑：把“总是 A 盘 / PF 总是 E”写死

- 旧代码只调用 `get_drv("A:\\")`，并要求设备名 `/dev/mmc*`、`fs_type=3`、PF `'E'`。
- 用户回放多张 SD 照片后再按 EXEC，取盘仍失败；精确诊断显示
  `ACQ_FAIL_STEP=7 (DRIVE_ALLOWED)`、`get_drv_rc=0`、`fs_type=0`、`name_len=14`。
- 直接读该对象的名称，得到 **`/dev/nflasha23`**，drv 指针和之前正常时也不同。
  即 **A: 盘符会动态变化，此时指向机身闪存，不是 SD**。SD 当时在另一个已挂载盘符
  （最终成功时是 B，PF `'D'`）。
- 结论：盘符和 PF 都不是身份。唯一身份是 drive-info 的设备名 `/dev/mmc*` +
  `fs_type=0x03`。采用 R3 的“遍历 `get_mount_drives()` 的 set bits，按 `/dev/mmc*`
  识别 SD”的做法后才真正成功。
- 为了排除 nflash 候选，会对候选调用 get_drv/get_mutex、读取名字和 fs_type，然后
  unlock；**不能对非 mmc 候选 open/read/write/fsfirst/fsnext/load**。host 测试要
  明确断言 `fopen/fsfirst=0`，并验证加解锁次数平衡。

## 2. 没有做干净基线，错误归因于相机

- 我们长时间把“开机后 `get_mount_drives()` 的 A bit 没出现 / get_drv 失败”解释成
  “A7R3A 无 USB 不会挂载 SD”，并据此做了轮询、early get_drv、主动 `Fsys_Mount`
  等越来越复杂的实验。
- 用户指出“开机后 SD 本来就可以正常读照片”。按用户要求回滚删除
  `/etc/ld.so.preload` 与 `/etc/A7R3PRE.SO` 后，用户确认无 USB 回放 SD 照片正常。
- 这说明：**相机原生挂载正常；故障在我们的 loader/假设里**。以后任何“硬件不
  就绪”的结论前，必须先做无 loader 的干净基线。
- 回滚时旧 `install_preload_a7r3a.py --rollback` 因本地 pin 变了拒绝；经用户授权
  只 `rm -f /etc/ld.so.preload /etc/A7R3PRE.SO` + sync + 冷启动，确认两个文件
  不存在、im.elf 无 A7R3PRE 映射、无 FL4、无 tmpfs。

## 3. 主动挂载 Fsys_Mount 的方向是错的

- 真实调用一次 `fsys_mount("/dev/mmcb", 0x41000100, &letter, NULL)` 的结果是
  `MOUNT_RC=0x80000021`（libObj 错误表：`FSYS_E_ALREADYMOUNTED`），`MOUNT_BEFORE=2`
  `MOUNT_AFTER=2`、`MOUNT_LETTER=32`。调用本身成功进到了 Fsys，但被内部状态拒绝。
- Fsys 内部已有 `/dev/mmcb` 的 drive-info/占用；发布 mask 与私有状态不是同一个东西。
  普通 flags/Async 不能绕过 guard；unmount/format/重试 mount 危险且无依据。
- 最终证明：根本不需要主动 mount；SD 正常被系统挂载在某个动态盘符。错误来自只查
  A。之前 `Fsys_Mount` 实验版不再使用，旧 wait_init/active_mount 已从 ARM 构建
  中编译掉（仅保留 host 测试），不要再把它当设备路径。
- 教训：在调用写 FAT 元数据可能发生的 mount API 前，要先确认问题真的是“未挂载”，
  并确认你查的是所有可能挂载点，而不是一个硬编码字母。

## 4. 观察者效应：USB 接入本身会改变 SD 状态

- 多次“自动加载成功/速度 20s”都在我们立即用 USB Service Mode 读取时发生；用户
  单独无 USB 启动时长时间无菜单。记录里出现过 `INIT_READY_CS` 常在 USB 查询
  附近才变化。
- 因此所有用 USB 在线读到的 readiness/timing 都不能直接当作独立无 USB 的证明；
  必须让用户按真实使用流程试，并由用户确认菜单，不要靠日志单独宣布成功。
- 同样，用 `readonly_cmd.py`/USB 诊断会把机器切到 Service Mode，可能改变状态；
  诊断完要拔 USB/重启再回到独立测试。
- `INIT_HIT` 等记录都是事后读，需结合 boot uptime/PID 看是否是新 boot；PID 和
  DSO base 会变，不能复用旧 boot 的地址。

## 5. 启动快照与 preload 的假死路

- 最初把 `/etc/ld.so.preload` 视为不加载进 im.elf：实际 `reboot -f` 可能是 WBI
  快照恢复（`/proc/ssboot/state=snapshot`），旧内存跳过 `/etc` 初始化。
- 用批准的 `/sys/power/image_drop` 使 WBI 头清零后真正冷启动，才看到
  im.elf 映射 7 段 A7R3PRE。后来还观察到 nflasha5 头部变回有效快照；
  R3 强制清零 nflasha5 头 64B 的原因就在此。
- 教训：先确认 `/proc/ssboot/state=idle`、nflasha5 头是否有效、im.elf maps 是否
  真的含 preload；不要用“新 shell 有 preload 但 im.elf 没有”推断 ld.so 机制不支持。
- 只允许官方 image_drop；**不要 raw 写 nflasha5 全分区**；nflasha5 没有全量备份，
  nflasha10 的 `/etc` 才有全量备份。
- 每次都读取当前 boot 的 `/proc/<pid>/maps` 重新计算 DSO base；符号偏移是
  build-specific，必须对 `port-artifacts.json`/symtab，不能跨 pin 沿用。

## 6. 轮询、等待与一次性

- 旧版本在 EXEC 后反复调用 wait_init / light mode / early get_drv，可能把
  detail10/11 循环很久；但最终根因不是“等得不够久”，而是固定查 A。
- 最小成功版本故意做成：
  - 启动期只挂钩，零 Fsys；
  - EXEC 命中后先纯 nanosleep 1.5s（没有任何函数调用，只 syscall），让 UI 回调/
    锁退出；这不是 readiness poll；
  - 然后只尝试一次 `a7r3p_a7r3a_init`；
  - 失败 rc18，停止。此 boot 内 worker 已经结束，**再按 EXEC 不会自动重试**，
    需要冷启动。
- 不要把 EXEC 的 1.5s grace 当成普遍保证；它不访问 Fsys，也不保证 SD 一定就绪。
- 旧 wait_init 的 `INIT_ATTEMPTS`/`ROUNDS`/`LIGHT_CHECKS` 诊断仅对旧 build 有效；
  最终 build 成功时应为 attempts=1、rounds=0、light=0、early=0、mount=0。

## 7. `detail11` 很含糊，必须记录具体失败步骤

- `detail10` 是 get_mount_drives mask 无 A（但根因可能是盘符换字母）；
  `detail11` 是选中候选的 acquire 失败——可能是 get_drv 失败、设备名不符、
  fs_type 不符、state busy、ctx 不可读、PF 不符等，单看 11 根本无法定位。
- 最终版本在每道门记录 `ACQ_FAIL_STEP`：1 get_drv rc/null、2 drv 不可读、3 name
  读取、4 get_mutex<0(poison)、5 namelen、6 fs_type 读取、7 drive_allowed、
  8 state_ptr 读取、9 state_ptr null/不可读、10 state busy、11 ctx 指针读取、
  12 ctx null/不可读、13 PF 读取、14 PF mismatch（旧保留）、15 release 失败、
  16 preconditions、17 acquire maps load。另记录 select_fail_step、
  get_drv_rc、drv_ptr、mutex_id、fs_type、pf、name_len、state_word、ctx_ptr、
  lock_poisoned、扫描 mask/选中字母/PF。
- 最终成功前一次失败快照：`ACQ_FAIL_STEP=7`、drv_ptr=0x04af5f50、
  mutex=4、fs_type=0、pf=0、name_len=14 → 读对象名 `/dev/nflasha23`，
  才定位到动态盘符。以后先加细粒度诊断，不要只根据 detail 猜。
- init 失败时 `/tmp_bt` 可能尚未被 loader 挂载，因此没有
  `/tmp_bt/a7r3_persist_smoke_result.txt` 是正常的；需要读 RAM diag 或先只读
  检查 tmpfs/模块状态。marker 只有在 tmpfs 已是 tmpfs 时才能写。

## 8. R3 参考代码的坑

- R3 主仓 `main` 与持久入口分支不同；完整 loader/guide 在
  `origin/feat/persistent-entry-flash`（最新拉到 b0d9c6f，另有 main e378126 /
  v3.3、native-tab7-a1 66eb2a2 等更新）。
- 不能把 R3 的 vtable 偏移、文字 GOT 偏移、PID/offset、`pf='E'` 直接套到 A7R3A；
  项目里 A7R3A-specific 偏移来自 `build/exec-hook-re/FINDINGS.md`、
  `port-artifacts.json`、本机阅读。
- R3 的 loader 原本就**遍历所有 get_mount_drives 的已挂载盘符并优先找含
  `A7R3EXT\PLUGIN.SO` 的卡**（或在选中后按 mmc 识别）；我们移植时把它简化成固定
  A，正是后面所有失败的来源。R3 新提交主要是 2MiB mmap/CAS、PLT0 冷启动兼容、
  WBI 清零和安装器；不要以为看过 main 的旧代码就理解了它的持久逻辑。
- R3 的 PF 规则是 drv+0x0a 是 A-Z 就用，否则回退到盘符；不是固定 E。
- R3 的 loader 也只在 EXEC 后读 SD；但它没有主动 mount API。

## 9. 工具与操作环境

- **沙箱假阴性**：默认权限下 `Get-PnpDevice`/`Get-CimInstance`/
  `win_usb_driver.py status` 可能返回无设备/访问被拒；USB 读写要
  `sandbox_permissions:"danger-full-access"` 并确认结果。不要把权限拒绝当没插相机。
- host 驱动被绑定成 libusb-win32（`0d99`/`0336`）时，Windows 普通 MSC 会报
  “请检查所连接的设备”；这不是相机坏。要恢复原生需管理员 PowerShell:
  `python -u host\win_usb_driver.py restore`（普通权限会 PermissionError）。
- `run_armed_smoke.py` 当前只允许空 fixture / no-STATE rc5 测试；**有有效 SD 时
  不要运行它当烟测**，会进入完整 STATE/FL4/dlopen 流程。真实设备操作前看脚本警告。
- `readonly_cmd.py` 每次查询会切 Service Mode/可能让 SD 可用；注意它的观察者效应。
- PowerShell 重定向日志常是 UTF-16LE；解析用 Python decode 或 Get-Content -Encoding
  utf8，不要直接按字节猜。
- `/proc/<pid>/mem` 读取要先从当前 boot maps 取 DSO base，用 dd/xxd；busybox 没有
  head/xxd -e 等选项，用 `tail`/PowerShell 侧解析。symbol offset 对 pin，可查
  `build/persist-loader/port-artifacts.json`。
- git commit 在默认沙箱可能因 `.git/index.lock` Permission denied 失败；确认不是
  stale lock 后用完整权限提交，不要重置他人改动。
- 测试/构建产物在未跟踪的 `build/`，不要提交；需要保留的旧 pin/备份放
  `build/persist-loader/pin-.../`。

## 10. 安全与状态机坑

- 禁止写 nflashaB0/B1/分区表；nflasha10 `/etc` 有备份，nflasha5 WBI 只用批准
  的官方 image_drop/只读确认，不能 raw 写全分区。
- 不要 `rmmod a7r3_fl4.ko`；只能用真正冷启动清 RAM。普通电源键可能是软重启。
- STATE 是粘性状态：写入 TRYING 后断电会拒绝下次（rc6）。最终 one-shot init
  失败发生在 STATE 写入前（通常 rc18），不会写 STATE；但一旦进入 load_fl4 后需要
  按原恢复流程检查 STATE=TRYING，别直接反复重试。**失败时先看 rc/marker，
  不要马上再次按 EXEC 或换 pin。**
- 非 mmc 候选的 get_drv/get_mutex/unlock 不是零接触：有 R3 依据且 host 测试确认
  无文件 I/O，但这是对旧“只查 A”规则的明确放宽；部署前应先让 reviewer 审核并
  记录用户授权。任何 unlock 返回异常要 poison 停止，不能继续扫描。
- 最终版仍会解析 `fsys.fsys_mount` 地址（历史实验遗留的 ops 表字段），但 ARM
  可执行路径不调用它；旧 wait_init/active_mount/early_probe 不在 ARM 符号里。
  审查时要看反汇编/符号，不要只看源码中还有函数。
- 双 SD 卡注意事项（尚未设备验证）：当前 `select_drive` 只选**第一个通过校验的
  mmc**，不会继续寻找“第二张真正含有效 PERSIST 的卡”。两张同时插入时，字母较小
  的卡若布局无效/STATE TRYING，会直接失败而不看另一张；两张都有效也只读第一张。
  目前可靠用法是只插一张，或两张放同版本完整布局。若要做双卡，应遍历所有 mmc
  并基于有效 manifest/STATE 选择，需新增测试/复核。

## 11. 速查诊断顺序（下次遇到失败照此做）

1. 先确认当前是不是新 boot：uptime 重置、PID、DSO maps base、当前 `/etc` pin；
   不要复用旧地址。
2. 确认有没有触发：`EXEC_STATE`、`EXEC_HIT`/count、`EXEC_HIT_CS`、
   `POST_EXEC_DELAY_MS`。
3. 读 `g_init_diag` 注意结构体大小/偏移随版本变化（最终版 160B，
   `g_exec_diag+0x42814`, `g_init_diag+0x42848`，但以 port-artifacts 为准）：
   attempts、init_elapsed_ms、last_detail、select_fail_step、acquire_fail_step、
   scan_mask、selected_letter/pf、acquire_* snapshot、mount_*。
4. 读 `/proc/modules`、`/tmp_bt`、`addon.log`、maps 数确认是否到 FL4/dlopen；
   没 marker 先判断是不是 tmpfs 没挂。
5. 需要读 drive-info 时：从当前 fsys base + g_fsys 找 published pointers，
   读取对象 `+0x954` 名称、`+0x920` fs_type、`+0x00a` PF、`+0x135c` state_ptr、
   `+0x250` ctx；对象可能动态变化，快照才是关键。
6. 如果还是 fails：先做最小无 Fsys 的干净基线（回滚），再改代码；每次只引入
   一个假设并记录可观察结果。

## 12. 成功验收清单

- [x] 无 USB 真冷启动，用户实际按中“认证标识” EXEC 一次
- [x] `EXEC_HIT=1`、`EXEC_HIT_COUNT=1`
- [x] `POST_EXEC_DELAY_MS=1500`，`INIT_ATTEMPTS=1`，失败/mount/light/early 均不活跃
- [x] 扫描 `SCAN_MASK=3`，A 的 nflash 被解锁跳过，选中 `SELECTED_LETTER=66 (B)`、
      `SELECTED_PF=68 (D)`，`ACQ_FS_TYPE=3`
- [x] `ARMED_RC=0`，`FL4_STEP=8`, `FL4_AUX=1`, `TMPFS_STEP=6`
- [x] `SDK_INSTALL_COMPLETE`, `SDK_LUT_READY=0x10000`, addon maps 7
- [x] **用户肉眼确认扩展菜单出现**（不能只凭日志）
- [x] 679 tests OK、独立 review 通过、最终源码/文档 commit `cefbad7`
- 未验：长期多次冷启动稳定性、不同卡/双卡、不同盘符顺序、所有机型（只 A7R3A fw1.00）

## 13. 常见误读 / 以后不要再写进结论的话

- “A7R3A 无 USB 时不会挂载 SD” — 错；用户无 loader 时正常回放照片。
- “EXEC 没按中” — 最终失败时多次有 `EXEC_HIT=1`；EXEC 槽是认证标识 exec，
  不是独立物理键。
- “需要主动 Fsys_Mount” — 最终证明不需要；`ALREADYMOUNTED` 是错误实验方向。
- “detail11 就是 SD 未就绪” — 可能是候选选错（A→nflasha）、fs/PF mismatch、
  state busy、ctx 等。必须看 ACQ_FAIL_STEP。
- “R3 代码能直接拿来用” — R3 有自己机型偏移/分支；但它的动态盘符扫描/PF 规则
  值得照搬。
- “成功计时固定是 25 秒” — 这是本次成功样本的 `TOTAL_MS=25030`，不具有普适保证。
