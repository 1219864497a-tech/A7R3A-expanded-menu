# A7R3A “固化”可行性、风险与分阶段方案（2026-12-21 晚）

> 用户询问：能否把当前 V1.82 固化，同时支持后续更新、避免死机。
> 本文记录调研、实验与回滚。**nflasha10 `/etc` 曾在受控实验中新增两个 preload 文件，
> 发现无法进入 im.elf 后已立即删除；当前没有持久 preload。nflashB0/B1/分区表从未写。**
> 先读结论：可以做“持久入口 + SD 可更新载荷”的工程方向，但目前 **不能诚实地承诺
> 防死机**；在完整备份与离线 loader 评审完成前，不应把任何字节写入相机持久分区。

## 当前状态（2026-12-22 21:30，18 轮后；目标未完成，触发载体被证明不可行）

- **已实证**：nflasha10 全量双份备份；A盘 Fsys 契约（PF='E'、fs_type=0x03、ctx非空、
  fsfirst rc0=found/rc2=no-more）；SD mkdir/fwrite/fsync/cold-boot验证通过（含
  `R1_WRITE.TXT`、A槽三文件、STATE.BIN TRYING/OK 写入）；`init_module` 从 im.elf 成功
  加载 ABI3 FL4（关键修复：第三参数不能为 NULL）；`ARMED` loader 手动注入后可完成
  STATE TRYING→FL4 ABI3/STAT探针→dlopen/health→STATE OK，**ARMED_RC=0, FL4_STEP=8**。
  已离线补 `/tmp_bt` 自挂载 ensure（尚未实机验证）。
- **失败的关键一步**：受控写入 nflasha10 `/etc/A7R3PRE.SO`(unarmed)+`/etc/ld.so.preload`
  并 USB冷启动后，**新起的 shell 加载了 preload（7段映射），但 im.elf maps=0**。
  `/usr/bin/im.elf` 是普通 `-r-xr-xr-x` 且 AT_SECURE=0，mountinfo与shell相同；最合理解释是
  im.elf 在 /etc 可读前已经 exec，/etc/ld.so.preload 只对之后 exec 的进程生效。**R3 的
  preload→im.elf 路线在 A7R3A 不可行**。已立即 rm 两文件并 sync、确认不存在；无持久
  preload（仅当前旧 shell 可能保留 unarmed 映射）。nflasha10其它内容未有意改。
- **当前 RAM/SD**：最后一次 ARMED 全链路成功后，为 preload 实验冷启动过；实验后已回滚
  /etc，未再加载 FL4/addon；SD仍有有效 slot/manifests 与 STATE.BIN=OK（未清除），
  R1_WRITE.TXT测试文件仍在。下一次试任何东西前先冷启动。
- **结论（后被 R3 资料修正，见 §20）**：内存全链路已打通；前述 `/etc/ld.so.preload`
  未进入 im.elf 的原因不能直接定为“im.elf 早于 /etc”。R3 分支资料指出热启快照会跳过
  ld.so.preload；A7R3A 实测 nflasha5 头部为 `WBI1`、`/proc/ssboot/state=snapshot`，支持
  这一解释。目前仍无已验证的持久自动加载，下一步应调查**真正冷启动/清除热启快照**。
  **未动 nflashB0/B1、分区表、/usr、/setting；无 /etc preload 保留。**

## 1. 当前相机只读事实（本轮服务终端，无写入）

- `/proc/cmdline` 为 A7R3A 现有 Linux 启动；`/dev/nflasha10` 同时挂 `/tmp` 与 `/etc`，
  vfat rw sync；`/dev/nflasha7` 为 / ext2 ro；`/dev/nflasha15` 为 /usr ext2 ro；
  `/dev/nflasha3 /system` vfat rw；`/dev/nflasha2 /setting` vfat rw。
- `/etc/ld.so.preload` 不存在，`/etc/A7R3PRE.SO` 不存在 → 当前相机**没有已安装的
  preload 固化入口**。之前所有功能都是 RAM；测试后 addon 已卸载，FL4 仍 RAM。
- `/etc` 下目前只看到少量配置/数据文件（services、protocols、mtab 等），没有 R3
  persistent-entry 的文件。A7R3A 的 `/tmp`（除我们单独挂的 `/tmp_bt` tmpfs）和 `/etc`
  都是 nflasha10，**误把 `/tmp` 当 RAM 写也会写 Flash**。
- 当前工程 `host/`、`tools/` **没有** A7R3A nflasha10 全分区备份/写入口/恢复工具。
  `build/fw_r3a/` 只是 8 个只读提取的 `.so/.uxc`，不是分区或启动链镜像。

## 2. R3 persistent-entry 分支为何不能直接用

R3 `origin/feat/persistent-entry-flash`（`4e6c9ee`）的设计是“最小持久入口 + SD 插件”：
写 nflasha10 `/etc/A7R3PRE.SO`（约12.8 KB，ELF preload库）和 16字节
`/etc/ld.so.preload` 指向它；构造器只在进程名 `im.elf` 且 `/etc/a7r3_off` 不存在时启动
轮询，等待 `viewUnified2.so` 基址后改 CertificationLogo 两个 vtable 槽，新线程读 SD
`A7R3EXT\PLUGIN.SO` 再 `dlopen`。后续更新只换 SD 文件（loader 自身不常改）。

**可借鉴**：触发只做短操作、从 `/dev/mmc*` 读、限制大小、ELF32 ET_DYN/EM_ARM 检查、
逐字节回读、失败不明装、按进程名只在 im.elf 动作、只读检查并 fail-closed。

**不能借用**：
- 该分支的目标是 **ILCE-7RM3 fw3.10**，不是 A7R3A fw1.00；loader 中 libInfraFsys /
  libInfraMediaCommon / libdl / viewUnified2 / CertificationLogo / FL4 偏移与结构全是
  R3 值，不能拷进 A7R3A。
- 它没有签名、固件哈希、版本兼容、回滚或单调防循环保护；只查 ELF 头，不能防“版本不兼容
  的合法 ELF”。`addon_quit` 只撤销钩子，不重置 loader 状态；更新需冷启动。
- `ld.so.preload` 会让**每个新动态进程**（包括 busybox、service shell）先加载该库；
  若库不兼容/崩溃，先失去的是恢复 shell。分支文档明确记录过这种重启风险。
- R3 的 `nf10_dump` 等工具没在 A7R3A 验证，可能本身 fault/reboot，不能直接运行。
- 分支没有 nflasha5/WBI 写入；WBI 头必须保持全零；普通热重启可能保留 RAM 造成“固化”
  假象，不等于冷启动成功。

## 3. A7R3A 其他持久化原语的证据

- nflasha15 `/usr`（ext2，默认 ro）：快门声项目文件中曾成功写盘并冷启动读回，但过程极
  危险（remount rw、压缩文件系统/块大小、busybox dd 会截断、sync 不足等已有失败记录）。
  这不是可用来承载 preload 的安全入口。
- nflasha2 `/setting` 的 Backup：只是设置属性，不是固件备份/代码入口。`bootin.elf`
  的官方 `LD_PRELOAD` 读 `/setting/mode/*`，但 bootin 运行时 /setting 未挂载，读不到
  标志（快门声研究已判死路）。而且改它也写 Flash。
- nflasha5 WBI：热启动快照，不是持久代码位置；清空/恢复规则未证。不要动。
- SD 卡：只证明 **A7R3A addon 已在运行时** 可读 `A7R3EXT\CONFIG.CFG` / LUT / 图片等；
  没有证据表明 A7R3A Boot ROM/updater 支持从 SD 自动执行代码。PlayMemories/App 自启动
  没有 A7R3A 支持证据。
- **结论**：目前没有任何“零 Flash 写入且全自动开机运行”的已验证路径。想固化必须承担
  写 nflasha10（或更危险分区）和启动链风险。

## 4. 建议的安全工程方案（尚未实施）

目标不是“整个 boot 自动跑一堆未知功能”，而是 **极小、可旁路的持久入口**：

1. **持久层**只放一个最小 preload loader（以及指向它的 `/etc/ld.so.preload`）；不把
   V1.82 addon、FL4 或功能逻辑写进 Flash。功能、LUT 包、驱动探针和配置数据全部放 SD
   `A7R3EXT/`，以后更新只替换 SD 文件。
2. **只对 im.elf 生效**：构造器在加载前检查进程名/路径；非 im.elf 立即返回，绝不碰
   busybox/service shell。最好同时要求显式用户动作（按键/特定 USB 状态）触发；不建议
   无确认开机自动执行。
3. **默认关闭 + 显式 armed**：SD 上放一个 "禁用/安全模式" 标记（例如
   `A7R3EXT\NO_PLUGIN`）或缺插件/校验失败时 loader 纯 no-op；不能因文件损坏进入循环。
4. **版本/哈希/回滚**：loader 只接受与自身协议版本匹配的 SD 插件；校验 SHA-256/清单；
   失败拒绝并保留上版。A/B 两个 SD 载荷槽 + 已知好副本，更新后需重新冷启验证。
   当前 R3 loader 没有这些，需要重新写。
5. **冷启动才重载**：不在本次 im.elf 热重载；每次更新靠冷启动生效。保留“R”键/电源
   键/长按等用户可阻止路径（若按键早于 loader 不可行，就至少保留 SD 删除/改名旁路）。
6. **可恢复**：先完成 nflasha10 全量原始备份（两份离线）、读回 SHA-256 与设备端比对，
   并验证恢复路径（明确如何从已知备份写回）。A7R3A 没有官方固件包，不能把“拔电池”
   当作 Flash 回滚。

## 5. 下一步需要用户明确批准，分层进行（目前停在 R0）

- **R0（已做，只读）**：确认 `/etc/ld.so.preload` 不存在；nflasha10 挂载事实；没有现成
  A7R3A loader/备份。相机未改。
- **R1（只读、需摄像头连接；可先做）**：针对 A7R3A 重新实现/审查一个只读 `nflasha10`
  12MB 全量 dump 与文件级 `/etc` 清单，读前后哈希一致、离线保存两份；验证能否重建
  原始镜像（只读）。**这步不改 Flash**，但需要可信的 A7R3A reader；不能拿 R3 nf10_dump
  直接跑。
- **R2（仅离线/不写持久区）**：写一个最小 preload loader 的 A7R3A 版本；用 A7R3A
  glibc/头文件交叉编译，静态证明非 im.elf 不动作；可在 RAM shell 的子进程用 `LD_PRELOAD`
  做无害测试。不把它放到 `/etc`。
- **R3（需要单独明确授权，写 nflasha10）**：先写**未激活**的 loader 文件并校验；再写
  `/etc/ld.so.preload` 激活；每次都按“回读+断电冷启动+可恢复”流程。任一异常即停；
  没有已验证恢复通道前不激活。
- **R4**：只有 R1–R3 都通过、用户再次确认风险，才把更新/旁路流程做成日常工具。

**当前不需要立即写相机**。之前只读侦察已经确认: 相机现在没有 preload/持久 loader；
状态仍是可恢复的 RAM 会话。要推进的话，最小下一步是 **只读完整备份 nflasha10**，而不是
直接写 `/etc/ld.so.preload`。任何 R3 写入（/usr remount、/setting、Backup、WBI）
不在本方案内，需另行证据与授权。

## 6. R1 离线备份工具与独立评审进展（2026-12-21 深夜）

- 已新增只读工具 `tools/nf10_backup_a7r3a.py`、freestanding helper `tools/nf10_dump.c`
  及 50 条离线测试；helper 离线 Zig 构建：**5648 B**，SHA-256
  `89777f5cb16257cede46d4e4c7b13bb7570c52544e6aa82ed53a75a114475420`，
  MD5 `65a6889728a1a164d798522ed080a439`；源码/ELF pin 校验。
- 静态/反汇编审计：仅 `exit/read/write/open/close/lseek`；open flags=0，设备
  `/dev/nflasha10`；write 全部 fd=1，≤513 字节；无 `.data/.bss`，一个只读段。
  `--backup` 只经 Senser Service Terminal（拒绝 MSC、不自动切模式/改绑驱动），
  `/tmp_bt` 必须是已存在 tmpfs；`--smoke-a7r3a` 只读块 0/3071、md5 before/after、
  finally 清理并检查 RC；`--verify` 严格校验 12MiB、3072 块 CRC/manifest/SHA256SUMS；
  `--restore-plan` 只打印 NOT EXECUTED，**无相机恢复写入实现**。
- 离线测试：**353 tests OK**（新增50）；独立 review 第一轮提两项 P1（Senser-only 身份门、
  用真实 terminal_shell 输出验证协议＋smoke），修复后复核结论
  “**可交用户批准只读 smoke，之后才全量**”。（reviewer 曾据过滤日志误以为 /tmp_bt
  未挂载；主代理随后以只读 `grep ' /tmp_bt ' /proc/mounts` 确认当前确有
  `none /tmp_bt tmpfs rw,size=16384k`，目录存在且可写。）
- **R1 尚未执行**：未上传 helper、未读取 nflasha10 到主机、未做任何 Flash 写入。
  下一步需用户批准：先运行 `--smoke-a7r3a --confirm-a7r3a`（只读首末块，最坏风险是
  helper 首次在 A7R3A 上运行触发 RAM 丢失/相机重启，**不写 Flash**）；通过后再单独批准
  `--backup NEW_DIR --confirm-a7r3a`（约 3072 次终端往返，耗时较长、无续传）并把两份副本
  复制到独立介质。之后仍需 **恢复写入通道**与 A7R3A 专用 loader 的离线实现/评审，
  当前都没有实现，不能宣称“已可固化”。

## 7. R2 前置研究：A7R3A 专用 loader 的可行原语与缺口

在等待用户批准 R1 smoke 期间只读检查了当前 V1.82 源码与 R3 preload loader 构建：

- R3 的 preload 产物是 freestanding ARMv7 `.so`（`--target=arm-linux-gnueabi -nostdlib
  -shared -fPIC -fno-builtin`，无 libc），构造函数只用直接 syscall 读取
  `/proc/self/comm`、`/proc/self/maps`、`/proc/mounts`，只对 im.elf 起 worker。
  说明“小 preload 库”本身在技术上可做，不需要链接大 addon。
- 当前 A7R3A V1.82 已有可复用的 A7R3A 事实：
  - `a7r3_comm_is_im()` 及 `a7r3_sys.c` 的直接 syscall/定时/自读 maps；
  - `a7r3_lut.c` 中已实机验证的 SD `libInfraFsys` / `libInfraMediaCommon` API 偏移和
    PRFILE2/TNTFS 打开/读/关路径（A7R3A 的 GOT 解址，不是 R3 常量）；
  - 可以静态证明 loader 对非 im.elf 无行为（comm 检查 + 只读文件 + 不 hook 其它进程）。
- **仍缺、不能宣称已实现**：
  1. R3 用 `viewUnified2` 的 CertificationLogo vtable 槽把加载绑定到 EXEC 按键；
     这两个槽是 R3 偏移。A7R3A 的“用户明确触发、异常可取消” boot 事件未定位，
     不能直接换成开机延时自动 dlopen（会降低可恢复性）。
  2. R3 loader 只读 SD `PLUGIN.SO`；它依靠插件内 kmod 模块从 SD 自动读/校验/初始化
     FL4。当前 V1.82 的 FL4 是**主机侧 insmod** 后再 `--so`，addon 本身没有“从 SD
     自加载 A7R3A FL4”的已验证代码。固化入口必须补这一整段，或改变设计把 FL4
     持久化（更危险，不做）。没有这一步，loader 即使 dlopen 成功也不能让 LUT Detail
     工作（ABI3 FL4 必须先加载）。
  3. A7R3A 的 glibc `dlopen`/libdl 入口和重定位约束需要在离线产物上验证；R3 的
     libdl `+0xBC9` 不可照搬。
  4. 崩溃循环断路器：若坏的 SD 插件让 im.elf 一启动就崩，入口库本身仍每次被加载；
     必须有用户可操作的旁路（删 SD 插件、`/etc/a7r3_off` 等）并且不能依赖坏插件先
     运行。SD 旁路的读取发生在哪一阶段、是否能在插件前生效仍需实机/只读验证。
- 结论：目前只完成了 **备份工具 + 概念设计**；最小 loader 的 A7R3A 版本尚不能安全
  编写成可上机产物，尤其缺少无害触发和 A7R3A FL4 SD 自加载。继续推进的前提仍是先获准
  做只读 R1 smoke/备份；未获批准不做任何相机侧执行或 Flash 写入。

## 8. R1 只读 smoke 实机结果（2026-12-21 23:0x）与大备份暂停

- 用户先通过确认卡明确批准只读 smoke；实际执行：
  `python -B tools/nf10_backup_a7r3a.py --smoke-a7r3a --confirm-a7r3a`，**exit 0**；
  日志 `build/device_persist_smoke.log`、rc 文件 `build/device_persist_smoke.rc`。
- live device: `SonySenserDevice`（仅 Senser 门通过，未从 MSC 切换、未改驱动绑定）。
- `/dev/nflasha10`：`252:10`，`/proc/partitions` `12288` 1K-blocks（12MiB）；tmpfs 检查
  `/tmp_bt` 已是 `size=16384k`。helper 上传到 `/tmp_bt/nf10h_a7r3a`，md5 校验。
- 实读块 **0**：CRC32 `4cfaf0aa`，SHA-256
  `df7e6e28105a40715a34f8329134ccfb2696b4150e9f6f66010c14916b8cee6b`；
  块 **3071**：CRC32 `c71c0011`，SHA-256
  `ad7facb2586fc6e966c004d7d1d16b024f5805ff7cb47c7a85dabd8b48892ca7`。
- 设备 md5 read-before == read-after =
  `1be0def6207bbc0273ed9311d5ef9dae`；helper 清理 `rm rc=0`。
- 读后只读核对：`/tmp_bt` 仍 tmpfs；helper 不存在；`/etc/ld.so.preload` 与
  `/etc/A7R3PRE.SO` 都不存在；相机响应正常、`/proc/uptime` 连续（未重启）。
  **没有写 Flash、/etc、loader 或启动链。**
- 用户随后选择“**暂停，明天再跑**”，没有批准全量只读备份。R1 全量备份（3072 块，本地
  两份镜像）尚未执行；下一步需用户再次批准才继续，不能把 smoke 通过当作全量备份或固化
  完成。当前相机保持服务模式、原 RAM 状态（addon 已卸载，ABI3 FL4 仍在）；明天可继续
  先做全量备份。

## 9. R1 全量只读备份完成（2026-12-22 17:4x）

- 用户恢复：“继续吧，记得不要碰 nflashb0 和分区表避免变砖”。本次操作只打开
  `/dev/nflasha10`（252:10，12MiB）；**未 open/read/write nflashaB0、B1、分区表或任何
  其它块设备**。只读 helper 只读同一设备；未写相机任何 Flash。
- 执行 `tools/nf10_backup_a7r3a.py --backup build\\persist-backup\\R1-20261222-1743
  --confirm-a7r3a`，**exit 0**。日志 `build/device_persist_fullbackup.log`，rc 文件
  `build/device_persist_fullbackup.rc`。
- 设备 md5 读前==读后==拼装镜像 md5：
  `1be0def6207bbc0273ed9311d5ef9dae`；镜像 12,582,912 B = 3072×4096。
- 镜像 SHA-256：
  `e56aceaca72029ded167380e818e89c9d53ff31e78bc604b09c1cd43b2622ab7`
- 本地备份集 `build/persist-backup/R1-20261222-1743/`：
  `primary/`、`secondary/` 各有 `nflasha10.bin`、`manifest.json`（3072 block CRC）、
  `metadata.json`、`SHA256SUMS`；顶层 `backup.json` + `backup.json.sha256`。
  backup.json sha256 `4bf3e1e609aea79fd35ff0cbb33d87b7e09eaeb2436ebc6e9e8a386addb0d3b4`；
  manifest_sha256 `5b352ba4cc3bf88ec0654a4707baceb1dd563ed8c288fe82c7c511420b0dba59`；
  metadata_sha256 `84925e54ca85b7991df160c1c49b5b0573e189a75de62bc7cc91dd29de8db253`。
  对 primary/secondary 分别重跑 `--verify`，均 exit 0；两个 bin 的直接 SHA-256 一致。
- 成功后 helper 已从 `/tmp_bt` 清理（rc=0）。备份仍在本机工作区；**尚未复制到独立物理
  介质**，用户应另行保存两份离线副本并用上面的 SHA-256 锚定。
- 下一步仍需完成：A7R3A 专用恢复写入通道 + 无损回滚验证；A7R3A 专用最小 loader
  （无害触发、SD 自加载 FL4/addon、完整性和故障旁路）的离线实现与独立评审；之后再
  逐阶段明确授权 Flash 写入。**目前没有写入任何持久入口**（`/etc/ld.so.preload` 仍不
  存在，nflasha10 内容与刚备份的原像一致）。

## 10. 触发方式决策：完全自动 boot 与“用户触发”二选一（2026-12-22）

进一步只读检查 A7R3A 的 glibc/构建环境：

- `sysroot/` 有 A7R3A 的 `libc-2.11.2.so`、`libdl-2.11.2.so`、
  `libpthread-2.11.2.so`（符号/偏移已知：dlopen `0xBB1`、dlerror `0xDED`）；
  没有随仓库保留的 `ld.so`。**2026-12-22 已用只读 shell 直接核对相机**：实际有
  `/lib/ld-2.11.2.so`（101,736 B，`/lib/ld-linux.so.3` 符号链接）且
  `busybox grep -a -c '/etc/ld.so.preload' /lib/ld-2.11.2.so` = **1**，同时含
  `/etc/ld.so.cache`。这证明该加载器二进制包含 preload 文件名支持（仍未实机写入
  `/etc/ld.so.preload` 做激活验证）；证据 `build/device_persist_ldsoconfirm*.log`。
- R3 的 preload 库之所以较“可控”，关键不是构造函数本身，而是它只在用户按 EXEC 后
  才触发；A7R3A 还没有等价的已定位按键/vtable 入口（R3 的 CertificationLogo 槽不能
  套用）。如果改为 im.elf 构造器启动定时线程自动 `dlopen`，则坏插件可能每次启动
  都在 UI 就绪时引发重启循环；用户只能拔 SD/改名文件来旁路（如果启动仍能到读 SD
  阶段）。风险高于“按键后才加载”。
- 可行的折中：持久 preload 库在 im.elf 内只等待一个**主机写的 RAM 标记**
  （例如 `/tmp_bt/addon_persist_go`）后才执行 SD→FL4→addon；摄像头正常开机不加载
  重型插件。每次开机后仍需一次 USB/Service Terminal 小脚本写标记并挂载 tmpfs，
  不是全自动，但没有该标记时插件完全不会运行，便于救援，仍需重写 loader 的工具链
  与测试。
- 推荐先做折中（手动触发）并验证；完全自动开机加载暂不推荐。任何方案在用户明确
  同意 Flash 写入和通过独立评审前都不执行。
- **用户通过确认卡选择“目标是全自动开机加载”**。因此后续设计目标改为：im.elf
  启动后加载器自动从 SD 读 FL4/插件并加载；必须有 SD 旁路（删/改名插件、禁用标记
  优先于加载）、失败不重试/不死循环的持久安全状态、以及加载器自身只读不改分区的
  最小实现。手动 USB 标记方案只作为中间验证，不作为最终目标。

## 11. 全自动加载离线原型 + 独立评审（2026-12-22）

详细设计见 [A7R3A-AUTOLOADER-DESIGN.md](A7R3A-AUTOLOADER-DESIGN.md)，代码在 `persist/`，
测试在 `tests/test_persist_loader.py`。**全部为离线主机测试/编译，未连相机、未运行 ARM
产物、未上传、未写 Flash 或 `/etc`。**

- 已实现纯 C 的策略状态机 `persist_persist_policy`：DISABLE → drive gate → STATE 检查 →
  校验 SD A/B manifest/payload → 写 `STATE=TRYING` + 回读 → 重查 gate → FL4 加载回调 →
  重查 gate → dlopen 回调 → grace + health_check → 重查 gate → 写 `STATE=OK`。
  `TRYING`/无效 state 下次开机会在 risky 动作前被拒绝（粘性、不重试坏插件）；A/B 新槽
  比旧 good seq 高才选，新槽坏则保留旧 good（但已尝试坏版导致 TRYING 时不会自动回退）。
- 已实现 160B manifest、96B state 的严格编解码、SHA-256、ELF32 结构边界、只允许
  `/dev/mmc*` 的驱动 gate、必须由端口提供的 `drive_is_allowed`、`health_check`；
  离线 SD 布局工具（install/disable/enable/recover/show）不碰设备。
- freestanding preload 门禁骨架：仅 `/proc/self/comm` 为 `im.elf`；默认 gate-only，
  worker 仅是等待 + ENOSYS stub，**无 SD/Fsys/init_module/dlopen 端口实现**。
  Zig 构建 gate-only 4,932 B（sha 4982ea31…4c0e8）/ worker skeleton 6,536 B
  （sha e792810a…84e73）——只是静态 ELF 审计，未执行。
- 离线测试：新增 60 条（PersistLoader 测试），全仓 **413 tests OK**；模型覆盖坏 manifest、
  坏 SHA、截断、越界 phdr、禁用、`TRYING` 断电、同 boot 并发 attempt、grace+health、
  nflash/TNTFS/未确认 FAT 拒绝、A/B 与更新、seq 保护、长 DISABLE 等。host simulator
  只是 callback 假实现，**不是固件真实 Fs 读写/init_module/dlopen**。
- 独立评审两轮：第一轮提 P1（OK 语义、sim 不真实等待、attempt 非原子、安装保护、
  DISABLE 长度、设备白名单、ELF phdr 边界）；修复后复审结论：
  **通过，可做离线硬件端口实现，但绝不可上机**；未发现残余阻断级 P0/P1。保留 P2
  纯文档/CLI 小项。
- 仍是上机前硬缺口：真实 Fsys SD 读写/锁/fsync/掉电持久性、Fs_type 正面值未实证、
  `init_module(128)` 从 im.elf 加载 FL4 的权限/时序/ABI 探针、已有 FL4 时 EEXIST、
  `pthread_create` 在构造函数早期的可行性、`/etc/ld.so.preload` 是否被 A7R3A
  ld.so 读取、真实 `dlopen`/tmpfs staging、以及恢复通道。**当前不可上机、不可写 `/etc`，
  不可宣称已实现安全全自动加载。**

## 12. 硬件端口离线原型与安全评审（2026-12-22 晚）

- 新增 `persist/port/`：A7R3A Fsys 端口、ARM 自动加载 worker 原型、主机 fake 与
  `tests/test_persist_port.py`；全仓 **449 tests OK**（新增36端口测试）。默认编译两道门
  (`A7R3P_CONFIRMED_FAT_FS_TYPE`、`A7R3P_CTX_RESTORE_CONFIRMED`) 都关闭，静态确认不进入
  Fsys；DSO 98,764 B（sha 7b4cf63a…aa8b8），只有 weak `pthread_create` 一个导入。
- 第一轮独立评审发现并修掉四个 P0：
  1. 旧端口遍历全部挂载盘符；实际日志 `build/device_lut_path_check.log` 证明
     `get_mount_drives=0x3`、**B 是 nflash**（`SDK_LUT_SKIP_NFLASH=0x42`）。新端口只查
     `get_mount_drives()` bit0 并只对 **A 盘** get_drv/get_mutex/unlock，不回退 B..Z；
     A 被拒也不碰其它盘。**仍依赖既有 A=SD、B=nflash 的本机实测日志；首次探测先确认 A
     的名称/fs_type，若不符就停止**。
  2. `fopen()==NULL` 不区分不存在与 I/O 错 → 可能绕过 TRYING/DISABLE。新端口用 PRFILE
     fsfirst/fsnext 完整枚举判定存在；错误或不能区分的返回不再当 absent。该返回契约
     （0 found / 2 no-more / 其它 error）**仍是 A7R3A 未实测假设**，正路径保持关闭。
  3. 仅看 dlopen 句柄会假 OK：现在 dlopen 前在已确认 tmpfs 清 `addon_off/quit` 并独占建
     `/tmp_bt/addon_arm`，health 要求 `SDK_INSTALL_COMPLETE`、`SDK_LUT_ABI=0x3`、无
     `SDK_FAULT`；未就绪留下 TRYING。仍有“旧 addon.log 新鲜度” P1 未修（正路径前）。
  4. staging 跟随预置 symlink：现在先 unlink 固定 `/tmp_bt` 路径并以
     `O_CREAT|O_EXCL` 独占创建；普通 root 竞态未完全消灭（P1）。
- 独立复审：**P0-1/P0-4 关闭；P0-2 逻辑关闭但 PRFILE 契约未实测；P0-3 假 OK 关闭，日志新鲜度
  为 P1。允许进入“经用户明确批准、独立设计、仅对存储只读的 A 盘硬件探测”；仍不批准加载
  本 DSO、不写 SD/STATE、不 `init_module`、不 dlopen。**
- 只读探测应确认：A 的 name、`+0x920 fs_type` 精确值、`+0x0a` PF 字母（旧日志提示可能不是
  A，强制相等只会 fail-closed）、fsfirst/fsnext 存在/缺失/错误返回码、unlock_dev 返回约定、
  ctx 是否非空等。**ctx 恢复 NULL 是否伤其它线程不能拿活动相机实验**，门保持关闭。
- 仍未验证、不能靠只读探测消除：`init_module(128)` 从 im.elf/worker 调用权限与时序、
  `pthread_create`/dlopen 在旧 glibc 的可行性、PLUGIN 就绪日志新鲜度、`pf2_fsync/fwrite`
  返回/掉电持久性、30s grace 真实时长与 BSS ~3.27MiB 内存预算、无硬超时/回滚。**当前没有
  写任何持久区，也没有上传/执行此 ARM 端口原型。**

## 13. 只读 A 盘契约探针（2026-12-22 晚；已就绪，未运行）

- 新增 `persist/probe/`、`tests/test_persist_probe.py`、`tests/test_persist_dso_probe.py`；
  全仓 **513 tests OK**。两产物：
  - standalone `build/persist-loader/a7r3_fsys_probe.elf`：21,840 B，
    sha256 `0d1a11468ece061af8496e8c263d6a3eaece15348ba32003d92eca64eb6b837a`；
    在 Service Terminal 的 BusyBox 新进程 maps 中**不会有 libInfraFsys.so**，预期
    `MAPS_FSYS=ABSENT`/exit 3，0 次 Fsys 调用；只用来验证 fail-closed。验证通过的严格
    runner `persist/probe/run_terminal.py` 应先做精确最后 `/tmp_bt` 挂载=fstype tmpfs 检查。
  - in-process DSO `build/persist-loader/a7r3_fsys_probe.so`：20,528 B，
    sha256 `97eb2a912413bafb2785be1df45c348d206446c28e1d814ab05b4717c66135be`；
    是真正取得 A 盘契约所需。由单独的 `persist/probe/run_dso_probe.py` 经严格
    `--confirm-a7r3a-dso-probe`、Senser-only、单次底层 remote_dlopen 注入 im.elf。**未执行。**
- 探针只读约束（已审）：只查询 `get_mount_drives()` 的 bit0→仅对 `A:\` get_drv→
  读 name/fs_type/PF/ctx/state/find cache→必须 name `/dev/mmc*` 才 get_mutex→用已有
  fsfirst/fsnext 对 4 个字面 `A:` pattern 枚举（不 set_ctx）→解锁（拿到 id 的路径）后
  才写输出。不写 SD/Flash、不写 /etc、不加载 FL4/addon、不 init_module/dlopen。
  fsfirst 前会清 `drv+0x254`（仅 Fsys 内存缓存）；输出有 12 KiB 缓冲，拿到有效 mutex id
  的路径解锁后才写；**name非mmc/get_mutex<0 等无 id 失败仍可能持未解决锁并写错误报告**，
  只能冷启动恢复，不得重试。只读核查发现 im.elf fd1 指向 `/dev/console`（不是 Service
  Terminal），所以 **DSO 不再写 stdout**：它在解锁后先自行确认最后 `/tmp_bt` 挂载为
  tmpfs，再 unlink+O_CREAT|O_EXCL 写固定 `/tmp_bt/a7r3_fsys_probe_result.txt`（≤12 KiB，
  close 后不删除），runner 在 dlopen 后轮询读取该文件、保存 transcript 并 finally 清理；
  旧结果预清理失败则中止。standalone ELF 仍只写 stdout。DSO 无 dlclose，会留在 im.elf
  到冷启动；runner 另记 handle/maps/fd1 目标/清理结果，缺失 result 时会标 captured=False。
- 独立评审：探针源码“存储只读、仅 A 盘”通过；输出持锁 P1、runner tmpfs 校验 P1、runner
  main allow-list P0、DSO stdout 输出通道改为 tmpfs 结果文件均修并复审；**standalone ELF 与 DSO
  runner 可分别交用户明确批准单次运行**。仍未执行，用户尚未批准。任何失败不保证无残余锁/
  不重启；失败即停，需拔电池冷启动清 RAM，不自动重试。runner 的 captured 仅表示结果
  文件存在，不校验尾部 PROBE_RESULT，需人工查看原文。

## 14. 第一次 DSO 只读探针失败（2026-12-22 19:34）

- 用户批准“DSO 只读探针单次”，未批准 standalone。第一次调用在主机 PID gate 安全中止
  （`get_verified_im_pid` 仍按 R3 常规 PID=158；本机 A7R3A PID=155，未上传/未 dlopen）。
  修正 runner 使用 `force=True`（保留单pid+comm检查）后，实际获准的 DSO 注入：
  mmap/cacheflush 正常，但 remote dlopen helper 返回 **DL_RC_25**。脚本 finally 已清理
  tmpfs helper；无结果文件；`/proc/155/maps` 无 `addon_ram_3.so` 映射；相机仍活、同PID/uptime
  连续、旧 addon_ram/.ram_2 映射仍在、dmesg无新 fault。**没有写 SD/Flash/etc，没有加载 addon/FL4。**
- 离线诊断（高置信）：runner 直接用了 `deploy_ram` 的 **R3** 默认 libdl offsets
  `dlopen=0xBC9 / dlerror=0xE05`；A7R3A 已证实应为 `0xBB1 / 0xDED`（r3a_inject 调用前会
  覆盖）。因此 stub 进入 dlopen 函数体 +0x18，非合法入口 → 非 SIGTRAP 停止，helper 返回25。
  `alloc_base=0xe44c000` 在map空洞内未重叠；DSO ELF 为 A7R3A soft-float，无 NEEDED/undefined，
  只有 R_ARM_RELATIVE，未见静态加载障碍。不是构造器/FSys 返回值诊断成功的场景。
- **已停止重试**；错误入口被 helper 抑制后进程虽活，但同一 boot 的 im.elf/dynamic loader
  状态可能已被扰动。建议先冷启动（拔电池约10秒或用户批准后USB reboot）清RAM；不自动重试，
  需要用户重新明确批准“一次”修复版 DSO 探针。日志：
  `build/device_persist_probe_run*.log`、`build/persist-loader/a7r3_dso_probe_run_20261222T113405Z.log`、
  `build/device_persist_probe_*postmortem*.log`。
- 离线已修复 runner：显式 resolve A7R3A offsets 并 fail-closed 断言
  `{dlopen:0xBB1,dlerror:0xDED,svc:0x24F78}`，不再读 D 的R3默认；写出全部 addresses；
  新增回归测试（libdl_base=0x0405f000→dlopen=0x0405fbb1/dlerror=0x0405fded）；当前
  dso tests 23、probe 41、全仓 **515 OK**。DSO/ELF bytes未变（sha 97eb…35be /
  0d1a…837a）。**修复版尚未获准、也未再运行。**

### 14.1 冷启动后的第二次单次 DSO 探针：成功取得契约字段

- 用户批准“USB 冷启动后重试一次”。`/bin/busybox reboot -f` 后只读确认：uptime≈80s、PID
  仍155、/proc/modules 无 a7r3、旧 addon_ram 映射数0、无 `/etc/ld.so.preload`；`/tmp_bt`
  目录存在但未挂，随后 `mount -t tmpfs -o size=16M none /tmp_bt`（RAM）后运行修复版
  `run_dso_probe.py --confirm-a7r3a-dso-probe` 一次，**exit 0**，结果文件被读到1907 chars，
  dlopen handle=0x002788f0；finally 已清理 RAM helpers/result（无 dlclose，DSO 留到下次冷启动）。
  日志 `build/device_persist_probe_run3.log`、
  `build/persist-loader/a7r3_dso_probe_run_20261222T114204Z.log`。
- 本次真实结果（仅 A 盘；**未写 SD/Flash/etc、未加载 FL4/addon/init_module**）：
  - `MAPS_FSYS=PRESENT base=0x04725000`，`MOUNT_MASK=0x3`、`A_BIT0=1`、`OTHER_BITS=0x2`；
    探针仍只对 `get_drv("A:\\")` 调用，没有访问 B 的驱动。
  - `GET_DRV_RC=0 DRV=0x047d3d18`；name mmc前缀=1（9字节 `/dev/mmcb`），
    **`fs_type=0x03`**、`DRV_PF_CHAR='E'`、`CTX=0x0479a688 nonnull`、
    state_ptr=0x047a1878 可读 state_word=0x00010000（busy140=0）、find cache=0x45 可写。
  - `GET_MUTEX_RC=3`（id=3），`UNLOCK_RC=0`，恰一次解锁。
  - `fsfirst/fsnext` 对 4 个字面 `A:\...` pattern 的 FIRST_RC 全是 `0x80000086`
    （signed -2147483514），COUNT=0。这是因为 **真实路径前缀应为 E:\（PF='E'），A: 前缀
    不被接受**；因此此轮没有取得“存在/缺失/结束”的返回码语义，只是错误路径的原始证据。
    `PROBE_RESULT=COMPLETE ENUM=EXECUTED` 不表示枚举找到了文件，需按原始结果解读。
- 结论/后续：
  - 已实证 A 盘真实 `fs_type=0x03`、PF='E'、ctx非空、mutex id3/unlock0、name mmc、state不busy。
  - port 原先把 PF 必须等于 'A'、FAT 值哨兵默认拒绝，会 fail-closed 拒绝正路径；现在应改为
    A→PF 'E'、fs_type `0x03`（仍保持编译门直到复审），不能再拿 `!=0x10` 任意放行。
  - 还需一次**新的、明确批准**的探针（旧 DSO 仍映射，必须先冷启动）把目录 pattern 改成
    已证实的 `E:\...`，确认 fsfirst 0/非0/错误及文件存在/不存在语义；在此之前不得启用
    自动加载。此次成功后相机保持运行，没有后续写入。

### 14.2 用户批准并完成 E 前缀目录枚举探针（2026-12-22 19:49）

- 再次用 USB 冷启动（uptime≈56s、PID155、addon_ram映射0）；把已有 `/tmp_bt` 挂为16M tmpfs
  后运行新 pin DSO 一次，exit0。新 pin：DSO 20,612B sha
  `001329eab27bebb3b3c5c3cffed6f66a790678e01cacc799714d0f4032252870`；
  ELF21,920B sha `d1a109d85dd78398246fd4abb52fba61cdb5b281291c45fa20fd43b3162b6291`；
  probe tests43 + dso tests23 + full **518 OK**。日志 `build/device_persist_eprobe_run.log`、
  `build/persist-loader/a7r3_dso_probe_run_20261222T114907Z.log`。handle=0x002b7358。
- 这次以实测 PF='E' 的字面 `E:\...` pattern 枚举；只对 A:\ get_drv/get_mutex，PF 必须
  ==0x45('E') 才枚举，否则 fail-closed。得到明确契约：
  - **fsfirst 返回 0 = 找到**；fsnext 返回0=下一条，返回 **2 = 没有更多/匹配不到**。
    `E:\A7R3EXT\*` → FIRST_RC0，列 `CONFIG.CFG`(attr0x20)，next→2；
    `E:\A7R3EXT\CONFIG.CFG` 直接命中 rc0，next→2；
    `E:\A7R3EXT\PERSIST_ABSENT_*` rc2；`E:\A7R3EXT\PERSIST\*` rc2（目录当前不存在）。
  - `get_mutex`=3，`unlock`=0；fsfirst前清 find_info/drv+0x254 缓存有效。探针没有调用
    set_ctx，仍能枚举；仍只读、不写SD/Flash、不加载FL4/addon。result在解锁后写tmpfs被读回，
    清理成功；DSO仍留到下次冷启动。**结果证明目录不存在（PERSIST）而非 I/O 错。**
- 这关闭了 P0-2 中“PRFILE fsfirst/fsnext 返回码”的最大未知。**仍未验证写入语义**：
  pf2_fopen("w")/fwrite/fsync/fclose 返回值、短写/掉电持久性、mkdir 后创建 TMP 目录；这些
  必须有单独的、经用户批准的 SD 写入试验（不是写 Flash）。目前仍没启用正路径，也没写
任何持久区。ctx restore 的语义仍需证据；正路径门保持关闭。

## 15. 受控 SD-only 写测试成功（2026-12-22 20:03）

- 用户批准“冷启动后单次 SD 写测试”。先 USB 冷启动（uptime≈59s、旧 addon_ram映射0），
  `/tmp_bt` tmpfs 后运行 `run_sd_write_probe.py --confirm-a7r3a-sd-write-probe`：
  **exit0**。写 DSO 28,856 B sha `b28b8a2d4011542d3351187e0584f83252c3f85dae4ae3b7a13657906b8b79ba`；
  日志 `build/device_persist_sdwrite_run.log`、transcript/result `build/persist-loader/a7r3_sd_probe_*_write_*`。
  **只写SD的固定目录/测试文件；未写 Flash/B0/分区表，未加载 FL4/addon，未 init_module。**
- 门与实测：只 A get_drv("A:\\")→name mmc→PF0x45/fs0x03/ctx非空/state0x10000不busy；
  get_mutex=3；`set_ctx(ctx)` 1次（**不恢复**）。
  - `A7R3EXT` 原只有 CONFIG.CFG；`mkdir("E:\\A7R3EXT\\PERSIST")` rc0 → 目录枚举见 PERSIST attr0x10。
  - 目标 `R1_WRITE.TXT`（真8.3）先 exact fsfirst rc2 + 清单空 → 确认不存在；
    `fopen("w")` 非空；`fwrite(size=1,count=32)`×4 每次 ret32；`fsync` rc0；写端 `fclose` rc0；
    `fopen("r")` + fread 128 B + `fclose` 成功，`READBACK_MATCH=1`；内容 sha256
    `851988586af0ca04dc8294491062f58d28122fdcbc635f56a71ecd995fa810d5`（128B，固定 magic+ASCII）。
  - 写后 PERSIST 枚举1项 `R1_WRITE.TXT` attr0x20；`WRITE_RESULT=OK`、unlock rc0、
    `UNLOCK_OK=1`、`PROBE_RESULT=COMPLETE`。
- **尚未验证跨冷启动**：文件保留未删（刻意）；需要另一次用户批准冷启动后运行只读
  Verify DSO 或 E 探针确认它仍在且内容一致。同次 fsync/回读≠硬掉电保证；不能据此称
  “已实现安全固化”。set_ctx 后不恢复、DSO无dlclose留到冷启；SD测试文件仍在，
  失败/之后记得清理需另批准。当前目标路径现在已被测试目录占据；未来 STATE.BIN 安装会在
  同一 PERSIST 里新增，不覆盖 R1_WRITE.TXT。生产正路径仍未启用。

### 15.1 冷启动后只读核验：测试文件跨普通冷启动保留

- 用户批准再次 USB 冷启动及只读 Verify DSO。重启后确认 uptime≈60s、旧 addon_ram映射0；
  mount tmpfs 后运行 `run_sd_write_probe.py --verify-existing
  --confirm-a7r3a-sd-verify-probe`：**exit0**。Verify DSO 24,236B sha
  `bd58a39412b4212f740ac387b90d76940d1eb20e9951bc1262414fede2f5a6b7`；
  日志 `build/device_persist_sdverify_run.log`、本地 result/transcript。
- 冷启后仍：`E:\A7R3EXT\PERSIST\` 枚举到 `R1_WRITE.TXT` attr0x20；exact fsfirst rc0；
  fopen r 成功，fread 128B、fclose0；**READBACK_MATCH=1**，期望内容 sha
  `851988586af0ca04dc8294491062f58d28122fdcbc635f56a71ecd995fa810d5` 一致；
  `VERIFY_RESULT=OK`、unlock0、`UNLOCK_OK=1`、`PROBE_RESULT=COMPLETE`。
- 这证明 **普通冷启动路径后 SD 上固定测试文件仍在且内容一致**（不是硬掉电或拔卡瞬间的
  耐久性证明；fsync 语义只证此正常路径）。A盘字段/只A/no B/nflash/FL4/addon均未变。
- 仍未做：真正 `PERSIST\STATE.BIN` 96B 的创建/截断覆盖/掉电耐久性、删除/清理测试文件、
  ctx 恢复语义（本次 Verify 再次 set_ctx 不恢复，故冷启前需注意）、fsync 失败矩阵真实值。
  生产正路径仍应保持关闭；未写 Flash//etc。Verify DSO 仍留到下次冷启动。

## 16. ARMED 早期 no-op 烟测：最终成功（标记延迟出现）

- 用户批准“冷启动后单次 ARMED 早停烟测”。ARMED smoke DSO（118,328B，sha
  `bcd42bf279c587307656900e0ce27e89ca6ead434f20e16d5de33471869c9f15`；这是修复前构建，
  其 GOT pthread_create 实测已被解析为 Thumb 地址 0x040122f1）被单次 dlopen。运行日志
  `build/device_persist_armed_smoke_run.log`、`build/persist-loader/a7r3_armed_smoke_run_20261222T122725Z.log`。
  当期状态：SD `PERSIST` 仅 R1_WRITE.TXT，无 STATE/manifest → 应该 no-op。
- **runner 5 秒（20×0.25s）没看到 marker，先报 rc1；实际 worker 约 2 分钟才完成**、在
  uptime≈120s 时写出 `/tmp_bt/a7r3_persist_smoke_result.txt`。后来只读抓到：
  **`ARMED_RC=5`（A7R3P_RES_NOOP_NO_VALID_SLOT）**，文件11B，随后 goroutine 线程已退出
  (im.elf comm数1)，`Threads=177`，相机正常；未在运行窗口中重试。
- 运行中只读内存/文件旁证：`g_inited=1`、`worker_started=1`、`boot.attempt_started=1`；
  `selected=1`、fs type=3、PF=E、name `/dev/mmcb`、ctx非空；`fl4_verified/log_fresh/
  plugin_handle=0`。说明 worker 确实跑进 policy 并提前返回 no-op，没有 FL4 init_module/
  dlopen。`/proc/mounts` 只14行、1450B、最大行长169，**排除“mounts超过64KiB导致 marker
  writer检查失败”**；延迟是实际 init/boot 路径慢（原因未细查，可能 Fsys/调度等待），不是
  标记写入检查失败。
- **结论**：ARMED worker 在无有效 SD 布局下的早期安全 no-op 通过（最终结果 rc5）；无 SD
  STATE/manifest 写入证据（按策略该路径无写）。当前 ARMED DSO 仍映射到冷启。**仍需**：
  修 runner 的轮询上限（≥180s，当前 5s 会误报）；之后才可能在明确批准下布置有效 SD
  布局、测试真实 STATE 写入 + FL4 `init_module` + dlopen + health/OK、旁路和回滚。
  目前仍不能上机安装 `/etc/ld.so.preload` 或 nflasha10 loader。

## 17. 首次全链路 ARMED RAM 测试：FL4 自加载失败（2026-12-22 20:54）

- 用户把本地生成的三文件（SLOT_A.MF、PLUGIN_A.SO、FL4_A.KO）复制进 SD 的
  `A7R3EXT\PERSIST` 后，只读 E 探针确认目录有 R1_WRITE.TXT+FL4_A.KO+PLUGIN_A.SO+SLOT_A.MF。
  用户明确批准“冷启动后单次全链路 ARMED RAM 运行”；重新冷启动确认 uptime≈57、无DSo/FL4，
  挂 tmpfs 后运行 ARMED DSO（新 pin 420c39d6…b8959；安装包 plugin sha E793A3… 对应当前
  V1.82，FL4 sha B8DC94… 为 ABI3；manifest seq1 digest 3625e98d…）。
- 结果 marker 很快返回 **`ARMED_RC=10` = `A7R3P_RES_FAIL_FL4`**（runner 期望 rc5，因此 exit1，
  但 marker 确实读到12字节 `ARMED_RC=10`；这是真正加载阶段的失败，不是烟雾测试超时）。
  按“失败即停”未重试。运行日志 `build/device_persist_fullarmed_run.log`。
- 读后检查：相机仍活、uptime连续、pid155；`/proc/modules` **无 a7r3_fl4**；
  `/tmp_bt` 不再有 addon.log/addon_arm/staged plugin/smoke result（runner清理了RAM），
  说明流程在写 SD STATE 后、FL4 加载步骤返回失败，没有到 dlopen；**没有安装 addon**。
  `/proc/155/status` CapEff/CapPrm/CapBnd 全 ffffffff，shell同样全；modules_disabled=0；
  dmesg 只有 remote dlopen 的已知 prefetch breakpoint debug exception(0x10d22034)，
  没有 a7r3 模块报错/Unknown symbol/vermagic 行（init_module 可能返回错误码但内核未打印）。
- 按 policy 顺序，进入 FAIL_FL4 前已经写并回读了 SD 的 **96B `STATE.BIN=TRYING`**。因此这张 SD
  现在处于 TRYING 粘性拒绝状态：不先删除/修复 STATE，下一次 ARMED 会返回
  `REFUSE_STATE_TRYING(6)`，不会重试坏加载。必须冷启动清 RAM，并另行只读/恢复处理 SD state。
- 根因待定位：可能 `init_module` 原始 syscall返回错误/ABI加载流程其它检查失败，端口未保存
  `rc` 到可读状态；需给 `load_fl4`/init_module 加具体错误码 trace（或确认已知可工作的
  API/syscall），然后经用户重新批准才可再试。仍不能声称全链路或“安全固化”完成。

## 18. 修复 FL4 传参后：全链路 ARMED RAM 测试成功（2026-12-22 21:12）

- 根因（高置信）：原 `init_module(128)` 第三参数 `uargs=NULL`，Linux 3.0 load_module 的
  `strndup_user(NULL,...)` 返回 -EFAULT；所以 step4 失败、无 /proc/modules、无 dmesg。
  离线把第三参改为静态空字符串 `&fl4_args_empty`。
- 用户授权“直接帮我进行所有操作”。按授权直接：
  1. USB 冷启动，挂 /tmp_bt tmpfs；
  2. `run_sd_state_reset_probe.py --confirm-a7r3a-state-reset` rc0：A盘 PF E/fs03 gate 后
     `fsfirst STATE.BIN rc0`→`pf2_remove` rc0→fsfirst after rc2、`RESET_RESULT=OK`、
     `UNLOCK_OK=1`/COMPLETE。**仅删除 STATE.BIN**，其余 slot/plugin/FL4/R1_WRITE.TXT 保留。
     日志 `build/device_persist_state_reset_run.log`。
  3. 再冷启动，挂 tmpfs，运行修复版 ARMED DSO（**123,124B sha
     `07a5cfc3b536af75e64a8d6d6f2930d944b5e5ff518933761ac58858c2ee97a4`**）一次。
- **结果 `ARMED_RC=0`、`FL4_STEP=8`、`FL4_RC=0`、`FL4_AUX=1`**（runner 仍按旧 smoke 期望
  rc5 而 exit1，但 marker 文本是完整成功结果；没有自动重试）。日志
  `build/device_persist_fullarmed_retry2_run.log`。
  证明：policy 写 STATE TRYING→SD 的 FL4 经 raw init_module 成功加载→ABI3/STAT probe通过
  →addon dlopen/health/grace→写 STATE OK 并返回 0。
- 读后状态：`/proc/modules` 有 `a7r3_fl4`；`/proc/155/maps` 有 staged addon 7段；
  `/tmp_bt/addon.log` `SDK_INSTALL_MASK=0x7f`、`SDK_FULL_DEFAULT=1`、`SDK_LUT_ABI=0x3`、
  `SDK_LUT_READY=0x10000`、`SDK_INSTALL_COMPLETE`、无 SDK_FAULT；dmesg显示FL4 detail
  support=1/cs_support=1 armed=0。**addon正在运行，LUT进入ready**（未装grid/dcal/config/
  evdial/lutdetail gates，按 default full_features 只有基础LUT/手势等）。
- **重要前提**：本次全链路成功前，是 host 显式 `mount -t tmpfs -o size=16M none /tmp_bt`
  的。冷启动后 `/tmp_bt` 目录存在但默认**不会自动挂载**（多次实测）；若直接把本 ARMED DSO
  放进 `/etc/ld.so.preload` 而不先挂 `/tmp_bt`，策略会在写TRYING/加载FL4之后到 dlopen
  staging 时因 tmpfs 校验失败（FAIL_DLOPEN），不能“全自动”。因此在装持久入口前还必须给
  loader 加一个**只对已存在 `/tmp_bt` 目录的 RAM tmpfs 自动挂载/确认**函数（R3曾这样做），
  并重新编译/评审/测试；不能把本轮称为真正无人值守启动成功。
- **仍未安装持久入口**：当前成功是经 host remote_dlopen 手动注入 ARMED DSO（等价内核
  模块自加载），`/etc/ld.so.preload`还不存在；SD `STATE` 现在为 OK。真正“固化”的最后一步
  是把同一 ARMED DSO 写为 nflasha10 `/etc/A7R3PRE.SO` 并写 `/etc/ld.so.preload`，然后
  冷启动验证由系统自动加载。该步是 **写 nflasha10 Flash**，需要用户再次明确批准；
  已有完整备份；加载后若启动异常需冷启动/按备份回滚。未安装前所有成功仅RAM+SD。

### 18.1 为真正无人值守启动补 `/tmp_bt` 自挂载（离线实现，未上机）

- 发现：本次宿主手动挂了 `/tmp_bt`，而正常冷启动只有现存目录、无 tmpfs。若原样写
  `/etc/ld.so.preload`，会先写 STATE TRYING/load FL4 后在 staging 前 FAIL_DLOPEN 并粘 TRYING。
- 新 `a7r3p_a7r3a_ensure_tmp_bt(&dev)`：读 `/proc/mounts`；若最后 `/tmp_bt` 已是 tmpfs
  直接成功；否则仅当 lstat64 确认 `/tmp_bt` 是真实目录，调用 raw ARM EABI mount(21,
  "tmpfs","/tmp_bt","tmpfs",0,"size=16M")，再复核 mounts。不 mkdir/不写任何 Flash；有非tmpfs
  挂载/非目录/失败则 fail-closed。glue 在 init后、boot前调用，失败码
  `A7R3P_RES_FAIL_ENSURE_TMPFS=16`，**此时尚未进 policy，因此不写STATE、不 init_module/dlopen**。
  dev 增加 ensure_step/rc，marker可含 TMPFS_STEP/RC（失败且无 tmpfs 时 marker 无法写，用 BSS 可读）。
- 离线 fake tests已覆盖already tmpfs no mount、目录 mount args/成功、无目录/普通文件/已有
  ext4/mount失败/回读失败、ensure失败不写SD不init_module；全仓 **568 tests OK**。
  新 pin：ARMED debug `fdc64029cc0f33df8568895b881608c7aa7efcceb1beecbfe5f3bf5b1da6164e`
  (128,084B) / unarmed `d54416ca…5b145` (125,460B)。**尚未在相机运行/未验证真机 mount 路径**；
  也尚未进行 `nflasha10 /etc` 写入。下一步必须先批准/验证该 ensure（或直接受控安装后冷启动
  观察），仍需完整备份的前提下操作。

## 19. 尝试真实 `/etc/ld.so.preload`：能加载到新进程但不进入 im.elf；已回滚

- 用户批准分阶段安装：先装 unarmed preload，冷启动验证，再另行确认 ARMED 替换。使用
  `host/install_preload_a7r3a.py --confirm-nflasha10-preload-install`：
  - 确认 /etc 在 `/dev/nflasha10 vfat rw`、/tmp_bt tmpfs、两目标不存在；
  - 上传 unarmed DSO（125,460B sha d544…）到 RAM `/tmp_bt/A7R3PRE.SO`，md5回读一致，
    `busybox cp` 到 `/etc/A7R3PRE.SO`，再次 md5一致；
  - 写 /etc/ld.so.preload = `/etc/A7R3PRE.SO\n`，sync。
  日志 `build/device_persist_preload_install.log`。没有动 nflashB0/B1/分区表/usr。
- USB 冷启动后只读核查（`build/device_persist_preload_boot_check.log`、
  `device_persist_preload_visibility.log`）：相机启动正常、PID155、无 FL4、未挂 /tmp_bt；
  但 `/proc/155/maps` **没有任何 A7R3PRE.SO 映射**，而 `/proc/self/maps`（新起的 shell
  busybox，动态 ELF）有 7 段 A7R3PRE 映射。`/etc/ld.so.preload` 内容16字节
  `2f6574632f413752335052452e534f0a` 正确。
- 结论：A7R3A 上 `/etc/ld.so.preload` 对**之后 exec 的新动态进程**生效，但主 `im.elf`
  启动时 /etc 尚未挂载/尚未可读（或等价的启动顺序），所以预加载从未进入 im.elf。R3 的
  “preload 构造器只对 im.elf 生效”路径在 A7R3A 上不能照搬，即使确保文件正确。
- 已立即通过 Service Terminal `rm -f /etc/ld.so.preload /etc/A7R3PRE.SO` + sync 回滚，
  读回两者不存在（`build/device_persist_preload_rollback.log`）。当前没有持久 preload；
  仅在已运行的 shell 进程里可能残留 unarmed 映射，重启即清。nflasha10 留完整备份。
- **后续方向需更换触发载体**（不能用 `/etc/ld.so.preload` 进入 im.elf）：可能需要更早的
  启动挂载/加载点、另一个后续会以 `im.elf` comm 持续运行的进程、或把加载器集成到
  会在合适时点执行的常驻组件；未找到已验证可行方案。不能宣称已固化。SD 上当前
  `STATE=OK`+有效 slot 未动；下一次重试前仍要评估。

## 20. 参考 R3 固化分支：热启快照可能解释为何 preload 没进入 im.elf（2026-12-22 晚）

- 用户指出 `D:\opencode\elser3a\a7r3-ram-extension-menu` 有 R3 固化方式。**实际内容在
  未检出的远程分支 `origin/feat/persistent-entry-flash`**（main 只有支持 SD 手动 EXEC 的
  插件；固化入口代码在分支）。只读 `git show` 读取了：
  `docs/AGENT_PERSISTENT_ENTRY.md`、`src/loader/a7r3_flash_loader.c`、
  `tools/camera_dump/preload_write.py`；副本在 `build/r3-persistent-entry/`。
- R3 固化入口思路与我们相同：nflasha10 写 `/etc/A7R3PRE.SO`+`/etc/ld.so.preload`，其
  `A7R3_PRELOAD_MODE` **constructor 只在 comm=im.elf 时** 启一个 poller；poller等
  viewUnified2.so 装载，然后在**内存**中改 CertificationLogo vtable 的 DIS/EXEC 两槽，
  使按 EXEC 时 `a7r3_loader_trigger()` 从 SD 读 PLUGIN.SO /tmp_bt staging 并 dlopen。
  **它不是开机自动加载插件；需要用户开机后按 EXEC 手动触发**。R3 的 preload 只是把
  EXEC 按钮常驻化，SD 插件仍是可替换载荷。R3 文档明确“已运行 im.elf 不会加载 preload，
  只有冷启动后的新 im.elf 才会加载”。
- **关键 R3 文档**：`冷启动后 nflasha5 头部必须仍为全零（若被改成有效头部，热启动会跳过
  ld.so.preload，入口失效）`；README 硬规则同样要求不改 nflasha5 头部（目前全零）。
  R3 的 flash_mods 历史代码通过官方内核 `/proc/*/image_drop` 节点 `echo 1` 清 WBI，不直接
  raw写 nflasha5。
- **A7R3A 只读核查**（未写）：`/proc/cmdline` 有 `warm.mode=2 ... warm.resume_drop=0`
  `warm.boot_drop=0 ... wbi...`；`/proc/ssboot/state=snapshot`、`mode=optimize`、
  `resmode=normal`；`/proc/udm/upm_bootmode=NORM`；`/dev/nflasha5` 前64B 十六进制以
  `57424931` 开始（ASCII `WBI1`），md5 `0cdc21341d59406061b34b3cc8197fe5`。日志
  `build/device_persist_wbi_{probe,nodes,magic}.log`。这证明 A7R3A 目前存在**有效 WBI1
  热启快照**，我们之前使用的 `/bin/busybox reboot -f` 会热恢复旧 im.elf 内存（所以
  新的 shell 能加载新的 preload，而被快照恢复的 im.elf 没有），并非真正的 clean cold boot。
  **所以不能据此认定 /etc/ld.so.preload 在 A7R3A 无效；需要先安全失效热启快照再重测。**
- `/proc/image_drop` 在 A7R3A 未找到；`/proc/ssboot/region/remove` 等存在（write-only），
  但尚未确认官方失效接口/语义。**不能直接 raw写 nflasha5**（未备份且风险高）。下一步
  需只读研究 ssboot/官方 drop 接口并请用户明确批准（这是额外 Flash 状态更改）；目前
   无 /etc preload（已回滚）、无 FL4/addon 加载。

## 21. 突破：官方 image_drop→真冷启动→unarmed preload 成功进入 im.elf（2026-12-22 晚）

- 用户在确认卡明确批准“先 image_drop + 真冷启动验证”。只读发现 A7R3A 也有
  `/sys/power/image_mode=2`、`/sys/power/image_drop`（mode0644），与同族 R3/7M3 研究一致。
  `echo 1 > /sys/power/image_drop` 返回 `dropped wbi`，随后只读 nflasha5 前4B 从 `WBI1`
  (`57424931`)变为 `00000000`；前64B md5 从0cdc2134…变为 `3b5d3c7d207e37dceeedd301e35e2e58`。
  日志 `build/device_persist_image_drop.log`。**这是对 nflasha5 快照头的官方失效写**；没有
  raw写nflasha5，也没有nflasha5全量备份（恢复只能靠官方固件/不保证）。
- `/bin/busybox reboot -f` 后变成真冷启动：uptime重置、im.elf PID155→148（冷启动固定148）、
  `/proc/ssboot/state=idle`、nflasha5头保持全零、dmesg无 `liro resume (WBI)`/warmboot/
  resume of devices；无 FL4、无 /tmp_bt 挂载。系统正常进入 Service Mode。日志
  `build/device_persist_truecold_verify.log`。
- 用户此前已批准 unarmed preload 阶段。在该真冷启动后挂 /tmp_bt tmpfs、用
  `host/install_preload_a7r3a.py` 重新写 unarmed `/etc/A7R3PRE.SO`(sha d544…) +
  `/etc/ld.so.preload`（目标先前已回滚，读回md5一致）。再次 `/bin/busybox reboot -f`：
  uptime重置、`/proc/ssboot/state=idle`；**im.elf(pid148) `/proc/148/maps` 有7段
  `/etc/A7R3PRE.SO` 映射**（例如 04240000-0424f000 ---p 与 0424f000-04250000 rw-p）。
  **R3 式 preload 进入 im.elf 在 A7R3A 上终于实证成功**；unarmed DSO（A7R3P_PRELOAD_ARMED=0）
  对 im.elf 只会空跑 worker 返回，不执行 Fsys/SD/FL4/dlopen。当前 `/etc` preload 仍在、
  **尚未替换为 ARMED**。
- 下一步（需用户明确批准替换）：把 `/etc/A7R3PRE.SO` 原子替换为最新
  ARMED DSO pin `fdc64029…6164e`（128,084B，含 /tmp_bt 自挂载 ensure 及 FL4 trace），
  真冷启动验证自动 full-chain（无 host tmpfs 预挂）。此前 ARMED_RC=0 是手动注入+host挂载
  的版本 07a5…；ensure 版本尚未实机跑过。注意 R3 为安全只打 EXEC 的 vtable 钩子待按键；
  我们当前 ARMED DSO 是启动后约20s自动尝试，需先确认 SD `STATE=OK`（有效 A 槽）并按
  失败即停/粘性 TRYING 的原则测试；切勿在不清楚 WBI/快照条件下反复热重启。

## 22. **真冷启动自动全链路成功**（2026-12-22 21:52，持久 preload 已安装）

- 第一次把 ARMED 换入 `/etc/A7R3PRE.SO`（pin fdc640…）并真冷启动后：preload 进入 im.elf、
  worker_started=1，但固定20秒时 init 失败，BSS `g_smoke_last_rc=3`；ensure/boot均0，
  未写 SD/未 init_module。约330s后 libInfraFsys/libdl已被映射，说明 true-cold 启动早期库
  尚未就绪（热快照时早已加载，所以手动注入测试没有暴露此问题）。
- 离线修 readiness：每200ms只读 `/proc/self/maps`，等 libInfraFsys + libdl 两库已映射才
  调用 init；失败重试至总窗口约360s；超时仍 rc3，**不 ensure/不写 SD/不 init_module**。
  加 g_init_attempts/rounds/stage/flags 诊断。新 pin：
  ARMED **0f9c6476eb361bea823d56a9a42e5ae81d9f44c996c029248b845e8bbaea43ee**，130,776B；
  unarmed 8805650f…ba1008，128,120B；47 port tests / 全仓569 OK。
- 用户再次批准原子替换 `/etc/A7R3PRE.SO`（同文件系统 rename，不改 ld.so.preload）为
  ARMED pin0f9c，然后真冷启动（WBI仍零）。约90s时只读已看到：
  - `/proc/modules`：`a7r3_fl4` 已加载；
  - `/proc/mounts`：**`tmpfs /tmp_bt tmpfs`**——由 loader 的 ensure 自动挂载，host未挂；
  - im.elf PID149；随后读 `/tmp_bt/a7r3_persist_smoke_result.txt`：
    **`ARMED_RC=0`、`FL4_STEP=8`、`FL4_RC=0`、`FL4_AUX=1`、`TMPFS_STEP=6`、`TMPFS_RC=0`**；
  - `/tmp_bt` 有 staged addon、addon.log、addon_arm、addon_live；日志
    `SDK_INSTALL_MASK=0x7f`、`SDK_FULL_DEFAULT=1`、`SDK_LUT_ABI=0x3`、
    `SDK_LUT_READY=0x10000`、`SDK_INSTALL_COMPLETE`、无SDK_FAULT；
    `/proc/149/maps` 有7段 staged addon 映射。
- **结论：首次实现从断电/重启（在 WBI 已清零的前提下）完全无人值守的自动链路：
  /etc preload → im.elf worker → wait libs/init → 自动 mount tmpfs → 读 SD STATE/slot →
  STATE TRYING → SD FL4 init_module → dlopen addon → health → STATE OK。** host未 remote_dlopen，
  未手动挂tmpfs。`build/device_persist_armedv3_successcheck.log`等。
- 仍待测：此成功后的再次冷启动重复性（`/proc/ssboot/state`是否一直idle、WBI是否被系统
  重建）、SD DISABLE marker 停机旁路、A/B 更新/回滚实操、异常失败时不自动重试、
  R3式 EXEC触发比20s自动更安全（需不需移植另定）。**目前 nflasha10 `/etc` 保留已安装的
  ARMED preload；nflasha5 头为0（由批准 image_drop 改写）；nflashB0/B1/分区表/usr未写。**
  当前 addon/FL4 正运行于 RAM。

### 22.1 重复启动观察（2026-12-22 22:00）

- 第一次自动成功后的 uptime190 只读：`/proc/ssboot/state=idle`、nflasha5头仍全零、
  FL4/addon 仍活、LUT ready、`/etc/A7R3PRE.SO` md5=3113c88e…（0f9c pin）。
- 随后发出 `/bin/busybox reboot -f` 进行第二次自动启动验证。等约100s后 USB 为
  `054C:0994`（Sony USB Charger/HID），Service Terminal 不可用；用户看到**屏幕黑屏**并
  手动重启/电源循环。**这次 host `reboot -f` 后没按预期回到系统，原因未定**（可能为
  FL4/addon 在跑时的强制重启路径、相机进入关机/充电，或 loader 二次启动问题；不能用
  它作为成功重复证据）。没有在该黑屏状态做任何写操作；也没法从主机侧检查其内存。
- 用户手动重启后，uptime35 已见 a7r3_fl4 加载、/tmp_bt tmpfs由loader自挂载、PID149；
  等待到约70s再读：marker **ARMED_RC=0, FL4_STEP=8, FL4_RC=0, FL4_AUX=1,
  TMPFS_STEP=6, TMPFS_RC=0**；addon log INSTALL_MASK0x7f、LUT_ABI3、LUT_READY0x10000、
  INSTALL_COMPLETE、无FAULT；/proc/149/maps 7段。**用户手动电源循环后的自动全链路
  再次成功**，说明至少可重复；但 host `reboot -f` 这条重启路径的结果需要另行诊断，之后
  验证冷启动建议改用用户正常断电/开机而不是强制 reboot。
- 仍未测：SD DISABLE 旁路、A/B 更新/回滚实机、失败不重试。

### 22.2 重复启动异常更正 & SD DISABLE 旁路实测成功（2026-12-22 22:10）

- 后续两次 `/bin/busybox reboot -f` 都在重启后 **约18–22s内重连 Service Terminal** 并正常
  看到新 boot 自动加载（第一次看到 FL4+tmpfs时uptime39，等35s后 marker rc0），系统未再
  黑屏。此前等待约100s无主机交互后出现 USB 054C:0994/黑屏，**更可能是相机待机自动关机**
  （Sony省电），而非 loader/强制重启故障；尚未专门测待机超时，但不再是未知 loader 问题。
  后续测试用早重连或用户电源循环，避免超过相机省电时间不交互。
- 新增受控探针 `run_sd_disable_probe.py`（DSO sha ccadb242…843909,24,288B；592 tests OK），
  只操作固定 `E:\A7R3EXT\PERSIST\DISABLE`，通过 RAM `/tmp_bt/a7r3_sd_disable_mode` 传set/clear。
  - set：fsfirst确认不存在→fopen w/fwrite1/fsync0/fclose0→fsfirst after0，
    `SET_RESULT=OK`/UNLOCK_OK1/COMPLETE。日志 `build/device_persist_disable_set_run.log`。
  - 重启（早重连）后：`/tmp_bt/a7r3_persist_smoke_result.txt` = **`ARMED_RC=1`（NOOP_DISABLED）、
    TMPFS_STEP=6、TMPFS_RC=0**；`/proc/modules` 无 a7r3_fl4；`/proc/148/maps` staged addon数0；
    无 addon.log；uptime72 PID148。证明 **SD DISABLE 在策略入口提前拦住，未写STATE/未加载**。
    日志 `build/device_persist_disable_{check1,verify2,postcheck}.log`。
  - clear：fsfirst确认存在→pf2_remove rc0→fsfirst after rc2，`CLEAR_RESULT=OK`、
    UNLOCK_OK1/COMPLETE。日志 `build/device_persist_disable_clear_run.log`。
  - 清除后再次重启并早重连：uptime39时 a7r3_fl4+tmpfs已就绪；等35s后 marker
    `ARMED_RC=0/FL4_STEP=8/TMPFS_STEP=6`、addon log COMPLETE/LUT_READY0x10000、map7。
    证明 **disable移除后自动全链路恢复正常**。日志
    `build/device_persist_disabled_cleared_{check1,check2}.log`。
- 当前 camera addon/FL4运行中、SD已无DISABLE、STATE=OK、/etc ARMED pin0f9c安装、WBI头零。
  尚待：真实 A/B 更新/回滚测试（离线 host tests已有，未实机），以及可选EXEC触发设计。

### 22.3 更新路径实机验证：SLOT_A.MF seq1→seq2 → STATE seq2/OK（2026-12-22 22:17）

- 生成同 payload（当前 V1.82 plugin/FL4 不变）的 seq2 清单：
  `build/persist-update-A2/A7R3EXT/PERSIST/SLOT_A.MF` 160B，
  sha256 `bf072cf0c2aba72963af40f99d433e075bd7d6ba6440ae80a089ac60bcedb2a8`，
  digest `32654ac1cdc6eace8769507257f8344b3c8059832cbc66334ed59be2bb5ad2f1`
  （旧 seq1 manifest sha `4d33669b…4222`，digest `3625e98d…ff51`；新只改 seq/payload相同）。
  未用persist_sd_layout默认写整个3文件，避免覆盖现有 payload。
- 新 `run_sd_slot_update_probe.py`（DSO sha `6af400900abf00f86acb51176e5f0ae1a501c649c42fd901cf89be7d43ae53b6`，
  30,168B，616 tests OK）。update 实机：先读旧 SLOT_A.MF 逐字节确认seq1→写新160B
  (5×32B ret32)/fsync0/fclose0→读回逐字节=seq2→`UPDATE_RESULT=OK`/UNLOCK_OK1/COMPLETE。
  只改 SLOT_A.MF，未动 plugin/FL4/STATE。日志 `build/device_persist_slot_update_run.log`。
- 重启（早重连避免待机）后：uptime39已见 FL4+tmpfs；uptime97读 marker
  `ARMED_RC=0/FL4_STEP=8/FL4_RC=0/FL4_AUX=1/TMPFS_STEP=6/TMPFS_RC=0`，
  addon COMPLETE/LUT_READY0x10000、map7。随后只读STATE探针 `--verify-state` rc0：
  `STATE_HEADER_OK=1`、**`STATE_SEQ=2`**、`STATE_SLOT=A`、`STATE_CODE=OK`、
  `STATE_DIGEST_OK=1`、digest `32654ac1…d2f1`、`STATE_RESULT=OK`、UNLOCK_OK1/COMPLETE。
  **证明 loader 读取并接受更新后的 seq2 manifest，用其 digest 写 TRYING/OK 并成功加载。**
  日志 `build/device_persist_update_{reboot,check1,check2,verify_state}.log`。
  注意：此次验证的是 manifest 序列更新（payload 字节未换），不是新的plugin二进制A/B切换；
  seq2→seq1 回滚尚待实机测试（正在准备反向probe，不能当作已完成）。

### 22.4 回滚实机验证成功：seq2→seq1 → STATE seq1/OK（2026-12-22 22:22）

- `run_sd_slot_update_probe.py` 更新为 DSO sha
  `82af80cba3fab6a4787ac6ad12ae9db0f83b0b872848f1182b28bb1299cfd47b`，30,824B
  （rollback/read1 modes；623 tests OK）。`--rollback-to-seq1` 实机：先读当前160B
  逐字节确认 seq2（sha bf07…），然后写回 seq1（5×32B ret32/fsync0/fclose0）、读回逐字节
  seq1（sha4d33…）、`ROLLBACK_RESULT=OK`/UNLOCK_OK1/COMPLETE；只改 SLOT_A.MF。
  日志 `build/device_persist_slot_rollback_run.log`。
- 重启后：uptime39已见a7r3_fl4加载+tmpfs自挂；uptime107读 marker
  **ARMED_RC=0/FL4_STEP=8/FL4_RC=0/FL4_AUX=1/TMPFS_STEP=6/TMPFS_RC=0**；
  只读STATE探针 `--verify-state --expect-seq1` rc0：`STATE_SEQ=1`、`STATE_SLOT=A`、
  `STATE_CODE=OK`、`STATE_DIGEST_OK=1`、digest `3625e98d…ff51`、`STATE_RESULT=OK`。
  **回滚后自动加载成功并记录seq1旧digest**。日志
  `build/device_persist_rollback_{reboot,check1,verify_state}.log`。
- 当前SD回到原seq1 manifest + 原payload，STATE=OK seq1；/etc ARMED pin0f9c持续安装；
  addon/FL4运行中。至此：真冷启动自动加载、故障旁路、manifest更新与反向回滚均实机通过。
  限制：更新测试未更换plugin/FL4二进制字节（只更新/回滚manifest seq与digest），
  未做长期稳定性/断电耐久/异常负荷测试；不宣称防死机。

### 22.5 首次物理拔电池（用户操作）后的实测：自动加载最终成功，但需等待（2026-12-22 晚）

- 用户报告“拔电池重启没有出现扩展菜单”。只读诊断该 boot：`/proc/ssboot/state=idle`、
  nflasha5头全零、uptime117/PID148、`/etc/A7R3PRE.SO` md5仍3113c88e…、FL4已加载、
  `/tmp_bt` 已自动挂载、addon.log `SDK_INSTALL_COMPLETE`/LUT_READY0x10000、maps7段。
  当时 marker 文件尚不存在；继续等约35s（uptime180）再读：
  **ARMED_RC=0、FL4_STEP=8、FL4_RC=0、FL4_AUX=1、TMPFS_STEP=6、TMPFS_RC=0**。
  日志 `build/device_persist_battery_diag{1,2,3}.log`。
- 因此拔电池后的自动加载**确实完成了**；用户未看到扩展菜单很可能是在约2–3分钟完成后
  之前就查看了，或中途被主机切进Service Mode影响界面。不是加载失败。后续需用户等
  loader最终完成后按MENU再次确认UI；不要在等待窗口内反复拔电池。
- **用户随后确认：“已经出现了”**——等待 loader 完成后扩展菜单确实出现。物理拔电池的
  真冷启动自动加载 + UI 显示闭环通过。用户可见延迟约2–3分钟；若要缩短需优化 wait_init/
  触发时机（当前尚未做）。

### 22.6 启动等待优化：20s 初始等待→1s；实测约52s到自动完成（2026-12-22 22:33）

- 旧版该 battery-pull boot 只读诊断：`g_init_diag.attempts=299/poll_rounds=299/flags=3`
  → 20s constructor sleep 后才开始 wait_init，init 共被调用299次才成功；旧版没精确
  记录绝对时间（uptime117尚未完成，uptime180已rc0）。
- 版本：由 persist-hwport 离线改（仅编译宏覆盖 `A7R3P_PRELOAD_WAIT_MS=1000u`；源码默认仍
  20000不破坏旧tests），wait_init仍200ms、1800轮/360s上限；30s grace未改。增加
  /proc/uptime计时：(at_boot_cs,init_ready_cs,init_elapsed_ms,last_init_fail_detail)，
  marker追加 INIT_ATTEMPTS/ROUNDS/START_CS/READY_CS/MS/TOTAL_MS；init失败细项。
  新 ARMED pin **4c1f071114b82d83a9c6be44228cb57be31368c1a602fc15c02c73415e23ba7d**
  (144,912B)；unarmed 88287ced…3423; 全仓623 tests OK。
- 已用同套原子替换将 `/etc/A7R3PRE.SO` 换为新pin（旧md5 3113…→新md5 a9dc25a7…），
  `/etc/ld.so.preload` 未改；重启并每几秒只读连接保活：
  - **发 reboot 后墙钟约52s读到 marker**；当时 uptime49.74s；
  - `ARMED_RC=0`、`FL4_STEP=8`、`FL4_RC=0`、`FL4_AUX=1`、`TMPFS_STEP=6`、`TMPFS_RC=0`；
  - `INIT_START_CS=201`（2.01s）、`INIT_READY_CS=1763`（17.63s）、`INIT_MS=15620`、
    `INIT_ATTEMPTS=51`、`INIT_ROUNDS=51`、**`TOTAL_MS=46980`**。
  → 新版本在约47s内完成全链路（旧版本同一 battery boot 到uptime117仍未完成），显著
  缩短；其中仍保留30s health grace。日志 `build/device_persist_speed_{replace,reboot}.log`、
  `build/device_persist_speed_progress_last.log`。
- 当前 `/etc` 是新ARMED 4c1f pin，addon/FL4已自动加载，SD seq1 STATE OK；WBI idle/零。
  下一步若还要缩短，主要只剩30s grace（需另行评估health风险，不建议盲减）。

### 22.7 第二轮缩时：自适应健康 grace + 轻量等待；实测约21–23s，仍达不到10s（2026-12-22 22:50）

- 用户要求“十秒内”。测量显示旧版仅 init ready 已17.63s，就算 grace=0 也>10s，故不能
  诚实宣称10s可达；进一步从两处缩短：
  1. `a7r3p_a7r3a_wait_init`完整init失败且detail==10（get_mount_drives尚无A盘）后进入
     light mode，每100ms只调已解析 `get_mount_drives()` 等A bit出现，再跑完整init；
     其他失败仍完整重试。保留成功前最后一次detail（不再清零）。
  2. 真实boot的 grace：不再固定睡30s，而每200ms只读addon.log，严格健康条件连续
     **3秒**稳定才结束；最长仍30s，最终 `health_check()`完全未放松。这是 soak 时间的
     安全权衡：3秒后的延迟异步故障原30s也不能保证，但观测窗口确实缩短。
- 新 ARMED pin **f5a29b055ed0b67b735e5ee34119280675b3d913af144138342014c15d4c136e**
  (148,416B)，unarmed c0ed5d4e…cc01；624 tests OK。已原子替换 `/etc/A7R3PRE.SO`
  （旧md5 a9dc… → 新md5 30c30d0f…）；`ld.so.preload`未改。
- 第一次新boot读出 `ARMED_RC=6`（STATE已是TRYING，策略直接拒绝）。只读STATE探针确认
  STATE_CODE=TRYING、seq1/digest正确；用既有 `run_sd_state_reset_probe` 仅删STATE.BIN
  (RESET_RESULT=OK) 后，再重启干净测试成功。**导致那次遗留TRYING的来源未完全确定**
  （可能为先前 experiment/人为断电在 grace 中打断）；粘性拒绝按设计生效，未自动重试。
- 干净 boot 实测：wall约23s到marker（当时uptime20.57s）；
  `ARMED_RC=0/FL4_STEP=8/FL4_RC=0/FL4_AUX=1/TMPFS_STEP=6/TMPFS_RC=0`；
  `INIT_ATTEMPTS=3/INIT_ROUNDS=54/INIT_LIGHT_CHECKS=53/INIT_START_CS=201/
  INIT_READY_CS=1289 (12.89s)/INIT_MS=10880/TOTAL_MS=16980 (16.98s)`。
  随后只读STATE探针确认 STATE_SEQ=1/STATE_CODE=OK/STATE_RESULT=OK。
  日志 `build/device_persist_speed2b_{reboot,progress_last}.log`等。
- 根因诊断（成功boot后读 `g_init_diag`）：上一次完整init的 `last_init_fail_detail=10`
  = `get_mount_drives()` 还没有A盘bit、`light_checks=53`；等A盘出现约10.9s。
  说明 **init等待主要是 A7R3A 开机后 Fsys/SD 的 get_mount_drives 就绪晚（~12.9s绝对）**，
  不是轮询检测慢。再压到<10s必须绕过/修改更早启动就绪或去掉3s健康稳定观察；
  前者高风险未证，后者也只能降至约17s仍不达10。**当前推荐接受~21s（比原生~120s快约6倍）**。
- 当前 /etc 是 f5a2 pin；SD干净seq1 STATE OK；addon/FL4自动加载、WBI零。
  本次是 USB reboot 真冷启动测的；物理拔电池同机制但未再次专门实测。

### 22.8 用户实测新版本1min仍无菜单→发现无USB时A盘就绪可晚至130s；实验early get_drv将其提前（2026-12-22 22:54）

- 用户反馈“等1分钟仍没菜单，上个版本两分钟也没”。只读检查这次 boot：最终
  `ARMED_RC=0/FL4_STEP=8/TMPFS_STEP=6`、addon COMPLETE、LUT_READY0x10000、map7；
  但计时 `INIT_ATTEMPTS=3 INIT_ROUNDS=478 INIT_LIGHT_CHECKS=477 INIT_READY_CS=13034
  (130.34s) INIT_MS=128340 TOTAL_MS=134610`。
  **结论：无USB交互时 `get_mount_drives()` 的 A bit 可能到约130s才出现；此前20s测量因
  高频Service Mode连接而偏乐观，不可代表日常开机。** 过程中未留下失败；用户看时
  loader还在等SD就绪，不是加载错误。
- 经用户批准一次实验 boot：新 ARMED pin
  **9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206** (154,092B,
  md5 d43c…，旧f5a2 pin已备份 `build/persist-loader/pin-f5a29b05-backup-20261222/`)。
  仅在完整init失败detail10(get_mount_drives无A bit)后：light poll的每1,5,9,13..轮
  只请求A盘 `get_drv("A:\\")` 做完整原校验（/dev/mmc*、fsFAT03、PF E、state、ctx、
  get_mutex/unlock）；成功即 `early_get_drv_ok=1`，不再等mask bit；失败无锁副作用；
  mutex等异常则lock_poisoned并fail-closed。light间隔backoff 250ms→500ms→1000ms；
  常规select_drive的mask gate/policy未改。该用法先前未实证，属实验。
- 实测实验 boot：墙钟约35s到marker，uptime32.42s；`ARMED_RC=0/FL4_STEP=8/
  FL4_AUX=1/TMPFS_STEP=6`；`INIT_ATTEMPTS=2/ROUNDS=74/LIGHT_CHECKS=73/
  EARLY_GET_DRV_ATTEMPTS=4/EARLY_GET_DRV_OK=1/EARLY_GET_DRV_CS=2510 (25.10s)/
  INIT_READY_CS=2510/INIT_MS=23130/TOTAL_MS=29450 (~29.45s)`。随后只读STATE确认
  seq1/OK/digest正确。**early get_drv确实绕过130s mask等待，这次约29.5s；但离10s还差。**
- 限制：get_drv何时可用也取决于系统SD就绪（这次25.1s才成功），目前尝试频率约每4s；
  更频繁尝试可观察是否还能提前，但10s依旧无保证。当前安装的是实验pin9b4e；如异常
  可回滚备份的 f5a2 pin（md530c3…）。日志 `build/device_persist_earlydrv_*`、
  `device_persist_speed2_user_no_menu_check.log`。

### 22.9 实验版物理拔电池复测：仍等待到 uptime160.5s 才 early get_drv 成功（2026-12-22 23:05）

- 用户拔电池后等1–2分钟仍无菜单（再次反馈）。只读此 boot：uptime167/PID149、WBI idle；
  marker最终 `ARMED_RC=0/FL4_STEP=8/FL4_AUX=1/TMPFS_STEP=6`；
  `INIT_ATTEMPTS=2/ROUNDS=562/LIGHT_CHECKS=561/INIT_START_CS=200/
  EARLY_GET_DRV_ATTEMPTS=4/EARLY_GET_DRV_OK=1/EARLY_GET_DRV_CS=16054/
  INIT_READY_CS=16054 (160.54s)/INIT_MS=158540/TOTAL_MS=164860 (164.86s)`。
  等待结束（uptime184）时 addon.log COMPLETE/LUT_READY0x10000、maps7。所以用户1–2分钟
  查看时仍早于完成；不是失败。
- 结论：early get_drv **并未改善这一次**（这次到160.5s才成功，反而比之前mask130s更晚）；
  SD/Fsys就绪时间高度波动，且可能仍须等很久。当前实验版不能消除2分钟级延迟，更不能
  保证10s。若继续追低延迟，需要不同机制而非继续调轮询；在此之前建议用户预计约3分钟，
  在已确认完成前不要反复断电（会粘TRYING）。

### 22.10 根因更正：无USB时A盘一直未就绪，USB诊断连接本身触发/伴随SD就绪（2026-12-22 23:10）

- 用户再次拔电池，等待至少3分钟仍无菜单。只读检查时 uptime204.72s：marker已经
  `ARMED_RC=0/FL4_STEP=8/TMPFS_STEP=6`；`INIT_READY_CS=19725 (197.25s)/
  INIT_MS=195260/TOTAL_MS=201520 (201.52s)`、`INIT_ROUNDS=682/LIGHT_CHECKS=681/
  EARLY_GET_DRV_OK=1/ATTEMPTS=4`。用户等待3分钟时仍未到完成，刚满3分17秒才ready。
- **关键旁证**：这一次ready时间(197.25s)恰好在我用USB `readonly_cmd`接进Service Mode
  诊断时（uptime204.72s查看）；此前无USB等1分钟没ready的boot也在我们连接后很快ready
  （uptime167查看时ready160.54s）。反观此前我们“很快”的测试（13s/17.6s/25.1s）都是
  启动后持续USB/Servie Mode连接。**高度可信：A盘/Fsys挂载未由loader自身的只读轮询或
  get_drv调用触发；直到USB主机进入/交互Service Mode才就绪。**
- 结论更正：这解释了为什么用户纯电池启动总看不到菜单，而我们在场测试常"很快成功"。
  **“无需电脑的全自动加载”在标准开机中尚未真正成功**——此前把USB观测者效应误判为speed
  改善。继续调轮询/early get_drv/ grace没有意义；必须让loader自身触发SD挂载，或改变触发
  路径（更复杂/风险更高）。在解决前，实际工作方式只能是：正常开机后接USB/进入Service
  Mode即可让A盘就绪，随后loader应完成；或者直接用USB手动注入。不要再声称10s/30s无人值守。
- 当前这次经USB连接后marker rc0、addon/FL4也应已加载；状态与长期可靠性待重新评估。
  **Goal status此前已complete，但此发现说明“无需USB自动加载”这一关键说法未成立；后续
  需重开任务/新的用户批准，先研究loader如何主动挂载A盘，否则只能作为USB辅助加载。**

### 22.11 R3式 EXEC vtable 触发版（A7R3A专用偏移）已构建并实机安装，待无USB按EXEC验证

- 用户决定“我们也EXEC按键触发”，授权继续、无需逐次询问、保证安全。注意 R3 的 EXEC
  是 `CertificationLogo` 原生菜单项的虚函数 `execProc` 动作，不是独立物理EXEC键。
- 离线逆向（`build/exec-hook-re/FINDINGS.md`）：A7R3A viewUnified2.so 的
  `CmnViewProcessDataElementCustomCertificationLogo` RTTI/vtable；vptr地址点
  `0x0088D998`，DIS槽 `0x0088D9E0` 原重定位stock `base+0x004372ED`，EXEC槽
  `0x0088DA00` stock `base+0x004372E1`。与本boot实际 `viewUnified2` base 0x1699b000
  的只读 `/proc/149/mem` 值完全一致。绝不能直接用R3的0x88D898/0x88D8B8常量。
- 独立review抓出并已修 P1：slot未可读时不能解引用；现在同一maps快照先检查两slot
  readable，再传入writable；不可读在有界arming期WAIT_MAP，可读但不可写REFUSED。
  另加 sleep失败fail-closed state7/last_rc-4；仅 `patched && hit_flag` 才接受触发；
  无Fsys/SD/FL4/dlopen之前的旧自动轮询已移除，改为等EXEC命中后才调用原wait_init/boot。
- 新 ARMED pin **ea7a4e7fbcc787171bcec5db7e946bb5ee131314c49977ce1d1021f709119908**
  (182,160B, md5 `cbdbb832e7e090a3df889dde271788d9`)；unarmed171,720B
  `0d66cbf5…f8fe4`，port.o144,772B `06ce7af7…a144`；643 tests OK，runner --check-only rc0。
  备份 `build/persist-loader/pin-ea7a4e7f-exec-trigger-20261223/`。P1后的独立review：
  **批准一次已授权的完整EXEC-trigger boot**（可正常写STATE/loadFL4/dlopen）。
- 2026-12-23晚已通过 `host/replace_preload_armed_a7r3a.py` 原子替换 /etc/A7R3PRE.SO，
  ld.so.preload/SD/其他分区未动；随后冷boot验证新DSO映到im.elf PID150、无FL4、无/tmp_bt。
  只读diag base 0x041b5000 + g_exec_diag 0x40584：
  `EXEC_STATE=3(PATCHED), EXEC_ROUNDS=3125, EXEC_PATCH_CS=509(5.09s), EXEC_HIT=0,
  EXEC_HIT_COUNT=0`（uptime658时读）；说明已只装钩子，未触发任何Fsys/SD动作。
- **下一步真实验收**：请用户拔掉USB、拔电池重装冷启动，无USB等正常UI -> 进入设置第7页找
  “认证标识”/CertificationLogo（DIS钩子应使其可用）-> 按OK/执行。若EXEC使SD就绪，则
  应自动加载并出现扩展菜单；如不，保持开机报告，再由host读取EXEC_HIT_CS与INIT_READY_CS。
  旧的 `run_armed_smoke.py` 仅适用于空fixture/no STATE（expected rc5），当前有效SD会走完整
  加载，**不得用它当无写入烟测**。设备未验收前不要宣称EXEC版成功。

### 22.12 用户实按EXEC结果：EXEC钩子成功触发，但EXEC本身没有唤醒SD；新增一次性主动Fsys_Mount实验

- 用户报告无USB冷启动后，在“认证标识”按OK/点击，仍无扩展菜单。只读检查新boot：uptime282.54、
  PID150、WBI idle；marker最终 `ARMED_RC=0/FL4_STEP=8/TMPFS_STEP=6`。EXEC字段：
  `EXEC_STATE=4/EXEC_HIT=1/EXEC_HIT_COUNT=1/EXEC_HIT_CS=7717(77.17s)/EXEC_PATCH_CS=512`；
  `INIT_START_CS=7717/INIT_READY_CS=27483(274.83s)/INIT_MS=197660`
  → EXEC确实调用了钩子一次并开始加载，但之后A盘仍未就绪，等了197.66秒；直到我这次USB
  诊断接入才 `EARLY_GET_DRV_OK=1` 并成功加载。结论：**EXEC钩子成功，但不是SD唤醒原因；
  根因仍是A7R3A的Fsys/SD需主动mount，R3只是假设已挂载（R3 loader也没有显式mount）。**
- 离线逆向（`build/sd-mount-re/FINDINGS.md`）：libInfraFsys.so 导出 `Fsys_Mount`，Thumb
  `fsys_base+0x00017121`，签名 `int(const char *path,uint32_t flags,uint8_t *out_letter,void *boot_info)`；
  内部自管锁、选择盘符、调 `PrFILE_Mount`。一次正常挂载可能写FAT元数据(dirty/FSINFO/GREC)，
  **不是只读查询**；用户已明确授权继续且无需询问、保证安全即可。禁止从vtable钩子调用；
  只从worker、EXEC后、无外层Fsys锁、full init detail10且mask无A、尚未尝试时调用一次，
  显式path="/dev/mmcb"、flags=0x41000100（高字节'A'强制A，防选B/nflash；0x100为生产GREC），
  out_letter&、boot_info=NULL。无重试/format/unmount/remount；若返回后 `get_mount_drives`
  仍有A才沿用原full init/全部严格校验；否则回旧light wait/超时。独立review确认ABI/偏移/调用点
  无阻塞（授权由用户“继续不用问”覆盖正常Fsys mount）。
- 新实验 ARMED pin **57108d9df62cc8f429be1f8056aad3e85b305a93b4300371eb47882dbd2949ba**
  (186,656B, md5 d3e0914eb71a2522ff4caad3ba3c58e4)；unarmed181,320B f3c8e3d6…5199；
  port.o155,424B a770e076…f161；651 tests OK；备份
  `build/persist-loader/pin-57108d9d-active-mount-20261223/`。已替换/etc/A7R3PRE.SO；
  随后USB下cold boot确认新DSO base0x040a1000/PID148：g_exec_diag state3 PATCHED patch_cs509,
  hit_count0/flag0；g_init_diag全部0（mount_attempted0），无FL4/tmpfs→EXEC前零挂载/零加载。
- **下一次实机测试**：用户再次拔USB、拔电池冷启动，无USB进“认证标识”按OK/中央键。期望
  EXEC_HIT_CS~、MOUNT_ATTEMPTED=1、MOUNT_RC=0、MOUNT_LETTER=65、MOUNT_AFTER bit0=1，
  然后原加载流程。若rc错误/after仍0，保持开机报告，接USB只读marker的MOUNT_*与INIT_READY_CS。
  若调用挂起，worker线程可能阻塞但UI应仍可用；不要反复尝试。挂载是新实验，未设备验证成功。

### 22.13 最终成功：R3式动态盘符扫描 + 最小一次性 EXEC 加载（2026-12-23 晚）

- 后续按用户要求先回滚删除 `/etc/ld.so.preload` 与 `/etc/A7R3PRE.SO` 并冷启动；用户确认
  **无 preload 时正常无 USB 回放 SD 照片**，证明相机原生挂载正常，之前“相机无USB不挂载”
  的推断错误，实际是我们只查 A 盘/Fsys 轮询干扰。
- 用户回放多张照片后再按 EXEC，一次性 init 仍 `detail11`。加诊断后：get_drv_rc0、
  drv_ptr=0x04af5f50、mutex_id4、fs_type0、name_len14、PF0。直接读该对象名得到
  **`/dev/nflasha23`**。结论：**A: 盘符不是固定 SD；播放后 A: 指向机身闪存，SD 在另一个
  已挂载盘符**。故硬编码 `get_drv("A:\\")` 且只接受PF E是根本错误。
- 最终采用与 R3 相同的动态盘符扫描：`get_mount_drives()` mask bits0..25 → 每个set bit
  调 get_drv/get_mutex，只读取名称/fs_type/state/ctx；非 `/dev/mmc*`/非FAT03 的对象
  unlock后跳过，**绝不 fopen/读取/写入 nflash**；首个通过严格校验的 mmc 盘为 selected。
  PF按R3规则取 drv+0x0a 若A-Z否则用盘符；后续PERSIST路径用实际 selected letter/PF。
  仍是最小 one-shot：EXEC前仅vtable挂hook；命中后 nanosleep 1.5s（不碰Fsys），再只调用
  一次 `a7r3p_a7r3a_try_init_once`；失败rc18立即停止，无 wait_init/active_mount/early_probe。
- 最终 ARMED pin **d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1**
  (223,436B, md5 f496f6272c87cd4eb4499449824aab4d)；backup
  `build/persist-loader/pin-d6ed0491-drivescan-20261223/`；679 tests OK，独立review通过。
- **用户无USB实按最终成功，亲眼确认扩展菜单出现。** marker证据：
  `ARMED_RC=0/FL4_STEP=8/FL4_AUX=1/TMPFS_STEP=6`；
  `EXEC_HIT=1/EXEC_HIT_COUNT=1/EXEC_HIT_CS=1971(19.71s)/EXEC_PATCH_CS=519(5.19s)`；
  `POST_EXEC_DELAY_MS=1500`；`INIT_START_CS=2122/INIT_READY_CS=2130/INIT_MS=80` (80ms)；
  `ATTEMPTS=1/ROUNDS=0/LIGHT_CHECKS=0/EARLY=0/MOUNT=0/ACQ_FAIL_STEP=0/SEL_FAIL_STEP=0`；
  `SCAN_MASK=3/SCAN_BIT_COUNT=2`，**`SELECTED_LETTER=66('B')/SELECTED_PF=68('D')`**；
  `ACQ_GET_DRV_RC=0/ACQ_FS_TYPE=3/ACQ_STATE_WORD=65536/ACQ_NAME_LEN=9`；
  `TOTAL_MS=25030` (约25s，含EXEC后1.5s等待)。随后 `SDK_INSTALL_COMPLETE`、
  `SDK_LUT_READY=0x10000`、FL4 loaded、addon maps7。**因此真正“无USB、EXEC触发、
  25秒内完成、持久加载”实机目标达成；根因是动态盘符，不是需要主动 mount。**
- 日志：`build/device_persist_drivescan_successverify.log`；R3最新已fetch至b0d9c6f等。
  仍需注意：本次是一回成功样本，不能承诺固定耗时/长期稳定性；nflash等非mmc候选仅查询/
  加解锁/读设备名/fs_type后拒绝，从未文件访问。旧active_mount实验属历史，不应再用。
