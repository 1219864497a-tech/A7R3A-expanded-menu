# A7R3A EXEC 触发加载 / USB 注入 / 更新回滚操作教程

适用目录：`D:\opencode\A7R3A-expanded-menu`。所有命令在 PowerShell 中、以该目录为当前目录运行。
当前相机不是出厂干净状态：nflasha10 `/etc` 和 nflasha5 的 WBI 快照头已经按批准改过，见文末。

## 0. 当前安装状态（2026-12-23 晚）

- `/etc/ld.so.preload`：内容 `/etc/A7R3PRE.SO\n`
- `/etc/A7R3PRE.SO`：**最终成功的 EXEC 触发 ARMED one-shot loader**，223,436 B，SHA-256
  `d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1`
  （冷启动只安装 `CertificationLogo` 的 RAM 钩子；按 EXEC 后纯等 1.5 秒，再只尝试一次
  初始化。会扫描所有已挂载盘符，只选择名称 `/dev/mmc*` 且 fs_type=3 的 SD；A: 在回放后
  可能是 `/dev/nflasha23`，会被解锁跳过，绝不读写非 mmc 设备。
  备份在 `build\persist-loader\pin-d6ed0491-drivescan-20261223\`）
- SD：`A7R3EXT\PERSIST` 有原 seq1 的 `SLOT_A.MF`、`PLUGIN_A.SO`、`FL4_A.KO`、`STATE.BIN=OK`，
  另有历史测试文件 `R1_WRITE.TXT`
- WBI 头（nflasha5）为零；真冷启动会重新执行 `/etc/ld.so.preload`
- 旧版固定查 A: 的失败原因已查明：**盘符会动态变化**，回放后 A: 可能是 nflash，SD 在其他
  已挂载字母（成功实测为 B:、PF='D'）。最终版已按 R3 方法扫描所有已挂载盘并按 `/dev/mmc*`
  识别 SD。未执行 EXEC 前，loader 不初始化 Fsys、不读 SD、不加载 FL4/addon、不改 STATE。
- **中断警告**：按 EXEC 后 loader 才可能写 `STATE=TRYING`；如果这次加载在完成前断电，
  下次按 EXEC 会被拒绝（`ARMED_RC=6`）。若粘性 TRYING，用 §5 恢复。

### 0.1 重新固化 / 从旧实验版升级到最终版

**当前相机已经是最终成功版 `d6ed0491…24d1`，日常不需要重装。** 只有在你主动回滚删除
`/etc/ld.so.preload` 和 `/etc/A7R3PRE.SO` 后想重新固化，或要在有完整备份的前提下升级
旧实验版时，才按这里做。涉及 nflasha10 写入，必须先有 nflasha10 备份并取得你的明确授权。

1. 确认本机存在最终 ARMED 构建（构建输出不被 git 跟踪，但备份应保留在
   `build\persist-loader\pin-d6ed0491-drivescan-20261223\`）：
   `build\persist-loader\a7r3_persist_preload_worker_port_armed_smoke.so`
   应为 223,436 B，SHA-256 `d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1`。
2. 接 USB，确认相机可进 Service Mode；先让已有 `/tmp_bt` 目录成为 RAM tmpfs（安装脚本拒绝
   非 tmpfs 暂存）：

```powershell
python -u build\readonly_cmd.py "/bin/busybox mkdir -p /tmp_bt; (/bin/busybox grep ' /tmp_bt ' /proc/mounts || /bin/busybox mount -t tmpfs -o size=16M tmpfs /tmp_bt); /bin/busybox grep ' /tmp_bt ' /proc/mounts" 20
```

3. 如果 `/etc` 两个入口文件都不存在（已完全回滚），运行**安装**脚本（它对缺失目标走创建
   路径，写入前校验旧目标不存在、读回 SHA/MD5）：

```powershell
python -u host\install_preload_a7r3a.py --confirm-nflasha10-preload-install
```

4. 如果当前还装着旧实验 pin，正确做法是先在相机上完成一次回滚，再按第 3 步安装最终版；
   `host\replace_preload_armed_a7r3a.py` 只识别它配置的旧 MD5（当前为中间版 `1cce…`），
   不会接受最终版或任意未知 pin，这是防误覆盖，不要改脚本绕过。用正确旧版升级时也需先让
   `/tmp_bt` 为 tmpfs，然后运行 `--confirm-nflasha10-armed-replace`，写后读回 SHA-256。
5. 升级/安装后必须**真正冷启动**（拔电池 ≥10 秒或经批准的 WBI 冷启动流程），确认
   `im.elf` 映射新 DSO、`EXEC_STATE=3 PATCHED`、`EXEC_HIT=0`、`init_diag` 全 0 且无
   FL4/tmpfs，再让用户按 EXEC。不要用热重启结果判断 preload 是否加载。

> 旧笔记中“回滚脚本因 pin 不符拒绝”的问题已处理：`install_preload_a7r3a.py` 现在 pin
> 已同步到最终版，`--rollback` 可在确认 `/tmp_bt` tmpfs 后使用；它仍只删两个 `/etc` 文件。
> 若脚本版本与机上 pin 不一致，它会安全拒绝，不要强删未知文件。

## 1. 日常使用

1. 插 SD，不接 USB 也可；正常装电池冷启动。
2. 等待相机进入正常界面（此时扩展菜单不会自动出现；这是预期的，loader 在等 EXEC）。
3. 打开 `MENU`，到 **设置第 7 页**找原生条目 **“认证标识” / CertificationLogo**。
   `DIS` 槽被 RAM 钩子改为返回 0，所以它应从不可用/隐藏变为可用。
4. **进入该项并按中央确认键执行（R3 的 EXEC 就是这个 `execProc` 虚拟动作，不是独立物理键）**。
5. 执行后 loader 先等 1.5 秒（不碰 Fsys），然后只尝试一次初始化和加载；成功时通常几秒内
   完成，按 `MENU` 看扩展菜单。**2026-12-23 已在无 USB 的冷启动中实机成功并亲眼确认菜单**：
   EXEC 19.71s 命中，`SCAN_MASK=3`，选中 B:/PF D，init 80ms，`ARMED_RC=0`，FL4 已加载，
   `SDK_INSTALL_COMPLETE`/`SDK_LUT_READY=0x10000`。详见
   `docs/PERSISTENCE-FEASIBILITY.md` §22.13。
6. 这是**一次性尝试**：若按 EXEC 时 SD 尚未就绪或校验失败，会返回 `ARMED_RC=18` 并停止，
   不会重试；下次需冷启动再按。若失败，保持相机开机并报告，不要反复按。

若等待/使用时异常，接 USB 后只读检查：

```powershell
python -u build\readonly_cmd.py "/bin/busybox cat /proc/uptime; /bin/busybox cat /tmp_bt/a7r3_persist_smoke_result.txt 2>&1; /bin/busybox grep a7r3 /proc/modules" 20
```

- `ARMED_RC=0` + 有 `a7r3_fl4`：加载成功；若菜单仍不见，是 UI 问题不是加载问题。
- `ARMED_RC=1`：SD `DISABLE` 生效，正常旁路。
- `ARMED_RC=6`：`STATE=TRYING` 粘性拒绝，见 §5。
- `ARMED_RC=0` 但 `fl4_step` 等非正常：按结果码诊断，不要重试同一 boot。

使用 `readonly_cmd.py` 会把相机切进 Service Mode，并可能让原本未就绪的 SD 变得可用，
因此它会污染“无需 USB”判断；诊断完请拔 USB / 退出服务模式再按 `MENU`。
新 EXEC 版的 RAM 诊断还可读 `g_exec_diag`：`EXEC_STATE=3` 表示已挂钩等待 EXEC，
`EXEC_HIT=1` 表示钩子确实被原生菜单项执行过。

## 2. 临时停用自动加载（SD DISABLE 旁路）

不用改 `/etc`。用读卡器把 SD 接到电脑，然后：

```powershell
$sd = 'X:\A7R3EXT\PERSIST'        # 改成你的 SD 盘符
python -B persist\persist_sd_layout.py disable --sd $sd
python -B persist\persist_sd_layout.py show --sd $sd
```

或者直接在 SD 的 `A7R3EXT\PERSIST\` 新建名为 `DISABLE` 的文件（1 字节也可以，非空不是必须）。

插回相机开机。loader 仍会加载进 im.elf 并只装 DIS/EXEC 钩子；等按 EXEC 进入策略后，
看到 DISABLE 返回 `ARMED_RC=1`（NOOP_DISABLED），**不加载 FL4、不加载 addon、不改 STATE**。
这是旧自动版实测过的策略旁路；EXEC 版下仍需按 EXEC 才会走到该旁路判断。

重新启用：

```powershell
python -B persist\persist_sd_layout.py enable --sd $sd
```

或直接删除 `DISABLE` 文件。再冷启动并按 EXEC 即可恢复自动加载。

旁路并不等于“完全停止进程”：`/etc/ld.so.preload` 仍会让新进程映射 ARMED DSO，但除
`im.elf` 外的进程会立即返回；im.elf 看到 DISABLE 后不加载插件/模块。若要完全移除持久入口，
见 §5.3 回滚。

## 3. 更新 SD 上的候选（正常更新）

更新只改 SD 卡；不用重新写 `/etc`、不用重刷 nflasha10。
**本教程的 payload 更新流程由 `persist_sd_layout.py` 与策略离线测试支持；实机已测的是
A 槽 manifest seq1→seq2→seq1 与 STATE 对应，全新 plugin/FL4 二进制的 B 槽切换未实机验收。
重要更新前请先在电脑备份整个 `A7R3EXT\PERSIST`。**

### 3.1 推荐：用 B 槽保留 A 槽

1. 相机正常关机，取出 SD，插到电脑。先备份：

```powershell
$sd = 'X:\A7R3EXT\PERSIST'
Copy-Item -Recurse $sd "$sd.backup-$(Get-Date -Format yyyyMMdd-HHmmss)"
python -B persist\persist_sd_layout.py show --sd $sd
```

`show` 会显示 A/B manifest 的 seq/digest 与 state。

2. 把新的 plugin/FL4 放到本地文件（例如 `build\addon_new.so`、`build\a7r3_fl4_new.ko`），
   写入另一个槽；**新槽的 seq 必须高于当前成功的槽**。例如当前成功槽 A seq=1，则写 B seq=2：

```powershell
python -B persist\persist_sd_layout.py install --sd $sd --slot B --seq 2 --plugin build\addon_new.so --fl4 build\a7r3_fl4_new.ko
python -B persist\persist_sd_layout.py show --sd $sd
```

`install` 先写 payload 再写 manifest；不要中途拔出卡。若 B 槽已有旧文件需要覆盖，先保留备份，
并按脚本提示决定是否加 `--force`。不改 `STATE.BIN`（它仍是 A 的成功状态）；loader 会看到
有效的更高 seq B，验证其 SHA/ELF 后再选择。

3. 安全弹出 SD，插回相机冷启动；进入设置第 7 页执行“认证标识”/CertificationLogo（EXEC），
   等加载完成后按 `MENU`。
4. 成功后 `STATE.BIN` 会记录新槽/新 digest/OK。可再读卡用 `show` 查看。

注意：若新插件在 grace/health 阶段失败，`STATE` 会留 TRYING，下次启动拒绝自动重试。
本设计不是“失败自动切回旧槽”：A/B 是更新/保留已知好副本用；有效载荷/失败状态的恢复见 §5。

### 3.2 仅更新同槽（实机走过的同类路径是只改 manifest seq，不是换 payload）

也可覆盖 A 槽但更不安全（没有旧槽可留）：保持旧的 manifest/payload 备份，使用更高 seq；
若中途失败，旧副本还在备份目录。**先备份，优先用 B 槽。**

## 4. 在 PC 上管理 SD 布局 / 看状态

```powershell
python -B persist\persist_sd_layout.py show --sd X:\A7R3EXT\PERSIST
python -B persist\persist_sd_layout.py disable --sd X:\A7R3EXT\PERSIST
python -B persist\persist_sd_layout.py enable  --sd X:\A7R3EXT\PERSIST
python -B persist\persist_sd_layout.py recover --sd X:\A7R3EXT\PERSIST
```

这些工具只改你指定的本地 SD 路径，不直接打开相机。`recover` 只在必要时删 `STATE.BIN`；
不要在相机已加载成功时随便删 STATE。

## 5. 失败恢复 / 回滚

### 5.1 清掉粘性 STATE（加载失败或中断后）

确认相机当前没有在加载（最好正常关机、拔 SD 用读卡器）：

```powershell
$sd = 'X:\A7R3EXT\PERSIST'
Copy-Item $sd\STATE.BIN "$sd\STATE.TRYING.bak" -ErrorAction SilentlyContinue
python -B persist\persist_sd_layout.py recover --sd $sd
```

如果没有 `recover` 可用，也可手工把 `STATE.BIN` 改名/移走保留证据。**不要删 manifest/payload。**
插回相机冷启动，再进入设置第 7 页执行“认证标识”/CertificationLogo（EXEC），会按有效槽重新尝试。

实机中曾出现 `ARMED_RC=6 (NOOP/REFUSE STATE_TRYING)`，确认后只删除 STATE，再由 ARMED loader
自动加载成功。这是已验证的恢复路径。

### 5.2 回滚到上一个可用版本

- 如果上一个好版本保留在另一槽（A 仍好，B 新失败），先清 STATE，再把 B manifest/文件移走，
  让 A 成为唯一有效槽，或安装一个**有效但 seq 较高**的旧版本 B；当前策略选最高有效 seq。
- 之前实机验证的回滚方式：把 `SLOT_A.MF` 从 seq2 写回原 seq1，并保持 payload 不变；
  重启并按 EXEC 后 `STATE_SEQ=1`、`STATE_OK` 且加载成功。若只是更换 manifest/payload 备份，
  恢复备份的 `SLOT*.MF`/`PLUGIN_*.SO`/`FL4_*.KO`，如 STATE 为 TRYING 先清 STATE，再开机并按 EXEC。
- 若新插件加载失败造成 TRYING，按 §5.1 清 STATE 后用备份恢复整个 PERSIST 目录。

### 5.3 完全移除持久自动入口（回滚 nflasha10）

如果希望回到“不自动加载”的原始状态（仍保留 SD 文件）：

通过 Service Mode 只读/命令删除 `/etc/ld.so.preload` 和 `/etc/A7R3PRE.SO`：

```text
/bin/busybox rm -f /etc/ld.so.preload /etc/A7R3PRE.SO
```

需要明确的写 Flash 授权；之前用户已批准过 staged 写入与回滚，本手册不自动执行。
nflasha10 有完整备份（`build\persist-backup\R1-20261222-1743\`），但**恢复整个备份是另一项
高风险写操作，没有实机验证过**。nflasha5 的 WBI 头已被官方 image_drop 清零，**没有全量
nflasha5 备份**，不要 raw 写 nflasha5；WBI 状态改动不是靠这个 nflasha10 备份恢复的。
删掉 /etc 两文件后 WBI 仍为零；需要时可用官方 image_drop 当前状态已无效。

## 6. USB 手动注入（备用路线；与自动加载互斥）

**手动注入用的 `r3a_inject.py` 是旧的纯 RAM 注入方式；在当前已安装 EXEC loader 的相机上，
不要同时按 EXEC，以免 FL4/addon 被双重安装。** 要用手动注入，请先按 §2 设置 SD
`DISABLE`，冷启动但**不要按 EXEC**；此时 loader 只等触发、不访问 SD。再接 USB 运行旧注入命令。
（本组合“持久 preload 存在 + DISABLE + USB 手动注入”没有在本次实机专门复测；
旧 V1.82 的手动注入本身以前已两轮实机通过。）

1. 退出 Service Mode / 拔 USB（如果刚诊断过），接 USB 让相机以正常驱动被识别。
2. 先手动加载内核模块（FL4 必须先在）：

```powershell
python -u host\r3a_inject.py --kmod build\a7r3_fl4_r3a.ko --force
```

3. 再加载 V1.82 addon，与以前测试相同的 gates：

```powershell
$env:A7R3A_GATES = 'grid,dcal,config,evdial'
python -u host\r3a_inject.py --so build\addon_lut.so --force
```

4. 成功标准：`/tmp_bt/addon.log` 有 `SDK_INSTALL_COMPLETE`、`SDK_LUT_READY=0x10000`、
   无 `SDK_FAULT`；正常界面按 `MENU` 出现扩展菜单。
5. 不要用 `r3a_inject.py --status` 读取大 addon.log（会超时/卡）。改用有界只读命令，例如：

```powershell
python -u build\readonly_cmd.py "/bin/busybox grep -a -E 'SDK_INSTALL_COMPLETE|SDK_LUT_READY=|SDK_FAULT' /tmp_bt/addon.log | /bin/busybox tail -n 8" 20
```

6. 手动注入是 RAM only，断电即清。恢复 EXEC 触发加载：删 SD 的 DISABLE，然后正常关机/开机，
   进设置第 7 页执行“认证标识”/CertificationLogo。

若 `r3a_inject.py` 提示驱动/型号/PID 不符，不要用 `--force` 硬来；先检查 USB 连接模式与
`host\win_usb_driver.py status`。当前驱动是 libusb-win32；不要同时运行自动加载诊断连接。

## 7. 当前已知限制（务必读）

- **最终版已在无 USB 冷启动下实机成功（2026-12-23）**：用户先正常回放 SD 照片，再按“认证标识”
  EXEC；`EXEC_HIT=1`、`SCAN_MASK=3`、选中 **B:/PF 'D'** 的 `/dev/mmc*` SD
  （A: 此时是 `/dev/nflasha23`，被解锁跳过）、`INIT_ATTEMPTS=1`、`INIT_MS=80`、
  `ARMED_RC=0`，随后 FL4+addon 加载，`SDK_INSTALL_COMPLETE`/`SDK_LUT_READY=0x10000`，
  用户亲眼确认扩展菜单出现。根因是盘符动态，不是“相机不挂载”，也不需要 `Fsys_Mount`。
- 成功版本的实际顺序：EXEC 命中后纯等 **1.5 秒**（不碰 Fsys），再只尝试一次 init；失败
  `ARMED_RC=18` 并停止，**不重试、不轮询**。该 boot 内 worker 已结束，失败后再按 EXEC
  不会重来，必须冷启动。时间样本约 25 秒（`TOTAL_MS=25030`，EXEC 在 19.71s 命中），
  不是固定保证。
- 更新测试只实机改了 `SLOT_A.MF` 的 seq/digest（payload 字节相同），完整 B 槽新 plugin/FL4
  自动切换未实机验收；更新前备份整个 PERSIST。
- 没有长期稳定性/硬断电耐久/异常负载验收；不能保证防死机。**双 SD 卡**也尚未实机验证：
  当前 `select_drive` 选遍历到第一个 `/dev/mmc*`+FAT03 的卡，不按“哪张卡有有效 PERSIST”
  挑选。两张卡同时插时，字母较小的卡若布局无效或 STATE=TRYING 会失败，不会改看另一张；
  两张都有效也只读第一张。可靠用法是先只插一张（或两张放同版本完整布局）。
- 持久入口涉及 nflasha10 `/etc` 写入与 nflasha5 WBI 头变更；勿动 nflashB0/B1 或分区表。
- 当前 `/etc/A7R3PRE.SO` 为最终成功 pin **d6ed0491…24d1**（223,436 B，md5 `f496f627…ab4d`）；
  旧实验 pin/备份保存在 `build\persist-loader\pin-*`，诊断日志在 `build\device_persist_*.log`；
  完整证据见 `docs\PERSISTENCE-FEASIBILITY.md` §22.13 与 `docs/PERSISTENCE-LESSONS-LEARNED.md`。
