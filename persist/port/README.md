# persist/port — A7R3A 自动加载的**离线设备端口原型**（P0 修订版）

> **状态：仅离线实现 / 主机 fake 测试 / ARM 只编译。**
> 本轮没有连接相机、没有 USB、没有向相机上传任何东西、没有写任何
> Flash / nflasha / `/etc` / 分区表，**没有执行过任何 ARM 产物**。
> 本目录不是可上机产品，也没有接入 `build.ps1` 或 `persist/preload` 的现有构建。
> 任何真实设备试验都需要单独的评审、备份与明确授权。

设备端口真实 C 逻辑在 `persist/port/a7r3a_port.c`，通过 `struct a7r3p_port`
接入已评审的 `persist/persist_policy.c` 状态机；密码学/格式/状态机原文件未改。

本轮（集成候选修订）相对上一版的关键改动：

1. **只探测量已证 SD 的 A 盘**：不再枚举 B..Z、不再对 nflash 候选调用
   `get_drv/get_mutex`（实证见 `build/device_lut_path_check.log`：mask=0x3，A 是 SD，
   `B: /dev/nflash*`）。双卡/其它槽未验证，代码不支持。
2. **存在性改用目录枚举**：`PRFILE fsfirst/fsnext` 列表成功才允许说“缺失”；
   `fopen(NULL)` 不再被当作 absent。列表错误 / 列表说存在但 fopen 失败 →
   I/O 错误按拒绝处理，不写 STATE。
3. **真正等 addon 完成**：确认 `/tmp_bt` 是 tmpfs 后、dlopen 前创建
   `/tmp_bt/addon_arm` 并移除 `addon_off`/`addon_quit`；健康检查要求
   `/tmp_bt/addon.log` 含 `SDK_INSTALL_COMPLETE`、最后一条 `SDK_LUT_ABI=` 为
   `0x3`、无 `SDK_FAULT`，否则 health 失败、STATE 留 TRYING。
4. **staging/标记防 symlink**：固定 tmpfs 路径先 `unlink` 再
   `O_WRONLY|O_CREAT|O_EXCL`（`0000301` = 0xC1），不再用 `O_TRUNC`；unlink 失败或
   EEXIST 都 fail closed。
5. **日志新鲜度（P1，复审新增）**：确认 tmpfs 后、dlopen 前 unlink 旧的
   `/tmp_bt/addon.log`（unlink 非 ENOENT 失败 → 不 dlopen），并置 `log_fresh=1`。
   `health_check()` 必须看到 `log_fresh`，否则拒绝（即使旧日志有完整
   `SDK_INSTALL_COMPLETE`+ABI3）。addon worker 的 `a7r3_log_init(O_CREAT|O_TRUNC)`
   会重建新日志；旧日志被删后 addon 未重建 → health 失败。
6. **P1**：`unlock_dev` 非 0 → poison 并向调用者传播错误。
7. **实机契约**：`drv+0x920` fs_type = **0x03**；A 盘的 PF 字母 `drv+0x0a` =
   **'E'**（不是 'A'）；ctx=0x0479a688 非空、state_word=0x10000（busy=0）、mutex id=3
   / unlock 返回 0、`get_mount_drives()` mask=0x3（B bit1 从未触碰）；
   `get_drv("A:\\")` 返回 drv、name `/dev/mmcb...`。默认
   `A7R3P_CONFIRMED_FAT_FS_TYPE=0x03`；Drive A 的 PF 字母**必须**为
   `A7R3P_A7R3A_SD_PF_LETTER 'E'`，路径/模式用 `E:\...`；`'A'` 或其它字母
   （B/F 等）一律拒绝，无回退、不碰 B。`get_drv` 仍用 `A:\`。
   **ctx 处理改为匹配已验证的 A7R3A config.c/lut.c 调用方式**：acquire 成功后
   `set_ctx(ctx)` 一次，**不恢复**；移除 `saved_ctx`/恢复 NULL 的代码和
   `A7R3P_CTX_RESTORE_CONFIRMED` 编译门。实机已证实 set_ctx 后 sfopen 写、4×
   fwrite/fsync/close/readback 成功且冷启动后文件仍在；set_ctx 未恢复时进程/dmesg
   正常。`Fsys_Context` 无线程局部性/全局影响的完整证据，残留风险见 §5。
   PRFILE 用 `E:\A7R3EXT\PERSIST\*` 的新只读探针已通过（fsfirst rc0=found，fsnext
   rc0=next 后 rc2=end/not-found；PERSIST 不存在时 rc2）。`A:\...` 字面曾返回
   0x80000086（前缀错误已排除）。**实际 96B STATE.BIN 写/完整 SD 布局、
   init_module、dlopen 自动动作仍未验证。**
8. **最终集成候选 DSO（不运行）**：`a7r3a_port_preload.c` 把 policy+format+port 与
   既有 preload worker（20 s 等待）链接成 DSO；新增顶层 `A7R3P_PRELOAD_ARMED`
   编译门，**默认 0**：`a7r3p_device_attempt()` 在任何 syscall/Fsys 之前返回 -38
   (ENOSYS)，因此默认候选即使被误加载也不会读 SD/写 SD/init_module/dlopen。
   额外用 `-DA7R3P_PRELOAD_ARMED=1` 构建了独立命名的 **ARMED smoke** artifact
   （`a7r3_persist_preload_worker_port_armed_smoke.so`，只编译、未获批准、未运行）：
   无 PERSIST manifests/STATE → `NOOP_NO_VALID_SLOT` 且不写 SD；坏 STATE →
   `REFUSE_STATE_INVALID`；TRYING → `REFUSE_STATE_TRYING`。开启时默认 worker 等待
   1000 ms（构建覆盖 `A7R3P_PRELOAD_WAIT_MS=1000u`，原默认 20000 ms）、grace 30000 ms。**这是离线候选，不可安装/运行。**
9. **ARMED smoke 结果标记**：仅在 `A7R3P_PRELOAD_ARMED=1` 的 glue 里，`a7r3p_boot()`
   返回（或 init 失败）后调用 `a7r3p_a7r3a_write_smoke_result(rc)`：再次确认
   `/tmp_bt` 最后挂载为 tmpfs，unlink+O_CREAT|O_EXCL 固定路径
   `/tmp_bt/a7r3_persist_smoke_result.txt`，写 `ARMED_RC=<十进制 rc>\n`、fsync、close；
   仅 RAM tmpfs，无 Fsys/SD/Flash 调用，且在 boot 返回后（无持锁）。当前布局
   （PERSIST 只有 `R1_WRITE.TXT`，无 STATE/SLOT）预期 `ARMED_RC=5`
   (`NOOP_NO_VALID_SLOT`)。默认 unarmed 候选不会写此标记。配套 host runner
   `persist/port/run_armed_smoke.py`（`--check-only` 可离线验证 pin；真机路径需
   `--confirm-a7r3a-armed-smoke`，当前未批准/未运行）复用 `run_dso_probe` 低层注入，
   仅把结果文件名改到 smoke marker，Senser-only、tmpfs 严格、finally 只清 RAM
   （trampoline + 本次上传 + marker），不写 probe result、不写 Flash。

---

## 1. 文件

| 文件 | 说明 |
|---|---|
| `a7r3a_port.h` | API、偏移/系统调用常量、编译期 FAT 门、`struct a7r3p_a7r3a_dev` |
| `a7r3a_port.c` | **真实端口逻辑**（离线审查 + 主机 fake 执行；未上机） |
| `a7r3a_port_preload.c` | 把现有 preload worker 的 `a7r3p_device_attempt()` 接到真实端口 + `a7r3p_boot()` |
| `a7r3a_port_hostsim.c` | **仅主机测试用** fake ARM syscall / fake Fsys / fake dlopen / 内存 SD |
| `run_armed_smoke.py` | 离线 pin/`--check-only` 可验证的 ARMED smoke host runner；真机路径需 `--confirm-a7r3a-armed-smoke`（当前未批准/未运行） |
| `tests/test_persist_port.py` | 48 个离线测试（主机 fake 执行 + ARM 只编译静态检查 + runner 离线检查） |

未改动任何既有文件（`persist/policy/format/sha`、`preload`、`local/`、`tools/`、
`build.ps1`、`AGENTS.md` 等）。

## 2. 构建产物（build/persist-loader/，本轮实测）

| 产物 | 大小 | SHA-256 |
|---|---:|---|
| `a7r3_persist_preload_worker_port.so`（默认 **unarmed**，readiness+timing+light+adaptive grace） | 147,692 B | `baedbe12377c3bd58d665812fd1f81c72daffec6ce8bd969ed935531a6a6d02a` |
| `a7r3_persist_preload_worker_port_armed_smoke.so`（**ARMED + timing + light init wait + adaptive grace**） | 154,092 B | `9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206` |
| `a7r3a_port.o`（ARM relocatable） | 117,644 B | `4e233a430455e5c7ba7f5b3307108411565a1e4008b36d66951b076e0f6482b8` |

`build/persist-loader/port-artifacts.json` 是机器可读的 size/SHA-256 清单（测试
会重建并更新它；哈希随源码/Zig 版本变化，以该文件为准）。
主机 fake harness 在 `build/persist-loader/host/` 有三个变体：
`..._confirmed.exe`（FAT=0x03，正常主机 fake 测试）与 `..._unconfirmed.exe`
（显式 `-DA7R3P_CONFIRMED_FAT_FS_TYPE=0xFFFFFFFFu`，仅验证可选 FAT 编译门仍全拒）。
没有 ctx 编译门；ctx 按实测调用方式 set_ctx 后不恢复。

ARM DSO 静态检查（真实解析 ELF32，不是“看起来像”）：

- ELF32 LSB，`ET_DYN`，`e_machine=EM_ARM(40)`；
- `.dynsym` 唯一 undefined 符号是 **weak** `pthread_create`（bind=2，`st_shndx=0`）；
- `DT_NEEDED` 为空；没有 libc/libdl 等动态导入，没有 `mount/system/popen/execve/dlopen` 等导入；
- 默认 unarmed DSO：`.text` 26,036 B，`.rodata` 1,448 B，`.bss` 3,407,876 B（约 3.25 MiB）；
  ARMED+FL4 trace DSO：`.text` 26,264 B，`.rodata` 1,448 B，`.bss` 3,432,644 B（约 3.27 MiB）。
  两者都只含 weak `pthread_create` undefined、无 `DT_NEEDED`；
- `.bss` 说明：
  （既有 policy 的 3 MiB plugin + 256 KiB FL4 固定缓冲 + 端口 maps 快照等）；
- 字符串含 `/proc/self/comm`、`/proc/self/maps`、`/proc/mounts`、`/proc/modules`、
  `/tmp_bt/a7r3_persist_addon.so`、`/tmp_bt/addon.log`、`/tmp_bt/addon_arm`、
  `/tmp_bt/addon_off`、`/tmp_bt/addon_quit`、`SDK_INSTALL_COMPLETE`、`SDK_LUT_ABI=0x3`、
  `SDK_FAULT`、`A7R3EXT`、`PERSIST`、`STATE.BIN`、`a7r3_fl4`；
  **不含** `nflash`、`/dev/mem`、`/etc`、`/dev/block`、`mmcblk`、`/tmp/`（注意 `/tmp_bt/` 不是 `/tmp/`）、
  `insmod`、`rmmod`、`dlclose`、`/dev/mmc` 整段字面量（`/dev/mmc` 前缀在
  `persist_format.c` 里被编译为逐字符立即数比较；源码中有）。
- 写面：Fsys 侧唯一 `fopen(path,"w")` 在 `a7r3p_a7r3a_write_file()` 内，且强制
  `name=="STATE.BIN"`、`len==96`；原始 syscall 的写只在 (a) FL4 ABI/STAT 零长探针
  `write(0x7E5F/0x7E59,0,0)`，(b) 已确认 tmpfs 上的 staging 文件，以及 (c) 已确认
  tmpfs 上的 `/tmp_bt/addon_arm` 空标记（`open(O_CREAT|O_EXCL)` + close）。

## 3. 真实端口代码行为

### 3.1 编译期门（FAT=0x03 已实测；ctx 门已移除）

- `A7R3P_CONFIRMED_FAT_FS_TYPE` 默认 `0x03u`：来自真实 A7R3A A 盘只读探针
  （`drv+0x920=0x03`）。仍保留 `-D` 覆盖能力。`0x03` 接受；TNTFS `0x10`、`0x2A`
  等所有其它值拒绝。主机 `..._unconfirmed.exe`（显式 `-D...=0xFFFFFFFFu`）实测
  `fat_confirmed=0`、所有 fs gate 0、`init/read` 的 `sys_open`/`get_drv` 增量为 0。
- 不再有 `A7R3P_CTX_RESTORE_CONFIRMED` 编译门：ctx 按实测调用方式处理（见 §3.3）。
  默认集成候选 DSO 的正路径由 preload glue 的顶层 `A7R3P_PRELOAD_ARMED`（默认 0）
  关闭，端口代码本身在 FAT/PF 契约下工作。
- 主机 `..._confirmed.exe` 用实测 `FAT=0x03` 跑正常 fake 测试；`..._unconfirmed.exe`
  仅验证可选 FAT 编译门仍 fail closed。没有 ctx 测试变体。
- 文件名白名单只有 8 个：`DISABLE`、`STATE.BIN`、`SLOT_A.MF`、`SLOT_B.MF`、
  `PLUGIN_A.SO`、`PLUGIN_B.SO`、`FL4_A.KO`、`FL4_B.KO`。
- `/dev/mmc` 名字白名单复用 `a7r3p_device_name_allowed()`（`/dev/mmc`+1..56 个 ASCII
  字母数字；拒 `/`、`\`、`.`、空格、NUL 等）。

### 3.2 只探测 SD 的 A 盘（P0-1）

- `select_drive()` 先调用 `get_mount_drives()`，要求位图 bit0（A）存在；**只**调用
  `port_acquire('A')`。位图里其它 bit 只读参与 `& 1` 检查，**永远不遍历 B..Z，也不对
  它们调用 `get_drv/get_mutex/unlock`**。`get_mount_drives()==0` 或 bit0 缺失 → 直接
  拒绝（不回退 `0x3` / 不猜）。
- 实证（`build/device_lut_path_check.log`）：`SDK_LUT_DRIVES=0x3`；A(drive bit0) 的
  `get_drv/get_mutex` 后 `SDK_LUT_ACQ` 成功；B(bit1) 的 `SDK_LUT_SKIP_NFLASH=0x42`
  → B 是 nflash。上一版“枚举所有 mount 位再按名过滤”的写法会触碰 nflash，已删除。
- **双卡 / 另一槽未验证**：本端口只支持已证 SD 在 A 的这台机身；若将来要支持别的
  槽，必须先有只读设备证据，不能恢复遍历。
- **PF 前缀字母（实测 A 盘 = 'E'）**：实机只读探针给出 `drv+0x0a = 0x45 ('E')`，
  而 Fsys 盘符仍是 `'A'`（`get_drv("A:\\")` 返回该 drv）。`port_acquire()` 只接受
  `pf == A7R3P_A7R3A_SD_PF_LETTER ('E')`；`'A'`、`'B'`、`'F'` 等其它字母或不可读
  都拒绝，无回退、不碰 B。所有 Fsys 文件路径/FindFirst 模式用观测到的 PF 前缀：
  `E:\A7R3EXT\PERSIST\...`；`get_drv` 仍用 `A:\`。主机 fake 现在同样要求 `E:\`
  前缀（`A:\` 会报 invariant 失败）。
- `libInfraFsys.so` / `libdl-2.11.2.so` 由 `/proc/self/maps` **basename 精确匹配**，
  取最低映射地址；所有 Fsys/dlopen 入口要求为奇数（Thumb）且地址可读。偏移沿用
  `a7r3_lut.c` / `a7r3_config.c` 的实机证据（见 §8）。

### 3.3 Fsys 锁配对、ctx 调用方式、字段边界

`port_acquire('A')`：重新读 `/proc/self/maps` → `get_drv("A:\\")` → 检查 `drv+0x980`
可读 → 逐字节读 `drv+0x954` 名字 → `get_mutex(drv+0x954)` → 逐字段验证 → `set_ctx(ctx)`。

- `get_mutex<0`、或 `drv`/名字不可读导致无法安全调用 `get_mutex`：没有 id 可解锁，
  置 `lock_poisoned=1` 并停止所有后续 Fsys（**残锁无法释放**，见风险）。
- `get_mutex` 成功后所有失败路径恰好 `unlock_dev(id)` 一次。
- **P1 unlock 检查**：`unlock_dev(id)` 返回非 0 → `lock_poisoned=1`，
  `a7r3p_port_release()` 返回失败，read/path_exists/write/select 把该次结果按错误处理
  （包括把本应 MISSING 的读改报 ERROR），之后不再调用 Fsys。注释明确把 unlock 的
  “0=成功”也列为待验证约定。
- 驱动字段：`drv+0x980` 可读；`drv+0x954` NUL 结尾名字逐字节可读且 <64 B；
  `drv+0x920` fs_type 过正白名单；`drv+0x135c` 的 `state_ptr` 可读非 NULL 且
  `*state_ptr & 0x140 == 0`；`drv+0x250` 的 ctx 可读非 NULL；`drv+0x0a` 可读且必须
  `== 'E'`（A 的实测 PF 字母）。
- **ctx（已按实测调用方式）**：每次 acquire 成功后只调用 `set_ctx(ctx)` 一次；
  `a7r3p_port_release()` (release) **不恢复 ctx**。这匹配已验证的
  `a7r3_config.c`/`a7r3_lut.c` 调用方式（只 set、不 restore）。实机探针证实
  set_ctx 后 sfopen/write/fsync/close/readback 成功、冷启动文件保持，且 set_ctx
  未恢复时进程/dmesg 正常。已移除 `saved_ctx`/恢复 NULL 与 ctx 编译门。
  **残余**：`Fsys_Context` 的线程局部/全局语义没有完整证据；最后一次 acquire 的
  ctx 会一直保持设置状态，是否影响其它线程/后续调用需继续评审（见 §5.2）。

### 3.4 目录枚举决定存在性（P0-2）

新增 `PRFILE_fsfirst/prfileFsnext` 解址：`0x0002033D` / `0x00020531`（与
`a7r3_lut.c` / `a7r3_shutter_sfx.c` 相同 Thumb 偏移；`find_info` 缓冲 **2112 B、
16 字节对齐**，首字为 entry name 指针，性质与既有真实代码一致）。

`a7r3p_dir_has(dev, hold, want, &present)` 的规则：

- 列表前先确认 `drv+0x254`（PrFILE 1-entry FindFirst 缓存）在 maps 中可写，并按
  `a7r3_lut.c`/`a7r3_shutter_sfx.c` 的做法清零（ARM 设备构建）；若不可写 → 不确定 →
  返回错误（不当作 absent）。主机 64-bit fake 因 8 字节 ctx 指针与 0x254 重叠，测试
  构建跳过这次写（`#ifndef A7R3P_PORT_HOST_TEST`），fake FindFirst 无缓存。
- 模式 `E:\A7R3EXT\PERSIST\*`（A 盘实测 PF 前缀 `E:`），attr=0x80，经 `set_ctx` 后调用 `prfile_fsfirst`，循环
  `fsnext` 直到 0=entry / 2=no more / 其他=error。
  **返回值语义**（0=找到，2=目录结束/无匹配，其它非零=错误/如 0x8000xxxx）：本仓库
  真实 A7R3A SFX 日志只有 `rc=2`（不存在目录）；其它值/错误码来自外部 ILCE-6400
  Fsys 逆向资料（[prism-research wifisync README](https://github.com/AlphaPrism-dev/prism-research/blob/main/mods/wifisync/README.md)：
  “real firmware's Fsys_FindNext ends a directory with code 2”，错误示例
  0x80000030/0x80010002）。**这不是 A7R3A 实测契约，上机前必须只读确认。**
- 任何 `fsfirst/fsnext` 错误码（非 0/2）、entry name 指针不可读、单次 walk 超过
  4096 项 → 返回 **uncertain/-1**，调用者不得把它当 absent。
- 完整 walk（或首调用即 2）且没看到 want → `present=0`；看到（FAT 名按 ASCII
  大小写不敏感比较）→ `present=1`。
- 空目录或缺失目录首调用返回 2 → present=0：随后 `read_file(STATE)` 会把
  STATE 当缺失（clean），但 manifest 也不存在 → `NOOP_NO_VALID_SLOT`，**不会写任何
  STATE**；只有目录可达且列出其它文件时才可能装。

使用规则：

- `path_exists(name)`：`present=1` → 返回 1；`present=0` → 0；列表错误 → -1。DISABLE
  以“列表中存在”为准（内容、长度无关；不要求再 fopen）。
- `read_file(name)`：**只有列表完整且明确没有该名字**才返回
  `A7R3P_FILE_MISSING(-2)`；列表错误或“列表有但 `pf2_fopen` 返回 NULL” →
  `A7R3P_FILE_ERROR(-1)`。存在且打开后仍按精确长度（不截断）读。
- `write_file(STATE)`：先目录列表（错误→拒）；若 STATE 已存在，必须能
  `fopen("r")` 成功（读权限确认）才允许进入 `fopen("w")`；若列表说存在但打不开 →
  拒绝且**不打开 "w"**。首次无 STATE 时，列表明确 absent 才允许新建。
- 这直接消除了上一版“`fopen(NULL)` 一律当 missing → 可绕过 TRYING/DISABLE”的 P0。

### 3.5 `STATE.BIN` durable write

只允许 `name=="STATE.BIN"`、`len==96`。同一锁/ctx 内：
`fopen(path,"w")` → 循环 `fwrite` 至 96 字节（短写继续；0/超界失败）→
`pf2_fsync==0` → `pf2_fclose==0` → 重新 `fopen("r")` 读回恰好 96 字节（并探测 EOF）
逐字节比对；policy 还会再读回一次。任何失败返回非 0；失败可能留下截断/旧 STATE
（设计上的 fail-closed，不改名/删除/重试）。

### 3.6 `load_fl4`（真实代码，未经设备验证）

长度边界 → 重算 SHA-256 与传入一致 → raw ARM EABI `init_module`（内联 `svc #0`，
`r7=128`）→ **完整**读 `/proc/modules`（上限 64 KiB），要求独立一行
`a7r3_fl4` 后接空格/Tab（`a7r3_fl4x` 等不算；找到后仍读完）→
`write(0x7E5F,0,0)==3`、`write(0x7E59,0,0)==0` → `fl4_verified=1`。失败不 rmmod、
不 dlopen；同一 boot 对象只成功一次；policy 不会在 FL4 失败后 dlopen。

### 3.7 `/tmp_bt`、staging 防 symlink、addon 门、dlopen（P0-3/4）

1. 读 `/proc/mounts`（上限 64 KiB，整文件；行>511 B 失败），只看 mountpoint 精确
   `/tmp_bt` 的**最后**一条挂载项，fstype 必须精确 `tmpfs`；不 mount，不存在/非
   tmpfs/被 overmount → 不进行任何 staging syscall。
2. **staging symlink/TOCTOU 修复**：固定路径 `/tmp_bt/a7r3_persist_addon.so` 先
   `unlink`（成功或 ENOENT 可接受；其它错误失败），再
   `open(path, O_WRONLY|O_CREAT|O_EXCL, 0644)`（ARM flags=`0000301`=0xC1；
   O_EXCL=0200=128）。unlink 失败 / open 返回 EEXIST 等 → 失败，不 fallback 到
   非独占 open；已测试“存在旧文件→删后重建”与两种失败注入。
3. 分块 `write`（EINTR 重试、拒绝 0/负数/超量）→ raw `fsync`(118)==0 → `close`==0 →
   重新只读打开，4 KiB 块逐字节比对 RAM 镜像 + 额外 1 字节必须 EOF；不匹配/超长失败。
   **未实现 fstat/fstatfs**：不验证打开的 inode 类型/tmpfs superblock，只依赖
   `/proc/mounts` 检查 + 末级路径 unlink + O_EXCL（断开常见末级 symlink 替换）。
4. **addon 门 + 日志新鲜度（确认 tmpfs 后、dlopen 前）**：先 unlink 旧的
   `/tmp_bt/addon.log`（成功或 ENOENT 可接受；其它失败 → 不 dlopen），再创建
   `/tmp_bt/addon_arm` 空文件（同样 unlink 后 O_CREAT|O_EXCL|O_WRONLY），并移除
   `/tmp_bt/addon_off`、`/tmp_bt/addon_quit`（各允许 ENOENT）。addon constructor
   (`local/a7r3a_entry.c:961-964`) 需要 `addon_arm` 存在且 `addon_off` 不存在才会
   `pthread_create(port_worker)`；缺 marker 会让 dlopen 有非 NULL 句柄但 worker 不跑。
   任一 unlink/open 失败 → 不 dlopen。只有以上步骤全部成功后才置
   `dev->log_fresh=1`；这是本次加载已删除旧日志的证明（addon worker 的
   `a7r3_log_init` 以 O_CREAT|O_TRUNC 新建日志）。
5. 重新读 maps 要求 `libdl_base+0xBB1` 为 Thumb 可读 → `dlopen(stage, RTLD_NOW=2)`
   → 非 NULL 句柄才记 `plugin_handle`。不 dlclose、不 rmmod；失败 staging 文件留在
   tmpfs（不删除）。

### 3.8 grace / health（P0-3）

- `grace_wait(ctx, ms)`：`nanosleep` 循环；`-EINTR` 用内核写回的 `rem` 继续补足；
  非法 rem 或其它错误返回 -1；完整期满才 0。
- `health_check()` 在 grace（默认 30 s）后调用，要求：
  1. `selected && !lock_poisoned && fl4_verified && plugin_handle != NULL`；
  2. **`log_fresh == 1`**（本次 dlopen 路径确实 unlink 过旧 `addon.log`）；否则即使
     存在一份 `SDK_INSTALL_COMPLETE`+ABI3 的旧日志也返回 -1；
  3. **重新确认 `/tmp_bt` 仍是 tmpfs**（读 `/proc/mounts`）；
  4. `write(0x7E5F)==3` 且 `write(0x7E59)==0`；
  5. 只读 `/tmp_bt/addon.log`（整文件、行/NUL 规则、**上限 256 KiB**，超限失败）：
     - 恰好一行 `SDK_INSTALL_COMPLETE`（addon 终态成功 marker，`a7r3a_entry.c:820`）；
     - 至少一条 `SDK_LUT_ABI=` 行，且**最后一条**必须精确 `SDK_LUT_ABI=0x3`；
     - 全文不得出现以 `SDK_FAULT` 开头的行（信号 handler 的 `SDK_FAULT=` 等）。
  缺日志/未完成/ABI 不符/有 fault/非 tmpfs/无新鲜度证明 → 返回 -1 → policy 返回
   `FAIL_HEALTH`，STATE 留 TRYING，不写 OK。旧日志已被 unlink，若 addon 未重建日志，
   `open("/tmp_bt/addon.log")` 失败 → 同样 -1。若 30 s 到期时 addon 尚未就绪，同样
  失败不留 OK。**残余：活跃 root 进程可在 unlink 后重新伪造新日志（见 §5）**。
- **这是 addon 专用的有限健康证据**：依赖 A7R3A addon 的日志文本/顺序；不证明相机/
  插件长期健康、异步故障或 30 s 之后的稳定性。初始就绪时间未实测。
- `a7r3a_port_preload.c` 提供 strong `a7r3p_device_attempt()`：
  `init → make_port → a7r3p_boot(&static boot)`（BSS 一次；默认门未过时直接
  `NOOP_DRIVE_DENIED`）。

## 4. 主机 fake 测试（全部离线）

```powershell
python -B -m unittest tests.test_persist_port -v          # 48 tests OK（本轮）
python -B -m unittest discover -s tests -p 'test_*.py' -q # 624 tests OK（全仓，含其它代理新增测试）
```

`a7r3a_port_hostsim.c` 提供 fake ARM syscall、fake PRFILE/Fsys、fake dlopen 与内存 SD；
`a7r3a_port.c`、`persist_policy.c`、`persist_format.c`、`sha256.c` 未修改地编译执行。
另有集成候选 glue/arming gate 的源码审计测试（默认 `A7R3P_PRELOAD_ARMED=0`，
`device_attempt` 在 init 之前返回 -38）；构建报告 worker 1000 ms（源码默认 20000 可覆盖）/ grace 30000 ms 检查。
场景：`gate`、`select`、`select_reject`、`select_no_a`、`select_empty`、
`select_ctxnull`、`lockfail`、`unlockfail`、`maps`、`read`、`write`、`dirfail`、
`openfail`、`health`、`logfresh`、`fl4`、`fl4_good`、`dlopen`、`dlopen_good`、`grace`、
`boot <pack> <out> [ok|fl4fail|disable|healthfail|healthfault|dirfail|openfail|stale]`。

关键覆盖（主机 fake 边界内，**不等于**设备证据）：

- 门：confirmed 构建下仅 `fs_type=0x03` 通过 name gate（TNTFS 0x10、0x2A、0x04、
  0xFF 等全拒）；`..._unconfirmed.exe`（可选 FAT override sentinel）的
  `init/read` 的 syscall/Fsys 增量为 0。**没有 ctx 编译门**。
- ctx：成功 acquire 调用一次 `set_ctx(ctx)`，之后不恢复（`set_ctx == get_drv`）；
  测试结束时 fake `ctx_null=0`（ctx 保持有效）。`select_ctxnull` 仍拒绝 NULL ctx。
- PF：`select_pf` 对 PF `'E'` 成功（letter=A、get_drv=1、set_ctx=1），对 `'A'`、
  `'B'`、`'F'` 均失败（selected=0、get_drv=1/get_mutex=1/unlock=1/set_ctx=0）；
  fake Fsys 的 fopen/FindFirst 只接受 `E:\A7R3EXT\PERSIST\...` 前缀，`A:\` 会
  触发 invariant 失败。
- **只碰 A**：mask 含 A/B/C 时只做 **1 次** `get_drv/get_mutex/unlock`，选中
  `letter=A /dev/mmcblk0`；A 被拒时 B/C 不被触碰；只有 B bit 时完全不调用
  `get_drv`；nflash 名候选不选；空 mask 不猜。
- 锁配对：成功/失败注入下 `get_drv==get_mutex==unlock`，除 get_mutex<0 的刻意
  残锁(`locks_held=1`)；每次成功 acquire 的 set_ctx 次数 == get_drv（一次、不恢复）；
  unlock 返回 -1 → poison、读操作结果变 ERROR（MISSING 也改 ERROR）、无后续 Fsys、
  select 失败。
- maps：basename 精确、最低段、chunk 跨读拼行、`---p` 不算可读、越界/长度 0/
  超长行失败。
- **目录枚举**：baseline 正常；`fsfirst` 硬错误 → path_exists=-1、read=-1（非 -2）、
  write=-1 且 `fopen_w/fwrite` 增量为 0；`fsnext` 硬错误 → 同样 -1；恢复后正常。
  列表说 absent → `path_exists=0`/read=-2；列表说 present 但 `fopen(NULL)`：
  read=ERROR 非 MISSING、write 拒绝且不开 "w"；DISABLE 以列表 present 为准（=1）。
- 读：精确长度、cap 过小报错不截断、缺失 -2、坏名字 0 次 Fsys、cap=0 拒绝。
- 写：只有 STATE.BIN、len 必须 96、7 B 短写循环、fsync/close/回读失败均报错且
  恰好解锁一次；回读逐字节；回读 mismatch 注入 -1。
- FL4：SHA 不符/init_module 失败/modules 缺失/仅前缀/超大/ABI≠3/STAT≠0 全失败、
  verified=0；成功顺序 init_module → 完整 `/proc/modules` → ABI → STAT。
- dlopen/TOCTOU：`/tmp_bt` 缺失/非 tmpfs/overmount → 不 staging；成功路径旧
  staging 文件被 unlink 后以 flags=c1 新建（`arm=1 off=0 quit=0`）；unlink 失败、
  EEXIST、addon_arm 创建失败 → 不 dlopen；分块写+EINTR、fsync、只读回读逐字节；
  `libdl base=0x7D000000 + 0xBB1`、`RTLD_NOW=2`；NULL 句柄/回读不符/fsync 失败/
  过小 payload 均失败。
- health：good=0；缺 `log_fresh`、缺 `SDK_INSTALL_COMPLETE`、`SDK_FAULT`、
  `SDK_LUT_ABI=0x2`、无日志、非 tmpfs、无句柄、ABI 探针错 → 全部 -1。
- **日志新鲜度**：`dlopen` 成功前重定向旧 good log 会被 unlink（dl_ok_log 显示
  `log_present_after=0 fresh=1`）；`logfresh` 场景中旧日志被删且 fake addon 不建新
  日志 → `health=-1`，随后创建新日志 → `health=0`；boot `stale` 模式（预置旧
  `SDK_INSTALL_COMPLETE`+ABI3、dlopen 后无新日志）→ `FAIL_HEALTH`、STATE TRYING、
  无 OK 写入。
- 默认无 PERSIST 文件（空 SD pack）：boot → `NOOP_NO_VALID_SLOT`，无
  fopen_w/fwrite/pf_fsync/sys_init_module/dlopen/sys_unlink/sys_write，输出无 SD 写。
- 坏 STATE（96 B 全零）+ 合法 slot 文件：boot → `REFUSE_STATE_INVALID`（7），
  STATE 字节不变，无写、无 init_module/dlopen。
- 候选集成：源码审计 `A7R3P_PRELOAD_ARMED` 默认 0 且 gate 在 init 之前返回 -38；
  DSO 链接了 worker（唯一 undefined 仍是 weak pthread_create）；文档/报告 pin
  worker 构建覆盖等待 1000 ms（源码默认 20000）、grace 30000 ms、FAT 3、PF 'E'。
- ARMED smoke：独立 `..._armed_smoke.so` 编译通过（仅编译、未运行）；静态检查
  其含 `/tmp_bt/a7r3_persist_smoke_result.txt`、`ARMED_RC=`、`NOOP_NO_VALID_SLOT`，
  仍只有 weak `pthread_create` undefined、`DT_NEEDED` 为空、无禁止字符串。
  `smokeresult` 场景实测 RAM marker 只在 last `/tmp_bt` 为 tmpfs 时写入
  （`ARMED_RC=5\n`，仅 11 B）、非 tmpfs 返回 -1 且不改已有 marker、可 unlink+O_EXCL
  重写（`ARMED_RC=0\n`）。runner `--check-only` 验证 pin（不导入 USB）；无确认旗标
  被拒（rc2）；`_smoke_shell_allowlist` 只允许 cat smoke marker、拒绝 probe result 路径，
  且上下文结束后恢复 base 允许表。
- grace：两次 EINTR 后按 rem 补足（请求 2159 ms ≥ 1234）；错误返回 -1。
- 端到端 boot（真实端口+policy）：ok→OK；fl4fail→TRYING+无 dlopen，再 boot
  `REFUSE_STATE_TRYING`；healthfail/healthfault→`FAIL_HEALTH` + STATE TRYING +
  addon_markers arm=1/off=0/quit=0；dirfail→`NOOP_NO_SD` 无 STATE 写；openfail
  （输入已有 STATE=OK、fopen r 暂时全失败）→`NOOP_NO_SD`、STATE 字节不变、
  fopen_w=0、sys_init_module/dlopen=0；DISABLE→`NOOP_DISABLED` 无写/无模块动作。

## 5. 明确未做 / 残余风险（上机前必须解决）

> **P1 状态（本轮）**：日志新鲜度 **已修**（dlopen 前 unlink 旧 `addon.log` + 
> `log_fresh` 门，旧日志不再能单独骗过 health）；**活跃 root 竞态仍存在**（可重建
> 伪日志）；**ctx 恢复已移除并改用实测方式**（set_ctx 一次、不恢复；不再是编译门）；
> **fstat/fstatfs 的 regular + tmpfs 校验仍未实现**（留 P1）；最终候选 DSO 的
> `A7R3P_PRELOAD_ARMED` 默认 0，未开启任何自动动作。

1. **FAT fs_type 已由实机只读探针确认 = 0x03**：默认编译现接受 `0x03`（TNTFS 0x10
   及其它值仍拒）。这是单次、单机、只读探针的证据；仍保留 `-D` 覆盖能力。FAT/PF
   契约确认不代表可上机：直接写 STATE.BIN/真实 SD 布局、init_module、dlopen 自动
   动作仍未验证；默认集成候选仍由 arming gate 关闭。
2. **ctx 处理已改，残余未消**：端口现在按实机已验证的 `a7r3_config.c`/`a7r3_lut.c`
   方式，每次成功 acquire 后 `set_ctx(ctx)` 一次、**不恢复**（已移除 `saved_ctx`
   恢复 NULL 和 ctx 编译门）。实机探针证实 set_ctx 后写/读回/冷启动保持文件成功，
   set_ctx 未恢复时进程/dmesg 正常。残余：`Fsys_Context` 是否有线程局部/全局语义、
   最后一次 ctx 保持设置对其它线程/后续调用的影响没有完整证据；这是默认候选
   unarmed 之外的又一项上机前评审项。
3. **PRFILE fsfirst/fsnext：基本语义已用 E: 前缀只读探针通过**：`E:\A7R3EXT\PERSIST\*`
   fsfirst rc0=found（A7R3EXT 列出 CONFIG.CFG），fsnext rc0=next 后 rc2=end/not-found；
   PERSIST 不存在时 fsfirst rc2；`A:\...` 曾返回 0x80000086（前缀错误已排除）。
   端口按 0=found、2=no-more/not-found、其它=error 处理；**错误/拒绝/拔卡等非正常
   返回码未穷举验证**，`find_info` 2112 B 首字指针/attr 0x80/`drv+0x254` 缓存清零
   来自既有代码。若真实 Fsys 把某些 I/O 错误也报 2，仍可能误判 absence（残余）。
4. **PF 前缀字母已由只读探针确认为 A 盘 = 'E'**：`drv+0x0a = 0x45 ('E')`，而 Fsys
   盘符仍是 `'A'`；代码只接受 `E`（A/E 合法，A/A 被拒，B/F 被拒）并用 `E:\...`
   构造路径/FindFirst 模式。仍不支持双 SD/其它槽；若将来换机身或槽位，必须先只读
   确认 PF 映射，不得恢复回退或遍历 B..Z。
5. **Fsys 写路径仅做了 SD 探针，未验证真实 loader 布局**：获批的 SD-only 写探针
   证明在 A 盘（PF E/0x03）上可创建 `A7R3EXT\PERSIST`、`fopen("w")`、
   4×fwrite(32)、fsync0、close0、重开 fread 字节匹配、目录可见，冷启后文件仍在
   （普通冷启动保持；非硬断电保证）。这覆盖了 `pf2_fopen("w")/fwrite/fsync/close`、
   set_ctx 写调用习惯的正向路径。**仍未验证/未做**：真实 96 B `STATE.BIN` 的首次
   创建、截断重写、TRYING/OK 写入持久性、完整 `A7R3EXT\PERSIST` 的 manifest/slot
   布局、load_fl4/dlopen 从 SD 自动动作；“缺真实 State/完整写 SD 布局”仍是上机前
   必须完成与批准的工作。`get_mount_drives`、unlock 返回值已实测符合预期。
6. **FL4 自加载从 im.elf 未验证**：CAP_SYS_MODULE/CAP_SYS_ADMIN、RT/锁上下文、
   `stop_machine`、软重启已加载时 init_module 返回 -EEXIST、`/proc/modules` 可见性、
   `write(0x7E5F/0x7E59)` 探针在 im.elf 的能力门；失败后模块可能残留 RAM，只能冷
   启动；必须备用机/恢复计划+独立授权。不能凭“有 init_module 代码”上机。
7. **addon 健康证据是 addon 专用文本假设**：`SDK_INSTALL_COMPLETE`、
   `SDK_LUT_ABI=0x3`、无 `SDK_FAULT`、`/tmp_bt/addon.log` 格式/256 KiB 上限；
   worker 异步启动时间未测，30 s 只是 policy 默认 grace；若 addon 日志超 256 KiB 或
   文本/顺序随构建变化，health 会误拒（fail closed）。`addon_dry`/`addon_live`
   等其它门存在时会缺 `SDK_INSTALL_COMPLETE` → health 失败；本端口未清理这些门。
   健康检查只证明那一瞬间日志满足条件，不是长期健康保证。
   **日志新鲜度已修**：dlopen 前（tmpfs 确认后）unlink 旧 addon.log，unlink 失败
   （除 ENOENT）即不 dlopen；只有成功后才置 `log_fresh`，health 要求它且读不到
   新日志就失败（测试 `logfresh`、boot `stale`）。**仍残余**：活跃 root 进程可在
   unlink 后重新创建一个含完成 marker 的伪日志；这不是可信启动度量，不能防恶意
   root/同权攻击。fstat/fstatfs 校验仍未实现（列 P1，本轮未做）。
8. **dlopen/线程/构造期**：libdl 是否已映射、worker 线程调用 dlopen 是否安全、
   `pthread_create` 弱符号能否解析、固定 20 s 等待没有依据；未验证。另有
   `/tmp_bt/addon_dry`/`addon_live` 残留时 addon 不安装（health 会失败）。
9. **TOCTOU 残余（P1）**：unlink+O_CREAT|O_EXCL 断开了固定路径上已存在的
   symlink/硬链接替换与常见抢跑；但 **未做 fstat/fstatfs 验证 regular file + tmpfs
   superblock（本轮留 P1）**、未检查 `/tmp_bt` 的父组件、unlink 与 open 之间目录
   权限若被篡改仍可能受影响（tmpfs 由内核管理）；失败时 staged 文件/门标记可能留
   在 tmpfs。STATE 写入没有 rename/独占创建。**活跃 root 竞态仍是残余**（同 §5.7：
   unlink 后重建日志可伪造健康证据）。
10. **fsync 掉电持久性未证**；TRYING 丢写仍会削弱循环断路器。
11. **BSS/内存预算**：ARM DSO `.bss` 约 3.25 MiB/进程地址空间（`im.elf` worker 执行时
    会 touch 大部分）；相机内存余量未测。
12. **无日志（event=NULL）、无 dlerror、无硬超时/取消、无回滚**；`get_mutex<0`/
    不可读驱动会 poison 并留下无法释放的锁（主机测试显式 `locks_held=1`）；发现阶段
    只碰 A 但仍会对 A 的 SD 做 get_drv/get_mutex/unlock（正常锁流量）；nflash 不再被
    探测，但 `/dev/nflash` 等名字从未被打开；无签名；不更改威胁模型。

## 6. 上机前只读探测清单（本轮全部**未执行**）

1. **已完成部分（记录，不再要求重做）**：A 盘 `fs_type=0x03`、PF=`'E'`、ctx 非空、
   state_word=0x10000、mutex id=3/unlock 0、mask=0x3（B 未碰）已由只读探针确认；
   E-prefix PRFILE 基本语义与 SD-only 写探针已通过（见 §5.3/§5.5）。尚未覆盖的只读
   项：`fsfirst/fsnext` 的错误码（拒绝/拔卡/忙）分支与 `drv+0x254` 缓存行为、
   `pf2_fopen` 对 `A7R3EXT\PERSIST\...` 完整 loader 布局（manifest/STATE/slot）的
   实际读路径。
2. 只读确认 `/tmp_bt` 在 worker 尝试时是最后挂载的 tmpfs 且可写；检查
   `/tmp_bt/addon.log` 中成功安装的真实文本：`SDK_INSTALL_COMPLETE` 行、
   `SDK_LUT_ABI=0x3` 行、无 `SDK_FAULT`、日志量级是否 < 256 KiB；测 addon worker
   从 dlopen 到 `SDK_INSTALL_COMPLETE` 的初始就绪时间（需备用机/授权，不是只读）。
3. 只读确认 `im.elf` 的 `/proc/self/status CapEff`（CAP_SYS_MODULE bit16 /
   CAP_SYS_ADMIN bit21）；`/proc/modules` 可读与模块行格式；这不能替代
   `init_module` 实机验证（授权后在备用机做）。
4. **PRFILE 错误分支（待只读确认）**：E-prefix 的 found/next/end/absent 已探明；
   仍需在授权只读探针中检查拒绝访问、拔卡/忙等情况下 fsfirst/fsnext 的实际返回码
   是否仍不会与 2 混淆（风险 3）；不打开/不写 nflash/分区表。
5. 已完成：`pf2_fopen("w")/fwrite/fsync/close/readback` 与冷启动保持、`unlock_dev`
   返回 0 已由已批准 SD-only 写探针确认。仍待做/批准：真实 96 B `STATE.BIN`
   首次创建/截断改写/TRYING→OK 持久性、完整 `A7R3EXT\PERSIST` manifest/slot
   布局与 loader 自动路径（见 §5.5）。
6. `Fsys_Context` 已按实测调用方式改为 set_ctx(ctx) 一次、不恢复；仍需评审其
   线程局部/全局语义与对其它线程的影响（风险 2）。
7. 只读估算 im.elf 地址空间/内存余量（约 3.25 MiB BSS）；确认 addon 版本日志格式与
   本端口 health 期望一致（`SDK_LUT_ABI=0x3` 等）。
8. 真实设备试验必须有备用机、冷启动/拔电池恢复方案，并先只做 no-op/门禁构建验证
   非 im 进程不受影响；**不是本轮**。

## 6.5 ARMED smoke（仅离线准备，**未批准/未运行**）

- 产物：`build/persist-loader/a7r3_persist_preload_worker_port_armed_smoke.so`
  **154,092 B**，SHA-256 `9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206`
  （`-DA7R3P_PRELOAD_ARMED=1` + `-DA7R3P_PRELOAD_WAIT_MS=1000u`；含 FL4 trace、uargs 非 NULL、ensure、true-cold readiness/timing、light init wait、adaptive grace；**未运行**）。
- 预期行为（当前 SD 布局：PERSIST 只有 `R1_WRITE.TXT`，无 STATE/SLOT manifest）：
  worker 等 20 s → policy/port 用实测 FAT 0x03 / PF 'E' → `NOOP_NO_VALID_SLOT`（5）
  → 不写 SD/STATE、不 init_module、不 dlopen → glue 在 tmpfs 严格检查后写
  `/tmp_bt/a7r3_persist_smoke_result.txt`，内容 `ARMED_RC=5\n`；这是 RAM-only marker。
- 离线检查（不导入 USB）：
  `python -B persist/port/run_armed_smoke.py --check-only`
- 真机路径（**需新的明确用户批准；当前未批准、未运行**）：
  `python -B persist/port/run_armed_smoke.py --confirm-a7r3a-armed-smoke`
  该 runner 复用 `persist/probe/run_dso_probe.py` 的低层 remote_dlopen；仅把允许的
  result 文件从 probe result 换为 smoke marker（不改 `run_dso_probe.py` 源码，不写
  probe result）；Senser-only + live terminal、严格 last `/tmp_bt` tmpfs、pin 校验、
  finally 只 munmap trampoline + rm 本次 tmpfs 上传和 smoke marker；无 flash/`/etc`/
  FL4/addon markers。**不 dlclose，DSO 映射留到冷启动。**
- 残余风险：runner 只能读 marker，不能独立证明 DSO 未写 SD；该点依赖 policy 的
  `NOOP_NO_VALID_SLOT` 分支（host 测试已证无写/无 init_module/dlopen）。若当前实际 SD
  布局与假设不符、或 `/tmp_bt` 非最后 tmpfs、或 fsfirst/open 与预期不同，marker 可能
  缺失/`ARMED_RC` 不同，必须停止、不要同 boot 重试；必须冷启动清理映射。smoke 通过
  也不代表允许正式开启自动加载（真实 STATE/SD 布局、init_module、dlopen 等仍未验证）。

## 6.6 首次 ARMED smoke（rc1，无 marker）早期诊断记录

> **后续更正**：实机只读内存证实 worker 正常且最终该次运行在约 120 s 后写出
> `ARMED_RC=5`（NOOP_NO_VALID_SLOT）；最初 runner 只轮询 5 s 导致假 rc1，现轮询
> 窗口已扩为 960×0.25 s。下面的 RELCOUNT/STT_NOTYPE “最可能根因”判断已被证伪（GOT
> `pthread_create` 实际解析为 libpthread 地址）；保留与 addon 管线对齐的修复，
> 但它不是该次故障根因。本节其余文字为当时记录。

首次已批准的冷启动后单次 ARMED smoke：remote dlopen 成功（handle=0x00252b28，
DSO 7 条 mapping + BSS），但等超过 20 s（实际数秒级轮询约 40 s）仍无
`/tmp_bt/a7r3_persist_smoke_result.txt`；im.elf 仍活、无 dmesg fault、tmpfs 无残留。
**未重试，等待用户另行批准。**

离线核查结论：

- **不是 build flags/构造函数缺失**：ARM smoke 的 `.symtab`/代码含
  `a7r3p_preload_ctor`、`a7r3p_worker`、`a7r3p_sleep_ms`（源码默认 20000，本 build 覆盖 1000）、
  `a7r3p_device_attempt`；`.init_array` 存在（size=4，entry=0x10940 即
  `a7r3p_preload_ctor`，有 R_ARM_RELATIVE）；ARMED=1 的 `device_attempt` 无 -38
  早退，任何 init/boot 返回（含失败）都会走 marker writer。
- **最可能根因**：预加载 DSO 绕过了 `build.ps1` 给所有可加载 addon 保持的两个
  已验证条件：(a) lld 生成的 `DT_RELCOUNT` 未按 `tools/so_doctor.py fix` 改为
  `DT_DEBUG`（仓库记录 glibc 2.11.2 dlopen 的已知坑；此前 probe DSO 能跑是因为
  它们只有 R_ARM_RELATIVE，本 DSO 在 18 个 RELATIVE 后还有唯一的
  `R_ARM_GLOB_DAT(pthread_create)`）；(b) 链接时未带 sysroot libc/libdl/libpthread，
  weak `pthread_create` 为 STT_NOTYPE（已知可工作的 addon 是 weak STT_FUNC）。
  任一都可使弱 GOT 槽为 0：构造函数的 `if (!create_fn) return;` 静默返回 →
  worker 从未启动 → 不经过 init、不会写 marker，且进程不崩溃。maps_before→after
  只多 9 行（trampoline + 7 DSO mapping + 1 BSS anon），没有新增 pthread 2MB
  guard/stack 映射（如复用 stack cache 则非绝对），与此一致。
- `a7r3p_a7r3a_init` 的 maps 解析不是容量/行截断问题：用日志中真实 maps
  （42,368 B、750 行、max line 92、473 readable ranges < 2048、两基址正确、全部
  Fsys 偏移可读）核对通过；marker writer 复用与已成功 probe 相同的 raw syscall
  tmpfs 协议。仅凭日志不能排除 worker 卡在 Fsys，需当前 boot 只读内存判读。
- **只读诊断（无需重试）**：若还允许读 `/proc/155/mem`，base 取当前 maps 首个
  `/tmp_bt/addon_ram.so` 映射（当时 0x276a1000），读：
  GOT `pthread_create` @ base+0x26b18（4B；0=未解析 → 根因确认）；`a7r3p_worker_started`
  @ base+0x36b20（u32；0=ctor 未发起/ptr NULL/create 失败并回滚）；`g_inited`
  @ base+0x36b24（u8；1=已进 device_attempt）；`g_port_dev.selected` @ base+0x36b58；
  `maps.range_count` @ base+0x36bbc；`maps.fsys_base` @ base+0x36bc0（应0x04725000）。
  另可数 `/proc/155/status` Threads / task 状态。`/proc/155/mem` 无权限则放弃。
- **已做的离线修复（未运行）**：`build_arm()` 现在与 build.ps1 对齐——链接
  sysroot libc/libdl/libpthread（`pthread_create` 变 weak STT_FUNC，`DT_NEEDED`
  仍为空），并在链接后把两个预加载 DSO 的 `DT_RELCOUNT` 唯一 tag 改写为
  `DT_DEBUG`（测试断言无 DT_RELCOUNT/DT_RELACOUNT、有 DT_DEBUG、weak FUNC）。
  产物 pin 已更新（见 §2 表与 §6.5）；默认 DSO sha `763f2198…7d4ba0`，ARMED
  smoke sha `420c39d6…1b8959`（大小仍 118,328 B）。对象文件未变。
- **下一步**：先在当前 boot 做上面只读判读（不改状态、不重试）；修复后的 ARMED
  smoke 必须冷启动并重新取得用户批准后才能再单次尝试。若再次失败，下一版应加
  constructor/worker/glue 阶段 marker（create ptr/rc、worker 睡醒、comm rc、
  init/boot rc）一次性定位。当前没有新 DSO 运行、没有相机连接。

## 6.7 首次全链路 ARMED 运行：FAIL_FL4（离线诊断中，未确认根因）

用户批准的一次冷启动全链路运行（旧 armed pin `420c…`，SD 有合法 manifest）结果：
`ARMED_RC=10` = `FAIL_FL4`；policy 已把 `STATE.BIN` 写成 TRYING；`/proc/modules`
没有 `a7r3_fl4`；`/tmp_bt` 无 addon.log/arm/插件；相机活，CapEff/Prm/Bnd 全
ffffffff、modules_disabled=0；dmesg 无 module 错误（只有已知 remote dlopen BKPT）。
**不要同 boot 重试。相机需冷启动；SD 的 STATE.BIN 需用户通过 PC 明确删除才可再测。**

- 已审计：旧调用 ARM 汇编为 `r7=128, r0=image, r1=len, r2=0`；offset 128
  正确、`a7r3p_fl4_buf` 为静态 RAM 缓冲（`copy_from_user` 无需页对齐）、len 34,620；
  `/proc/modules` 解析按行首 `a7r3_fl4` + 空格/Tab，无前缀误匹配。
- **根因假设（待新 pin 的 rc 验证）**：Linux 3.0 `kernel/module.c` 的
  `load_module()` 无条件执行 `mod->args = strndup_user(uargs, ...)`；
  旧 `init_module` 第三参数是 NULL，`strnlen_user(NULL)`→0→`-EFAULT(-14)`，
  在模块加入链表前失败，故没有 /proc/modules、无 printk、无模块。**已按该假设修复**：
  `load_fl4` 现在把 `r2` 指向静态空字符串 `static const char a7r3p_a7r3a_fl4_args_empty[]=""`，
  不再为 NULL；host fake 断言 `uargs_nonnull=1`。若修复成立，下一次运行会继续
  ABI/STAT probe → dlopen/grace/health/OK（不再是早停 NOOP）。
- 新调试 DSO 的 marker 在 `fl4_step != 0` 时追加：
  `FL4_STEP=<1..8>\nFL4_RC=<signed init_module/ABI/STAT rc>\nFL4_AUX=<0|1 listed>\n`；
  step：1=进入、2=参数、3=SHA 匹配、4=init_module、5=modules 检查、6=ABI probe、
  7=STAT probe、8=verified。字段存于 `dev->fl4_step/fl4_rc/fl4_aux`（追加在 dev 尾部）。
  runner 已改为解析第一行 `ARMED_RC=`，并保留 960×0.25s 轮询窗口。
- 仅离线：修复后调试 DSO pin `07a5…`；host `fl4_good` 断言 step=8/rc=0/aux=1，
  `fl4_init_fail` 断言 step=4/rc=-1/aux=0、`uargs_nonnull=1`；`smokeresult_detail`
  精确匹配 `ARMED_RC=10\nFL4_STEP=4\nFL4_RC=-14\nFL4_AUX=0\n`。当前全仓 624 tests OK。
- 下一次获批前：冷启动；PC 删除 SD `A7R3EXT\PERSIST\STATE.BIN`（只删 STATE，
  不动 SLOT_A.MF/PLUGIN_A.SO/FL4_A.KO，建议先留副本）；用新 pin 调试 DSO 单次运行。
  若成功越过 FL4，marker 仍会带 `FL4_STEP=8` 与最终 `ARMED_RC`，runner 会按 240 s
  窗口读取；若仍是 `ARMED_RC=10`，按 FL4_STEP/RC/AUX 继续定位。

## 6.8 `/tmp_bt` tmpfs 安全自挂载（ensure，离线，待批准）

冷启动的 `/tmp_bt` 目录存在但默认**未挂载**；若不处理，直接 `/etc` 自启动到
dlopen staging 时会 `FAIL_DLOPEN` 并留下 TRYING。现在 ARMED worker 在 **init 成功之后、
make_port/`a7r3p_boot` 之前**调用 `a7r3p_a7r3a_ensure_tmp_bt(&dev)`（因此早于任何
STATE.TRYING 写或 init_module）：

1. 读 `/proc/mounts`：最后一条精确 `/tmp_bt` 挂载为 tmpfs → OK，不 mount（不调用
   lstat/mount）；若存在但非 tmpfs → 失败，绝不 over-mount。
2. 没有任何 `/tmp_bt` 挂载时，仅当 `lstat64("/tmp_bt")` 成功且 `st_mode` 为目录
   （`S_IFMT==S_IFDIR`；symlink/普通文件/ENOENT 均拒绝）才调用 raw ARM EABI
   `mount(21, "tmpfs", "/tmp_bt", "tmpfs", 0, "size=16M")`。不 mkdir、不 open/create，
   不触碰其它路径/文件系统；失败（任意负 errno）即拒绝。
3. 重新读 `/proc/mounts`，最后 `/tmp_bt` 必须是 tmpfs，否则失败。
4. 失败时 glue 返回唯一 rc **`A7R3P_RES_FAIL_ENSURE_TMPFS = 16`**，在 `a7r3p_boot` 之前
   直接结束：不写 STATE、不 init_module、不 dlopen；成功则照常进入 boot。
   `dev->ensure_step`（1=进入、2=已 tmpfs、3=lstat、4=mount、5=verify、6=OK）与
   `dev->ensure_rc` 记录诊断；glue 的 `a7r3p_g_smoke_last_rc`（BSS）也存最后 rc，
   即使 tmpfs 失败导致 marker 无法写入，也可通过 `/proc/PID/mem` 只读读取。
   marker 在 ensure_step!=0 时追加 `TMPFS_STEP=<n>\nTMPFS_RC=<signed>\n`（与 FL4 行并存）。
- hostsim fake：新增 lstat64(196) 与 mount(21) 模拟；`ensuretmb` 场景覆盖
  already-tmpfs（mount 0 次）、未挂载目录→mount 成功（参数逐项核对+挂载后 tmpfs 复核）、
  无目录/普通文件（不调 mount）、已有 ext4 挂载（不调 mount/stat）、mount 失败、
  mount 返回 0 但复核失败、ensure 失败后不进入 boot（无 fopen_w/STATE写/init_module）。
  测试数 48（port），全仓 624 OK。
- 待验证：在冷启动后、未经 host 手动 mount 的相机的 `/tmp_bt` 确实未挂载时，
  单次 ARMED 运行应出现 `TMPFS_STEP=6, TMPFS_RC=0` 并继续 FL4/dlopen/grace/health/OK。
  在此之前仍不得安装 `/etc` 自启动。可选只读预检：冷启动后用 Senser shell 仅读取
  `/proc/mounts`（grep `/tmp_bt`）和 `/tmp_bt` 目录类型，确认未挂载/是目录。
- 新 pin（debug，未运行）：ARMED `9b4eb1de…1206`（154,092 B）、unarmed
  `baedbe12…d02a`（147,692 B）、obj `4e233a43…82b8`（117,644 B）；runner pin 已同步。

## 6.9 true-cold readiness：等待库映射、重试 init 与计时诊断

真实 WBI-drop 真冷启动早期，worker 固定 20 s 唤醒时 `libInfraFsys.so` /
`libdl-2.11.2.so` 可能尚未映射；旧 glue 用 `g_inited=1` 一次性锁死，失败即结束。
实测另一次 boot：`g_init_diag` = attempts=299, poll_rounds=299, flags=3，
说明库已映射后 `a7r3p_a7r3a_init()` 仍连续失败 298 次（约 60 s）才成功。现结构：

- glue 调用 `a7r3p_a7r3a_wait_init(&dev, 200ms, 1800轮)`（总窗口 360 s）；
  每轮仅读 `/proc/self/maps`，同时见到 libInfraFsys.so + libdl-2.11.2.so 后才调用
  `a7r3p_a7r3a_init()`；init 失败 200 ms 后重试，成功后 `g_init_ready=1` 才
  `ensure→make_port→boot`。超时仍 `finish(NOOP_DRIVE_DENIED=3)`：不 ensure、不写
  STATE、不 init_module。init 的 Fsys 调用仍是 lock/unlock 配对，无 SD 写入。
- **constructor wait 缩时**：编译 ARMED/unarmed 时新增
  `-DA7R3P_PRELOAD_WAIT_MS=1000u`（原默认 20000 ms 只在源码 `#ifndef` 默认里；
  build 显式覆盖为 1 s）；`wait_init` 在 1 s 后就开始只读 maps 轮询。
  轮询间隔保持 200 ms（不采用 50 ms：298 次失败显示瓶颈是 init 就绪的绝对时间，
  50 ms 会约4倍增加失败 init/Fsys 调用，只减少<150 ms 检测延迟）。
- **计时诊断**（新增 `/proc/uptime` 只读解析 `a7r3p_a7r3a_uptime_cs()`，单位
  centisecond）：`init_diag.at_boot_cs`（wait 开始）、`init_ready_cs`（成功时）、
  `init_elapsed_ms`（wait 时长，ms）。glue 另存 `a7r3p_g_entry_cs`（device_attempt
  入口）、`a7r3p_g_smoke_total_ms`（entry→finish）。marker 追加：
  `INIT_ATTEMPTS=`、`INIT_ROUNDS=`、`INIT_START_CS=`、`INIT_READY_CS=`、
  `INIT_MS=`、`TOTAL_MS=`（仅在 init 轮次/计时非 0 时；旧 detail 文本测试保持）。
- **失败细项**：`a7r3p_g_init_diag.last_init_fail_detail`（失败时 init 返回后设置，
  成功清 0）：1=dev NULL、2=FAT gate、3=maps_load、4=Fsys fn_addr、5=fsys_base=0、
  6=select dev NULL/poison、7=select fat gate、8=select Fsys 指针缺失、9=select
  maps_load、10=get_mount_drives 无 A bit、11=port_acquire 失败（未 poison）、
  12=port_acquire 失败且 lock_poisoned、13=release/unlock 失败。下一 boot 可分清
  298 次失败是 get_mount_drives 未就绪还是别的阶段；不提前猜测/绕过安全门。
- **grace 30 s 保持不变**：addon worker/日志就绪时间未知，health 只在 grace 后检查，
  缩短会降低健康确认裕量；没有设备证据支持，故不动。
- 新 ARMED DSO 符号偏移（base=首个 addon_ram.so mapping）：
  `a7r3p_g_init_diag` @ base+0x3e4a0（attempts +0、poll_rounds +4、
  last_fail_stage +8、last_maps_flags +12、at_boot_cs +16、init_ready_cs +20、
  init_elapsed_ms +24、last_init_fail_detail +28）；
  `a7r3p_g_smoke_last_rc` @ base+0x3e4c8；`a7r3p_g_smoke_total_ms` @ base+0x3e4cc；
  `a7r3p_g_port_dev` @ base+0x383e4（ensure_step @ base+0x3e498、ensure_rc @
  base+0x3e49c）；`a7r3p_g_init_ready` @ base+0x383e0；`a7r3p_g_entry_cs` @
  base+0x383dc；`a7r3p_g_boot` @ base+0x3e4c0。
- hostsim `waitinit` 场景扩展：库缺失→第3轮成功（attempts=1, rounds=3, flags=3，
  start_cs=100000, ready_cs=101234, init_ms=12340）；永远缺库 3 轮超时
  （attempts=0, stage=2, flags=0, init_ms=1500，mount/fopen_w/init_module=0）；
  maps 就绪→init 首轮失败（mount mask 空）→第2轮成功（attempts=2, rounds=2,
  ready_cs=300550, init_ms=5500，成功时 detail 清0）；maps 就绪但 init 持续失败
  （get_mount_drives 无 A bit）→ attempts=2, rounds=2, stage=4, detail=10，无写/无 mount。
  `/proc/uptime` fake 与 `a7r3p_port_test_wait_hook` 驱动 uptime/条件变化；
  host 的 `a7r3p_port_test_init` 仅替换 fake Fsys/select_drive，真实 wait_init/maps 逻辑不变。
- 新 pin（debug，未运行）：ARMED `9b4eb1de…1206`（154,092 B）、unarmed
  `baedbe12…d02a`（147,692 B）、obj `4e233a43…82b8`（117,644 B）；runner 已更新。
- 预计节省：constructor wait 20 s→1 s 上限约 19 s；若实测 init 失败是 SD/get_mount
  的绝对就绪时间（读 `INIT_READY_CS` 判断），则总到 init_ready 可能不变，只省下
  检测延迟/更早开始等待；grace 30 s 不减。下一 boot 后由 `INIT_START_CS/INIT_READY_CS/
  INIT_MS/TOTAL_MS/last_init_fail_detail` 决定是否值得继续优化。

## 6.10 “十秒内”定向优化：light init wait + 自适应 grace（离线，待真冷启动验证）

最新真机基线（ARMED pin `4c1f0711…`）：`INIT_START_CS=201` (2.01 s)、
`INIT_READY_CS=1763` (17.63 s)、`INIT_MS=15620`、`INIT_ATTEMPTS=51`、
`INIT_ROUNDS=51`、`TOTAL_MS=46980` (~47 s)。即 init 等待约15.6 s、固定 grace
30 s、其余约1.4 s。本次新增 A、B 两项（尚未上机）：

### A) 保留失败细项 + light init wait

- `wait_init` 成功时**不再清零** `diag.last_init_fail_detail`：保留成功前最后一次
  failed init 的 detail code（0 = 从未失败）。如果下一 boot 是 `attempts>1`，
  BSS `a7r3p_g_init_diag.last_init_fail_detail` 就能看到此前一直失败的阶段。
- 若某次完整 `a7r3p_a7r3a_init()` 失败且 `last_init_fail_detail==10`
  (`get_mount_drives` 无 A bit)，随后进入 light wait：每轮仅调用已解析的
  `dev->fsys.get_mount_drives()` 做一次 Fsys 只读查询（**不调用 init、不重读
  maps、不取/放 Fsys lock、不写 SD**）；仍无 A bit 则 100 ms 后再查
  （`poll_ms/2`，真实配置 200→100 ms）。一旦 A bit 出现，才再调用完整 init。
  连续失败时 `attempts` 只计数完整 init 调用次数；`light_checks` 单独计数，
  marker 新增 `INIT_LIGHT_CHECKS=`。若失败 detail==11（Fsys 指针已解析但
  select_drive 失败、lock_poisoned=0，例如 get_drv 尚未就绪），另用 light_mode=2：
  仅重试 `a7r3p_a7r3a_select_drive(dev)`（不再 bzero/解析全部 Fsys 函数），按原
  200 ms 轮询；成功同样转 ready。其余 detail（1..9、12、13）仍走原完整 init 重试。
  - 安全理由：`get_mount_drives` 是 select_drive 在拿任何锁之前就已调用的同一
    无副作用 Fsys 函数；detail10 说明 dev->fsys 指针已解析且 lock_poisoned=0。
  - 轮询 100 ms 仅限这一个轻查询；完整 init 仍按原 200 ms/次上限与 360 s 窗口。
  - 速度影响：在 A bit 成为就绪瓶颈时减少大量完整 init/maps/lock 开销并更早
    检测到就绪，但若 SD/get_mount 是绝对时间就绪，主要节省的是失败 init 的
    累计开销（毫秒级到数百毫秒级），不是必然把 15.6 s 变成几秒。
- hostsim `waitinit` 覆盖 detail11：首轮 get_drv 不可用（detail=11）后 hook 使 drive present，
  light select-only 第二轮成功：attempts=1, rounds=2, detail=11 仍保留, light=1；
  detail10 持续失败时 attempts=1（仅首次完整 init）、light=1、rounds=2；
  并继续断言无 mount/fopen_w/init_module。
- 不改变任何安全门：A 盘、FAT 类型、drive 名/PF 校验、set_ctx、unlock 仍由完整
  `a7r3p_a7r3a_init`/`select_drive` 执行；light wait 只读一个 mask。

### B) 自适应 grace（最大仍 30 s，3 s 连续稳定窗口）

- `a7r3p_a7r3a_grace_wait(ctx, ms)` 在真实 boot（`grace_ms=30000` 且
  `selected/fl4_verified/plugin_handle/log_fresh` 且未被 poison）时不再固定睡满：
  每 `200 ms`（`A7R3P_GRACE_POLL_MS`）只读 `/tmp_bt/addon.log`，使用未被放松的
  `a7r3p_addon_log_healthy()`：必须出现字面 `SDK_INSTALL_COMPLETE`、最后一条
  `SDK_LUT_ABI=` 恰为 `0x3`、全程无 `SDK_FAULT`。连续健康满
  `3000 ms`（`A7R3P_GRACE_STABLE_MS`）才提前返回 0；期间任一 poll 不健康
  （缺 complete、ABI≠3、出现 SDK_FAULT、文件消失/超限）都会把稳定计时清零。
- 提前返回后，policy 仍原样调用严格的 `a7r3p_a7r3a_health_check()`：再次检查
  tmpfs、ABI/STAT raw probe、log_fresh 和同一套完整/ABI3/无 fault 日志判定；
  未通过仍不写 STATE OK。
- 最大仍为调用者给出的 `grace_ms`（boot 默认 30000 ms）。到最大时尚未完成连续
  3 s 稳定窗口，返回 `-1` → policy `FAIL_GRACE`/TRYING（**比旧版超时后交
  health_check 得 FAIL_HEALTH 更严格，绝不写 OK**）。短测试/非真实 dev 的
  grace_ms（如 host boot 的 1 ms）走原固定 nanosleep 路径。
- **安全权衡**：这是把 grace 的 30 s “soak” 缩到“日志完整后至少再观察 3 s”。
  能更早发现安装日志中的 fault/ABI 异常，但无法排除 3 s 稳定窗口之后才发生的
  异步故障（原 30 s 也只能降低不能消除这种风险）。health_check 的最终门槛
  未降低；SDK_FAULT/最后 ABI 检查仍未放松。若用户不接受缩短 soak，可把
  `A7R3P_GRACE_STABLE_MS` 调回更大值或仅禁用此优化（但需重编）。
- hostsim 新增 `adaptivegrace` 场景（fake nanosleep 不真实等待，靠请求 ms
  计数）：日志已有健康 → rc0, slept=3200 ms, sleeps=16；第5次 sleep 后才健康 →
  rc0, slept=4000 ms；健康后被 SDK_FAULT 破坏 → 重置并走满30000 ms, rc=-1，
  health=-1；最后一轮才健康（未满3 s）→ rc=-1, slept=30000 ms（health 此时
  已能通过，但 grace 仍拒绝写 OK）。所有 sleep 都通过原 EINTR-remainder helper。

### 预计能缩短多少 / 能否十秒内

- grace：若 addon 日志在 dlopen 后很快完整，grace 从30 s变为约3.2 s（首个
  200ms poll 后再连续3 s），**约节省26.8 s**；若日志更慢，从日志完整时刻再
  加3 s，上限仍30 s。
- init light wait：若此前 298/51 次失败确为 `get_mount_drives` 的绝对就绪等待，
  它消除约每次完整 init 的 maps/锁开销并更早探测，但无法让 SD 更早就绪；
  实际节省要看下一 boot 的 `INIT_READY_CS`、`INIT_ATTEMPTS`、`INIT_LIGHT_CHECKS`、
  `last_init_fail_detail`。按旧测量 init_ready 绝对时间17.63 s，**即使 grace
  缩到3 s，总时长仍约20 s，不能在“十秒内”证明安全**；必须先确认为何 init
  到17.63 s才成功。若想<10 s，需要 init_ready ≤约6 s，目前没有任何安全证据
  支持；不建议绕过 get_mount_drives/drive 校验或去掉 Fsys 初始化等待。
- 新 ARMED DSO（debug）符号偏移（base=首个 addon_ram.so mapping）：
  `a7r3p_g_init_diag` @ base+0x3edf0（attempts+0, poll_rounds+4,
  last_fail_stage+8, last_maps_flags+12, at_boot_cs+16, init_ready_cs+20,
  init_elapsed_ms+24, last_init_fail_detail+28, light_checks+32）；
  `a7r3p_g_smoke_last_rc` @ +0x3ee28；`a7r3p_g_smoke_total_ms` @ +0x3ee2c；
  `a7r3p_g_port_dev` @ +0x38d34（ensure_step @ +0x3ede8, ensure_rc @ +0x3edec）；
  `a7r3p_g_init_ready` @ +0x38d30；`a7r3p_g_entry_cs` @ +0x38d2c；
  `a7r3p_g_boot` @ +0x3ee20。
- 新 pin（debug，未运行）：ARMED `9b4eb1de…1206`（154,092 B，sha256
  `9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206`）、
  unarmed `baedbe12…d02a`（147,692 B，sha256
  `baedbe12377c3bd58d665812fd1f81c72daffec6ce8bd969ed935531a6a6d02a`）、
  obj `4e233a43…82b8`（117,644 B，sha256
  `4e233a430455e5c7ba7f5b3307108411565a1e4008b36d66951b076e0f6482b8`）。
  runner pin 已同步；port 48 tests / 全仓 624 tests OK；hostsim timeout 无写/
  无 mount/无 init_module 断言继续覆盖，waited init 未改变安全门。

## 6.11 实验：A bit 出现前直接 get_drv("A:\\") + backoff（离线，未上机）

无USB最新 boot（同 f5a2 pin）：`ARMED_RC=0`，但 `INIT_ATTEMPTS=3 INIT_ROUNDS=478
INIT_LIGHT_CHECKS=477 INIT_START_CS=200 INIT_READY_CS=13034 INIT_MS=128340
TOTAL_MS=134610`；`get_mount_drives` 的 A bit 到 uptime130.34s 才出现。此前带 USB
Service Mode/干净 boot 为12.89s、17.63s，说明20s/10s结论不具代表性。本实验同时
压缩就绪等待与轮询自扰。

### A) 实验性 early get_drv 探测（默认宏关闭；本构建开启）

- 编译宏 `A7R3P_EARLY_GET_DRV_PROBE=1`（host 测试与两份 ARM DSO 构建均显式开启；
  源码 `#ifndef` 默认0，避免默认候选/其它构建意外开启）。
- 仅在 detail10（`get_mount_drives()` 已确认没有 A bit）的 light wait 内：每4个
  light 检查（第1个立即）调用 `a7r3p_a7r3a_early_probe_a(dev)`：
  * **只请求 drive A 的 `get_drv("A:\\")`**（`A7R3P_A7R3A_SD_DRIVE_LETTER`），
    绝不枚举 B..Z，也不读 nflasha。
  * 不依赖 `get_mount_drives` 的 A bit gate；但走既有 `a7r3p_port_acquire()` +
    `a7r3p_port_release()`：完整 /dev/mmc* 前缀、fs_type==3、PF=='E'、
    drv/state 可读、set_ctx 等原校验全部保留（与 select_drive 成功后相同的
    dev 字段填充、同样的 unlock）。
  * 成功：立即作为 wait_init 成功（无需等 mask、无需第二次完整 init），
    `early_get_drv_ok=1`、`early_get_drv_ok_cs` 记录时间；`last_init_fail_detail`
    保持10。没有 `get_mount_drives` mask bit 也可通过 early 路径，这是实验的
    唯一策略差异（原 `a7r3p_a7r3a_select_drive()` 的 mask gate 未改动，普通
    路径仍完全一致）。
  * 失败：port_acquire 只在已拿锁时释放；若返回时 `lock_poisoned=1`（get_drv
    成功但 get_mutex/读取失败等无法安全解锁），wait_init 立即返回失败，绝不再
    摸 Fsys，不 ensure/不 boot。若 get_drv 直接返回失败，无锁副作用，继续本
    round 的 get_mount_drives 检查。
- 诊断新增（BSS init_diag）：`early_get_drv_attempts`、`early_get_drv_ok`、
  `early_get_drv_ok_cs`；marker 新增 `EARLY_GET_DRV_ATTEMPTS=`、
  `EARLY_GET_DRV_OK=`、`EARLY_GET_DRV_CS=`（在 INIT 行块中）。
- **为何先探测**：若 Fsys 的 get_drv(A) 能按需触发 SD 挂载，则首轮 light check
  （约初始 init 失败后250ms）即可成功，可能把 init ready 从130s降到数秒，并
  才有机会接近10s；若它必须等 mount 完成才成功，则只是额外轻量探测，不保证
  提前就绪。**风险**：在 get_mount_drives 尚未报告 A 时调用 get_drv 是未验证
  的 Fsys 用法；可能立即失败、持锁后校验失败（会 poison并停）、或触发挂载。
  已用完整 port_acquire/release 严格兜底；仍建议只作为一次用户批准的实验 boot，
  失败/异常以备份 pin 回滚。

### B) light wait backoff（减少自扰）

- detail10 的 get_mount_drives/get_drv light 检查之间的 sleep 改为：
  light_checks 1..4 -> 250 ms；5..12 -> 500 ms；13+ -> 1000 ms（实际间隔再加
  上 get_mount_drives 自身约100-170ms调用耗时）。host poll_ms=0 时保持0。
- 旧版 477 次/130s；backoff 后预计约100-120次/130s（约1/4），大幅减少 Fsys/mutex
  轮询可能对 SD 挂载的干扰；代价是 mask 就绪检测延迟最多约1s。
- early get_drv 的尝试在 light_checks 1,5,9,13,17,...（约0.25s、1.25s、3.25s、
  5.25s、之后约每4s一次）。只探测 A；不会在每轮重复。

### C) sysfs/proc 其它就绪信号：本轮未实现

- 目前 port 只读 `/proc/self/maps`、`/proc/mounts`（仅 `/tmp_bt` 检查）、
  `/proc/uptime`。没有已证实的 A7R3A sysfs/proc 路径能安全加速 A 盘 mount；
  不建议盲读未知 `/sys` 或 nflasha。先用 next boot 的 early_get_drv 诊断确认
  根因；若需 sysfs 探测，应另行离线/只读侦察并单独审查。

### 测试 / 备份 / pin

- hostsim 新增 `waitinit_earlygetdrv`：fake `get_mount_drives` 始终无A bit，但
  fake `get_drv("A:\\")` 忽略 mask 成功（`g_get_drv_ignore_mask=1`）；实际走
  port_acquire 的完整字段校验与 unlock：rc1, selected1, attempts1, rounds2,
  light1, early_attempts1, early_ok1, early_cs600000, detail10, locks_held0,
  bad0, mount/fopen_w/init_module0。另更新 initretry（early成功）、initerrors
  （mask0且get_drv也失败，early_attempts1但不ok）等既有断言。
- **port 48 tests OK；全仓 624 tests OK；runner --check-only rc0**。
- 当前旧 pin 完整备份：`build/persist-loader/pin-f5a29b05-backup-20261222/`
  （旧 ARMED 148,416 B/f5a2…、unarmed 142,080 B/c0ed…、obj 113,432 B/f11c…、
  port-artifacts.json、run_armed_smoke.py）。
- 新实验 pin（debug，未运行）：
  * ARMED smoke：154,092 B，sha256
    `9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206`
  * unarmed：147,692 B，sha256
    `baedbe12377c3bd58d665812fd1f81c72daffec6ce8bd969ed935531a6a6d02a`
  * a7r3a_port.o：117,644 B，sha256
    `4e233a430455e5c7ba7f5b3307108411565a1e4008b36d66951b076e0f6482b8`
  * `port-artifacts.json` 新增 `"early_get_drv_probe":1,"experimental":true`。
- 新 ARMED 符号偏移（base=首个 addon_ram.so mapping；覆盖 §6.10 旧偏移）：
  `a7r3p_g_init_diag` @ base+0x3edf0（大小为0x30：attempts+0, poll_rounds+4,
  last_fail_stage+8, last_maps_flags+12, at_boot_cs+16, init_ready_cs+20,
  init_elapsed_ms+24, last_init_fail_detail+28, light_checks+32,
  early_get_drv_attempts+36, early_get_drv_ok+40, early_get_drv_ok_cs+44）；
  `a7r3p_g_smoke_last_rc` @ +0x3ee28；`a7r3p_g_smoke_total_ms` @ +0x3ee2c；
  `a7r3p_g_port_dev` @ +0x38d34（ensure_step @ +0x3ede8, ensure_rc @ +0x3edec）；
  `a7r3p_g_init_ready` @ +0x38d30；`a7r3p_g_entry_cs` @ +0x38d2c；
  `a7r3p_g_boot` @ +0x3ee20。

## 7. 复现（离线；不执行 ARM 产物）

```powershell
python -B -m unittest tests.test_persist_port -v
```

Zig 0.17.1（测试自动找 `ZIG_EXE`/uv cache）。测试里 `host_exe()` 组建两个主机变体
（FAT=0x03 的 `..._confirmed.exe` 和可选 FAT sentinel 的 `..._unconfirmed.exe`）
并重编 ARM 下的 `.so` 与 `.o`（`-mcpu=cortex_a9 -mfloat-abi=soft`、freestanding、
`-nostdlib`、`-Wl,--no-gc-sections`）。完整命令见 `tests/test_persist_port.py`
的 `host_exe()` 与 `build_arm()`。

**再次强调：所有 ARM 产物没有在 ARM 上运行、没有上传；默认集成候选 DSO 带
`A7R3P_PRELOAD_ARMED=0`，`device_attempt` 返回 -38，不读/写 SD、不 init_module、
不 dlopen（即加载也应是 inert）。任何设备测试（包括加载/运行 DSO、写真实
STATE.BIN、安装持久入口）都需要独立评审和明确授权；当前不得上机。**
