# A7R3A 自动加载 / USB 注入 / 更新回滚操作教程

适用目录：`D:\opencode\A7R3A-expanded-menu`。所有命令在 PowerShell 中、以该目录为当前目录运行。
当前相机不是出厂干净状态：nflasha10 `/etc` 和 nflasha5 的 WBI 快照头已经按批准改过，见文末。

## 0. 当前安装状态（2026-12-22 晚）

- `/etc/ld.so.preload`：内容 `/etc/A7R3PRE.SO\n`
- `/etc/A7R3PRE.SO`：**实验版 ARMED loader**，154,092 B，SHA-256
  `9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206`
  （带 early get_drv 探测；上一稳定版 f5a2 的备份在
  `build\persist-loader\pin-f5a29b05-backup-20261222\`）
- SD：`A7R3EXT\PERSIST` 有原 seq1 的 `SLOT_A.MF`、`PLUGIN_A.SO`、`FL4_A.KO`、`STATE.BIN=OK`，
  另有历史测试文件 `R1_WRITE.TXT`
- WBI 头（nflasha5）为零；真冷启动会重新执行 `/etc/ld.so.preload`
- **耗时警告**：不同 boot 的 SD/Fsys 就绪时间实测约 13–160 秒，全流程约 20–165 秒。
  当前不能保证 10 秒内，也不要再依据“固定约 20 秒”判断失败。
- **中断警告**：如果 loader 已经写了 `STATE=TRYING` 却在完成前断电，下次会自动拒绝
  （`ARMED_RC=6`）。等足约 3 分钟；不要反复重启。若粘性 TRYING，用 §5 恢复。

## 1. 日常使用

1. 不接 USB 也可，正常装电池开机。
2. **至少等 3 分钟**；慢的 boot 到约 2 分 45 秒才完成。
3. 按 `MENU`，顶栏应出现扩展菜单。
4. 不保证每次速度一致。无 USB 启动的 A 盘就绪时间是变动的，目前没有办法安全压到 10 秒。
5. 不要在没有确认“已加载”前拔电池；也不要等一分钟没看到就重启。

若等待/使用时异常，接 USB 后只读检查：

```powershell
python -u build\readonly_cmd.py "/bin/busybox cat /proc/uptime; /bin/busybox cat /tmp_bt/a7r3_persist_smoke_result.txt 2>&1; /bin/busybox grep a7r3 /proc/modules" 20
```

- `ARMED_RC=0` + 有 `a7r3_fl4`：加载成功；若菜单仍不见，是 UI 问题不是加载问题。
- `ARMED_RC=1`：SD `DISABLE` 生效，正常旁路。
- `ARMED_RC=6`：`STATE=TRYING` 粘性拒绝，见 §5。
- `ARMED_RC=0` 但 `fl4_step` 等非正常：按结果码诊断，不要重试同一 boot。

使用 `readonly_cmd.py` 会把相机切进 Service Mode；诊断完请拔 USB / 退出服务模式再按 `MENU`。

## 2. 临时停用自动加载（SD DISABLE 旁路）

不用改 `/etc`。用读卡器把 SD 接到电脑，然后：

```powershell
$sd = 'X:\A7R3EXT\PERSIST'        # 改成你的 SD 盘符
python -B persist\persist_sd_layout.py disable --sd $sd
python -B persist\persist_sd_layout.py show --sd $sd
```

或者直接在 SD 的 `A7R3EXT\PERSIST\` 新建名为 `DISABLE` 的文件（1 字节也可以，非空不是必须）。

插回相机开机。loader 仍会加载进 im.elf 并挂 `/tmp_bt`，但策略看到 DISABLE 后返回
`ARMED_RC=1`（NOOP_DISABLED），**不加载 FL4、不加载 addon、不改 STATE**。此实测通过。

重新启用：

```powershell
python -B persist\persist_sd_layout.py enable --sd $sd
```

或直接删除 `DISABLE` 文件。再冷启动即可恢复自动加载（实测通过：清除后 marker `ARMED_RC=0`）。

旁路并不等于“完全停止进程”：`/etc/ld.so.preload` 仍会让新进程映射 ARMED DSO，但除
`im.elf` 外的进程会立即返回；im.elf 看到 DISABLE 后不加载插件/模块。若要完全移除持久入口，
见 §6 回滚。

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

3. 安全弹出 SD，插回相机开机。等待足够时间（实际可到约 3 分钟），按 `MENU`。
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
插回相机开机，会按有效槽重新尝试。

实机中曾出现 `ARMED_RC=6 (NOOP/REFUSE STATE_TRYING)`，确认后只删除 STATE，再由 ARMED loader
自动加载成功。这是已验证的恢复路径。

### 5.2 回滚到上一个可用版本

- 如果上一个好版本保留在另一槽（A 仍好，B 新失败），先清 STATE，再把 B manifest/文件移走，
  让 A 成为唯一有效槽，或安装一个**有效但 seq 较高**的旧版本 B；当前策略选最高有效 seq。
- 之前实机验证的回滚方式：把 `SLOT_A.MF` 从 seq2 写回原 seq1，并保持 payload 不变；
  重启后 `STATE_SEQ=1`、`STATE_OK` 且自动加载成功。若只是更换 manifest/payload 备份，
  恢复备份的 `SLOT*.MF`/`PLUGIN_*.SO`/`FL4_*.KO`，如 STATE 为 TRYING 先清 STATE，再开机。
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

**手动注入用的 `r3a_inject.py` 是旧的纯 RAM 注入方式；在当前已安装自动 loader 的相机上，
不要直接和自动加载同时用，以免 FL4/addon 被双重安装。** 要用手动注入，请先按 §2 设置 SD
`DISABLE`，冷启动使自动路径在 `ARMED_RC=1` no-op 结束后，再接 USB 运行旧注入命令。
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

6. 手动注入是 RAM only，断电即清。恢复自动加载：删 SD 的 DISABLE，然后正常关机/开机，
   等约 3 分钟。

若 `r3a_inject.py` 提示驱动/型号/PID 不符，不要用 `--force` 硬来；先检查 USB 连接模式与
`host\win_usb_driver.py status`。当前驱动是 libusb-win32；不要同时运行自动加载诊断连接。

## 7. 当前已知限制（务必读）

- 启动延迟不可稳定小于 10 秒；实测无 USB 等待 A 盘/Fsys 可达约 13–160 秒，全链路约
  20–165 秒。实验 early get_drv 一次25秒成功、一次160秒成功，尚不稳定。
- 两次没等够时间就看菜单会误判失败；确认状态以 `/tmp_bt/a7r3_persist_smoke_result.txt`
  与 addon.log 为准。
- 更新测试只实机改了 `SLOT_A.MF` 的 seq/digest（payload 字节相同），完整 B 槽新 plugin/FL4
  自动切换未实机验收；更新前备份整个 PERSIST。
- 没有长期稳定性/硬断电耐久/异常负载验收；不能保证防死机。
- 持久入口涉及 nflasha10 `/etc` 写入与 nflasha5 WBI 头变更；勿动 nflashB0/B1 或分区表。
- 当前 `/etc` 为实验早取盘版 pin9b4e（md5 d43c…）；其旧 f5a2 备份、各阶段日志均在
  `build\persist-loader\` 与 `build\device_persist_*.log`；设计与运行说明见
  `docs\A7R3A-AUTOLOADER-DESIGN.md` 与 `docs\AUTO-LOADER-CN-20261227.md`。
