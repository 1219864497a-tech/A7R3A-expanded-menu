# A7R3A 一键固化使用与安全指南

> 适用：Sony **ILCE-7RM3A（A7R3A）fw1.00**、Windows 10/11、Python 3.8+。
> 双击仓库根目录的 **`一键固化.cmd`**；它会自己申请管理员权限。
> 本流程可以反复运行：首次安装、同版本重跑、升级旧 loader、修复残缺状态都用同一个入口。

> **高风险警告：一键固化是持久化修改，不是普通插件注入。**
> 它会写入相机 `nflasha10` 的 `/etc`（loader 与 `ld.so.preload`）以及 SD 卡的
> `A7R3EXT\PERSIST`，改变相机启动链。刷写失败、断电、拔线、SD 卡异常、被其他程序占用
> 或误操作都可能导致相机无法启动、启动循环、功能异常或失去保修。脚本虽会先做
> `nflasha10` 全量备份并要求多次大写确认，但**不提供任何成功保证或数据/设备恢复保证**。
> 请完整阅读本指南、确认电源稳定、并自行承担风险后再继续。只想临时体验插件，请使用
> `一键注入.cmd`（纯 RAM，拔电池约 10 秒即恢复，不写 `/etc`）。

## 1. 准备清单

- 相机开机，用**数据线直连电脑**，相机 `MENU → 设置 → USB连接 = 大容量存储`。
- SD 卡可以插在**电脑读卡器**里，也可以**留在相机里**使用相机自己的原生大容量存储；
  后者要求 Windows 当前把相机认成 `USBSTOR` 并给出盘符（见下文“不拔 SD 卡”）。
- `prebuilt\oneclick-a7r3a-20261226\` 中要有本包三个已校验的二进制（见第 7 节），不要删除它们。
- 不要在压缩包里直接双击，先把整个包完整解压。

一键流程只操作这些位置：

| 位置 | 用途 |
|---|---|
| `/etc/A7R3PRE.SO` | 持久化 loader（核心文件） |
| `/etc/ld.so.preload` | 指向 `/etc/A7R3PRE.SO` 的一行入口 |
| `/etc/A7R3PRE.NEW`、`/etc/ld.so.preload.NEW`、`/etc/A7R3PRE.PREV` 等 | 升级/修复时的临时文件和上一版回滚备份，只有升级/残缺修复才会使用 |
| `/tmp_bt`（若相机上缺少这个空目录，会创建；随后挂为 16 MB RAM tmpfs） | 只放 RAM 上传的临时文件，断电即消失 |
| SD 卡 `A7R3EXT\PERSIST` | A/B 槽清单、插件、FL4；不碰 SD 其他文件 |

**绝对不会操作**：`nflashB0`、`nflashB1`、`nflasha5`、分区表、`/usr`、`/setting`，也不会调用 `erase`、`format`、`mount B..Z`。

## 2. 首次固化（高风险，请先确认）

1. 双击 **`一键固化.cmd`**。
2. 看风险提示，输入大写 **`AGREE`**。
3. 脚本先检查 SD：空卡会写槽 A `seq=1`，写前再输入一次大写 **`YES`**。
4. 自动绑定相机 USB 驱动 → 只读检查 `/etc` → 把 `/tmp_bt` 确认为 RAM tmpfs。
5. 对全新相机，自动只读全量备份 `/dev/nflasha10`（约 **10–60 分钟**，请保持 USB 连接、不要断电/拔卡）。
   备份保存在 `build\oneclick-backup-<日期-时间>\`；建议复制一份到别的磁盘。
6. 备份完成后输入大写 **`YES`**，才会真正写 `/etc`。
7. 看到 `一键固化成功` 后：
   1. 关闭相机并拔掉 USB（SD 卡若在读卡器，把它插回相机；一直留在相机里则不用）。
   2. **拔相机电池，等 10 秒再装回**（彻底冷启动，不要只按开机键/软重启）。
   3. 开机时先不要接 USB。默认自动触发版 loader 在约 5 秒后开始等待 SD/Fsys 就绪，
      约每 1 秒重试一次，最长 300 秒；**不需要原厂「认证标识」入口**（国行菜单没有这一项）。
      成功初始化后加载 FL4 和扩展插件，失败或超时会安全停止。
   4. 等最多约 5 分钟，按 `MENU`；出现第 7 类 **`拓展菜单`** 即成功。不要因 30 秒没出来就反复拔电池。
8. 以后每次冷启动都会自动尝试加载（最长 5 分钟）；若想临时停用，按第 5 节恢复原厂启动或使用 SD `DISABLE`。

### 不拔 SD 卡：让脚本使用相机原生大容量存储的盘符

2026-12-26 在本机相机上实测：Windows 原生驱动将相机认成 `USBSTOR / USB Mass Storage Device`
时，相机内的 SD 卡会直接得到盘符。本机相机同时出现多个可移动盘（SD 为 `F:`，另有 `I:`、`J:`
等相机自带卷）。脚本现在会：

- 枚举所有可移动盘，优先选择**唯一一个已有 `A7R3EXT\PERSIST` 的卷**，因此正常双击
  `一键固化.cmd` 不需要 `--sd F:\` 或手输盘符；只有无法唯一判断时才询问；
- 仍按原规则写另一个槽（当前正常槽保持不动作回滚保险），`os.fsync()` 每个载荷后再继续；
- 需要写 `/etc` 时照旧临时绑定 libusb、完成后还原原生驱动。**只更新 SD 槽时**也可只准备 SD：

```powershell
python -u host\oneclick_persist_a7r3a.py --sd F:\ --skip-camera --yes
```

注意相机提示“请检查所连接的设备”或 Windows 看不到盘符，通常是相机 USB 还被 `libusb-win32`
占用（`0D99 / libusb0`），不是卡坏了；先在管理员 PowerShell 还原原生驱动。SD 卡留在相机内时
不要在脚本刚写完 SD 就拔线，等所有写入返回并让系统刷新后，再关闭相机、拔掉 USB，拔电池 10 秒
冷启动验证新槽。本机实测本次只写了 `F:\A7R3EXT\PERSIST` 的 B 槽 `seq=6`，A 槽和 `STATE.BIN`
原内容（仍指向 A 槽 `seq=5`）未改；用户随后拔电池冷启动成功，并确认相册左右滑动修复生效，
即不拔卡暂存的新槽已被 loader 校验启用。

## 3. 重复固化：再次运行会发生什么

直接再双击 `一键固化.cmd` 即可，**不需要先卸载**。

### 相机 `/etc` 的判定

| 相机当前状态 | 脚本动作 | 是否写相机 |
|---|---|---|
| loader 就是本包版本，`ld.so.preload` 内容正确 | 同版本重跑：报告已安装并结束 | **否**（不重复刷写、不做无谓等待） |
| `/etc/A7R3PRE.SO` 和 `/etc/ld.so.preload` 都不存在 | 首次安装 | 是：先全量备份，再传 RAM、校验、原子改名 |
| 已有旧版/其他版本的 A7R3A loader（路径还是 `/etc/A7R3PRE.SO`） | 升级：旧 DSO 先另存为 `/etc/A7R3PRE.PREV`，再替换为目标版 | 是：先全量备份 |
| 目标 loader 正常，但 `ld.so.preload` 缺失/为空 | 修复入口：只把 preload 补好 | 是：先全量备份 |
| `ld.so.preload` 已指向本工具，但 loader 文件丢失 | 修复 loader：重新上传、校验、替换 | 是：先全量备份 |
| `/etc/ld.so.preload` 内容不是本工具的路径，或含其他内容 | **拒绝**；不改任何 `/etc` 文件 | 否 |
| `/etc/A7R3PRE.SO` 或 `/etc/ld.so.preload` 不是普通文件 | **拒绝** | 否 |

> 文件名 `/etc/A7R3PRE.SO` 是本工具保留的。即使旧内容是旧版/损坏版，也会先做完整的
> `nflasha10` 备份并另存 `.PREV`，再尝试修复；**不会**把未知内容当成普通文件直接覆盖。
> `ld.so.preload` 不同：它可能同时被其他组件使用，内容不认识时只拒绝，绝不覆盖。

### SD 卡的判定

- **空卡**：写槽 A `seq=1`。
- **同包重跑**：检测到已有有效槽与目标插件/FL4 完全一致 → 跳过写入。
- **已有 `STATE=OK` 但插件/FL4 不同**：保留当前正常槽和 `STATE.BIN` 不动，把新包写到**另一槽**，
  并把序号加一（例如 A 正常，则写 B 的更高 `seq`）。下次冷启动由 loader 验证新槽后才更新 STATE；
  旧槽保留作回滚保险。**升级后第一次冷启动务必等待、不要中途拔电池。**
- **新槽已暂存同包、还没冷启动验证**：识别为“待验证”，再次双击不会重复写第三份。
- **另一槽有未验证内容但和本次包不同**：拒绝；先冷启动让 loader 完成一次验证。
- **`STATE=TRYING`、STATE 损坏、清单/载荷校验失败、或有效旧槽没有 STATE 且内容不同**：
  一律停止并保护现场，不自动覆盖；保留完整备份并冷启动后重试，不要格式化整张卡。
- **存在 `DISABLE` 标记**：一键固化视为“用户要重新启用”，会仅删除该标记（这是写入 SD 的动作）。

### 升级/修复时怎么避免中途断电变砖

实际写相机前严格按这个顺序：

1. 先做挂载校验和 `/etc` 剩余空间**预检**：`/etc = /dev/nflasha10 vfat rw`、
   `/tmp_bt = tmpfs rw`；若 `busybox df` 可用就解析 Available 列。**A7R3A 的 BusyBox
   实际没有编译 `df` applet（返回 `df: applet not found`）**，此时跳过数值预检，不算失败。
   真正的空间保护是下面第 5～7 步：空间不足会让写 `.NEW`/`.PREV` 的 `cp` 失败并停止，
   **活动 DSO 和 preload 尚未被改名替换**。其他机器若 df 输出异常，原始输出保存到
   `build\oneclick-last-df.txt`。
2. 用独立进程做只读**全量 `nflasha10` 备份**（失败则完全停止）。
3. 写前再确认 `/proc/mounts`；若 df 可用且 Available 明确不足（约需 500 KB）就停止。
   `df: applet not found` 时继续走临时文件写入校验，不把“未知”当成“可用”或“不足”。
4. 把新 loader 上传到 **RAM** `/tmp_bt/A7R3PRE.UP`，校验 MD5；校验失败不写 `/etc`。
5. 旧 loader 先复制到 `/etc/A7R3PRE.PREV.NEW`，校验 MD5 后才改名成 `/etc/A7R3PRE.PREV`。
6. 新 loader 复制到 `/etc/A7R3PRE.NEW`，**再次校验 MD5**，然后才改名替换
   `/etc/A7R3PRE.SO`。**不直接覆盖正在使用的文件**；`.NEW` 和 `.PREV` 都不被 preload 引用。
7. 只有确实需要才更新 `/etc/ld.so.preload`：先写 `.NEW`、校验内容与字节数，再改名。
8. 每次关键写入后 `sync`；最后回读 `md5sum` 和 preload 内容，必须与目标完全一致才算成功。
9. 替换后校验失败会自动尝试用 `.PREV` 恢复旧 loader（首次安装没有旧版则回到空状态）。
10. 失败/状态变化/空间不足时不做后续写入；驱动在离开流程时总会尝试还给 Windows。

中途断电最多留下不被引用的 `.NEW`、`.PREV` 临时文件；下一次运行会先重新检查状态，再
覆盖我们自己的临时文件。**不要手动删除 `/etc/ld.so.preload` 之外的未知文件。**

## 4. 升级/更换插件包（高级用户）

2026-12-29 起，双击运行的默认包是 `prebuilt\oneclick-a7r3a-20261226\addon_lut.so`
（2,298,164 B，SHA-256 `FF9B864D…315FC1`），即当前最新构建：含精简 5 页菜单、
SA2、经典对焦包围、B门选项与触摸/遮罩修复。它不带原生 resource-id 的「认证标识 → 一键固化」改名钩子；**自动触发版
loader 不需要那个入口**。旧默认包 `addon_lut_zh_label.so`（2,132,592 B，`5c80f41a…`，按
原生 ID 改名 + 相册滑动手势修复）仍留在包内，可作回退或旧 EXEC/标签组合使用。
若要换一个已构建好的插件，
在管理员 PowerShell 中运行：

```powershell
cd <解压后的仓库目录>
python -u host\oneclick_persist_a7r3a.py --plugin build\你的新插件.so
```

- 新插件的 ELF 形状和大小会检查；默认包还会按固定 SHA-256 校验。
- **若使用旧 EXEC/标签版 loader 或旧回退包，不要随便退回到没有链式兼容的旧插件**：
  原生 TextSprite 钩子会替换 loader 的钩子，若旧插件自己直接调用原厂函数，标题会重新
  显示为 `认证标识`。旧 `addon_lut_zh_label.so` 已改为先调用前一个钩子，并在入口直接
  识别 `0x0204ECBA` 写入新标题。新默认 `addon_lut.so` 不带改名钩子（自动 loader
  不依赖它）。
- SD 的 A/B 更新规则见第 3 节：旧正常槽保持不动，新槽由下一次冷启动验证。
- **不要把它当成“回滚”用**：要回滚 loader 看下一节；要让旧插件重新生效，请保留旧 SD 槽/备份。

## 5. 回滚 / 卸载（出问题时先看这里）

所有恢复操作都**不会自动修改不认识的 preload 内容**；开始前仍会先做一次 `nflasha10` 全量备份。

### 5.1 恢复升级前的 loader（`--restore-prev`）

只对**成功执行过一次升级**的机器有效；升级时保存了 `/etc/A7R3PRE.PREV`。

在管理员 PowerShell 中运行：

```powershell
python -u host\oneclick_persist_a7r3a.py --restore-prev
```

它会把 `.PREV` 再复制成 `.NEW`、校验后改名回 `/etc/A7R3PRE.SO`，并确保 `ld.so.preload` 指向它。
成功后拔 USB、插回 SD，**拔电池 10 秒冷启动**验证。

### 5.2 完全卸载固化入口（`--uninstall`）

```powershell
python -u host\oneclick_persist_a7r3a.py --uninstall
```

只删除本工具在 `/etc` 的保留文件（`A7R3PRE.SO`、`ld.so.preload` 及其 `.NEW`/`.PREV` 临时文件）；
之后相机回到原厂启动方式。`ld.so.preload` 含有陌生内容时会拒绝；遇到这种情况不要强行删，
先保留完整备份并冷启动，确认原因后再处理。

### 5.3 其他情况

- 如果新 loader 后相机行为异常：先拔 USB 再拔电池冷启动；**能重新进入 Service Mode/USB 时**，
  优先用 `--restore-prev`，没有 `.PREV` 再用 `--uninstall`。
- 驱动还原失败（退出码 70）：在**管理员** PowerShell 运行
  `python -u host\win_usb_driver.py restore`。
- 完整 `nflasha10` 备份不是自动恢复工具；不要在没有确认恢复方案前用其他分区镜像工具乱刷。
- 回滚/卸载也会自动耗时备份 10–60 分钟，请保持供电和 USB 连接。

## 6. 常见问题

| 现象 | 处理 |
|---|---|
| 双击后提示找不到 Python | 安装 Python 3.11（`winget install Python.Python.3.11`）后重试 |
| 提示 `已停止：... ld.so.preload 含有未知内容` | 没有改文件；该文件可能装载了其他组件，先保留现场并按操作手册人工核对 |
| 提示 `备份后相机 /etc 状态发生变化` | 备份期间状态被其他操作改动，重新运行脚本让其重新检查 |
| 提示 `df: applet not found` | A7R3A 的 BusyBox 没编入 df applet，脚本已自动跳过数值检查，靠 `.NEW` 写入校验保护活动文件；不是错误，不需要处理 |
| 提示 `剩余空间不足` | 未写 `/etc`；备份并检查 nflasha10，不要擅自删系统文件 |
| SD 处于 `TRYING` / STATE 无效 | 不要格式化；保留完整备份，冷启动后重试，并确认旧槽内容与 STATE |
| 相机 USB 不识别 | 确认数据线、相机开机；相机驱动未绑/未还原时运行 `python -u host\win_usb_driver.py status`（管理员） |
| 提示 `0x054C:0x0336` 当前驱动为“无驱动”/ libusb 绑定失败 | 这是上一次失败后还原驱动的残留 Service Mode 节点。**拔掉 USB，关机并拔电池等 10 秒再装回**，开机让它回到正常大容量存储模式（`0x054C:0x0D99`），再重新双击一键固化；不要停在 0336 反复重试 |
| 提示 `pnputil 安装 libusb-win32 1.2.7.3 失败`，错误码 `0x800B0109`（`2148204809`） | 随包 `.cat` 是 libwdi 的自签名目录文件，需要它的签名证书在本机 **Root / TrustedPublisher**。新机器按提示用随包 Zadig 2.8 手动绑一次；本机已修复证书信任（`Get-AuthenticodeSignature host\win_driver\drv\libusb-win32-1.2.7.3\ILCE-7RM3A.cat` 应为 `Valid`） |
| 提示“驱动已绑定，但 libusb 打不开 … Access denied” | 绑好后第一次打开失败会被同进程的 libusb 上下文缓存；不是装错版本。脚本现在改为每次在一个**全新的 Python 子进程**里只读探测，最多等 30 秒；不要再在同一进程里重装或用旧脚本重试 |
| 相机在等待 Service Mode 时枚举成 `0x054C:0x0994`、流程卡住 | 这是相机休眠/充电 HID 节点，不是相机损坏；终止等待并还原临时驱动后，拔 USB、关机重新上电，再开一次相机后重试 |
| 想要详细日志 | 整个流程的控制台输出可复制保存；每次实际备份目录在 `build\oneclick-backup-*` |

只检查、不写 SD 也不改驱动：

```powershell
python -u host\oneclick_persist_a7r3a.py --dry-run --yes --sd E:\
```

只准备 SD、不接相机：加 `--skip-camera`。`--yes` 只适合你已读懂本指南后的自动化；普通用户
双击时请手动输入提示的 `AGREE`/`YES`。

## 7. 固定产物与校验值（防装错东西）

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `prebuilt\oneclick-a7r3a-20261226\addon_lut.so`（**默认**，2026-12-29 最新构建：触摸/遮罩修复 + 精简 5 页菜单 + SA2/经典包围对焦 + 34 个自定义快门音源支持） | 2,298,164 | `ff9b864d08cffc099b4a3fb2b761ec7f95deba3c0dd896bc5906b29700315fc1` |
| `prebuilt\oneclick-a7r3a-20261226\a7r3_fl4_r3a.ko`（ABI3 v2.4.4） | 34,652 | `a54701b4aeadfba4928a505a352e43718741ca1f2625ecaf10c5362d1de83978` |
| `prebuilt\oneclick-a7r3a-20261226\addon_lut_zh_label.so`（旧默认包，保留回退；按原生 ID 改名 + 相册手势修复） | 2,132,592 | `5c80f41a321cea40c6f06d6393f99cc8e935655eed8e6edf4b652ad9d6c8aaea` |
| `prebuilt\oneclick-a7r3a-20261226\a7r3_auto_preload_cn.so`（默认自动触发版 v2，国行菜单兼容，自动扩容 /tmp_bt） | 225,952 | `dd718a0eefb5e8feec99c1ee43ac68d7982fb24192fc09e1231988b4f9d50b14` |
| `prebuilt\oneclick-a7r3a-20261226\a7r3_persist_preload_worker_port_armed_smoke.so`（旧 EXEC/标签版，保留备用） | 228,652 | `31b2145a4e0ca22e4937767eca225dbdb58d0dfb27f007129c2f5eb10a6baecf` |

-- 默认自动版 v2 loader 的 MD5：`1a2a70722635c77edf064b3deaf2a7b1`（相机侧回读用）。
  旧 EXEC/标签版 loader 的 MD5：`7038141014f5e53e17db63472002158a`。
- 旧标签版插件保留在 `prebuilt\oneclick-a7r3a-20261226\addon_lut_zh_label.so`；旧组合不会显示新标题。
-- 默认 loader 以实机成功的最终 d6ed0491 动态盘符扫描源码（commit `cefbad7`）为基，
  把等待 `CertificationLogo` 的 EXEC 触发改成自动就绪轮询（5 秒初始等待、1 秒间隔、300 秒上限、
  成功后 1.5 秒 settle）；动态盘符扫描仍只接受 `/dev/mmc*` FAT `0x03`，锁中毒立即停，
  STATE/FL4/dlopen 路径不变。v2 还在暂存插件前检查 `/tmp_bt`：若蓝牙服务只挂了 1 MB tmpfs，
  会把已有 tmpfs 原地 remount 扩容到 16 MB（≥4 MB 的挂载不缩小）。构建/审计细节见 `docs/AUTO-LOADER-CN-20261227.md`。
  自动版**不依赖**「认证标识」，适合国行或其它没有该原厂菜单项的机型。
-- 旧的 EXEC/标签版 loader 仍以原文件名保留在包内，并为有该入口的机型留用；默认一键流程选自动版。
  它会在 `/proc/self/maps` 解析 `libObj.so` 并挂钩 `TextSprite::SetString(unsigned)` GOT 来改名；
  这条改名路径尚未在真实相机上验证。
-- 三个产物任一大小/SHA-256 不符：脚本在写 SD 或相机之前就停止。
-- 三个默认成品已放入 `prebuilt\oneclick-a7r3a-20261226\`；`SHA256SUMS.txt` 也列出
  同样的校验值。运行时备份目录会在 `build\oneclick-backup-*` 生成，不属于仓库内容；
  缺文件时脚本会明确报错停止。
- 参考：`docs\A7R3A-AUTOLOADER-DESIGN.md`（loader 设计）。本指南优先描述一键流程的当前行为。
