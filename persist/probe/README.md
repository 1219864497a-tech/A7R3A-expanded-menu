# persist/probe — A7R3A fw1.00 只读 Fsys 契约探针（离线；**未上机、未上传、未运行 ARM**）

本目录是为“独立设计、仅 A 盘、存储只读的 A7R3A 硬件探测，确认 Fsys 契约”准备的最小工具。
**本轮只写离线代码/测试；没有连接相机、没有上传、没有执行 ARM、没有 ARM/FL4/addon 加载。**
任何上机动作都需要用户新的明确批准；批准前不得运行 `run_terminal.py` 或 `run_dso_probe.py` 的
相机路径，也不得加载 DSO。

## 1. 产物

| 产物 | 大小 | SHA-256 | 用途 |
|---|---:|---|---|
| [a7r3_fsys_probe.elf](../../build/persist-loader/a7r3_fsys_probe.elf) | 21,920 B | `d1a109d85dd78398246fd4abb52fba61cdb5b281291c45fa20fd43b3162b6291` | freestanding ARM ET_EXEC；Service Terminal 新进程可执行；**fail-closed**（见 §2） |
| [a7r3_fsys_probe.so](../../build/persist-loader/a7r3_fsys_probe.so) | 20,612 B | `001329eab27bebb3b3c5c3cffed6f66a790678e01cacc799714d0f4032252870` | freestanding ARM ET_DYN；constructor 形态，**只有另行批准并注入 im.elf 后才有效** |
| [a7r3_fsys_probe_build.json](../../build/persist-loader/a7r3_fsys_probe_build.json) | — | — | 源文件 sha、两次编译命令、大小/sha/md5、ELF 形状审计结果 |

源文件（全部新增，没有改任何已有文件）：

- [a7r3_fsys_probe.c](a7r3_fsys_probe.c) — 探针核心 + 两种形态的入口 glue（ELF `_start` / DSO constructor）
- [build_probe.py](build_probe.py) — 离线构建设备两个产物并做 ELF 形状检查（不运行 ARM）
- [run_terminal.py](run_terminal.py) — **可选** host runner：只有显式 `--confirm-a7r3a-readonly-probe` 才连相机；`--check-only` 完全离线
- [run_dso_probe.py](run_dso_probe.py) — **可选的 DSO host runner**：只有显式 `--confirm-a7r3a-dso-probe` 才连相机；走
  `build_remote_dlopen_elf` 底层 alloc/stub/ptrace-dlopen 路径（不调用 `cmd_deploy`、不加载 FL4、不写 addon 标记）；`--check-only` 完全离线
- [a7r3_fsys_probe_hostsim.c](a7r3_fsys_probe_hostsim.c) — **仅测试**：把真实核心 `#include` 进来，用假 syscall / 假 Fsys 跑主机模拟；不会进 ARM 产物
- [tests/test_persist_probe.py](../../tests/test_persist_probe.py) — 43 个离线测试（源码审计、ELF 审计、主机模拟行为、runner 守卫）
- [tests/test_persist_dso_probe.py](../../tests/test_persist_dso_probe.py) — 23 个离线测试（DSO pin 校验、shell allow-list、假 USB 管线）

构建 / 测试（主机离线，无相机）：

```powershell
python -B persist\probe\build_probe.py
python -B -m unittest tests.test_persist_probe -v
```

## 2. 必须先知道的限制：两种形态不是重复

Service Terminal 是一个 **BusyBox 新进程**（见 `host/ram_loader/terminal_shell.py`）。由它
直接执行静态 ELF 时，该进程的 `/proc/self/maps` 里通常**没有** `libInfraFsys.so`：库只映射在
`im.elf` 进程里。因此 standalone ELF 的预期输出是：

```
A7R3_FSYS_PROBE 1
MODE=elf
MAPS_LOAD=OK bytes=... ranges=...
MAPS_FSYS=ABSENT
PROBE_RESULT=STOP_NO_FSYS_BASE
```

然后以 exit code **3** 退出，**一个 Fsys 函数都不会调用**（`MASK`/`get_drv` 等全部未执行）。
这不是故障，是 fail-closed；它本身**拿不到**契约字段。若真的找到 `libInfraFsys.so` 才会进入
§3 的流程（例如未来环境被 preload 进普通进程；当前 AGENTS 记录是“没有 `/etc/ld.so.preload`”）。

要读到 A 盘的 name / fs_type / PF / ctx / state / fsfirst 契约，**必须**在已经映射
`libInfraFsys.so` 的 `im.elf` 里运行同一份核心 → 即 `a7r3_fsys_probe.so` 的 DSO 形态。
把 DSO 载入 `im.elf` 是另一项状态变更，**需要用户另行明确批准**；本轮未执行，而且：

- 现有 `host/deploy_ram.py:validate_arm32_shared_elf()`（`r3a_inject.py --so` / `deploy_ram.py deploy`
  的入口）要求普通 addon 的 4 个 `HARDENED_ADDON_MARKERS`。本探针 DSO 是极简 constructor，不含这些
  门禁字符串，因此 **会被该 validator 在接触相机之前拒绝**。不要把本 DSO 伪装成 addon，也不应修改
  validator。本目录另提供 `run_dso_probe.py`：它不调用 `cmd_deploy`，而是按既有
  `deploy_ram.cmd_deploy` 的 alloc/stub/ptrace-dlopen 低层顺序自行实现（等价机制），并有独立的
  Senser-only、确认旗标、pin/hash、tmpfs 严格检查；**仍需用户另行明确批准才可运行**。
- `dlopen` 后 constructor 在 `im.elf` 某个线程的栈上跑（约 23 KiB 栈帧：12 KiB 输出缓冲 +
  maps 快照 8.3 KiB + `find_info` 2112 B + 少量局部）。硬件只读核查已确认 `im.elf` 的 fd 1 指向
  `/dev/console`（不是 Service Terminal）；因此 DSO **不再写 fd 1**（满管道/控制台会卡住 im.elf
  线程），改为解锁后在严格 `/tmp_bt` tmpfs 检查后只写固定结果文件
  `/tmp_bt/a7r3_fsys_probe_result.txt`（`unlink`+`O_WRONLY|O_CREAT|O_EXCL`+`write`+`close`），
  host runner 读回。不写 SD、不写其它文件/串口/kmsg；该结果通道真机尚未验证。
- 同一 DSO 路径只应加载一次（loader 若把同一路径 dlopen 两次通常会复用 handle；不要让两条注入
  路径各载一份）。

## 3. 探针做什么 / 输出什么

顺序固定，行格式稳定、无终端控制字符；不输出文件内容，只输出目录项文件名/attr。**输出通道**：
standalone ELF 仍写 stdout；DSO（`PR_DSO_FILE_OUTPUT`）**完全不写 fd 1**，只写固定 RAM tmpfs
文件 `/tmp_bt/a7r3_fsys_probe_result.txt`（见下方“DSO 结果文件通道”）。
（`%p` 一类由自写的 `pr_out_hexptr` 打印：ARM 上 8 位十六进制，host 模拟 16 位。）

1. **maps**：`open("/proc/self/maps", 0)` → 分块 `read` → 按行解析；只把 readable 映射记入
   快照（最多 1024 个 readable 映射，1 MiB / 512 B 行）。按 basename `libInfraFsys.so` 取最低
   映射 lo 作为 base。逐行输出：
   `MAPS_LOAD=OK|FAIL bytes=... ranges=...`、`MAPS_FSYS=PRESENT base=0x...` 或 `ABSENT`。
   地址解析后（目标构建）还要求每个 Fsys 入口 `base+offset` 带 Thumb 位、且其 2 字节代码在快照
   中可读（与 port 的 `fn_addr` 相同）；否则 `FSYS_RESOLVE=FAIL name=...` 并停止，仍不调用 Fsys。
2. **`Fsys_GetMountDrives()` 恰好一次**（offset `0x17D71`）：输出
   `MOUNT_MASK=0x%08x MOUNT_MASK_DEC=... A_BIT0=0|1 OTHER_BITS=0x...`。
   **只有 bit0 存在才继续**；不存在 → `PROBE_RESULT=STOP_NO_A_BIT`，exit 4。**不会遍历/回退任何其它位**。
3. **`get_drv("A:\\")` 恰好一次**（offset `0x16AF1`；源码里唯一的 root 字面量就是 `A:\`；
   没有 B..Z 的字符串或循环）。报告 `FSYS_STEP=get_drv root=A:\`、`GET_DRV_RC=0x%08x
   GET_DRV_RC_S=%d DRV=0x... DRV_NULL=0|1`。`rc!=0 || drv==NULL` → `STOP_GET_DRV_FAILED`，exit 5
   （沿用现有代码：get_drv 失败不假定有锁可取）。
4. **drv 字段（先 maps 覆盖检查再读；每个字段都报告读取是否成功）**：
   - `drv+0x0a`：`DRV_RD_PF=1 DRV_PF=0x.. DRV_PF_CHAR=<graphic or ?>`（实测 A7R3A 为
     `DRV_PF=0x45`/`E`；只有恰为 `'E'` 才允许枚举，见 6）
   - `drv+0x920`：`DRV_RD_FS_TYPE=1 DRV_FS_TYPE=0x..`
   - `drv+0x954`：逐字节 maps 检查读到 NUL（cap 96）；`DRV_RD_NAME=1 DRV_NAME_LEN=.. 
     DRV_NAME_MMC_PREFIX=0|1`；若前缀是 `/dev/mmc`（8 字节）→ `DRV_NAME=<text>`；否则
     **不文本回显**，只 `DRV_NAME_HEX=<hex>`（例如非 SD 名不会出现在日志明文里）。
   - `drv+0x250`：`DRV_RD_CTX=1 DRV_CTX=0x... DRV_CTX_NONNULL=0|1`
   - `drv+0x135c`：`DRV_RD_STATE_PTR=1 DRV_STATE_PTR=0x... DRV_STATE_PTR_NONNULL=0|1`；
     仅当非 NULL 且其 4 字节可读时：`DRV_RD_STATE_WORD=1 DRV_STATE_WORD=0x........
     DRV_STATE_BUSY_140=0|1`（busy = word & 0x140）；否则 `DRV_RD_STATE_WORD=0`。
   - `drv+0x254` 一字节 find 缓存：`DRV_RD_FIND_CACHE=1 DRV_FIND_CACHE=0x.. 
     DRV_FIND_CACHE_WRITABLE=0|1`（可写性来自 maps 的 `w` 位）。
5. **`get_mutex(drv+0x954)` 只在 name 可读且以 `/dev/mmc` 开头时调用**（offset `0x16A11`）。
   否则输出 `GET_MUTEX_CALLED=0 GET_MUTEX_SKIP=NAME_NOT_MMC|NAME_UNREADABLE`、
   `LOCK_NOTE=GET_DRV_LOCK_STATE_UNRESOLVED_NO_MUTEX_ID`，exit 6；**不调用 unlock、不再调其它 Fsys**。
   注意：现有 A7R3A 代码（`a7r3_lut.c` 实机经验）认为 `get_drv` 成功即已持有设备锁；因此这一路
   可能留下一个**没有 id 可释放**的锁。探针遵守“非 `/dev/mmc` 绝不取 mutex”的指示并把该不确定性
   如实打印，不自作主张解锁/重试。
   调用时报告 `GET_MUTEX_CALLED=1 GET_MUTEX_RC=0x........ GET_MUTEX_RC_S=... MUTEX_ID=<id>`
   （`GET_MUTEX_OK=1`）。返回 `<0` → 无 id 可用：`LOCK_NOTE=NO_MUTEX_ID_GET_DRV_LOCK_STATE_UNRESOLVED`、
   `PROBE_RESULT=STOP_GET_MUTEX_FAILED`，exit 7；不调用 unlock、不枚举。
6. **PRFILE `fsfirst`/`fsnext` 只读枚举**（offset `0x2033D` / `0x20531`）。**不调用 `set_ctx`**，
   不调用 `fopen`/任何写 API。枚举前检查（任一不满足 → `ENUM_ALLOWED=0 ENUM_SKIP_REASON=...`，
   不调 fsfirst/fsnext，但仍解锁）：PF 可读且**必须 == 0x45 ('E')**（否则 `ENUM_SKIP_REASON=PF_NOT_E`）、
   fs_type 可读、ctx 可读且非 NULL、state_ptr 可读且
   非 NULL、state word 可读且 `(word & 0x140)==0`、`fs_type != 0x10`（0x10=TNTFS；现有 LUT 对
   TNTFS 不走 PRFILE）、find 缓存可读且 maps 标记可写。
   枚举时，**每次 fsfirst 前**都：`find_info[2112]` 整个清零（本探针栈上数组）→ `drv+0x254` 写
   一字节 0（已有源码的顺序；写前已查可写）→ `fsfirst(drv, pattern, 0x80, find_info)`。
   `get_drv` 的 root **仍是唯一的 `A:\`**（只对 A 盘取 drv/mutex）；PRFILE pattern 前缀必须用实测的
   PF 字符 `'E'`，并且先 fail-closed 断言 `pf == 0x45`。四个 pattern 是：
   - `E:\A7R3EXT\*`
   - `E:\A7R3EXT\CONFIG.CFG`
   - `E:\A7R3EXT\PERSIST_ABSENT_*`
   - `E:\A7R3EXT\PERSIST\*`

   每个 pattern 输出：
   ```
   FIND label=<name> pattern=<...> attr=0x80 info_zero=2112 cache_zero=1
   FIND label=<name> FIRST_RC=0x........ FIRST_RC_S=<int>
     ENTRY idx=0 attr=0x.. name=<printable, ≤64 chars>
     ...（只打印前 8 个）
   FIND label=<name> COUNT=n NEXT_CALLS=k END_RC=0x........ END_RC_S=<int> LIMIT_HIT=0|1
   ```
   `rc==0` 才进入 fsnext 循环；`COUNT` 是成功返回的条目数（含 first）；`NEXT_CALLS` 是 fsnext
   调用数；首个非 0 的 END_RC 原样以无符号十六进制和有符号十进制报告——**不假设 2 就是“不存在”**
   （0/2/0x8000xxxx/负数都只是原样上报）。最多 64 条/pattern（`LIMIT_HIT=1` 时停止调用 fsnext）。
   `find_info[0]` 当作指针、`find_info[0x26]` 当作 FAT attr；名字指针与名字字节都逐字节做 maps
   可读检查，读不到输出 `<NULL>`/`<UNREADABLE>`（attr 照报）。只打印文件名与 attr，不打印文件内容。
7. **`unlock_dev(id)` 恰好一次**（offset `0x24F09`）：拿到非负 mutex id 之后，代码形状是
   `try { ...读字段/可选枚举... } finally { unlock_dev(id) }`，中间**没有 return**；不论字段是否可读、
   枚举是否跳过/出错/超限，都会且只会调用一次。报告
   `UNLOCK_CALLED=1 UNLOCK_RC=0x........ UNLOCK_RC_S=... UNLOCK_OK=0|1`；非 0 → exit 8。
   最后 `PROBE_RESULT=COMPLETE ENUM=EXECUTED|SKIPPED`，exit 0。
8. 除上面明确列出的 6 个 Fsys 入口（`get_mount_drives`、`get_drv`、`get_mutex`、`unlock_dev`、
   `fsfirst`、`fsnext`）外，**没有任何其它 Fsys 调用**；不 `dlopen`、不 `init_module`、不
   `set_ctx`、不 `fopen/fread/fwrite`、不 `mkdir/unlink/mount/fsync`、不打开任何块设备/设备节点。

退出码：`0` 完成（解锁成功，枚举可能 SKIPPED）；`1` stdout 写失败；`3` maps 失败/找不到
libInfraFsys/入口解析失败（尚未调用任何 Fsys）；`4` mount mask 无 bit0；`5` get_drv 失败或 NULL；
`6` name 非 `/dev/mmc` 或不可读（未取 mutex，可能留下无 id 锁）；`7` get_mutex<0（同上）；
`8` unlock 返回非 0。每个提前停止都打印 `PROBE_RESULT=STOP_...` 行。

**输出缓冲（P1 修复，评审要求）**：`pr_out_ch`/`pr_out_str` 等只向一个 **12,288 B 有界缓冲**追加
（`PR_OUT_CAP`，结构体在 `a7r3_probe_core` 栈上），**newline 不再触发 write**。**在取得非负
mutex id 的路径上**，`unlock_dev(id)`（成功或失败）一定在**首次 write 之前**调用；
`pr_out_flush()` 只出现在 (a) 尚未取得任何 mutex id 的提前停止路径，或 (b) `unlock_dev` 之后。
**无锁提前失败的例外（如实声明）**：`get_drv` 成功本身可能已持锁；若 name 不是 `/dev/mmc*`
（未调用 get_mutex）或 `get_mutex<0`，则没有可用 id 去 unlock，探针会在可能仍持有**未解决
get_drv 锁**的情况下直接写出部分报告（含 `LOCK_NOTE=...UNRESOLVED`）并以 exit 6/7 退出。因此
“先 unlock 再写输出”只对取得非负 mutex id 的路径成立，不适用于这两类无锁可放的提前失败。
缓冲区满了就丢后续字节并设 `overflow`，最终 `pr_out_flush()` 追加一行 `PROBE_OUTPUT_OVERFLOW=1`
（有界打印；在 mutex-id 路径上仍保证先解锁）；此时常规输出尾部（含 `PROBE_RESULT`）可能被截断。
主机模拟用 fake syscall 记录：
`ok` 场景 `SIM_WRITES_BEFORE_UNLOCK=0`、`SIM_FIRST_WRITE_UNLOCK_CALLS=1`、`SIM_WRITES_AFTER_UNLOCK=11`、
`SIM_STDOUT_BYTES=2088`；把 `PR_OUT_CAP` 在 host 编译成 512 的溢出变体同样 `WRITES_BEFORE_UNLOCK=0`、
`UNLOCK_CALLS=1` 且输出含 `PROBE_OUTPUT_OVERFLOW=1`（≤552 B）。

**DSO 结果文件通道（硬件只读核查发现 im.elf fd1 = `/dev/console` 后修改）**：
DSO 以 `-DPR_DSO_FILE_OUTPUT=1` 编译（build_probe.py 固定加入；若 `A7R3_PROBE_DSO` 未定义该宏则
`#error` 拒绝编译）。DSO 的 `pr_out_flush()` 不再调用 fd 1；它在解锁后（或无 mutex id 可 unlock 的
提前失败时）先**自己**以 flags=0 打开/读取 `/proc/mounts`，严格 token 判断 mountpoint 字段精确
`/tmp_bt` 的**最后一条**记录 fstype 是否为 `tmpfs`；不是则**什么都不写**（不 unlink、不 open）。
是则只操作固定路径：`unlink("/tmp_bt/a7r3_fsys_probe_result.txt")`（忽略 ENOENT）→
`open(path, 193 /*O_WRONLY|O_CREAT|O_EXCL*/, 0600)` → `write` 全部缓冲（≤12,288 B，溢出同前加
`PROBE_OUTPUT_OVERFLOW=1`）→ `close`；不写别处，不做 fsync，不依赖 stdout。DSO 源码只新增
`open/read/close`（`/proc/mounts`）、`unlink` 与结果文件 `open/write/close`，写到 `/tmp_bt`
RAM tmpfs；ELF 编译不包含这些字面量/代码。主机 `-DPR_DSO_FILE_OUTPUT=1` 模拟验证：`ok` 时
`SIM_FD1_WRITE_CALLS=0`、`SIM_STDOUT_BYTES=0`、`SIM_RESULT_WRITE_CALLS=11`、`WRITES_BEFORE_UNLOCK=0`、
`FIRST_WRITE_UNLOCK_CALLS=1`、`RESULT_UNLINK_CALLS=1`、`RESULT_OPEN_CALLS=1`、结果 2088 B（含
`UNLOCK_CALLED=1…`/`PROBE_RESULT=COMPLETE`）；`result_notmpfs` 场景则无 fd1 写、无 result
write/open/unlink；`non_mmc` 等无 id 的提前失败也绝不写 fd1（结果文件仍写出 `STOP_NAME_NOT_MMC`，
这是上面已声明的未解决锁例外）。

## 4. 批准后怎么运行（standalone ELF，仅 Service Terminal，不加载 addon/FL4）

**前提：用户已经明确批准这次只读硬件探测，相机已在 Service Mode（Senser 节点）并已有可用
Service Terminal。** 本工具不会自动切 MSC、不会改绑 USB 驱动、不会上传/加载任何 addon/kmod。

推荐的入口（会校验本地 ELF 与 build report 的 size/sha 及源 sha，Senser-only；**读取完整
`/proc/mounts`**，按严格 split 取 mountpoint 精确等于 `/tmp_bt` 的**最后一条**记录并检查 fstype
字段必须是 `tmpfs`；上传前、上传后执行前、以及 `rm` 前都会重新读取校验，拒绝 grep 任意行/
只在 options 或设备名里出现 tmpfs 的 fake line/后挂的 ext4；再用既有 `deploy_ram.upload_tmpbt()`
上传到 `/tmp_bt/a7r3_fsys_probe` 并 md5 校验，然后执行并保存本地 transcript，最后只 `rm` 这个
tmpfs 里的探针文件）：

```powershell
python -B persist\probe\run_terminal.py --confirm-a7r3a-readonly-probe
```

离线自检（完全不 import USB 代码、不碰相机）：

```powershell
python -B persist\probe\run_terminal.py --check-only
```

若 Service Terminal 已由操作者手动打开，相机侧等价命令只有这一条：

```sh
/tmp_bt/a7r3_fsys_probe; echo A7R3_PROBE_RC=$?
```

（上传等价于 `D.upload_tmpbt(D.SenserPlatformBackend(D.SonySenserCamera(dev)), sh,
"/tmp_bt/a7r3_fsys_probe", <21,920-byte ELF>, executable=True)`；请先核对 §1 的 sha256。）

**预期输出（本轮最重要的一条）**：standalone ELF 在 BusyBox 新进程里大概率只到
`MAPS_FSYS=ABSENT` / `PROBE_RESULT=STOP_NO_FSYS_BASE` / `A7R3_PROBE_RC=3`。这是安全、正确的停止，
不是要据此添加任何重试/回退/加载动作。如果确实打印了 `MAPS_FSYS=PRESENT`，才会继续 §3；
遇到任何 `STOP_...` 或 `FSYS_RESOLVE=FAIL` 行，保持原样记录并停止，不要重跑/换盘符。

## 5. DSO（im.elf 内）——需另行明确批准，绝不自动

- DSO constructor 只调用同一个 `a7r3_probe_core()` 一次：查 maps → 只读字段/锁/四个 E: pattern（先要求 PF='E'）
  枚举 → 取得 mutex id 的路径先 unlock 再把缓冲写入**固定结果文件**（`PR_DSO_FILE_OUTPUT`，
  **完全不写 fd 1**）；返回后**不退出 im.elf**（**没有 exit 调用**）。例外同 §3：name 非
  `/dev/mmc*` 或 get_mutex<0 时可能持未解决锁并直接写结果文件（无 id 可 unlock，仍不写 fd 1）。
- **本轮未加载、未注入、未执行。** 如 §2 所述，`r3a_inject.py --so` 的
  `validate_arm32_shared_elf` 会因缺少 addon 门禁 markers 直接拒绝本 DSO；**不要去改 validator 或
  伪造 markers**。本目录的 [run_dso_probe.py](run_dso_probe.py) 是一条独立、仅显式批准才启用的
  最小 loader：不使用 `cmd_deploy`、不加载 FL4/KMOD、不写任何 addon 标记，而是复用现有
  `host/ram_loader/build_ram_tools.py` 的 `build_remote_svc_elf`、`build_dlopen_stub_bytes`、
  `build_remote_dlopen_elf` 以及 `build_mem_writer_elf` / `build_show_hex_elf`，按 `cmd_deploy`
  已有的 alloc → mem_writer → cacheflush → ptrace remote dlopen → reader 顺序执行一次。
- **批准后的命令（仍只是离线准备，未运行）**：

  ```powershell
  python -B persist\probe\run_dso_probe.py --confirm-a7r3a-dso-probe
  ```

  离线自检（不 import USB 模块、不碰相机）：

  ```powershell
  python -B persist\probe\run_dso_probe.py --check-only
  ```

  该 runner 在触碰 USB 之前先严格校验：DSO 大小 **20,612 B**、sha256
  `001329ea…252870`（pin 常量 + build report + 当前源码 sha 三者一致）+ `check_probe_dso` 形状；
   **libdl/libc 偏移必须用仓库既有 A7R3A 解析**：`resolve_a7r3a_offsets()` 调 `r3a_inject.resolve()`
   （sysroot dynsym 或已验证 fallback），断言 `dlopen=0xBB1, dlerror=0xDED, svc=0x24F78` 并显式设置
   `D.LIBDL_DLOPEN_OFF/D.LIBDL_DLERROR_OFF/D.LIBC_SVC_OFF`；**不再使用 `deploy_ram` 的 R3 默认
   0xBC9/0xE05**（A7R3A 上那是函数体内 +0x18，曾导致一次已获批尝试 `DL_RC_25`）。
   `libc_base/libdl_base/dlopen_addr/dlerror_addr/alloc_base/trap_addr/stack_top` 全写入
   `transcript["addresses"]` 与 outcome（`transcript` 落本地 log）。
  之后仅接受**已是** `SonySenserDevice` 且 Service Terminal 可 ping 的节点（不自动切 MSC、不改绑
  驱动、不认证/不 enable 终端）；读取**完整** `/proc/mounts` 用严格 split 检查 `/tmp_bt` 最后一条
  mountpoint 记录的 fstype 必须为 `tmpfs`（上传前再次检查，清理 rm 前再查）。
  它把 DSO 上传到未占用且未映射的 `/tmp_bt/addon_ram[.N].so`（N≤31），helper 文件用本轮随机
  token 的 `/tmp_bt/a7r3dp<token>_*` 独立名（不覆盖既有 `sdk_*` 文件、不写 addon 标记）；所有
  shell 命令都经过脚本内**小 allow-list**（`cat /proc/mounts`、pidof/comm/maps/readlink、tmpfs
  存在性检查、upload_tmpbt 的 md5/base64/chmod、helper 执行与 reader、rm；拒绝 `> /etc`、mount、
  insmod/rmmod 等任何其它命令）。远端 dlopen helper 报告 `DL_RC_0` 后，用 reader 读取 res_addr
  的 `(handle, dlerror_ptr)`；`handle!=0` 才认为 dlopen 成功（constructor 已在 dlopen 返回前执行）。
  dlopen 后 runner 轮询 `if [ -e /tmp_bt/a7r3_fsys_probe_result.txt ]` 并 `cat` 该**固定文件**，
  把内容打印到 transcript 并存本地 log（`probe_result_captured` / `probe_result_text` /
  `transcript["probe_result_file"]`）；预检/上传前/清理前均重新做严格 tmpfs 检查，并只预清理
  这个固定 result 文件（不删其它文件）。
  清理（finally）：用 `build_remote_svc_elf(..., 91, (alloc, 0x10000))` **munmap 仅 64 KiB 临时
  trampoline 页**，然后只 `rm -f` 本轮上传的 tmpfs 文件**加固定 result 文件**。**没有 dlclose：
  DSO 仍映射在 im.elf 里，直到冷启动**；不能也不会卸载它。
- **能记录什么**：DSO 的字段报告由固定结果文件回传：runner 读取 `/tmp_bt/a7r3_fsys_probe_result.txt`
  并把内容打印进 transcript、保存到本地 `build/persist-loader/a7r3_dso_probe_run_*.log`，读后
  （finally）删除该固定文件；同时记录 dlopen handle / dlerror_ptr（失败时读 dlerror 文本）、
  dlopen 前 `/proc/<pid>/fd/1` readlink 目标（实机证据是 `/dev/console`，不再是输出通道）、
  dlopen 后 maps 是否出现该 DSO 映射、清理结果。**不要依赖 fd1 stdout**：DSO 完全不写 fd 1；
  脚本仍保留 `probe_stdout_captured` 观测（只有 dlopen transcript 真出现 `A7R3_FSYS_PROBE 1`+
  `PROBE_RESULT=` 才为 True），但在实机上应为 NO。若结果文件读取失败，
  `probe_result_captured=False` 且只有 host 侧 handle/maps 证据，不夸大。

## 6. 变更范围（写什么、不写什么）

**探针进程内的内存副作用（仅此）**：

- Fsys 设备锁：`get_drv("A:\")`（现有实机语义：成功即持锁）→ 仅 `/dev/mmc*` 名字时
  `get_mutex(drv+0x954)` 取 id → **恰好一次** `unlock_dev(id)`。`get_drv` 成功但名字不是
  `/dev/mmc*`、或 `get_mutex<0` 时无法解锁，探针停止并打印 `LOCK_NOTE=...UNRESOLVED`（这是按指示
  不自作主张取锁/解锁的已知残余）。
- Fsys 驱动内存：**只写 `drv+0x254` 的 1 个字节为 0**，且在每次 fsfirst 之前、已通过 maps 确认
  该地址可写；这是现有 LUT 源码对 PrFILE find 缓存的失效方式。除此之外不写任何 Fsys 内存。
- 本进程内存：栈上的 `maps` 快照、`find_info[2112]`、**12,288 B 有界输出缓冲**、字段局部变量。
  `find_info` 清零只是本进程栈数组，不是驱动内存；在取得 mutex id 的路径上输出缓冲只在
  unlock 之后才写（ELF→fd 1；DSO→固定 result 文件）；无 mutex id 可用的提前停止（含 name 非
  `/dev/mmc*` / get_mutex<0，此时可能仍持未解决 get_drv 锁）直接写部分报告。overflow 时有界截断
  并加 `PROBE_OUTPUT_OVERFLOW=1`。
- **不写 SD/Flash、不写 `/etc`**：没有 SD/Flash 写、没有挂载、没有 fsync、没有 `fopen`/`fwrite`；
  **不打开任何块设备/设备节点**。ELF 仅以 flags=0 读 `/proc/self/maps` 并写 fd 1。DSO 以 flags=0
  读 `/proc/self/maps` 与 `/proc/mounts`，并在严格 tmpfs 检查后只对**唯一固定 RAM tmpfs 路径**
  `/tmp_bt/a7r3_fsys_probe_result.txt` 做 `unlink` + `O_WRONLY|O_CREAT|O_EXCL(193)` 创建、
  `write`、`close`（DSO 不写 fd 1、不写任何其它文件）。host `run_dso_probe.py` 只在 `/tmp_bt`
  tmpfs 上传 helper/DSO 并 `rm -f` 本轮上传文件 + 固定 result 文件（不删其它文件）。
- host `run_terminal.py`（仅批准后运行）：通过既有 USB 工具**上传**到 `/tmp_bt/a7r3_fsys_probe`
  （RAM tmpfs）并执行，最后 `rm -f` 这个 tmpfs 文件；不写 SD/Flash，不加载 addon/kmod。
- host `run_dso_probe.py`（仅另行批准后运行）：先校验 pin，再用既有底层 helper 在 im.elf 内做
  `mmap2(64 KiB)`、写 stub、cacheflush、ptrace remote dlopen 一次并读 handle；**写 RAM 注入临时页
  与 /tmp_bt tmpfs 文件属于状态变更**（不写 SD/Flash、不写 /etc、不加载 FL4/KMOD、不写 addon
  标记）。finally 只 munmap 该 64 KiB 临时页并 `rm -f` 本轮上传的 tmpfs 文件；**没有 dlclose**，
  DSO 留在 im.elf 映射中直到冷启动。
- 未做的事：`set_ctx`、`dlopen`（探针内部）、`init_module`、`mkdir`、`unlink`、`mount`、任何 B..Z
  的 `get_drv`/`get_mutex`、任何非 A: 的 fsfirst pattern、任何目录/文件创建。

## 7. 静态 / 模拟审计证据

`tests/test_persist_probe.py`（43 项，离线通过）：

- 源码（去注释后）禁止 token：`O_WRONLY/O_RDWR/O_CREAT/O_TRUNC/...`、`openat/creat/unlink/rename/
  mkdir/rmdir/truncate/ioctl/mmap/execve/fork/clone/writev/pwrite/...`、`mount/umount/fsync/
  init_module/delete_module/dlopen/set_ctx/fopen/fread/fwrite/fclose/...` 均不出现；无任何 `O_*` 宏。
- syscall 编号 define 恰好是 `PR_SYS_EXIT=1, PR_SYS_READ=3, PR_SYS_WRITE=4, PR_SYS_OPEN=5,
  PR_SYS_CLOSE=6, PR_SYS_UNLINK=10`；源码仅 1 个 `svc #0`；`probe_sys` 调用点计数为
  EXIT1/READ2/WRITE1/OPEN3/CLOSE3/UNLINK1（write 1 个站点在 `pr_out_write_fd`；open 仅
  `/proc/self/maps` flags0、`/proc/mounts` flags0、固定 result 的 `PR_RESULT_OPEN_FLAGS=193`+
  mode0600；unlink 仅固定 result）。**取得 mutex id 的 stdout 分支只在 `#ifndef PR_DSO_FILE_OUTPUT`
  使用字面 fd1**，DSO 分支无 `pr_out_write_fd(1,`。`#if defined(A7R3_PROBE_DSO) &&
  !defined(PR_DSO_FILE_OUTPUT)` → `#error`。exit 只在 ELF entry 中，DSO constructor 段没有 exit。
- 绝对路径字面量是 `/proc/self/maps`、`/proc/mounts`、`/tmp_bt/a7r3_fsys_probe_result.txt`、
  `/tmp_bt`、`/dev/mmc`；盘符字面量共 5 个：**1 个 `A:` root + 4 个 `E:` PRFILE pattern**，
  没有其它盘符；`ops.get_mount_drives/get_drv/get_mutex/unlock_dev/fsfirst/fsnext` 调用点各 1 个；
  `get_drv` 调用参数是 `PR_ROOT_A`；`get_mutex` 调用参数是 `(const char*)drv + PR_DRV_OFF_NAME`；
  `if (!name_mmc)` 分支在 get_mutex 之前并 `return`（不 unlock、不枚举）；`GET_MUTEX_OK=1` 之后到
  `unlock_dev(mid)` 之间没有任何 `return`。
- 源码含 `PR_FIND_INFO_SIZE 2112`、`attr 0x80`、每次 fsfirst 前 `pr_zero(find_info, 2112)` 再写
  `*(volatile uint8_t*)cache_addr = 0`、`count>=64` 上限、`fsnext` 只在 `rc==0` 时进入。
- 两个 ARM 产物：ELF32 LE；ELF 是 ET_EXEC/EM_ARM、**单一 PT_LOAD 且 R+X、filesz==memsz、无
  writable/NOBITS 节**；DSO 是 ET_DYN/EM_ARM、无 `DT_NEEDED`、无未定义动态符号、`.init_array`
  非空且带 1 个 `R_ARM_RELATIVE` 重定位（constructor 会被 loader 调用）；两产物各只有 **1 个**
  ARM `svc #0` 指令字；两产物均含 `/proc/self/maps`、`/dev/mmc`、`A7R3_FSYS_PROBE 1` 等预期字面量；
  **DSO 含 `/proc/mounts` 与 `/tmp_bt/a7r3_fsys_probe_result.txt`，ELF 不含这两个路径/`/tmp_bt`**；
  不含任何禁用字节串（包括任何 `nflash` 大小写形式、`/dev/sd`、写 API 名）。
- 主机模拟（`persist/probe/a7r3_fsys_probe_hostsim.c` 把真实核心同源编译到 x86，不跑 ARM）：
  - `no_fsys_map` → exit 3，0 次 Fsys 调用；
  - `no_a_bit`（mask=2）→ exit 4，只有 1 次 get_mount_drives，0 次 get_drv/mutex/fsfirst；
  - `ok`（mask=0x7，故意含 B/C 位；PF 默认 `0x45 'E'`）→ `DRV_ROOTS=A:\|` 只 1 次；mount=1、drv=1、mutex=1、unlock=1、
    fsfirst=4、fsnext=6；4 次 fsfirst 的 `find_info` 都是全零且 `drv+0x254==0`；输出含全部字段行、
    `A7R3EXT_ALL COUNT=3 ... END_RC=0x00000002`、`CONFIG_CFG COUNT=1`、`PERSIST_ABSENT FIRST_RC=2`、
    `PERSIST_ALL COUNT=2`、`UNLOCK_OK=1`、`COMPLETE ENUM=EXECUTED`；host syscall mask 仅
    `{READ,WRITE,OPEN,CLOSE}`，无 exit、无其它 open、无坏 fd 写；
    四个 fsfirst pattern 全为 `E:\A7R3EXT\...`（`DRV_PF=0x45 'E'` 后才允许枚举）。
  - `pf_not_e`（PF='A'）：`ENUM_ALLOWED=0 ENUM_SKIP_REASON=PF_NOT_E`、0 次 fsfirst、仍 mutex/unlock 各 1、
    `COMPLETE ENUM=SKIPPED`、exit 0；DSO 文件模式下同样无 fd1 写、结果文件在 unlock 后写出。
  - `non_mmc` / `non_mmc_pf_e`：名字 `/dev/sda1` 只以 hex 输出（`DRV_NAME_HEX=...`），
    `GET_MUTEX_CALLED=0 NAME_NOT_MMC`、0 次 mutex/unlock/fsfirst、`LOCK_NOTE=...UNRESOLVED`、exit 6；
  - `mutex_fail`：get_mutex=-1 → exit 7、0 次 unlock/fsfirst；`unlock_fail`：枚举后 unlock 一次并
    报 -1 → exit 8；`getdrv_fail/getdrv_null` → exit 5、0 次 mutex；
  - `state_busy`(0x140)、`tntfs`(0x10)、`cache_ro`、`state_badptr` → `ENUM_ALLOWED=0` 带原因、
    0 次 fsfirst、仍 `unlock=1`、`COMPLETE ENUM=SKIPPED`、exit 0；
  - `fs_error`（fsfirst=0x80000005）与 `next_error`（fsnext=0x80000003）原样报告，不吞成“不存在”；
  - `many_entries`（70 个）→ `COUNT=64 NEXT_CALLS=63 LIMIT_HIT=1`，只打印前 8 个 ENTRY。
  - **P1 顺序**：`ok` 场景 `SIM_WRITES_BEFORE_UNLOCK=0`、`SIM_FIRST_WRITE_UNLOCK_CALLS=1`、
    `SIM_WRITES_AFTER_UNLOCK=11`、`SIM_STDOUT_BYTES=2088`；`state_busy/tntfs/cache_ro/state_badptr`
    等 SKIPPED 路径也 `WRITES_BEFORE_UNLOCK=0`；把 `PR_OUT_CAP` 用 host 编译定义改为 512 的溢出
    变体得出 `PROBE_OUTPUT_OVERFLOW=1`、输出 ≤552 B、`UNLOCK_CALLS=1`、`WRITES_BEFORE_UNLOCK=0`。
  - 源码审计另断言：`pr_out_ch` 只 append 不 flush；`pr_out_flush` 不出现在 `GET_MUTEX_OK=1` 与
    `unlock_dev(mid)` 之间；唯一 write 调用点在 `pr_out_write_fd`。
  - **DSO 文件输出变体**（同一 hostsim 用 `-DPR_DSO_FILE_OUTPUT=1` 重编）：
    `ok` → `SIM_FD1_WRITE_CALLS=0`、`SIM_STDOUT_BYTES=0`、`RESULT_WRITE_CALLS=11`、
    `RESULT_OPEN_CALLS=1`、`RESULT_UNLINK_CALLS=1`、`RESULT_LEN=2088`、`WRITES_BEFORE_UNLOCK=0`、
    `FIRST_WRITE_UNLOCK_CALLS=1`，`RESULT_HEX` 解码含 `UNLOCK_CALLED=1…`、`PROBE_RESULT=COMPLETE`；
    `state_busy` → 无 fd1 写、结果文件含 `ENUM_ALLOWED=0 …`、`COMPLETE ENUM=SKIPPED`；
    `result_notmpfs` → fd1=0、RESULT write/open/unlink 全 0、RESULT_LEN=0、`UNLOCK_CALLS=1`；
    `result_stale` → unlink 1 次后重建（结果不含 `STALE-OLD-RESULT`）；`non_mmc` → fd1=0、
    `UNLOCK_CALLS=0`、结果文件仍写 `STOP_NAME_NOT_MMC`/未解决锁说明（无 id 例外）；`pf_not_e` →
    fd1=0、先 unlock 后写结果、`ENUM_SKIP_REASON=PF_NOT_E`、0 次 fsfirst。
- `tests/test_persist_dso_probe.py`（23 项，离线通过；只用假 shell/USB 模块，不跑 ARM）：
  pin 篡改（data/report/source/path）被拒；`--check-only` 不 import USB、无确认旗标 rc2；shell
  allow-list 正例/反例（含 `rm -rf /etc`、`> /etc/passwd`、mount/insmod/rmmod、拼接命令等被拒，
  `checked_shell` 在调用 fake sh 之前抛 ShellDenied）；tmpfs fake line 被拒（options 里 tmpfs/
  `/tmp_bt_evil`/后挂 ext4）；目标槽位跳过已映射与已存在文件（`addon_ram.so`→`_2.so`→`_3.so`），
  31 个全占抛错；**假管线**端到端确认 `mmap→writer→cflush→dlopen 一次→reader`、handle 读取、
  dlerror 失败路径、maps 后验、上传顺序、finally `munmap` + `rm` 后所有 tmpfs 文件清空、
  `dlclose_called=False`、`dso_remains_loaded=True`；新增：dlopen 成功后轮询并读回固定结果文件
  `probe_result_captured=True`、内容在 `probe_result_text`/`transcript["probe_result_file"]`、
  清理 `rm_paths` 含固定结果文件且**不删其它 sentinel tmpfs 文件**、旧 STALE 结果先被预清、结果
  文件缺失时 `probe_result_captured=False` 仍照常清理；探针 stdout 只在 transcript 真含
  `A7R3_FSYS_PROBE 1`+`PROBE_RESULT=` 时才标记 captured；非 tmpfs 挂载时上传数为 0。
- **真实 `main()` 回归测试（P0）**：monkeypatch `_import_camera_modules` 为假 USB/Fsys 模块
  （真实 pin gate、真实 `inject_dso_once`）并传确认旗标，验证 `main()` 的 `/tmp_bt` 检查使用
  allow-listed `/bin/busybox cat /proc/mounts`、能走到 inject、`dlopen` 恰好 1 次、清理完成并
  rc0；无确认旗标时不会 import 相机模块、rc2。（主入口曾误用未允许的 grep 命令，已在源码与测试中
  一并修复，allow-list 未放宽。）
- 全量测试 `python -B -m unittest discover -s tests -p 'test_*.py' -q`：**518 tests OK**（含本模块 43 项 + DSO runner 23 项）。

## 8. 残余风险 / 未验证（批准前请评审知悉）

1. **standalone ELF 几乎肯定拿不到 Fsys 契约数据**（§2）；它的价值是安全、可审计的终态与
   fail-closed 证据。实际字段只能靠 DSO 在 `im.elf` 里跑；实机只读核查已确认 im.elf fd1 指向
   `/dev/console`（不是 Service Terminal），因此 DSO 已改为固定 `/tmp_bt` 结果文件通道且不写
   fd1；该文件通道在 im.elf/真机上的写入、读回、tmpfs 余量、loader 兼容性和 `im.elf` 线程栈
   余量（本核心约 23 KiB 栈）仍未在设备上验证。
2. **`get_drv` 成功即持锁**来自现有 `a7r3_lut.c` 的实机经验，不是本轮证明；名字非 `/dev/mmc*` 或
   `get_mutex<0` 时可能留下不可释放的锁（exit 6/7 会打印 `LOCK_NOTE=...UNRESOLVED`）。这是按
   “非 SD 不取 mutex / 拿到 id 才 unlock”的指示能给出的最保守行为，不是已解决。
3. **`set_ctx` 未调用**：fsfirst/fsnext 不 `set_ctx` 是否能工作（现有 LUT 的 `try_read_sd_dir` 前
   也不 set_ctx，但与 fopen 前的 set_ctx 不同）未证实；若返回 2/错误，应如实视作“在未 set_ctx
   的契约下观测到的值”，不能据此声称 PERSIST 一定不存在/一定存在，也不能为探测调用 setter 去
   “恢复 NULL”。`fsfirst` 前清 `drv+0x254`/`find_info` 是现有源码行为，同样未经本轮实机重验。
4. **PF 门禁与 E: pattern**：2026-12-22 真机 DSO 成功返回 PF=`'E'`（0x45）、fs_type=0x03；当时的
   四个字面 `A:` pattern 全部返回 `0x80000086`（prefix 错，COUNT 0，未取得存在/缺失语义）。本版本
   已按实测改为：先读 PF 并 fail-closed 只接受 `0x45 ('E')`，四个 pattern 用 `E:\A7R3EXT\...`；
   若 PF 不是 'E' 则 `ENUM_SKIP_REASON=PF_NOT_E`、不调用任何 fsfirst。仍不尝试 PF+1 或其它盘符
   改写；E-prefix 结果尚未实机验证，需下一次单独批准。
5. **枚举前强门禁会 SKIP 一些本来想看的 fsfirst**：`fs_type==0x10`（TNTFS）、state busy 0x140、
   ctx NULL/不可读、state ptr 不可读、find cache 不可写都会 `ENUM_ALLOWED=0`（只报告 + 解锁）；
   因此部分“需要确认的 fsfirst 返回码”首次运行可能是 NOT_TESTED；是否放宽是下一次评审/批准的事。
6. **maps 快照是时点的**：快照 1024 个 readable 映射上限；实际 maps 超限/格式异常/行>511 字符/
   总>1 MiB 会 fail-closed（exit 3，无 Fsys 调用）。地址可读性检查与实际调用/读取之间仍有 TOCTOU
   （与现有 port 同级残余）。maps 只在开头读一次。
7. **未验证**：`get_mount_drives` 的位图语义/返回多于 32 位（类型按 unsigned）；`get_drv`/
   `get_mutex`/`unlock_dev` 成功码未在真机重新取证（unlock 非 0 只报告）；`fsfirst/fsnext` 的
   attr=0x80 / info[2112] / 首字指针 / attr 0x26 布局来自现有源码与仓库外资料，不是 A7R3A 本轮
   契约；`find_info` 名字指针指向的内存若在后续 fsnext 后才失效/越界，本探针按快照逐字节检查并
   显示 `<UNREADABLE>`，不猜。
8. **DSO 的 loader**：如 §2，现有 `r3a_inject.py --so`/`deploy_ram.validate_arm32_shared_elf()` 因
   本 DSO 不含 addon 门禁 markers 会直接拒绝；`run_dso_probe.py` 是独立的最小实现（不调用
   `cmd_deploy`、不改 validator、不加假 markers），仍须另行批准。它依赖既有 host 环境里的
   `keystone-engine` 来生成远端 helper blob（本机测试把 wheel 放在 `build/persist-loader/probe-pydeps`
   仅供离线验证；该目录是构建缓存不是源码）；若 camera-time 环境缺少它会在 USB 前报错退出。
   `get_verified_im_pid(force=False)` 仍要求 im.elf PID=158；终端必须已经可用（脚本不认证/不
   enable）；`dlopen` 后没有 dlclose，DSO 保持映射直到冷启动。DSO 输出改走固定 tmpfs 结果文件
   （硬件核查 fd1=/dev/console 后不再依赖 stdout）；runner 的 dlopen 后轮询读取、本地保存、
   预清理旧 result、读后删除该固定文件均只在 fake 管线离线验证过，真机未验证；若 result 写入
   或读取失败，只报告 `probe_result_captured=False`，没有契约字段文本。
9. **P1 输出缓冲的残余**：12 KiB 上限溢出时后续输出被截断（加 `PROBE_OUTPUT_OVERFLOW=1`），
   不保证 `PROBE_RESULT` 等尾部行存在；在取得 mutex id 的路径上解锁一定在首次 write 前完成。
   **例外**：name 非 `/dev/mmc*` 或 get_mutex<0 的提前失败没有 id 可 unlock，可能仍持 get_drv
   的未解决锁却需要直接写错误报告（exit 6/7，`LOCK_NOTE=...UNRESOLVED`）——此时写的是固定的
   `/tmp_bt/a7r3_fsys_probe_result.txt`（DSO，已不写 fd1）/ stdout（ELF）。DSO 写结果文件本身
   是 tmpfs I/O；若 tmpfs 写阻塞/满，仍可能阻塞 im.elf 线程（比旧 stdout=/dev/console 风险小，
   但不是零），且未做 fsync/回读校验（write_all 返回值纳入 out.err）。正常完整输出约 2.1 KB；
   栈占用约 23 KiB（im.elf 线程栈余量未验证）。

10. **已发生的一次 DSO 尝试（2026-12-22）**：曾获单次批准执行，`remote_dlopen` helper 返回
    `DL_RC_25`；只读定位为 runner 误用了 `deploy_ram` 的 R3 libdl 默认偏移 0xBC9/0xE05（A7R3A
    实际 0xBB1/0xDED，进入 dlopen 函数体内 +0x18）。当时无 addon_ram_3 映射、无 result 文件、
    相机仍活/同 PID/uptime 连续；helper 已恢复寄存器并抑制了 stop 信号。该次后已修 runner 并
    fail-closed 断言；**不要未经新批准重试**，下一测试前建议冷启动，并仍需用户另行授权。

## 9. 建议的批准措辞（尚未获批准，勿执行）

- **ELF（Service Terminal，单独一次）**：“批准把已校验 sha256=`d1a109d8…2b6291` 的 21,920 字节
  `a7r3_fsys_probe.elf` 上传到相机 `/tmp_bt`（RAM tmpfs）并通过 Service Terminal 运行一次；它只
  读 `/proc/self/maps`、只写 stdout，不打开块设备、不写 SD/Flash、不加载 addon/FL4；若 maps 中
  没有 libInfraFsys 则立即停止（预期如此）。”
- **DSO（另行、更敏感）**：“另行批准运行 `python -B persist\probe\run_dso_probe.py
  --confirm-a7r3a-dso-probe`：用 `build_remote_dlopen_elf` 低层路径把 20,612 字节
  `a7r3_fsys_probe.so` dlopen 进 `im.elf` 一次（写 RAM 注入代码/临时页属于状态变更）：它只读
  maps/Fsys 元数据与 A 盘（PF='E'）四个 `E:\` pattern 的 fsfirst/fsnext、取得 mutex id 后先 unlock 再写固定
  `/tmp_bt/a7r3_fsys_probe_result.txt` 结果文件（unlink+O_EXCL；**完全不写 fd 1**）、最多写
  `drv+0x254` 1 字节、取/放 A 盘设备锁各一次（非 `/dev/mmc*` 或 get_mutex<0 的无锁提前失败会
  直接写结果文件并可能留下未解决锁）；不写 SD/Flash、不写 /etc、不加载 FL4/KMOD、不写 addon
  标记；runner 读回并展示结果后清理该固定文件和本轮上传的 `/tmp_bt` RAM 文件，并 unmap 64 KiB
  临时页（无 dlclose，DSO 留到冷启动）。”
