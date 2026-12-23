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
   仅 RAM tmpfs，无 Fsys/SD/Flash 调用，且在 boot 返回后（无持锁）。**历史 empty
   fixture**（当时 PERSIST 只有 `R1_WRITE.TXT`，无 STATE/SLOT）下预期 `ARMED_RC=5`
   (`NOOP_NO_VALID_SLOT`)；**当前 SD 已有有效 `SLOT_A`/`STATE OK`，该预期不再适用
   （见第 10 条 / §6.12）**。默认 unarmed 候选不会写此标记。配套 host runner
   `persist/port/run_armed_smoke.py`（`--check-only` 可离线验证 pin；真机路径需
   `--confirm-a7r3a-armed-smoke`，当前未批准/未运行）复用 `run_dso_probe` 低层注入，
   仅把结果文件名改到 smoke marker，Senser-only、tmpfs 严格、finally 只清 RAM
   （trampoline + 本次上传 + marker），不写 probe result、不写 Flash。
10. **EXEC 触发的 ARMED preload（2026-12-23，仅离线，未上机）**：`A7R3P_PRELOAD_ARMED==1`
    时，worker 在任何 Fsys init / SD 访问之前先执行 `a7r3p_a7r3a_wait_exec_trigger()`：
    每 200 ms 读 `/proc/self/maps` 等 `viewUnified2.so` 映射；仅当 A7R3A
    CertificationLogo vtable 两个槽（`base+0x0088D9E0` DIS、`base+0x0088DA00` EXEC）
    恰为 relocated stock（`base+0x004372ED` / `base+0x004372E1`，含 Thumb bit）且
    两个地址都在可写映射内时，才在 RAM 写入 DIS/EXEC 两个 Thumb hook。raw 或
    half-relocated（R3 逻辑）继续等；其它值、不可写或回读不一致立即 REFUSE。
    arming 阶段超时 600000 ms（或 3000 轮硬上限）→ 不触碰 Fsys/SD/FL4/dlopen。
    **只有 EXEC hook 原子置位触发 flag 后**，worker 才继续既有
    `wait_init -> ensure_tmp_bt -> make_port -> a7r3p_boot`。hook 只置 flag/计数并
    返回 1（DIS 返回 0），幂等；`device_attempt` 仍只运行一次（另有 ARMED-only
    single-shot 原子门，重复调用直接返回 `NOOP_ALREADY_ATTEMPTED=2`）。unarmed 路径
    仍在任何新代码之前 `return -38`，无新副作用。诊断在 BSS
    `a7r3p_g_exec_diag`，marker 追加 `EXEC_STATE=`/`EXEC_ROUNDS=`/`EXEC_PATCH_CS=`/
    `EXEC_HIT_CS=`/`EXEC_HIT=`/`EXEC_HIT_COUNT=`/`EXEC_WAIT_MS=`（buffer 512→1024，
    有界 append；全字段最大宽度实测 531 B）。独立评审后修订：任何解引用前先在同一份
    maps 快照要求 DIS/EXEC 两槽 `maps_readable`（base 已映射但 RW 段未映射/不可读 →
    不读不写、继续有界 `WAIT_MAP`；可读但不可写 → `UNWRITABLE(-1)` → REFUSED）；
    只有 `patched` 之后才接受 EXEC flag；nanosleep 失败 → state 7 `SLEEP_FAIL`/
    `last_rc=-4`，立即 fail closed，不 busy-loop。**未在相机上运行过，见 §6.12。**
    注意：`run_armed_smoke.py` 的 `EXPECTED_RC=5` 只对 **empty fixture**（无 STATE/
    SLOT 的测试 SD）成立；当前相机 SD 已有有效 `SLOT_A`/`STATE OK`，按 EXEC 后会走完整
    STATE/FL4/dlopen 路径——**不得**用该 runner 对当前 SD 或作部署用途。
11. **主动 SD mount 实验（2026-12-23，仅离线 / 未设备验证，见 §6.13）**：设备结果
    （root 提供）：EXEC hook 已工作（`EXEC_HIT=1`、`EXEC_HIT_COUNT=1`、
    `EXEC_HIT_CS=7717`、随后 USB 连接后 `ARMED_RC=0`），但 EXEC 后 `init` 仍等到 USB
    诊断连接（197.66 s）才就绪——**EXEC 本身不会唤醒 SD**。离线 RE
    `build/sd-mount-re/FINDINGS.md` 找到正常顶层 `Fsys_Mount`（libInfraFsys.so Thumb
    `fsys_base+0x00017121`）。现在在 EXEC 之后，**每次完整 init 失败 detail10 或 detail11**
    时立即（在选择 light_mode 1/2 之前）尝试显式 A-only 调用；light_mode2 的 select_drive
    返回 detail10 时也在该转换处立即尝试；light_mode1 的 mask-noA 兜底仍保留且**先于
    early get_drv probe**。helper 每次自己读 fresh mask：A 已在则直接 skip（不记录/不调用/
    不消耗 one-shot）。
    `mount("/dev/mmcb", 0x41000100u, &out_letter, NULL)`（worker 线程、无外层 Fsys 锁，
    永不从 hook）；mount 成功醒来后跳过 light 等待/early probe，失败/仍无 A 时才继续原
    light/early fallback。
    不重试、不 format/unmount、不摸其它盘。**正常 Fsys_Mount 是真实
    FAT mount，可能写 FAT metadata**。诊断 marker 追加
    `MOUNT_ATTEMPTED=`/`MOUNT_BEFORE=`/`MOUNT_RC=`/`MOUNT_LETTER=`/`MOUNT_AFTER=`/
    `MOUNT_AFTER_CS=`，以及 `FIRST_FAIL_DETAIL=`/`FIRST_LIGHT_MODE=`/
    `LIGHT_MODE1_ROUNDS=`/`LIGHT_MODE2_ROUNDS=`；新 pin/测试/风险见 §6.13。
    **最新修订未经设备验证。**
12. **MINIMAL one-shot（2026-12-23 本轮，§6.14；仅离线 / 未设备验证）**：取消设备路径
   上的 `wait_init` 轮询。boot 仍只装 EXEC hook（不碰 Fsys）；EXEC hit 后只调用
   **恰好一次** `a7r3p_a7r3a_try_init_once()`（内部恰好一次
   `a7r3p_a7r3a_init()`）。成功才继续原有 `ensure_tmp_bt → make_port → boot`；失败
    立即停，in-RAM `a7r3p_g_smoke_last_rc=A7R3P_RES_ONESHOT_INIT_FAIL(18)`，
    `a7r3p_g_init_diag` 填 attempts=1/start/ready_ms/detail/stage/flags；不重试、
    不 light、不 early get_drv、不 Fsys_Mount、不 ensure/boot；只有 `/tmp_bt` 已是
    tmpfs 才会写 marker。**旧 wait_init / active_mount_once / early probe 现在仅在
    host 测试 (A7R3P_PORT_HOST_TEST) 中编译，ARM DSO 完全不含其符号/代码/`/dev/mmcb`。**
    新 pin 见 §2/§6.14；旧 §6.13 仅作 legacy 记录。
13. **EXEC 后无 Fsys 宽限 + acquire 精确失败快照（2026-12-23 第二轮，§6.15；仅离线 /
    未设备验证）**：pin `36f9…` 设备结果 detail11/90 ms 且之后 USB 读 A 盘字段全有效。
    本构建在 EXEC hit 之后、单次 `try_init_once` 之前加 **一次纯 nanosleep 1500 ms**
    （`A7R3P_PRELOAD_POST_EXEC_GRACE_MS`；无 maps/Fsys/SD/lock 调用，仍恰好一次 init），
    并在 `dev` / `init_diag` / `smoke_detail` 末尾 + marker 追加 acquire 精确失败步
    （`ACQ_FAIL_STEP` 1..14 等）、原始观测值（get_drv rc/drv ptr、mutex_id、fs_type、pf、
    name_len、state_word、ctx_ptr、lock_poisoned）和 select 失败步。新 pin/符号/测试见 §6.15。
    注意：`host/install_preload_a7r3a.py` 与 `host/replace_preload_armed_a7r3a.py` 由 root
    维护（当前分别 pin `36f9…` 旧构建 / 更旧的 `edf2…`）；本构建安装由 root 处理。
14. **Drive-letter 扫描（R3-style）+ R3 PF 规则（2026-12-23 第三轮，§6.16；仅离线 /
    未设备验证）**：设备诊断 `acquire_fail_step=7 (DRIVE_ALLOWED), get_drv_rc=0, mutex_id=4,
    fs_type=0, pf=0, name_len=14`，读失败对象名字为 **`/dev/nflasha23`** —— 播放照片后
    `get_drv("A:\\")` 返回内置 nflash，SD 在别的盘符。`select_drive` 改为**升序扫描
    `get_mount_drives()` 全部 set bits 0..25**，对每个候选调用 `port_acquire(letter)` 做
    完整校验；非 `/dev/mmc*` / 非 FAT3 候选被拒后**正确 unlock 并继续**；第一个通过的
    `/dev/mmc*`+fs3 盘被选中，`drive_letter/pf_letter/dev_name` 来自实际对象。PF 采用 R3
    规则：`drv+0x0a` 为 `'A'..'Z'` 就用它，否则回退为候选盘符（不再固定要求 `'E'`）。
    `dir_has` 不再硬编码 A/E；所有文件/path/pattern 用选中的盘符与有效 PF。**任何候选
    都不做 fopen/read/write/fsfirst；文件 I/O 只发生在选中的 mmc 盘上。** 追加
    `acquire_letter/selected_letter/selected_pf/scan_bit_count/scan_mask` 诊断（init_diag
    160 B、smoke_detail 200 B、marker max 1241 B）；新 pin/符号/测试见 §6.16。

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
| `a7r3_persist_preload_worker_port.so`（默认 **unarmed**；含 one-shot/诊断/扫描代码但 `device_attempt` 永远先返回 -38） | 214,280 B | `d699d73313452e0f37939d44a7263e4839b13b78469506c1ef54573523ebabdf` |
| `a7r3_persist_preload_worker_port_armed_smoke.so`（**ARMED + EXEC gate + 1500 ms no-Fsys grace + MINIMAL one-shot init + 全 mask 位 drive-letter 扫描（§6.16）**；失败即停 rc18） | 223,436 B | `d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1` |
| `a7r3a_port.o`（ARM relocatable） | 193,672 B | `5479242fc3881c14d672fcea22bf22464c599c3ce005c06726377d76427d1998` |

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

> **历史记录 / 重要更正**：本节的 154,092 B pin、20 s 等是当时的旧构建记录。当前 SD
> **已不是**“只有 R1_WRITE.TXT”的 empty fixture：它有有效的 `SLOT_A` manifest 和
> `STATE OK`。`ARMED_RC=5`/`NOOP_NO_VALID_SLOT` 的“不写 SD/不 init_module/dlopen”结论
> **只对 empty fixture（无 STATE、无 SLOT manifests）成立**。在当前有效 SD 上按 EXEC
> 后，同一 ARMED DSO 会继续执行完整 STATE.BIN 写、FL4 init_module、dlopen addon；
> `EXPECTED_RC=5` 不适用且 runner 仅 240 s 等待可能在 worker 仍于 wait_init（最长约
> 360 s）时退出（清理不 dlclose，worker 继续）。`run_armed_smoke.py` 现在只是
> **empty-fixture-only** host harness，**绝不可**用于当前 SD/部署。

- 产物：`build/persist-loader/a7r3_persist_preload_worker_port_armed_smoke.so`
  **154,092 B**，SHA-256 `9b4eb1de586a362d40baf44fb280fbe1622b7c25f9314bbcad46f5def89e1206`
  （`-DA7R3P_PRELOAD_ARMED=1` + `-DA7R3P_PRELOAD_WAIT_MS=1000u`；含 FL4 trace、uargs 非 NULL、ensure、true-cold readiness/timing、light init wait、adaptive grace；**未运行**）。
- 预期行为（**仅 empty fixture**：PERSIST 只有 `R1_WRITE.TXT`，无 STATE/SLOT manifest）：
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

## 6.12 EXEC-triggered ARMED preload（R3 风格；离线实现，**未上机**）

**状态：仅源码 + 主机 fake 执行 + ARM 只编译。没有连接相机、没有写入 `/etc`/SD/Flash，
没有运行过任何新 ARM 产物；`run_armed_smoke.py` 的新 pin 只经过 `--check-only`。**

背景：§22.10 记录的 standalone boot 中 Fsys/SD 只在 USB Service Mode 连接后才就绪。
R3 的 persistent preload 不在 constructor 后直接摸 SD，而是等 `viewUnified2.so` 的
CertificationLogo vtable 可定位后 patch 两个槽，由用户按 EXEC 触发。本轮把该设计移植
到 A7R3A（A7R3A 专用常量/已验证 relocated stock 值见
`build/exec-hook-re/FINDINGS.md`），并且**只有 `A7R3P_PRELOAD_ARMED==1` 的构建**会走
这个路径。

### A) 顺序（`persist/port/a7r3a_port_preload.c`）

```
ARMED gate: if (A7R3P_PRELOAD_ARMED != 1) return -38;      // 仍是最先，unarmed 无新副作用
ARMED single-shot: atomic exchange(a7r3p_g_attempt_once)   // 重复调用直接返回 rc=2
g_entry_cs = uptime
a7r3p_a7r3a_wait_exec_trigger(&port_dev, 200, 600000, &exec_diag)   // 新
   返回 0 -> g_smoke_last_rc = 17 (NO_EXEC_TRIGGER)，直接 return；不 ensure/不 boot/不写 marker
   返回 1 (EXEC 已按) -> 下面完全保持原顺序：
wait_init(200ms, 360000ms)  ->  ensure_tmp_bt  ->  make_port  ->  a7r3p_boot
```

`a7r3a_port.c` 中 `wait_exec_trigger` 每轮只做：可选 host test hook → 原子读 flag →
`maps_load`（`/proc/self/maps`）→（若尚未 patch）classify / patch → timeout 检查 →
`nanosleep(poll_ms)`。**没有任何 `dev->fsys`、`a7r3p_a7r3a_init()`、`select_drive`、
`ensure_tmp_bt`、`a7r3p_boot`、`init_module`、`dlopen` 调用**；source audit 有断言。
逐轮顺序为：host test hook（仅主机）→ 原子 flag 检查（**仅当 `patched` 已为 1**）→
`maps_load` → `maps_readable` 两槽 → classify/patch → timeout → nanosleep。

- **P1（独立评审修订，必须先看）**：读取任何槽 word 之前，用**同一份**
  `/proc/self/maps` 快照对 DIS/EXEC 两个 4 字节范围都调用 `maps_readable`。若
  `viewUnified2.so` 的 base 已映射但其 RW 段/槽页尚未映射或不可读 → **不解引用**、
  不写入，状态保持 `WAIT_MAP`，在 arming 超时内继续重试（超时后 TIMEOUT）。若可读但
  不可写 → 传 `writable=0`，`classify` 返回 `UNWRITABLE(-1)` → `REFUSED`，不写。
  `vu2_patch_words` 自身在 `writable==0` 时也提前返回 `UNWRITABLE`，不读 `*dis/*ex`。
- **P2（独立评审修订）**：只在 `patched` 已为 1（本轮已安装 hooks）时接受 EXEC 原子
  flag（`patched && __atomic_load_n(...)`）。nanosleep 失败（非 EINTR，`poll_ms!=0`）
  立即 `state=7 (SLEEP_FAIL)`、`last_rc=A7R3P_VU2_SLEEP_FAIL(-4)`、返回 0：不
  busy-loop、不继续下一轮、不进入 Fsys/SD/boot。若失败发生在 PATCH 之后，两个
  hooks 已留在 RAM，本设计不回滚；之后按 EXEC 仍只返回 1/置 flag，但 worker 已退出
  → 不会继续 Fsys/SD/FL4；冷启动清除 RAM。该路径从未在设备发生。

### B) vtable 校验与 hook（A7R3A 常量）

- `struct a7r3p_a7r3a_maps` **末尾追加** `uintptr_t vu2_base`（原有字段偏移不变，
  port_dev 体积 24764→24768 B）。`maps_load` 把 basename 为 `viewUnified2.so` 的最低
  映射地址记入 `vu2_base`（0 = 还没映射）。
- 槽地址和 **A7R3A** stock 值（R3 的 `0x0088D898/...` 等在可执行代码中严禁出现，有测试）：

  | 项 | A7R3A 值 |
  |---|---:|
  | `A7R3P_VU2_SLOT_DIS_VA` | `0x0088D9E0` |
  | `A7R3P_VU2_SLOT_EXEC_VA` | `0x0088DA00` |
  | `A7R3P_VU2_STOCK_DIS`（Thumb entry 0x4372EC） | `0x004372ED` |
  | `A7R3P_VU2_STOCK_EXEC`（Thumb entry 0x4372E0） | `0x004372E1` |

- `a7r3p_a7r3a_vu2_classify(base, dis_word, exec_word, writable)` 是纯函数：
  * `writable==0` → `UNWRITABLE(-1)`；`base==0` → `REFUSE(-2)`；
  * 两个 word 都 == `base+stock` → `PATCH(0)`；
  * `(dis_raw||dis_ok) && (ex_raw||ex_ok)` → `WAIT(1)`（raw 或 half-relocated：继续等）；
  * 其它 → `REFUSE(-2)`。
- `a7r3p_a7r3a_vu2_patch_words(...)` 只在 `PATCH` 时写：先 EXEC 槽、后 DIS 槽（R3 顺序），
  随后读回逐字比较，不符 → `WRITE_FAIL(-3)`；WAIT/REFUSE/UNWRITABLE 不写任何字节。
  `writable==0` 时在读取 `*dis/*ex` 之前直接返回 `UNWRITABLE(-1)`。
  **hook 指针原样写入（不屏蔽 Thumb bit）**：`a7r3p_a7r3a_pre_dis_hook` 是
  `target("thumb")` 函数，DSO 符号值 base+0x14b55（奇数）；EXEC hook base+0x14b5d
  （奇数）。主机 x86 上这两个符号是普通 C 函数，由 host fake harness 直接调用验证语义。
- hook 语义：DIS 返回 0（不读 stock `BackupManager::Bkup_Read`，同 R3 pre_dis_hook）；
  EXEC `__atomic_fetch_add(hit_count)` + `__atomic_store_n(hit_flag,1,RELEASE)` + 返回 1
  （同 stock Thumb 返回值）。不阻塞、不调外部函数、不调用 `device_attempt`；多次 EXEC
  只有 flag/count 变化，worker 的启动流程只执行一次（另有 `a7r3p_g_attempt_once`
  single-shot 门）。反汇编确认两者为 Thumb、无函数调用（EXEC 为 ldrex/strex + dmb）。
- **超时范围**：`A7R3P_EXEC_TIMEOUT_MS=600000` 与编译期轮数上限
  `A7R3P_EXEC_MAX_ROUNDS=3000`（`(600000+200-1)/200`，编译期常量，避免引入
  `__aeabi_uidiv`）只约束 arming 阶段（等映射/reloc/完成 patch）。**PATCHED 之后不再
  超时**：worker 每 200 ms 查一次 flag，直到用户按 EXEC；期间无 Fsys/SD 访问。若从不
  按 EXEC：线程睡等、无 marker、无 tmpfs 写入。若 arming 超时/拒绝：worker 返回 rc17，
  EXEC 永不触发加载（未 patch），也没有 marker。
- 状态 (`A7R3P_EXEC_STATE_*`，存 `a7r3p_g_exec_diag.state`)：0=IDLE、1=WAIT_MAP、
  2=WAIT_RELOC、3=PATCHED（等 EXEC）、4=HIT、5=REFUSED、6=TIMEOUT、7=SLEEP_FAIL
  （等待期间 nanosleep 失败，fail closed；last_rc=-4）。

### C) 诊断（marker 与 /proc/pid/mem）

`struct a7r3p_a7r3a_exec_diag`（32 B，`a7r3a_port.h`；glue BSS `a7r3p_g_exec_diag`）：
`state@0, rounds@4, patch_cs@8, hit_cs@12, hit@16, hit_count@20, wait_ms@24,
last_rc@28`。host 测试打印 offsetof 校验。

marker 在原有字段之后追加（仅当任一非 0；旧字段与顺序完全保留）：

```
EXEC_STATE=<0..7>
EXEC_ROUNDS=<轮数>
EXEC_PATCH_CS=<安装 hooks 时的 /proc/uptime 百分秒>
EXEC_HIT_CS=<worker 观察到 flag 时的 uptime 百分秒>
EXEC_HIT=<1 观察到了 flag>
EXEC_HIT_COUNT=<观察时 EXEC hook 调用次数>
EXEC_WAIT_MS=<poll 开始到 hit 的 ms>
```

- `EXEC_STATE=3`（PATCHED 等按）/`4`（HIT）是 marker 里最可能看到的成功状态；若 0 次
  EXEC，marker 不会出现（tmpfs 未确认/未触发前不写）。`REFUSED/TIMEOUT` 同样无 marker，
  此时读 `/proc/<pid>/mem` 的 `a7r3p_g_exec_diag`（state 5/6 + last_rc）和
  `a7r3p_g_smoke_last_rc`(17)。state 7=SLEEP_FAIL 同样无 marker，last_rc=-4。
- `TOTAL_MS` 语义保持 entry→finish（entry 在 EXEC 等待之前），所以现在**包含**等 EXEC 的
  时间；`EXEC_WAIT_MS` 单列这段；`INIT_START_CS/INIT_READY_CS/INIT_MS` 仍是 wait_init
  自己的计时。
- **marker buf 512→1024**：新增有界 `a7r3p_buf_int()`，所有整数 append 都不会越过 cap；
  内容装不下时仍 `return -1`（不写 tmpfs）。host 测试用全部字段 INT_MIN/INT_MAX 得到
  531 B 的精确 marker（旧 512 装不下），逐字节比较通过。fake `g_smoke_buf` 同步 64→1024。

### D) 新 pin 与符号偏移（ARMED；base=该 DSO 首个 mapping 起点）

> 注：下面 D/E 的 pin、偏移和测试数是 §6.12 那一版（P1/P2 修复后）的记录；加入
> §6.13 的主动 mount 后 pin/偏移/测试数均更新，**最新值以 §6.13 为准**。

- ARMED smoke DSO：**182,160 B**，sha256
  `ea7a4e7fbcc787171bcec5db7e946bb5ee131314c49977ce1d1021f709119908`
- unarmed DSO：171,720 B，sha256 `0d66cbf54cece89913183fc4fb3ca74dcd3c9919bbe2e6a7f0540aeb224f8fe4`
- `a7r3a_port.o`：144,772 B，sha256 `06ce7af74046b93e4b1d1c82245557ab25b5e2bed3799083318f0d20be82a144`
- 以上为 P1/P2 修订后的 pin；`run_armed_smoke.py` 的 PIN_SIZE/PIN_SHA256 已同步。
- `port-artifacts.json` 的 `exec_trigger` 另记录 `slot_readable_checked_before_deref`、
  `hit_requires_patched`、`sleep_failure_state/last_rc`、`unreadable_slots`、
  `readable_but_unwritable`；`armed_smoke.expected_no_valid_rc_scope` 写明
  **EMPTY FIXTURE ONLY**（详见 E 节）。
- `port-artifacts.json` 新增 `candidate_loader.exec_trigger`（constants/poll/timeout/
  marker fields/device_tested=false）和 `armed_symbols`（下表的机器可读版；`.symtab`
  解析，无 strip）。`run_armed_smoke.py` 的 PIN_SIZE/PIN_SHA256 已更新为本 ARMED
  （`host/replace_preload_armed_a7r3a.py` 未改）。
- 两个 DSO 的 `.dynsym` 仍只有唯一 undefined **weak** `pthread_create`、无 `DT_NEEDED`
  （已回归；新代码不能引入 `__aeabi_uidiv` —— 已用编译期轮数上限解决）。
- ARMED 符号（`base+`；P1/P2 后 BSS 偏移 +0x80，代码偏移不变）：
  * `a7r3p_g_exec_diag` +0x40584（0x20）；`a7r3p_g_exec_hit_count` +0x405ec；
    `a7r3p_g_exec_hit_flag` +0x405f0；`a7r3p_g_init_diag` +0x405b0（0x30）；
  * `a7r3p_g_smoke_total_ms` +0x405a4；`a7r3p_g_smoke_last_rc` +0x405a8；
    `a7r3p_g_init_ready` +0x405ac；`a7r3p_g_boot` +0x405e0；
  * `a7r3p_g_port_dev` +0x3a4c4（0x60c0；比原始版 +4，来自追加 vu2_base）；
    `a7r3p_g_entry_cs` +0x3a4c0；`a7r3p_g_attempt_once` +0x3a4bc；
  * hooks：`a7r3p_a7r3a_pre_dis_hook` +0x14b55、`a7r3p_a7r3a_pre_exec_hook` +0x14b5d
    （均奇数/Thumb）；`a7r3p_a7r3a_vu2_classify` +0x14b8c；
    `a7r3p_a7r3a_vu2_patch_words` +0x14bfc；`a7r3p_a7r3a_wait_exec_trigger` +0x14cd8
    （size 0x5e8）。
  * smoke_detail 新字段偏移（原有 0..59 不变）：exec_state +60、exec_rounds +64、
    exec_patch_cs +68、exec_hit_cs +72、exec_hit +76、exec_hit_count +80、
    exec_wait_ms +84；sizeof=88。
  * tools：stdlib Python ELF32 解析（测试里的 `_symtab_info`）；`zig objdump` 的 ELF
    符号支持有限，本轮实际用 Python；capstone（`build/persist-loader/probe-pydeps`）
    仅用于核对 Thumb 反汇编。`build/exec-work/` 下的脚本是本轮临时审计工具（build
    产物，不是源码）。

### E) 离线测试（新增；主机 fake 实际执行 port.c 代码）

- `tests/test_persist_port.py` 新增 hostsim 场景 `exectrigger` 及断言测试：hostsim 把
  fake `viewUnified2.so` 行指向按真实 slot 偏移布置的 host 假 vtable，跑的是真实
  `a7r3a_port.c` 的 classify/patch/wait 代码：
  * 纯 `classify`：relocated→PATCH(0)、raw→WAIT(1)、两种 half→WAIT、garbage/0/错
    base→REFUSE(-2)、不可写（relocated/raw）→UNWRITABLE(-1)；
  * `patch_words` 注入栈上 words：仅 PATCH 写、hook 值原样（奇数保留）、WAIT/REFUSE/
    不可写时不改任何字；
  * 真 `wait_exec_trigger` 循环脚本：无映射→raw 映射→relocated→patch→hook 调用→hit；
    记录 `rc=1 state=4 rounds=4 patch_cs=100120 hit_cs=100250 hit=1 hit_count=2
    wait_ms=2500 last_rc=0`、`seen_patched=1`、hook 返回 0/1/1；
  * REFUSED(5)/TIMEOUT(6)/只读映射 UNWRITABLE(-1) 路径：返回 0、无 patch 写入，且
    Fsys/get_drv/fopen/dlopen/init_module/mount/lstat/sys_sleep 等计数全部 0（仅有
    `/proc` open/read）；`bad=0 locks_held=0`；
  * **P1 回归**（`exec_no_readable`）：fake maps 只映射 `viewUnified2.so` 的一页 r-xp
    base（`0x7ffffff00000`，槽 VA 因此是 x86-64 non-canonical 地址，解引用必崩），
    不覆盖 `base+0x88D9E0/DA00`；真实 wait 循环必须**不解引用**，保持 WAIT_MAP 到
    arming 超时（结果 `rc=0 state=6 rounds=3 patch_cs=0 hit=0 last_rc=0 vu2_mapped=1`；
    进程存活/测试完成本身证明没有读）。可读但不可写的旧 `exec_unwritable_wait`
    仍得 `state=5 last_rc=-1`（UNWRITABLE→REFUSED，无写）。
  * **P2 回归**（`exec_sleep_fail`）：脚本首轮即 patch，随后把 fake nanosleep 设为
    `-22`（非 EINTR）；loop 必须只睡一次就返回：`rc=0 state=7 rounds=1
    patch_cs=100000 last_rc=-4 hit=0 hit_count=0 wait_ms=0 patched_words=1 sleep=1`
    （不 busy-loop；无 Fsys/SD/boot）。源码还断言 `patched &&` 才读 EXEC flag。
  * marker 最大字段 531 B 字节精确，旧 512 放不下；
  * 源码/编译期：A7R3A 常量精确、R3 常量不在可执行代码、ARMED gate 仍最先且 unarmed
    `return -38` 唯一、`wait_exec_trigger` 在 `wait_init/ensure/boot` 之前、wait 函数
    body 不含 Fsys/SD/init_module/dlopen 调用、hook 为 Thumb target 属性且指针未屏蔽、
    状态码齐全；
  * ARM 产物：`viewUnified2.so`/EXEC marker 字符串存在、hook `.symtab` 值为奇数
    (Thumb)、`a7r3p_g_exec_diag` 32 B 且在 `port-artifacts.json` 中、未定义符号仍只有
    weak `pthread_create`。
- port 模块 67 tests OK。全仓 **643 tests OK**（624 baseline + 19 新增；§6.12 阶段结果；
  §6.13 加入 mount/排序/detail11/fresh-gate 修正后为 port 79 / 全仓 655）。
- `python -B persist/port/run_armed_smoke.py --check-only` rc0（新 pin；仅离线）。
- **runner 仅 empty-fixture harness，绝不可用于当前 SD / 部署**：`EXPECTED_RC=5`
  (`NOOP_NO_VALID_SLOT`) 只在 SD 没有 `STATE.BIN` 且没有 `SLOT_*` manifests 的
  empty fixture 下成立（2026-12-22 的 smoke 是这种情况）。**当前相机 SD 已有有效
  `SLOT_A` manifest 和 `STATE OK`**：按 EXEC 后同一 ARMED DSO 会走完整 STATE 写 /
  FL4 init_module / dlopen 路径，不是 no-op。并且 runner 只等 240 s，而 worker 在
  EXEC 之后可能仍会 wait_init 最长约 360 s——runner 超时不会停止 worker（清理仅
  RAM、不 dlclose，DSO 仍映射），不能把 rc!=0 当作“什么也没发生”。
  `run_armed_smoke.py` 的 docstring、参数描述、`--check-only` 输出与运行时警告，以及
  `port-artifacts.json` 的 `armed_smoke.expected_no_valid_rc_scope` 都已写明
  **EMPTY FIXTURE ONLY / NEVER with a valid SLOT_A/STATE OK SD**；`load_verified_smoke_dso`
  还会检查该 scope 文本存在。该 runner 的真机路径仍**未批准/未运行**。

### F) 残余风险 / 未验证（必须在任何上机前正视）

- 独立评审的 **P1**（`maps_writable=false` 但 `vu2_patch_words` 已先读 `*dis/*ex` →
  base 已映射但 RW 槽页未映射时 SIGSEGV）已修：同一 maps 快照先对两槽
  `maps_readable`，不可读则不读不写、继续有界 WAIT_MAP。**P2**（只在 `patched` 后接受
  flag；nanosleep 失败不 busy-loop，state 7 / last_rc -4 fail closed）也已修并有 host
  回归。残余理论竞态：检查 `maps_readable` 与真正读取之间若同进程把该页 unmap 仍可能
  崩（正常固件不这么做；非本轮可证）。
- **完全没有设备验证**：本轮没有接触相机；新 ARMED DSO 没有被 dlopen/执行。之前对
  A7R3A 的运行期证据只有静态 ELF 定位（RTTI→vtable）与 relocated stock 值的只读验证；
  **未验证**按 EXEC 真会经该槽 dispatch，未验证现场两 word 在 patch 时仍为 stock
  （被改写则 REFUSE），未验证 viewUnified2 映射的 rw 属性（静态 ELF 无 RELRO；以
  `/proc/self/maps` 为准），未验证多线程写 vtable 与 UI 并发、指令/数据一致性、Thumb
  状态切换（`blx` 按 bit0 切到 Thumb；EXEC hook 有 `dmb ish`）。
- 若固件不是这版 / 库名/映射不同 / 槽值非 relocated stock：fail-closed（REFUSED 或
  TIMEOUT），不会 Fsys/SD。这是有意的。
- **600 s 只约束 arming**；PATCHED 后等用户 EXEC 无超时（线程存活并每 200 ms wake，
  无 Fsys）；一直不按则无加载、无 marker。相比 R3（hook 在 UI 线程直接
  `pthread_create` 起 worker），本轮由 worker 轮询 flag 触发，时序/线程模型不同，
  但 hook 不直接调用 `device_attempt`，`device_attempt` 仍只执行一次。
- DIS hook 恒返回 0 会隐藏 CertificationLogo 的 stock disabled 语义（同 R3）；EXEC
  hook 恒返回 1 并设 flag 而非执行 stock `Normal::execProc` 后续逻辑。R3 同样替换这
  两个槽；但 A7R3A 上除菜单入口外的其它调用方影响未验证。
- `TOTAL_MS` 现在包含 EXEC 等待（见 C）；旧分段字段仍在。
- `struct a7r3p_a7r3a_maps` / dev 体积 +4 B（追加 `vu2_base`）；BSS 页成本略增。
- 既有 safety 设计（A 盘 only、FAT=0x03、PF='E'、STATE TRYING/OK、ensure tmpfs、
  health 等）未改动；但真实机器上的 STOCK 值/时序/并发仍是判断题。**不可仅凭离线测试
  就上机或安装到 `/etc`。**
- `run_armed_smoke.py` 不是部署/验证工具：对当前有效 SD 会造成完整 STATE/FL4/dlopen
  动作，且 240 s 超时不终止 worker。需要真实上机验证时应另行设计一次性、针对明确
  fixture 的授权流程。

## 6.13 EXEC 后主动 SD mount 实验（Fsys_Mount；仅离线，**未设备验证**）

> **LEGACY / SUPERSEDED by §6.14（2026-12-23）**：本节的 `wait_init` 轮询与
> active `Fsys_Mount` 已**不再编入 ARM 设备 DSO**，也不再被 `device_attempt` 引用；
> 只作为 `A7R3P_PORT_HOST_TEST` 下的离线回归测试保留（`wait_init`/`wait_init_mount`）。
> 新的设备路径是 §6.14 的最小 one-shot：EXEC 后只做一次 `init`，失败即停 rc18，
> 不重试、不 light、不 early、不 mount。以下为历史记录。

**状态：仅源码 + 主机 fake 执行 + ARM 只编译。没有连接相机 / 写 SD / `/etc`。**
设备侧已发生的结果（root 完成，不是本轮）：EXEC hook 工作（`EXEC_HIT=1`、
`EXEC_HIT_COUNT=1`、`EXEC_HIT_CS=7717`；随后 USB 连接后 `ARMED_RC=0`），但 EXEC 后 init
仍等到 USB 诊断连接（197.66 s）才 A ready。**EXEC 只解决触发，不会唤醒 SD。**

**顺序修正（2026-12-23 设备发现）**：首版把 active mount 放在 early get_drv 之后；设备
结果（新 boot `EXEC_HIT=1`/`EXEC_HIT_CS=1141`、`EARLY_GET_DRV_ATTEMPTS=1 OK=1`、
`INIT_ATTEMPTS=1`、`INIT_READY_CS=3793`、host 解码 `mount_attempted=0` 全部 mount 字段 0）
表明 mount **从未被调用**：最早那次 early get_drv probe 会阻塞到 A ready 或直接成功，
使后面的 mount 代码在实践上不可达。现在把 mount attempt **移到 early get_drv probe
之前**；若 mount+recheck 得到 A（`mount_woke`）则该 light 轮不跑 early probe，并让同轮
原 full init 继续。若 mount 失败/仍无 A，early get_drv fallback 照旧在其后执行。

**detail11 修正（2026-12-23 第二次设备反馈）**：排序修正后的 pin `bb02…` 设备结果：
`EXEC_HIT=1`(CS2575)、`INIT_START=2575`、`INIT_READY=10774`（81.99 s）、
`LIGHT_CHECKS=298`、`INIT_ATTEMPTS=2`、`EARLY_ATTEMPTS=0/OK=0`，host 解码
`mount_attempted=0`（全部 mount 字段 0），但 dump 证实 `dev->fsys` 的
`fsys_base+0x17121` 已解析非零。原因：EXEC 后第一次 full init 先以 **detail 11**
（A mask 有 bit 但 acquire/get_drv 失败）失败，`wait_init` 进入 `light_mode=2` 只重试
`select_drive` 很多轮；之后 `select_drive` 返回 detail10 才切到 mode1，而那时 mask
已有 A，light_mode1 里的 `(mask&A)==0` mount 条件已不成立 → mount 仍未调用；最后
第二次 full init 成功。现在：**每次 full init 失败且 detail∈{10,11}、!lock_poisoned、
本 wait_init 内未试过时，在该失败处理处立即调用一次 mount helper（先于选择/进入
light_mode 1/2）**。detail10 且 mount 之后 mask 有 A → 直接 `light_mode=0`（下一轮
full init，不进入 light 等待）；detail11 保持原 `light_mode=2`（下一步 `select_drive`
重试照旧）；mount 失败/仍无 A → 原 light_mode1/2/early fallback 继续。light_mode1
内部 mask-noA 的 mount 调用保留为兜底（helper 共享同一 `mount_attempted` one-shot）。

**评审修正（fresh-mask gate + mode2 detail10 立即尝试）**：
- `a7r3p_a7r3a_active_mount_once` 现在**自己在入口读取 fresh `get_mount_drives()`**；
  若 bit A 已在 mask 中，立即 `return 0`，**不设置 `mount_attempted`、不写任何 diag
  字段、不调用 Fsys_Mount**。所有 caller 都继承该 gate：detail11 的 maskA case 不会
  做重复/busy mount，也不会消耗 one-shot；one-shot 留给之后真正的 mask-noA 时刻。
- `light_mode == 2u` 的 select_drive-only 重试一旦返回 **detail10**（mask 刚变成无 A），
  在**该失败转换处立即调用 helper**（select_drive 已返回、无锁），不再只设
  `light_mode=1` 等下一轮（下一轮 USB/wake 可能已把 mask 变回 A 而跳过 mount）。
  helper 成功且 after mask 有 A → `light_mode=0`（下一轮 full init）；否则照旧
  `light_mode=1`。full-init failure handler detail10/11 与 light_mode1 的 helper 调用
  保留，全部共享同一个 `mount_attempted` one-shot。
- 时间相关性核对：`bb02` boot 的 round24 文件 mtime 21:08:14 / uptime115.07 → boot≈
  21:06:18.9、EXEC hit≈21:06:44.7、INIT_READY≈21:08:06.7；root 的 readonly 连接约
  21:08:06 → **很可能是 USB 唤醒 SD**，不是 standalone 自证。因此本实验仍在等真正的
  无 USB 设备验证。

离线 RE 证据：`build/sd-mount-re/FINDINGS.md` / `verification.txt`。
`Fsys_Mount` 是 libInfraFsys.so 导出真实顶层 mount API，Thumb 偏移 **`0x00017121`**
（含 bit0），签名
`int (*)(const char *path, uint32_t flags, uint8_t *out_letter, void *boot_info)`。
它自己取 per-device + global list 锁，再 `FsysDep_SetDriver` → `PrFILE_Mount`；
**调用方不得持有 Fsys 锁**。只在 worker 中调用，绝不在 UI/EXEC hook。

### A) 实现（a7r3a_port.h / a7r3a_port.c）

- `struct a7r3p_a7r3a_fsys_ops` **末尾追加** `a7r3p_fsys_mount_fn fsys_mount;`（旧字段
  偏移不变；`port_dev` 0x60c0→0x60c4）。新 typedef：
  `int (*a7r3p_fsys_mount_fn)(const char *, uint32_t, uint8_t *, void *)`。
- 常量：`A7R3P_FSYS_OFF_MOUNT 0x00017121UL`；`A7R3P_FSYS_MOUNT_DEV_PATH "/dev/mmcb"`；
  `A7R3P_FSYS_MOUNT_FLAGS 0x41000100u`（`('A'<<24) | 0x100`）。
  `a7r3p_a7r3a_init()` 在 bzero 后通过现有
  `A7R3P_FSYS_FN(fsys_mount, a7r3p_fsys_mount_fn, A7R3P_FSYS_OFF_MOUNT)`（`a7r3p_fn_addr`）
  解析 base+0x17121；解析失败走现有 detail 4 fail-closed（不猜地址）。
- 触发条件（严格，latest）：`a7r3p_a7r3a_wait_init()` 内，本 wait_init 尚未尝试
  （`mount_attempted` one-shot），`!dev->lock_poisoned`、`dev->selected==0`、
  `dev->fsys.fsys_mount` / `get_mount_drives` 非 NULL；**并且 helper 自己读取的
  fresh mask 必须无 A**（有 A → return 0，无记录/无调用/不消耗 one-shot）：
  * **每次 full `a7r3p_a7r3a_init()` 失败**且 detail 为 10 或 11：在该失败处理处立即
    试一次（先于选择 light_mode 1/2）；detail11 时 mask 通常有 A → helper skip；
  * `light_mode == 2u` 的 select_drive-only 重试返回 **detail10** 时：在该失败转换处
    立即调用（先于设 light_mode=1/进入下一轮）；
  * 或 `light_mode == 1u`（detail10 light wait）且刚读取的 mask 无 A：调用（兜底；
    正常情况下第一次 full init 失败时已试过，`mount_attempted` 已为 1）。
  初次 full init 成功 / A 已在 / 其它 detail / lock_poisoned / selected 等都不会调用；
  early get_drv 成功仍可能发生在 mount 失败后的 fallback。
- 调用点（latest）：唯一的 `dev->fsys.fsys_mount(` 在静态 helper
  `a7r3p_a7r3a_active_mount_once(dev, diag, &mount_attempted)` 内（一次调用、一次
  记录）；helper 在 (a) full-init failure detail10/11 的失败处理处、(b) light_mode2
  的 select_drive detail10 失败转换处、以及 (c) light_mode1 的 mask-noA/兜底处被调用。
  无外层 Fsys 锁（失败处理/select_drive 已返回且未持锁；light_mode1 只读了 mask、
  early probe 尚未运行）。参数固定：
  `dev->fsys.fsys_mount("/dev/mmcb", 0x41000100u, &out_letter, NULL)`。高 byte `'A'`
  强制首选 A（缺省会由 Fsys 自动选第一个空字母，可能 B）——所以写死 `0x41000100u`；
  0x100 是 production GREC/recovery 选项。
- 在同一位置记录：调用前 `mount_before`（刚读到的 mask）、`mount_rc`、`out_letter`
  （`MOUNT_LETTER` 为 ASCII code，'A'=65，未写=0）、`mount_after_cs`
  （`/proc/uptime` 百分秒）、然后立即 `get_mount_drives()` 得 `mount_after`。
- 如果 after mask 有 A：
  * 在 full-init failure 处理处（detail10）：`light_mode=0` → 下一轮直接重试完整
    `a7r3p_a7r3a_init()`（不进入 light 等待，`first_light_mode` 保持 0）；
  * 在 light_mode2 的 detail10 转换处：`light_mode=0` → 下一轮直接重试完整
    `a7r3p_a7r3a_init()`；
  * 在 light_mode1 兜底处：`mount_woke=1`，**跳过该 light 轮的 early get_drv probe**，
    `light_mode=0`，同一轮落回原有 `if (!skip_full_init)` 的完整 `a7r3p_a7r3a_init()`。
  两种情形都仍走原 `select_drive` 全套校验（/dev/mmc*、fs_type=3、PF 'E'、set_ctx、
  mutex/unlock）→ 后续 ensure_tmp_bt/boot 完全不变（只有全部既有验证通过才会走）。
  detail11 失败处理处即使 after 有 A 也仍保持原 `light_mode=2`。
- 如果 rc 非 0（Fsys 错误）或 after mask 仍无 A：**保持原 fail-closed 行为**（继续
  detail10 light wait 直到 max_rounds/timeout，返回 0；不 ensure/不 boot；不把 mount
  rc 当成功）；并且该 light 轮仍会在 mount 之后继续原有 early get_drv fallback
  （若轮到每 4 次的条件），fallback 若成功照旧走 early 路径、若失败继续等。
  detail11 的失败处理处若 mount 没帮上（或因为 mask 有 A 被 helper skip），原
  `light_mode=2` 的 select_drive-only 重试照旧继续；如果重试后来返回 detail10，会先
  在转换处用 helper 试一次（fresh mask 无 A 时），没帮上再切到 light_mode1（此时
  `mount_attempted=1`，不会再次 mount）。
  **不重试 mount，不尝试其它盘/路径，不 format / unmount / remount**。
- 普通 `Fsys_Mount` 可能合法写 FAT metadata（dirty bit / FSINFO / GREC recovery 等）；
  无可靠只读 flag。mount 会阻塞 worker 线程（UI 不受影响；若挂死则本轮 worker 不再
  推进）；使用同步调用（未使用 async 的 0x2c request 结构）。

### B) 诊断（追加；既有字段偏移不变）

- `struct a7r3p_a7r3a_init_diag` 末尾追加：`mount_attempted@48`、`mount_before@52`、
  `mount_rc@56`、`mount_letter@60`、`mount_after@64`、`mount_after_cs@68`；
  size 0x30（48）→ **0x48（72）**。
- `struct a7r3p_a7r3a_smoke_detail` 末尾追加：`mount_attempted@88`、`mount_before@92`、
  `mount_rc@96`、`mount_letter@100`、`mount_after@104`、`mount_after_cs@108`；
  size 88→**112**。
- 再次追加（detail11/first-failure 诊断）：init_diag `first_init_fail_detail@72`、
  `first_light_mode@76`、`light_mode1_rounds@80`、`light_mode2_rounds@84`；size
  0x48→**0x58（88）**。smoke_detail 同名字段 `@112/@116/@120/@124`；size 112→**128**。
  `first_init_fail_detail` = 本次 wait_init 第一次 failed full `a7r3p_a7r3a_init()` 的
  detail（0 = 没有失败）；`first_light_mode` = 实际进入的第一个非零 light mode
  （1 或 2；0 = 从未进入 light 等待）；两个 rounds 是各 light 分支被进入的轮数
  （mode2 的 select_drive-only 重试也算 mode2_rounds）。
- marker（在 EXEC block 之后；仅当任一 mount 字段非 0 时）：
  `MOUNT_ATTEMPTED=`、`MOUNT_BEFORE=`、`MOUNT_RC=`、`MOUNT_LETTER=`、`MOUNT_AFTER=`、
  `MOUNT_AFTER_CS=`。`MOUNT_LETTER` 为 ASCII code（65 = 'A'）；`MOUNT_RC` 为 signed
  Fsys 返回（0x8000xxxx 显示为负），0=成功。
- 再追加（仅当任一非 0）：`FIRST_FAIL_DETAIL=`、`FIRST_LIGHT_MODE=`、
  `LIGHT_MODE1_ROUNDS=`、`LIGHT_MODE2_ROUNDS=`。
- glue `a7r3p_armed_smoke_finish()` 把 init_diag 的 6 个 mount 字段和 4 个 new
  first-failure/light-mode 字段复制到 detail（共 10 字段）。
- marker buffer **仍 1024**：所有字段最大宽度时为 **793 B**（旧 512 仍装不下；有界
  append 不变，装不下照旧 return -1 不写 tmpfs）。未增加 mount 第二路径/第二 tmpfs 写者。

### C) 新 pin / artifacts / 符号（覆盖 §6.12 D 的旧 pin）

- ARMED smoke DSO：**195,952 B**，sha256
  `edf2a718a532c64085c28bfabb5a84feec5fcbcf2d2f216f509c73b5e50a9653`
- unarmed DSO：190,204 B，sha256 `739f64f09465e281af27f9e71421e6f0678e2c177de6ee6b469ef5181ca99cc8`
- `a7r3a_port.o`：165,492 B，sha256 `dce0aca3ff0c47386052efc3f7c3fbafa628ed72a0c13fb40e9d27171d62c3f8`
- `port-artifacts.json` sha256 `c5acc06078cc9b701e040ff21cd1c30f764e26671e74ca3ddee92580d6f95043`；
  新增 `candidate_loader.active_mount`（device_tested=false、api、offset、path、flags、
  max_calls=1、may_write_fat_metadata=true、marker fields 等）。
- `run_armed_smoke.py` 的 PIN_SIZE/PIN_SHA256 更新为本 ARMED；`--check-only` rc0；仍
  EMPTY-FIXTURE-ONLY（见 §6.12 E），不得用于当前 SD。
- 新 ARMED 符号偏移（base+；因添加代码/layout 而重排）：
  * `a7r3p_g_exec_diag` +0x41394（0x20）；`exec_hit_count` +0x41424；`exec_hit_flag`
    +0x41428；`init_diag` +0x413c0（0x58）；`smoke_total_ms` +0x413b4；
    `smoke_last_rc` +0x413b8；`init_ready` +0x413bc；`boot` +0x41418；
  * `port_dev` +0x3b2d0（0x60c4）；`entry_cs` +0x3b2cc；`attempt_once` +0x3b2c8；
  * hooks `pre_dis_hook` +0x14d01、`pre_exec_hook` +0x14d09（仍奇数/Thumb）；
    `vu2_classify` +0x14d38；`vu2_patch_words` +0x14da8；`wait_exec_trigger` +0x14e84
    （size 0x5e8）。
  * 两个 DSO 仍只有唯一 undefined **weak** `pthread_create`、无 `DT_NEEDED`。

### D) 离线测试（host fake 执行真实 port.c）

- `tests/test_persist_port.py` 新增 hostsim 场景 `waitinit_mount`（真实
  `a7r3p_a7r3a_wait_init()` + fake Fsys 表）：
  * `mount_success`（failure-handler 回归）：fake `get_drv` 设置 `ignore_mask=1`（early
    probe 若被调用就会成功）；A 缺失 → full init 失败 detail10 → **失败处理处立即 mount
    （恰好 1 次**，path `/dev/mmcb`、flags `41000100`、boot_info NULL、有效 out-letter
    指针）→ fake 置 mask=1 → after=1 → `light_mode=0` → 下一轮 full init 成功：
    `rc=1 selected=1 attempts=2 rounds=2 light=0 early_attempts=0 early_ok=0 detail=10
    mount_attempted=1 mount_before=0 mount_rc=0 mount_letter=65 mount_after=1
    mount_after_cs=200000 mount_calls=1`；`initmod=0 fopen_w=0 dlopen=0 bad=0 locks=0`。
    **early_attempts=0 证明 early probe 未被调用；light=0 证明未进入 light 等待**。
    对应 `mount_success_diag`: `first_fail_detail=10 first_light_mode=0 mode1_rounds=0
    mode2_rounds=0`。
  * marker 字节精确（107 B）：`ARMED_RC=0\nMOUNT_ATTEMPTED=1\nMOUNT_BEFORE=0\n
    MOUNT_RC=0\nMOUNT_LETTER=65\nMOUNT_AFTER=1\nMOUNT_AFTER_CS=200000\n`。
  * `mount_error`：mount 返回 -5 且 mask 保持 0 → `rc=0 selected=0 attempts=1
    rounds=3 light=2 mount_attempted=1 mount_before=0 mount_rc=-5 mount_letter=0
    mount_after=0 mount_after_cs=210000 mount_calls=1`（多个 light 轮中仍只一次调用），
    `initmod=0 fopen_w=0 dlopen=0 sys_mount=0 bad=0 locks=0`；diag
    `first_fail_detail=10 first_light_mode=1 mode1_rounds=2 mode2_rounds=0`。
  * `mount_error_early_fallback`（排序回归）：mount 失败（rc=-5，mask 仍 0）但 early
    probe 若被调用就会成功（`ignore_mask=1`）→ mount 仍先调用一次，**之后** early
    fallback 继续运行并成功：`rc=1 selected=1 attempts=1 rounds=2 light=1
    early_attempts=1 early_ok=1 early_cs=240000 detail=10 stage=0 mount_attempted=1
    mount_before=0 mount_rc=-5 mount_letter=0 mount_after=0 mount_after_cs=240000
    mount_calls=1 initmod=0 fopen_w=0 dlopen=0 bad=0 locks=0`；diag
    `first_fail_detail=10 first_light_mode=1 mode1_rounds=1 mode2_rounds=0`。
  * `mount_not_needed`：A 已 mask=1 → `rc=1 selected=1 attempts=1 rounds=1
    mount_calls=0 mount_attempted=0`（不调用 mount）；diag 全 0。
  * `mount_no_effect`：rc=0 但 after mask 仍 0 → `rc=0 selected=0 attempts=1 rounds=3
    light=2 mount_rc=0 mount_letter=65 mount_after=0 mount_calls=1`，无成功/无重试，
    `initmod/fopen_w/dlopen/sys_mount=0`；diag
    `first_fail_detail=10 first_light_mode=1 mode1_rounds=2 mode2_rounds=0`。
  * **detail11 回归**（`waitinit` 场景既有 `waitinit_selretry` 扩展）：初始 mask=1（A 在）
    但 `g_drive_present[0]=0` → 第一次 full init 以 detail11 失败；helper 被调用但
    fresh mask 有 A → **立即 return 0**：`mount_attempted=0 mount_before=0 mount_rc=0
    mount_letter=0 mount_after=0 mount_after_cs=0 mount_calls=0`（无 mount、不写
    diag、不消耗 one-shot）；`first_fail_detail=11 first_light_mode=2 mode1_rounds=0
    mode2_rounds=1`；然后原 mode2 的 select_drive-only 重试（hook 使 drive present）成功：
    `attempts=1 rounds=2 light=1 detail=11 early_attempts=0 early_ok=0 ready_cs=500500
    init_ms=5000` 保持原值。证明 detail11 maskA 不会 mount，one-shot 留给以后。
  * `mount_mode2_detail10`（review reachability 回归）：初始 mask=1/A 在但 drive 缺 →
    round1 full init detail11 → helper skip（mount 仍 0）；hook 在 round1 末把 mask 改 0；
    round2 的 light_mode2 select_drive 重试返回 detail10（mask 刚无 A）→ **在该转换处
    立即 mount**（一次），fake mount rc0/letter 65 使 mask=1 → light_mode=0 → round3
    full init 成功：`rc=1 selected=1 attempts=2 rounds=3 light=1 early_attempts=0
    early_ok=0 early_cs=0 detail=10 stage=0 mount_attempted=1 mount_before=0 mount_rc=0
    mount_letter=65 mount_after=1 mount_after_cs=270000 mount_calls=1
    mount_path=/dev/mmcb mount_flags=41000100 initmod=0 fopen_w=0 dlopen=0 sys_mount=0
    bad=0 locks=0`；diag `first_fail_detail=11 first_light_mode=2 mode1_rounds=0
    mode2_rounds=1`。仅一次 mount（无 double call；mask A 的 detail11 没 mount）。
  * `exec_detail_layout` size 128；`mount_detail_layout` (128,88..108)；
    `init_diag_mount_layout` (88,48..68)；`first_fail_layout`: smoke_size=128 offsets
    112/116/120/124，init_size=88 offsets 72/76/80/84。
- `smokeresult` maxfields marker **793 B** 字节精确（旧 512 不够；buffer 仍 1024；新增
  4 条 FIRST_FAIL_DETAIL=/FIRST_LIGHT_MODE=/LIGHT_MODE1_ROUNDS=/LIGHT_MODE2_ROUNDS=）。
- 源码审计：`fsys_ops` 字段在 `prfile_fsnext` 之后；`A7R3P_FSYS_FN(fsys_mount, ...,
  A7R3P_FSYS_OFF_MOUNT)` 恰在 `a7r3p_a7r3a_init` 内一次；`dev->fsys.fsys_mount(` 全
  port.c 恰一次且在静态 helper `a7r3p_a7r3a_active_mount_once` 内（wait_init 不直接
  调用）；**helper 入口读取 fresh `get_mount_drives()`，mask 有 A 时在
  `*mount_attempted = 1u` 之前 `return 0`**（顺序断言；不记录/不调用/不消耗 one-shot）；
  helper 在 failure handler(detail10/11)、light_mode2 的 detail10 转换处、light_mode1
  mask-noA 兜底共 **3 处**被调用；light_mode1 调用**先于 `a7r3p_a7r3a_early_probe_a(dev)`**
  且 early probe 受 `!mount_woke` 守卫、`mount_woke=1` 只在 after mask 有 A 时设置；
  不在 hooks / wait_exec_trigger / init 的调用体里；无其它路径字符串（`/dev/sda`、
  `/dev/mmcblk`、`/dev/block`、`nflash`）；无 Format/Remount/Unmount；header literal
  精确 `/dev/mmcb`、`0x41000100u`；glue 复制 10 字段（6 mount + 4 first-failure/light-mode）；
  marker literal 顺序在 EXEC 块之后。
- ARM DSO string audit：新增 `/dev/mmcb`（仅 1 次，`/dev/mmc` 次数 == `/dev/mmcb`），
  无 `/dev/mmcblk` / `/dev/sda`；mount marker 字段存在；未定义符号仍只有 weak
  `pthread_create`。
- port 模块 **79 tests OK**；全仓 **655 tests OK**（624 baseline + 31 新增；本轮最终运行）。
- `python -B persist/port/run_armed_smoke.py --check-only` rc0（新 pin）。

### E) 风险 / 未验证（experiment；未经设备验证）

- **本功能完全没有设备验证**：没有连接相机/SD；新 pin 产物没被执行。是否能 mount
  成功取决于 EXEC 时内核 SD/MMC 设备是否已探测/ready；静态路径正确 ≠ `/dev/mmcb`
  已 ready（FINDINGS 也如此说）。若 mount 早于 device ready → rc 错误 → 本轮不重试
  → 继续旧等待（可能还是等 USB）。需要在设备上看 `MOUNT_RC/MOUNT_AFTER/MOUNT_LETTER`。
  设备已验证到：pin `bb02…`（mount 先于 early get_drv）仍因首次 full init 失败为
  detail11、只进 light_mode2 而 `mount_attempted=0`；本次又把 mount 提前到 first
  full-init failure detail10/11 之后。最新评审修订：helper 只有 fresh mask 无 A 才
  mount（detail11 maskA skip，不消耗 one-shot），并在 light_mode2 的 detail10 转换处
  立即尝试。**该最新修订版仍未设备验证。**
- **mount 可能合法写 FAT metadata**（dirty bit / FSINFO / GREC recovery 等）。它不是
  read-only 操作；没有已证实的只读 flag；已获准继续实验，但必须如实记录此副作用。
  本实现不调用 Format/Unmount/Remount、不换路径/盘、不重试。
- 同步 `Fsys_Mount` 可能长时间阻塞 worker（UI 不受影响；但 addon 加载/ensure 被延迟）。
  它自己取锁；调用时绝不持有外层 Fsys 锁（调用前只读了 mask；early probe 尚未运行；
  若 lock_poisoned 会直接返回，不再摸 Fsys）。若调用挂死，本轮 worker 不再推进；
  无超时/取消。首版排序 bug 已修，但**修正版本身仍未设备验证**。
- 只做一次 mount；如果 rc==0 但 A 未在立即 after mask 出现，本轮不会再 mount，也没有
  延迟 after 重试（现有 light poll 会继续 get_mount_drives 直到 timeout）；若 A 后来出现，
  后续轮次照旧走 full init；一直不出现 → 返回 0（timeout），不 ensure/boot。
- 即使 mount 成功且 A 出现，后续仍必须通过原 `select_drive` 全套校验（fs_type 0x03、
  PF 'E'、`/dev/mmc*`、state busy、mutex/unlock），否则 fail closed；没有放宽任何既有
  安全门。unarmed 构建仍最先 `return -38`，永远到不了 wait_init，也无 mount 调用。
- `MOUNT_LETTER` 是整数 ASCII code；`MOUNT_RC` 是 signed Fsys 返回（0x8000xxxx 为负）。
  `MOUNT_AFTER_CS` 是 `/proc/uptime` 百分秒。
- 在 detail11 时 mask 本来已有 A（A bit 在但 acquire/get_drv 失败）：本实现仍调用一次
  Fsys_Mount；真实 API 可能返回 "already mounted"/busy 或其它错误，本实现把它当普通
  rc 记录并**不重试**，然后照旧 light_mode2 重试 select_drive。该调用是否有帮助/是否
  安全（对已挂载 A 再 mount 的语义）未设备验证。
- `struct a7r3p_a7r3a_fsys_ops` +4 B → `port_dev` 0x60c4；`init_diag` 0x30→**0x58
  （88）**；`smoke_detail` 88→**128 B**；marker buffer 仍 1024（max **793**）。

## 6.14 MINIMAL 一次性 EXEC 触发 ARMED 预加载（one-shot init；仅离线，**未设备验证**）

> **SUPERSEDED by §6.15（2026-12-23 第二轮）**：§6.14 的 pin `36f9…`（188,904 B）设备实测
> EXEC 后单次 init detail11/90 ms（原生 playback 已挂载但失败）。§6.15 在其上增加
> EXEC 后 1500 ms no-Fsys grace 和 acquire 精确失败快照；`init_diag` 88→140、
> `smoke_detail` 128→180、marker buffer 1024→2048。下面的 hash/大小/布局数字为历史记录；
> 最新 pin/符号见 §2 / §6.15。

**状态：仅源码 + host fake 执行 + ARM 只编译。本轮没有连接相机 / USB / SD，没有写
`/etc`，没有执行任何 ARM 产物。** 当前相机已被回滚为 clean no-preload（`/etc` 无
`ld.so.preload`/`A7R3PRE.SO`）；`host/replace_preload_armed_a7r3a.py` 仍 pin 旧的
`edf2…`（且要求既有 /etc 文件），**不要用它安装**——安装由 root 另行处理。
`run_armed_smoke.py` 仍是 EMPTY-FIXTURE-ONLY，不得用于当前有效 SD。

这是下一次（唯一一次）设备实验的最小候选。**boot 只安装 EXEC hook，不碰 Fsys**；
用户按 EXEC 后只做**一次** `a7r3p_a7r3a_init()`；失败立即停止，成功才继续既有
`ensure_tmp_bt → make_port → a7r3p_boot`。旧 `wait_init` 轮询 / light 模式 /
early get_drv / 一次性 `Fsys_Mount` **不再编入 ARM DSO**，也不被设备 glue 引用。

### A) 实现与精确行为

- **boot 阶段（EXEC 之前）**：worker 等 `A7R3P_PRELOAD_WAIT_MS`（build 设 1000 ms）→
  comm==`im.elf` → `a7r3p_device_attempt()`。其第一步仍是
  `a7r3p_a7r3a_wait_exec_trigger()`：只读 `/proc/self/maps`、`/proc/uptime`、
  nanosleep；在 `viewUnified2.so` 两个 CertificationLogo 槽精确等于 relocated stock
  后写 RAM vtable 两句（DIS 返回 0 / EXEC 幂等计数+置 flag）；**不调用 Fsys/SD/
  init_module/dlopen**。拒绝/超时仍 rc17。
- **EXEC hit 后**：glue 不再调用 `wait_init`，而是调用
  `a7r3p_a7r3a_try_init_once(&a7r3p_g_port_dev, &a7r3p_g_init_diag)`，该函数体内
  **恰好一次** `a7r3p_a7r3a_init(dev)`（ARM 反汇编核对：函数内 `bl` 只到
  `a7r3p_a7r3a_init` ×1 与 `a7r3p_read_text` ×3（3 次 uptime 读取），无其它调用、
  无循环）。`a7r3p_a7r3a_init()` 本身未改：bzero dev → FAT 编译门 → maps →
  解析 Fsys ops（含末尾 fsys_mount 指针，**只解析地址，设备代码里从不调用**）→
  `select_drive` 完整严格校验（只 A：mask bitA、`/dev/mmc*`、fs_type==0x03、
  PF=='E'、state busy、ctx、get_mutex/unlock 配对，unlock 失败 poison）。
- **失败（init 返回 0）**：`try_init_once` 只记录诊断并返回 0；glue **立即**
  `return a7r3p_armed_smoke_finish(A7R3P_RES_ONESHOT_INIT_FAIL)`。
  `finish` 置 in-RAM `a7r3p_g_smoke_last_rc = 18`、`a7r3p_g_smoke_total_ms`，复制
  `init_diag` 到 `smoke_detail`，再走既有 marker writer：writer 先要求 **LAST
  `/tmp_bt` 挂载是 tmpfs**，只有满足才 unlink+O_EXCL 写
  `/tmp_bt/a7r3_persist_smoke_result.txt`（`ARMED_RC=18\n` + 既有诊断字段，
  `INIT_ATTEMPTS=1`、`INIT_START_CS=`、`INIT_MS=`、`FIRST_FAIL_DETAIL=` 等），
  否则不写任何文件、只在 RAM 可读。**不进入 ensure_tmp_bt / make_port / boot**，
  因此无 STATE 写、无 FL4 init_module、无 dlopen。无重试、无 light 模式、无
  early get_drv、无 Fsys_Mount、无 sleep。
- **成功（init 返回 1）**：glue 置 `a7r3p_g_init_ready=1`，然后走完全不变的
  原有顺序：`ensure_tmp_bt`（只对既有 `/tmp_bt` 目录，必要时单次挂 tmpfs）→
  `make_port` → `a7r3p_boot`（DISABLE/STATE/manifest/TRYING/FL4/dlopen/health/OK
  等原有策略和全部安全检查不变）。in-RAM `smoke_last_rc` 仍为 boot 的返回码。
- **守卫**：`device_attempt` 中 `A7R3P_PRELOAD_ARMED != 1` 仍最先 `return -38`
  （unarmed 无任何动作）；随后 `__atomic_exchange_n(&attempt_once)` 保证只执行一次；
  之后才 EXEC wait；EXEC hook 自身只计数+置 flag（多次按也只一个 flag）；worker
  只有一个。`A7R3P_PRELOAD_INIT_POLL_MS/TIMEOUT_MS/MAX_ROUNDS` 已从 glue 删除。
- **legacy 编译隔离**：`a7r3a_port.c` 中 `active_mount_once`（唯一
  `dev->fsys.fsys_mount(` 调用点）与 `wait_init` 整块包在
  `#ifdef A7R3P_PORT_HOST_TEST … #endif` 内；`a7r3p_a7r3a_early_probe_a` 包在
  `#if defined(A7R3P_PORT_HOST_TEST) && A7R3P_EARLY_GET_DRV_PROBE` 内。ARM 的 DSO /
  `.o` 编译不带 `A7R3P_PORT_HOST_TEST`，所以 **ARM 产物中不含
  `a7r3p_a7r3a_wait_init` / `a7r3p_a7r3a_active_mount_once` /
  `a7r3p_a7r3a_early_probe_a` 符号，也不含 `/dev/mmcb` 字符串**；旧的
  `wait_init` / `waitinit_mount` 用例只由 host 编译执行。

### B) 诊断（结构布局完全不变）

- `struct a7r3p_a7r3a_init_diag` 仍 0x58（88 B），字段不变。one-shot 填充：
  `attempts=1`；`at_boot_cs`=调用前 uptime 百分秒；成功时 `init_ready_cs`=成功后
  uptime 百分秒，失败时 0；`init_elapsed_ms=(end-start)*10`（host fake 时钟不前进
  时实测 0）；失败时 `last_init_fail_detail`/`first_init_fail_detail` =
  `a7r3p_a7r3a_init()` 的 detail（成功 0）；`last_fail_stage`=4
  (`A7R3P_INIT_FAIL_INIT`)（成功 0）；`last_maps_flags`=调用后 dev->maps 的
  bit0=libInfraFsys已映射 | bit1=libdl已映射。**其余全为 0**：
  `poll_rounds`、`light_checks`、`early_get_drv_attempts/ok/ok_cs`、
  `mount_attempted/before/rc/letter/after/after_cs`、`first_light_mode`、
  `light_mode1_rounds`、`light_mode2_rounds`。这直接证明没有轮询/light/early/mount。
- detail 数值（沿用 init/select_drive 既有）：2=FAT 未确认、3=初始 maps 失败、
  4=Fsys 指针地址解析失败、5=fsys_base==0、8=ops 缺失、9=select maps 失败、
  10=mask 无 A bit、11=选盘校验失败（含 get_drv 失败/名字/fs_type/PF/state 等）、
  12=lock_poisoned、13=unlock 失败。
- 失败时 `a7r3p_g_smoke_last_rc=18`（`A7R3P_RES_ONESHOT_INIT_FAIL`）；
  `a7r3p_g_smoke_total_ms` 为 entry→finish；`a7r3p_g_exec_diag` 仍记录 EXEC。
  marker buffer 仍 1024；示例：`ARMED_RC=18\nINIT_ATTEMPTS=1\nINIT_START_CS=…\n
  INIT_MS=…\n… FIRST_FAIL_DETAIL=10\n…`（仅 tmpfs 已挂时）。

### C) 新 pin / artifacts / 符号（覆盖 §6.13 C 的旧 pin）

- ARMED smoke DSO：**188,904 B**，sha256
  `36f9162cfb0469617719f87d76523da973e0efe85f8c2c56ec78a4d989722536`
- unarmed DSO：**183,176 B**，sha256
  `3c30b07f8aec89a4e53a861a4c35412a178ede5713a7d0fd787341404af49a4f`
- `a7r3a_port.o`：**159,324 B**，sha256
  `a083b8c870b3a7cc9a94ca0d5c7b868bc370f0d5577039d4f323da63d388a27c`
- `port-artifacts.json` sha256 `32e8a699cbdf77d6b91ae282a4ab00dab083eb66ccb90ca6daef894274cd1378`；
  新增 `candidate_loader.oneshot`（function、init_calls_per_exec_hit=1、retry=false、
  light_modes=false、early_get_drv=false、fsys_mount=false、on_init_fail_rc=18、
  writes_marker_without_tmpfs=false、legacy_*_compiled_in_arm=false、diag_layout），
  `legacy_init_poll`（host-test-only 说明），`active_mount.scope`=LEGACY host-only。
- `run_armed_smoke.py` 的 `PIN_SIZE=188904` / `PIN_SHA256=36f9162c…` 已更新；其 DSO
  gate 额外拒绝 `/dev/mmcb` 与 `a7r3p_a7r3a_wait_init` 字节（回归即失败）；docstring
  改为 one-shot 说明（不再是 360 s wait_init）；`--check-only` rc0。
- 新 ARMED 符号偏移（DSO-relative；host 上 in-process addr = load base + value）：
  * `a7r3p_g_exec_diag` **+0x40bd0**（0x20）；`exec_hit_count` +0x40c60；
    `exec_hit_flag` +0x40c64；
  * `a7r3p_g_init_diag` **+0x40bfc**（0x58，layout 同 §6.13：attempts@0、
    at_boot_cs@16、init_ready_cs@20、init_elapsed_ms@24、last_init_fail_detail@28、
    early_get_drv_attempts@36…、mount_attempted@48…、first_init_fail_detail@72…）；
  * `a7r3p_g_smoke_last_rc` +0x40bf4；`smoke_total_ms` +0x40bf0；`init_ready`
    +0x40bf8；`boot` +0x40c54（0x8）；
  * `a7r3p_g_port_dev` +0x3ab0c（0x60c4）；`entry_cs` +0x3ab08；`attempt_once`
    +0x3ab04；
  * **`a7r3p_a7r3a_try_init_once` +0x140c4（size 456，ARM 模式非 Thumb）**；
    `a7r3p_a7r3a_init` +0x12b38（size 1324）；`a7r3p_device_attempt` +0x10c6c
    （size 400；反汇编 `bl` 目标：uptime_cs、wait_exec_trigger、try_init_once、
    ensure_tmp_bt、make_port、boot、armed_smoke_finish —— **无 wait_init /
    active_mount / early_probe**）；
  * hooks `pre_dis_hook` +0x1428d、`pre_exec_hook` +0x14295（奇数/Thumb）；
    `vu2_classify` +0x142c4；`vu2_patch_words` +0x14334；`wait_exec_trigger`
    +0x14410（size 1512，同前）。
  * 两个 DSO 仍只有唯一 undefined weak `pthread_create`、无 `DT_NEEDED`；ARM 符号表
    中 **没有** `a7r3p_a7r3a_wait_init` / `a7r3p_a7r3a_active_mount_once` /
    `a7r3p_a7r3a_early_probe_a`，ARM 字节中无 `/dev/mmcb`。

### D) 离线测试（host fake 执行真实 port.c）

- `tests/test_persist_port.py` 新增 `OneShotInitTests`（hostsim 场景 `oneshot`，5 个）
  + `OneShotSourceAuditTests`（3 个）+ ARM artifact 隔离测试（1 个）= **+9**；
  port 模块 **88 tests OK**（原 79），全仓 **664 tests OK**（原 655）。
- hostsim `oneshot` 失败用例（real `a7r3p_a7r3a_try_init_once()` + fake Fsys）：
  * `oneshot_fail_no_a`：mask 只有 B、无 A；**故意**设 `get_drv_ignore_mask=1`
    （旧 early probe 若被调用会成功）且 fake `fsys_mount` rc0/会成功。结果：`rc=0
    selected=0 attempts=1 rounds=0 light=0 flags=3 stage=4 detail=10 start_cs=200000
    ready_cs=0 init_ms=0 early_attempts=0 early_ok=0 mount_attempted=0`；计数
    `get_mounts=1 get_drv=0 get_mutex=0 unlock=0 set_ctx=0 fsys_mount=0 sys_mount=0
    sleeps=0 fopen_r=0 fopen_w=0 initmod=0 dlopen=0 bad=0 locks=0`。
  * `oneshot_fail_detail11`：mask 有 A 但 drive 缺 → get_drv 失败：`rc=0 attempts=1
    detail=11 get_mounts=1 get_drv=1 get_mutex=0 unlock=0 fsys_mount=0 sleeps=0…`
    （只一次 get_drv，无 select_drive 重试/light/sleep）。
  * `oneshot_fail_fs_type`：A 盘 fs_type=0x10(TNTFS) 严格校验失败：`detail=11
    get_drv=1 get_mutex=1 unlock=1 set_ctx=0 fsys_mount=0 sleeps=0…` 一次尝试后停。
  * diag 预填 0xAA 验证 `try_init_once` 会清空全块（失败后 legacy 计数器全 0）。
- hostsim `oneshot` 成功用例（带 pack）：`try_init_once` → `ensure_tmp_bt` →
  `make_port` → `a7r3p_boot`（与 glue 顺序一致）。`oneshot_success`：`rc=1 selected=1
  attempts=1 rounds=0 light=0 flags=3 stage=0 detail=0 start_cs=123456 ready_cs=123456
  init_ms=0 get_mounts=1 get_drv=1 get_mutex=1 unlock=1 set_ctx=1 fsys_mount=0
  sys_mount=0 sleeps=0 fopen_r=0 fopen_w=0 initmod=0 dlopen=0 bad=0 locks=0`；
  `oneshot_ensure rc=1 step=2`；`oneshot_make_port rc=1`；`oneshot_boot rc=0 OK`；
  输出 pack 的 STATE=OK/A/seq1；整个成功流程 `fsys_mount=0 sys_mount=0
  sys_init_module=1 dlopen=1 fopen_w=2`。
- 源码审计：glue 中**完全不存在** `wait_init`/`active_mount`/`fsys_mount`/
  `A7R3P_FSYS_MOUNT_DEV_PATH`/`A7R3P_PRELOAD_INIT_*` 引用，无 `for (` / `while (`
  循环；`try_init_once` 恰一次调用；`return finish(A7R3P_RES_ONESHOT_INIT_FAIL)`
  位于 try 之后、ensure 之前；旧 `ExecTriggerSourceAudit` 顺序测试已改为
  gate→-38→attempt_once→EXEC wait→try_init_once→(fail 18)→ensure→boot。
  `try_init_once` 函数体：恰 1 次 `a7r3p_a7r3a_init(dev)`、1 个 `return 1`、2 个
  `return 0`（NULL 参数守卫 + 失败）；无循环/无 wait_init/active_mount/early/
  fsys_mount/get_drv/select_drive/睡眠/ensure/boot/init_module/dlopen；失败部分只有
  uptime 读取与记录。`A7R3P_RES_ONESHOT_INIT_FAIL 18` 在 header 且与 16/17 不冲突。
- ARM 静态审计：`a7r3p_a7r3a_try_init_once`/`a7r3p_a7r3a_init` 在 armed+unarmed
  symtab 与 `.o` 中；`a7r3p_a7r3a_wait_init`/`a7r3p_a7r3a_active_mount_once`/
  `a7r3p_a7r3a_early_probe_a` 不在；`/dev/mmcb` 字节不在两个 DSO 和 `.o`；旧
  `/dev/mmc` 字符串计数=0。上述记录在 `build/persist-loader/port-artifacts.json`。
- 既有 legacy host 用例（`waitinit`、`waitinit_mount`）保持通过（host 编译有
  `A7R3P_PORT_HOST_TEST`）；它们不再代表设备路径。
- `python -B persist/port/run_armed_smoke.py --check-only` rc0（新 pin）。

### E) 风险 / 未验证

- **完全未经设备验证**：本轮离线重建的两个 ARM DSO 没有上传/执行。真实相机上
  `a7r3p_a7r3a_init()` 的单次尝试若在 EXEC 时 Fsys/SD 尚未就绪（例如 detail 10/11
  或 maps/detail 4/5），会直接以 18 停止 —— **没有重试**，这正是本轮的设计目标
  （避免之前的轮询/Fsys_Mount 扰动 Fsys）。用户应在正常 UI/SD 已挂载后再按 EXEC；
  即便此时，一次 init 也只是把原来的“第一次尝试”提前，不保证一定 ready。
- 一次 init 自身仍可能做 Fsys 调用（`get_mount_drives`、`get_drv("A:\\")`、
  一次 `get_mutex`/`unlock`、`set_ctx` 等）和 maps 读取；它不调用 `Fsys_Mount`、
  不 mount、不 sleep、不轮询。若该次 init 在某个 Fsys 调用中挂死，worker 仍会停住
  （无超时/取消，UI 不受影响）——与之前一次 init 的固有风险相同。
- 失败时仅 RAM 保证 `smoke_last_rc=18` 与 `g_init_diag`；若 `/tmp_bt` 不是 tmpfs
  （正常 UI 尚未挂载）则**不写 marker**（符合既有 writer 安全规则），需 root 通过
  /proc/PID/mem 读 BSS（offsets 见 C）。
- `a7r3p_a7r3a_init()` 仍解析 `dev->fsys.fsys_mount = base+0x17121` 地址并存入
  ops；设备代码中没有任何调用该指针的路径（legacy helper 编译掉了）。这是纯地址
  计算，不是 mount 调用。
- 当前 `host/replace_preload_armed_a7r3a.py` 未更新（旧 `edf2…` pin、旧 OLD_MD5，
  且要求已有 /etc preload/文件；当前相机 `/etc` 无这些文件）。root 负责安装；
  本候选的文件哈希/符号见上。不要用 `run_armed_smoke.py` 跑有效 SD（EMPTY fixture
  only 警告未变）。
- `struct a7r3p_a7r3a_fsys_ops`/`init_diag`/`smoke_detail`/marker buffer 布局本轮
  **未改**（init_diag 88 B、smoke_detail 128 B、buffer 1024）。

## 6.15 EXEC 后 no-Fsys 宽限 + acquire 精确失败快照（2026-12-23 第二轮；仅离线，**未设备验证**）

> **SUPERSEDED by §6.16（2026-12-23 第三轮）**：§6.15 的 pin `fe1e…` 设备上 grace 1500 ms
> 正常，但仍 detail11；精确快照显示 `acquire_fail_step=7 (DRIVE_ALLOWED)`、`fs_type=0`、
> `name_len=14`，失败对象名是 **`/dev/nflasha23`** —— 播放照片后 A 盘是 nflash，SD 在别的
> 盘符。§6.16 用 R3-style 全 mask 位扫描 + R3 PF 规则修复并追加扫描诊断字段；下面的
> hash/布局数字为历史记录。

**状态：仅源码 + host fake 执行 + ARM 只编译；本轮没有连接相机 / USB / SD，没有写 `/etc`，
没有执行任何 ARM 产物。**

**设备反馈（root 提供，非本 agent 上机）**：§6.14 的 pin `36f9…` 在用户正常查看多张 SD
照片（SD 已挂载、原生 playback 工作）后按 EXEC：
`EXEC_HIT_CS=2710`、`waitms=25130`、`hit1 count1`；`try_init_once attempts=1`、
`init_elapsed_ms=90`、`last_fail_detail=11`、`init_ready=0`、`light/early/mount all 0`、
`smoke_last_rc=18`。之后 USB 只读读取 A 盘字段全部有效（name `/dev/mmcb`、fs_type 3、
PF 'E'、ctx=0x4acb688 可读 RW anon、state word=0x00010000 且 `&0x140=0`、published A、
`pMmcb==pA`、lock_poisoned 隐含 0）。即：原生 playback 已挂载，detail11 发生在唯一一次
init 内。假设是 EXEC hook 所在的 UI 回调/其它锁在瞬间竞争；**不盲目重试 Fsys**。

本构建只做两件事（离线）：(1) EXEC hit 后、单次 `try_init_once` 前加**一次纯 nanosleep
宽限 1500 ms**；(2) 在 `a7r3p_a7r3a_select_drive` / `a7r3p_port_acquire` 记录**精确的失败
步骤**和已观测 raw snapshot（纯赋值，不增加任何 Fsys 调用、不改原行为）。仍然恰好一次
`a7r3p_a7r3a_init()` 尝试、无重试、无 light、无 early get_drv、无 Fsys_Mount、device glue
不引用 wait_init/active_mount。

### A) 实现

- **宽限**：`a7r3a_port_preload.c` 新宏
  `A7R3P_PRELOAD_POST_EXEC_GRACE_MS`（默认 **1500u**，`#ifndef` 可编译覆盖）。
  `a7r3p_a7r3a_wait_exec_trigger()` 返回成功后（EXEC hit 已发生），glue 先把宏值/结果
  记到 BSS `a7r3p_g_post_exec_delay_ms` / `a7r3p_g_post_exec_delay_rc`，然后调用
  `a7r3p_a7r3a_post_exec_delay(1500)` **一次**，之后才调用 `try_init_once()` **一次**。
  `a7r3p_a7r3a_post_exec_delay(uint32_t ms)` 是纯 no-Fsys helper：只调用
  `a7r3p_sleep_ms_exact(ms)`（ARM 反汇编显示内联为 `svc #0`，r7=0xa2 nanosleep，无任何
  `bl`/call；EINTR 用 kernel remainder 续睡；ms==0 直接返回）；不读 maps、不碰 Fsys/SD/
  lock/dev 状态。返回 0 表示完整睡满，-1 表示 nanosleep 失败；失败是 best-effort：
  记录 `post_exec_delay_rc=-1`，但那一次 init 仍只做一次（不重试/不额外等待）。
  `init_diag.at_boot_cs` 现在应约等于 `exec_hit_cs + 1500ms`（`/proc/uptime` 百分秒）。
  宽限期间不调用 `try_init_once`/init/ensure/boot/dlopen/init_module。
- **补偿拷贝**：`try_init_once()` 入口会清空整个 `init_diag`（防 stale），因此 glue 在它
  返回后立刻把 `post_exec_delay_ms/rc` 写入 `a7r3p_g_init_diag`（成功、失败两路），再由
  `armed_smoke_finish()` 复制进 `smoke_detail` 与 marker。
- **失败快照（无行为变化）**：
  * `struct a7r3p_a7r3a_dev` 末尾追加 10 个字段（`select_fail_step`、`acquire_fail_step`、
    `acquire_get_drv_rc`、`acquire_drv_ptr`、`acquire_mutex_id`、`acquire_fs_type`、
    `acquire_pf`、`acquire_name_len`、`acquire_state_word`、`acquire_ctx_ptr`）；
    `sizeof(dev)` 24772 → **24812 (0x60ec)**。
  * 新增 static `a7r3p_acquire_snapshot_reset(dev)` 在每个 `select_drive` 和每个
    `acquire` 入口清零快照（`acquire_mutex_id=-1`，其余 0）。新增 static
    `a7r3p_a7r3a_copy_acquire_diag(dev, diag)` 在 `try_init_once()` 的**成功和失败两路**
    各调用一次，把 dev 快照复制到 diag（`acquire_lock_poisoned = dev->lock_poisoned ? 1 : 0`；
    `-O2` 下被内联）。
  * `a7r3p_port_acquire()` 按原检查顺序记录观测值并在每个失败点写
    `dev->acquire_fail_step = A7R3P_ACQ_FAIL_*`；所有原 goto/return/poison/unlock 行为
    保持。额外开销只有 plain stores/loads，**没有新增 get_drv/get_mutex/unlock/set_ctx/
    maps_load/任何 Fsys 调用**（源码审计断言每 acquire 仍恰好 1 次 get_drv、1 次
    get_mutex、1 次 set_ctx，0 次 get_mount_drives/unlock_dev）。
  * `a7r3p_a7r3a_select_drive()` 每个失败出口写 `dev->select_fail_step = A7R3P_SEL_FAIL_*`；
    成功时保持 0。`release` 失败（原 detail13）同时写 acquire_step=15 / sel_step=7。
  * 失败时“已观测到的值”保留；失败点之后尚未读的字段保持 reset 值（0；mutex_id -1）。
    例如 state busy 时 pf/ctx 未读 → 0；ctx 失败时 pf 未读 → 0；pf mismatch 时 pf 已读 →
    65 且 ctx ptr 非 0。成功时 step=0 且快照仍保留观测值（可核对成功时的 fs_type/PF/state）。
- **步骤表（`A7R3P_ACQ_FAIL_*`，写入 `acquire_fail_step`）**：
  `0` none；`1` get_drv rc!=0 或 drv==NULL；`2` drv 不满足 maps_readable(DRV_MIN_READABLE)；
  `3` 读取 driver name 失败；`4` get_mutex<0（原语义：lock_poisoned=1 → select detail12）；
  `5` name 长度被拒；`6` drv+0x920 fs_type 不可读；`7` drive_allowed(name,fs_type) 拒绝；
  `8` state_ptr 字段不可读；`9` state_ptr NULL 或 state word 不可读；`10` state word &
  0x140 != 0（busy）；`11` ctx 指针字段不可读；`12` ctx NULL 或不可读；`13` PF 字节不可读；
  `14` PF != 'E'；`15` 验证成功后 release 失败（detail13）；`16` 参数/letter/ops 缺失前置
  条件；`17` acquire 内部 maps_load 失败（原 detail11）。  
  `A7R3P_SEL_FAIL_*`（`select_fail_step`）：`0` none；`1` 入口 lock_poisoned；`2` FAT 门；
  `3` 必需 ops 缺失；`4` select maps_load 失败；`5` get_mount_drives 无 A bit；`6` acquire
  失败；`7` acquire 成功后 release 失败。

### B) 诊断布局（追加；旧字段偏移不变）

- `struct a7r3p_a7r3a_init_diag`：88 → **140 B**。追加：
  `select_fail_step@88`、`acquire_fail_step@92`、`acquire_get_drv_rc@96`、
  `acquire_drv_ptr@100`、`acquire_mutex_id@104`、`acquire_fs_type@108`、
  `acquire_pf@112`、`acquire_name_len@116`、`acquire_state_word@120`、
  `acquire_ctx_ptr@124`、`acquire_lock_poisoned@128`、`post_exec_delay_ms@132`、
  `post_exec_delay_rc@136`。
- `struct a7r3p_a7r3a_smoke_detail`：128 → **180 B**。旧字段 0..127 完全不变；新字段同序
  追加 `@128..@176`（`select@128 acq@132 get_drv_rc@136 drv_ptr@140 mutex@144 fs@148
  pf@152 name_len@156 state@160 ctx@164 lock@168 delay_ms@172 delay_rc@176`）。
- glue `a7r3p_armed_smoke_finish()` 复制全部 13 个新 diag 字段到 smoke_detail。
- marker：在既有块之后仅当任一新字段非零时追加（新 literals）：
  `ACQ_FAIL_STEP=`、`SEL_FAIL_STEP=`、`ACQ_GET_DRV_RC=`、`ACQ_DRV_PTR=`、`ACQ_MUTEX_ID=`、
  `ACQ_FS_TYPE=`、`ACQ_PF=`、`ACQ_NAME_LEN=`、`ACQ_STATE_WORD=`、`ACQ_CTX_PTR=`、
  `ACQ_LOCK_POISONED=`、`POST_EXEC_DELAY_MS=`、`POST_EXEC_DELAY_RC=`。  
  marker buffer 1024 → **2048**；所有字段最大宽度实测 **1122 B**（hostsim `smokeresult_maxfields`
  字节精确验证）。失败且 `/tmp_bt` 非 tmpfs 时仍不写文件，快照只在 RAM（`g_init_diag`）。
  `ACQ_*` 为无符号十进制（drv/ctx ptr 若最高位为 1 会显示为负数，按 32-bit 原值解释）；
  `ACQ_GET_DRV_RC`/`ACQ_MUTEX_ID`/`POST_EXEC_DELAY_RC` 为 signed。

### C) 新 pin / artifacts / 符号（覆盖 §6.14 C）

- ARMED smoke DSO：**215,360 B**，sha256
  `fe1e6b369ba48ebf9a5a79feebd74bd85d9a64352608cbdcc462bd1eb4c5d121`
- unarmed DSO：**206,040 B**，sha256
  `7dc84ab43f9468cbcc5e96b8c62e83ea64a754c0d480b8fe90ba3b380cabe774`
- `a7r3a_port.o`：**184,552 B**，sha256
  `405564adfcfa872c5d00d8525df1831a864427bfde7e663d9ce0aaa06cf0ffa9`
- `port-artifacts.json` sha256 `7848d22f68671426ccde65813bd9ad3a66dcb1a06a1b93a268571bfc77b868b2`；
  `candidate_loader.oneshot` 追加 `post_exec_grace_ms=1500`、`post_exec_grace_no_fsys=true`、
  `post_exec_grace_before_single_init=true`、`acquire_failure_snapshot=true`、
  `acquire_fail_step_codes`、`smoke_detail_layout`、`marker_buffer_bytes=2048`、
  `marker_max_bytes=1122`；`diag_layout` 更新到 140 B。armed_symbols 加
  `a7r3p_a7r3a_post_exec_delay`、`a7r3p_g_post_exec_delay_ms/_rc`。
- `run_armed_smoke.py`：`PIN_SIZE=215360`、`PIN_SHA256=fe1e6b36…`；期望 token 增加
  `ACQ_FAIL_STEP=`/`SEL_FAIL_STEP=`/`POST_EXEC_DELAY_MS=`；保留对 `/dev/mmcb`、
  `a7r3p_a7r3a_wait_init` 的拒绝；`--check-only` rc0。
- 新 ARMED 符号（DSO-relative）：
  * `a7r3p_g_exec_diag` **+0x42078**（32）；`a7r3p_g_init_diag` **+0x420ac**（140）；
    `a7r3p_g_smoke_last_rc` +0x4209c；`smoke_total_ms` +0x42098；`init_ready` +0x420a8；
    `g_post_exec_delay_ms` +0x420a0；`g_post_exec_delay_rc` +0x420a4；`g_boot` +0x42138；
    `exec_hit_count` +0x42144；`exec_hit_flag` +0x42148；
  * `a7r3p_g_port_dev` +0x3bf8c（**0x60ec = 24812 B**）；`entry_cs` +0x3bf88；
    `attempt_once` +0x3bf84；
  * `a7r3p_a7r3a_try_init_once` **+0x1431c（size 676）**；`a7r3p_a7r3a_init` +0x12d90
    （1324）；`a7r3p_a7r3a_post_exec_delay` **+0x18eac（size 208）**；`device_attempt`
    **+0x10d30（size 476）**；hooks +0x145c1/+0x145c9（奇数 Thumb）；`vu2_classify`
    +0x145f8；`vu2_patch_words` +0x14668；`wait_exec_trigger` +0x14744（1512）。
  * 反汇编核对：`a7r3p_device_attempt` 的 `bl` 依次为 `uptime_cs`、`wait_exec_trigger`、
    **`a7r3p_a7r3a_post_exec_delay`**、`try_init_once`、`ensure_tmp_bt`、`make_port`、
    `a7r3p_boot`、`uptime_cs`、`armed_smoke_finish`；`try_init_once` 仍只 `bl`
    `a7r3p_read_text` ×3 + `a7r3p_a7r3a_init` ×1（copy helper 内联）；`post_exec_delay`
    函数内 0 个 `bl`，只有内联 nanosleep `svc #0`。两个 DSO 的 symtab 仍无
    `a7r3p_a7r3a_wait_init`/`active_mount_once`/`early_probe_a`，字节仍无 `/dev/mmcb`。

### D) 离线测试

- `tests/test_persist_port.py`：port 模块 **97 tests OK**（原 88，+9）；全仓 **673 tests OK**
  （原 664，+9）。
- 新增 `PostExecDelayTests`（hostsim `postexecdelay`）：
  * `postexec_delay`：`rc=0 sleep_calls=1 requested_ms=1500`，`get_mounts/get_drv/get_mutex/
    unlock/set_ctx/fsys_mount/sys_mount/sys_open/fopen_w/initmod/dlopen` 全 0，bad=0 locks=0。
  * `postexec_delay_eintr`：`rc=0 sleep_calls=2 requested_ms=2250`（1500 + kernel remainder
    750），Fsys/睡眠期间计数全 0。
  * `postexec_delay_fail`：`rc=-1 sleep_calls=1 requested_ms=1500`，Fsys 全 0；
    `postexec_delay_zero`：`rc=0 sleep_calls=0 requested_ms=0`。
- `OneShotInitTests` 新增 4 个精确失败步用例（hostsim `oneshot`）：
  * `oneshot_fail_state_busy`：`detail=11 sel_step=6 acq_step=10 get_drv_rc=0 drv_ptr>0
    mutex_id=500 fs_type=3 pf=0 name_len=12 state_word=320 ctx_ptr=0 lock_poisoned=0`；
    `get_mounts=get_drv=get_mutex=unlock=1 set_ctx=0 fsys_mount=0 sleeps=0`（detail11，非12）。
  * `oneshot_fail_ctx_invalid`（ctx 指针=NULL）：`detail=11 sel=6 acq=12 mutex=500 fs=3
    pf=0 name_len=12 state_word=0 ctx_ptr=0 lock=0`。
  * `oneshot_fail_pf_mismatch`（PF='A'）：`detail=11 sel=6 acq=14 mutex=500 fs=3 pf=65
    name_len=12 state_word=0 ctx_ptr>0 lock=0`。
  * `oneshot_fail_get_mutex`（get_mutex=-2）：`detail=12 sel=6 acq=4 get_drv_rc=0 drv_ptr>0
    mutex_id=-2 fs=0 pf=0 name_len=12 state=0 ctx=0 lock_poisoned=1`；unlock=0（无 id 可解锁，
    fake locks=1），其余 Fsys/睡眠/模块计数与之前一致。
  * 既有失败用例补断言：no-A → `sel=5 acq=0 mutex_id=-1`；get_drv 失败 → `sel=6 acq=1
    get_drv_rc=-1 drv_ptr=0 mutex_id=-1`；TNTFS → `sel=6 acq=7 fs_type=16 mutex_id=500
    name_len=12`（fail 在 PF/state/ctx 之前故为 0）。
  * 成功用例快照：`sel=0 acq=0 get_drv_rc=0 drv_ptr>0 mutex_id=500 fs_type=3 pf=69
    name_len=12 state_word=0 ctx_ptr>0 lock=0`（host fake A 盘）；其后 ensure/make_port/boot
    OK、STATE OK、init_module=1、dlopen=1、fsys_mount 全程 0。
  * 布局：`init_diag=140` offsets 88..136；`smoke_detail=180`（旧 0..127 不变，新 128..176）；
    max marker **1122 B** 字节精确；buffer 2048 源审计。
- 源码审计：glue 宏默认 1500，`wait_exec_trigger → post_exec_delay → try_init_once` 顺序
  （delay 恰一次，两者之间无 Fsys/init/ensure/boot/dlopen 调用）；`post_exec_delay` 函数体
  只调用 `a7r3p_sleep_ms_exact(ms)` 且无 fsys/maps/dev/open 等；acquire 每个 `A7R3P_ACQ_FAIL_*`
  赋值/观测字段存在、每 acquire 的 Fsys 调用计数不增加；select 每 `A7R3P_SEL_FAIL_*` 存在；
  `try_init_once` 两路调用 copy helper；glue 复制 13 个新 diag 字段；13 个 marker literal 存在。
- `python -B persist/port/run_armed_smoke.py --check-only` rc0（新 pin）。

### E) 风险 / 未验证

- **完全没有设备验证**；本轮未连接相机/USB/SD、未写 `/etc`。这是下一次 targeted 实验候选；
  root 负责更新/使用安装脚本（`host/install_preload_a7r3a.py` 当前仍是上一版 `36f9…` 的 pin，
  `host/replace_preload_armed_a7r3a.py` 更旧；本 agent 未改 host 脚本）。
- 宽限为 1500 ms 纯 nanosleep（一次 + EINTR remainder），**不保证** UI 锁/回调一定结束；
  若 EXEC 时 detail11 不是瞬态竞争，仍会失败，但新的 `ACQ_FAIL_STEP` + raw snapshot 会指出
  具体是哪一步（如 state busy=10、ctx=12、pf=14、get_drv=1 …）。
- 宽限期间零 Fsys；但 EXEC hit 发生在 `wait_exec_trigger` 轮询循环里（该循环仍在每个
  200 ms 轮次检查 atomic flag + 读 `/proc/self/maps`；它从不碰 Fsys）。hit 后立刻退出
  该循环并睡眠 1500 ms，期间无 maps/Fsys 轮询。若 `nanosleep` 失败，只记录 rc=-1，仍只
  做一次 init。
- 快照字段只有 32-bit 地址（ARM 是 32-bit，故为完整指针值）；名称本身不存，只存
  `name_len`；失败点之后尚未读的原始字段为 0/-1（不是额外读取）。`ACQ_*` 仅诊断，不改变
  detail/poison/unlock 语义；没有增加 `Fsys_Mount` 或任何 mount/format/unmount。
- 成功后 `acquire_fail_step=0` 且快照保留；`smoke_last_rc` 仍为 boot 返回码（如 0/5/10…），
  失败时仍为 18。`/tmp_bt` 非 tmpfs 时仍无文件 marker（仅 RAM）。
- `init_diag` 88→140、`smoke_detail` 128→180、`port_dev` 0x60c4→0x60ec、marker buffer
  1024→2048（max 1122）；所有旧字段偏移未变。若 root 的 host 读取脚本硬编码旧大小，需按
  新 offsets 更新（见 C / port-artifacts.json）。

## 6.16 Drive-letter 全扫描（R3-style）+ R3 PF 规则（2026-12-23 第三轮；仅离线，**未设备验证**）

**状态：仅源码 + host fake 执行 + ARM 只编译；本轮没有连接相机 / USB / SD，没有写 `/etc`，
没有执行任何 ARM 产物。**

**设备诊断（root 提供）**：§6.15 的 pin `fe1e…` 设备上 1500 ms grace 正常，但 one-shot
仍 detail11。精确快照：`select_fail_step=6`、`acquire_fail_step=7 (DRIVE_ALLOWED)`、
`get_drv_rc=0`、`drv_ptr=0x04af5f50`、`mutex_id=4`、`fs_type=0`、`pf=0`、`name_len=14`、
`state_word=0`、`ctx=0`。读失败对象名字（drv+0x954）为 **`/dev/nflasha23`**。即：用户播放
SD 照片后 `get_drv("A:\\")` 返回的是内部 flash，SD `/dev/mmc*` 在另一个盘符。**硬编码 A 是
真正的 bug**。R3 loader 的做法是遍历 `get_mount_drives()` 的所有 set bits、逐盘 get_drv、
按 `/dev/mmc` 名字筛出 SD；本构建采用同样思路，并保留 §6.15 的 1500 ms 纯 nanosleep grace、
EXEC-only 触发、恰好一次 `try_init_once`、无轮询/无 active mount/wait_init。

### A) 实现

- **`a7r3p_a7r3a_select_drive()`（全 mask 位扫描）**：
  * 读一次 `get_mount_drives()` 得 mask，写入 `dev->scan_mask`，`scan_bit_count=0`。
    `mask==0` → 原样 detail10、`select_fail_step=5 (SEL_FAIL_NO_A)`、返回 0。
  * `for (idx = 0u; idx <= 25u; idx++)`（A..Z）：对每个 set bit `letter='A'+idx`，
    `scan_bit_count++`，调用 `a7r3p_port_acquire(dev, letter, ...)`（**不再是固定 A**）。
  * 候选被拒（非 mmc / 非 FAT3 / 校验失败）且 `lock_poisoned==0`：该候选已在 acquire 里
    正确 `unlock`，**`continue;` 扫描下一个 set bit**（不会因为 A 是 nflash 就停）。
  * 第一个通过完整严格校验的候选即 SD：`selected=1`、`drive_index=(int)idx`、
    `drive_letter=letter`、`pf_letter=pf`（acquire 返回值）、`dev_name/name_len/fs_type`
    复制自该对象；随后 release（unlock）→ 成功返回 1。
  * acquire 失败且 `lock_poisoned==1`（get_mutex<0 / 不可读锁状态）：poison sticky →
    **停止扫描**，`select_fail_step=6`，detail12，返回 0。
  * release 失败（验证成功后解锁失败）：`acquire_fail_step=15`、`select_fail_step=7`、
    detail13、`selected=0`，返回 0。
  * 所有 set-bit 候选都失败（未 poison）：detail **11**、`select_fail_step=6`，acquire
    快照保留**最后一个**被拒候选的观测值（含 `acquire_letter`）；返回 0。`scan_bit_count`
    为实际检查过的 set-bit 数，`scan_mask` 为原始 mask。
  * scan / acquire 只做校验用的 Fsys 读取（`get_mount_drives`、逐候选 `get_drv`/`get_mutex`/
    name/fs_type；只有通过 `drive_allowed` 的候选才会继续读 state/ctx）；**select_drive 里
    没有任何 fopen/fread/fwrite/fsfirst/fsnext**；被拒候选没有文件 I/O。
- **PF 规则（R3）**：`acquire` 在通过 state/ctx 校验后读 `drv+0x0a`：若为 `'A'..'Z'` 就作为
  `pf`，否则 `pf = letter`（候选盘符）；记录到 `dev->acquire_pf` 并返回。**旧“必须等于 'E'”
  的失败门已删除**（`A7R3P_ACQ_FAIL_PF_MISMATCH=14` 仅保留编号、不再产生）。`acquire` 的
  `set_ctx(ctx)` 仍只在校验通过后调用一次，unlock 仍恰好一次。
- **其它硬编码 A/E 清除**：
  * `a7r3p_dir_has()` 不再要求 `drive_letter=='A' && pf_letter=='E'`；改为要求
    `a7r3p_a7r3a_drive_is_allowed(dev)`（selected + FAT confirmed + `/dev/mmc*` +
    fs_type 0x03）且 `drive_letter`/`pf_letter` 在 'A'..'Z'，然后 pattern 用
    `dev->pf_letter` 构建（任意选中 PF）。
  * `read_file`/`write_file`/`path_exists` 原本就用 `dev->drive_letter` 重新 acquire、
    用返回的 `pf` 构建路径/模式（现在自然支持任意盘符/PF）；`drive_is_allowed`/`sd_available`
    已不依赖 A。`a7r3p_a7r3a_drive_allowed` 仍是 `/dev/mmc*` 前缀 + FAT3 的唯一文件 I/O 门。
  * `A7R3P_A7R3A_SD_DRIVE_LETTER/INDEX/PF_LETTER` 宏保留但仅供 legacy host-only
    wait_init/early-probe/旧注释/测试引用；**设备扫描不再使用它们**（host legacy 代码仍按
    旧 A-only mask 逻辑，编译在 `#ifndef A7R3P_PORT_HOST_TEST` 之外）。
- **未改变**：EXEC wait/hook、1500 ms no-Fsys grace、单次 `try_init_once`、失败 rc18、
  ensure/boot 策略、所有既有安全检查；`fsys_mount` 仍只在 host-only legacy helper 中调用。
- **新 dev 字段**：`acquire_letter`（最近一次 acquire 的候选盘符）、`scan_bit_count`、
  `scan_mask`；`sizeof(dev)` 24812 → **24824 (0x60f8)**。

### B) 诊断布局（追加；旧字段偏移不变）

- `init_diag`：140 → **160 B**。在既有的 `post_exec_delay_rc@136` 后追加：
  `acquire_letter@140`、`selected_letter@144`、`selected_pf@148`、
  `scan_bit_count@152`、`scan_mask@156`。  
  `selected_letter/selected_pf` = 成功选中的 `dev->drive_letter/pf_letter`（失败/未选为 0）；
  `acquire_letter` = 最后一次 acquire 尝试的候选盘符 ASCII（失败时即最后被拒候选；
  mask==0 时为 0）；`scan_bit_count` = 检查过的 set-bit 数；`scan_mask` = 原始
  get_mount_drives() mask。
- `smoke_detail`：180 → **200 B**；新字段在 `@180..@196`：
  `acquire_letter@180 selected_letter@184 selected_pf@188 scan_bit_count@192 scan_mask@196`。
- marker 在 ACQ/delay 块之后、仅当任一扫描字段非零时追加：
  `ACQ_LETTER=`、`SELECTED_LETTER=`、`SELECTED_PF=`、`SCAN_BIT_COUNT=`、`SCAN_MASK=`
  （十进制；letter/PF 为 ASCII 码，如 B=66、F=70）。marker buffer 仍 2048；全字段最大
  宽度实测 **1241 B**（hostsim `smokeresult_maxfields` 字节精确）。失败且 `/tmp_bt` 非
  tmpfs 时仍不写 marker，扫描诊断只在 RAM 的 `g_init_diag`（root 用 /proc/PID/mem 读）。
- 之前所有字段/偏移（`ACQ_FAIL_STEP@92`、`ACQ_GET_DRV_RC@96`、`ACQ_MUTEX_ID@104`、
  `ACQ_FS_TYPE@108`、`ACQ_PF@112`、`ACQ_NAME_LEN@116`、`ACQ_STATE_WORD@120`、
  `ACQ_CTX_PTR@124`、`ACQ_LOCK_POISONED@128`、`POST_EXEC_DELAY_MS@132` 等）均未变。
- 设备失败时用 `ACQ_LETTER` 可知道最后检查的是哪个候选；用 `ACQ_NAME_LEN`/`ACQ_FS_TYPE`/
  `ACQ_PF`/`ACQ_MUTEX_ID` 可判断它是否是 nflash（例如 name_len=14、fs_type=0、pf=0 即
  `/dev/nflasha23` 的典型模式）——但这只是长度/值，**不存名字字符串**（不额外读名字；
  名字本身仍只在 dev->dev_name 里，成功选中时可从内存读）。

### C) 新 pin / artifacts / 符号（覆盖 §6.15 C）

- ARMED smoke DSO：**223,436 B**，sha256
  `d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1`
- unarmed DSO：**214,280 B**，sha256
  `d699d73313452e0f37939d44a7263e4839b13b78469506c1ef54573523ebabdf`
- `a7r3a_port.o`：**193,672 B**，sha256
  `5479242fc3881c14d672fcea22bf22464c599c3ce005c06726377d76427d1998`
- `port-artifacts.json`：12,329 B，sha256
  `707c9627dee367ad0c9c9d4e23c57b9895b135a84eac19d4f074ec051cb8913f`；
  `candidate_loader.oneshot` 加 `drive_letter_scan`（scope/枚举/PF 规则/无候选文件 I/O/
  新字段）、`diag_layout` 160 B、`smoke_detail_layout` 200 B、`marker_max_bytes=1241`；
  `armed_symbols` 加 `a7r3p_a7r3a_select_drive`、`a7r3p_port_acquire`（实际报告以测试
  生成的 port-artifacts.json 为准）。
- `run_armed_smoke.py`：`PIN_SIZE=223436`、`PIN_SHA256=d6ed0491…`；gate 增加
  `ACQ_LETTER=`/`SELECTED_LETTER=`/`SELECTED_PF=`/`SCAN_BIT_COUNT=`/`SCAN_MASK=` 期望
  token；仍拒绝 `/dev/mmcb` 与 wait_init 符号；`--check-only` rc0。
- 新 ARMED 符号（DSO-relative）：
  * `a7r3p_g_exec_diag` **+0x42814**（32）；`a7r3p_g_init_diag` **+0x42848**（160）；
    `a7r3p_g_smoke_last_rc` +0x42838；`smoke_total_ms` +0x42834；`init_ready` +0x42844；
    `g_post_exec_delay_ms` +0x4283c；`g_post_exec_delay_rc` +0x42840；`boot` +0x428e8；
    `exec_hit_count` +0x428f4；`exec_hit_flag` +0x428f8；
  * `a7r3p_g_port_dev` **+0x3c71c（0x60f8 = 24824 B）**；`entry_cs` +0x3c718；
    `attempt_once` +0x3c714；
  * `a7r3p_a7r3a_try_init_once` +0x14430（756）；`init` +0x12e60（1324）；
    `a7r3p_a7r3a_select_drive` **+0x12720（752）**；`a7r3p_port_acquire`
    **+0x12a10（1104）**；`a7r3p_a7r3a_post_exec_delay` +0x1963c（208）；
    `device_attempt` +0x10d74（476）；hooks +0x14725/+0x1472d（Thumb）；`vu2_classify`
    +0x1475c；`vu2_patch_words` +0x147cc；`wait_exec_trigger` +0x148a8（1512）。
  * 反汇编核对：`device_attempt` 的 `bl` 仍为 uptime_cs → wait_exec_trigger →
    post_exec_delay → try_init_once → ensure_tmp_bt → make_port → boot → uptime_cs →
    armed_smoke_finish；`try_init_once` 仍只 `bl` read_text ×3 + `a7r3p_a7r3a_init` ×1；
    `post_exec_delay` 0 个 `bl`（仅内联 nanosleep svc）；`select_drive` 的 `bl` 是
    maps_load → 间接 get_mount_drives → `a7r3p_port_acquire` → 间接 unlock_dev（release），
    **没有 fopen/fsfirst/fsread/fsnext**；`port_acquire` 只有 read_text、maps_readable、
    read_cstr、device_name_allowed 及 4 个间接 Fsys 调用（get_drv/get_mutex/set_ctx/unlock；
    get_mutex 失败等路径不调用其余）。两个 DSO 仍无
    `a7r3p_a7r3a_wait_init`/`active_mount_once`/`early_probe_a` 符号、无 `/dev/mmcb` 字节，
    唯一 undefined 仍 weak `pthread_create`。

### D) 离线测试

- port 模块 **103 tests OK**（原 97，+6）；全仓 **679 tests OK**（原 673，+6）。
- 新 `DriveScanTests`（hostsim `drive_scan`，real `try_init_once`/`select_drive`/`acquire`）：
  * `scan_success_mixed`：A=`/dev/nflasha23` fs0，B=`/dev/mmcb` fs3 **PF='F'**，
    mask=3 → **选中 B，PF 'F'**：`rc=1 selected=1 attempts=1 detail=0 start_cs=100000
    ready_cs=100000`；`get_mounts=1 get_drv=2 get_mutex=2 unlock=2 set_ctx=1 fsys_mount=0
    sys_mount=0 sleeps=0 fopen_r=0 fopen_w=0 initmod=0 dlopen=0 bad=0 locks=0
    fsfirst=0 fsnext=0`；`acq_sel_step=0 acq_fail_step=0 acq_get_drv_rc=0 acq_mutex_id=501
    acq_fs_type=3 acq_pf=70 acq_name_len=9 acq_state_word=0 acq_lock_poisoned=0
    acq_letter=66(='B') selected_letter=66 selected_pf=70 scan_bit_count=2 scan_mask=3`。
    nflash 候选只被 get_drv/get_mutex/name/fs_type 校验并 unlock；没有任何文件 I/O。
  * `scan_fail_nflash_only`：A=`/dev/nflasha23` fs0，仅 mask bit0 → `rc=0 selected=0
    detail=11 sel_step=6 acq_step=7 get_drv_rc=0 mutex=500 fs=0 pf=0 name_len=14
    state=0 ctx=0 lock=0 acq_letter=65 selected_letter=0 selected_pf=0 scan_bit_count=1
    scan_mask=1`；`get_drv=get_mutex=unlock=1 set_ctx=0 fopen_r=fopen_w=0 initmod=0
    dlopen=0 fsfirst=fsnext=0 bad=0 locks=0`。安全失败。
  * `scan_pf_fallback_success`：B mmc fs3 原始 PF='?'（非法）→ R3 回退为盘符 'B'(66)：
    `selected_letter=66 selected_pf=66 acq_pf=66 acq_letter=66 acq_mutex_id=501
    acq_fs_type=3 acq_name_len=9 scan_bit_count=2 scan_mask=3`，选中成功。
  * `test_full_boot_from_b_mmc_with_pf_f_completes_policy_path`：带 pack 运行
    ensure_tmp_bt → make_port → boot（fake 文件 API 只接受 SD 盘 index=1 的有效 PF 'F'，
    任何 nflash/drive A 前缀都会 g_bad++ 或失败）→ `scan_boot_mixed ensure=1 make_port=1
    boot_rc=0 OK bad=0 locks=0 initmod=1 dlopen=1 fopen_w>0 fopen_r>0 fsfirst>0`；输出
    pack 的 STATE=OK/A/seq1。**full boot 全程没有触碰 nflash 文件 I/O**。
- 既有 `SelectTests` 更新为新语义：A TNTFS 被拒后继续到 B（`/dev/mmcblk1`）并选中
  （get_drv/mutex/unlock=2、set_ctx=1、get_mounts=1）；仅 B bit 的 mask 选 B；
  PF 测试把 `'E','A','B','F'` 全部接受（各自 pf_letter），`'?'`/`'a'` 回退到 `'A'`。
- `OneShotInitTests` 更新：F1 改为 mask==0 → detail10/sel5/acq0/scan 全 0；F6 改为
  PF '?' 回退成功（rc1 selected1 acq_pf=65 selected_letter=65 selected_pf=65
  scan_bit_count=1 scan_mask=1）；新增 `test_scan_fields_for_oneshot_cases` 校验各失败/
  成功用例的 acq_letter/selected_letter/selected_pf/scan_bit_count/scan_mask；原有
  get_drv/fs_type/state/ctx/get_mutex 精确步用例保持通过。
- 源码审计：select_drive 含 `for (idx = 0u; idx <= 25u; idx++)`、mask 位测试、
  `letter=(char)('A'+idx)`、`scan_bit_count++`、非 poison `continue;`、按实际 idx/letter/pf
  赋值；select body 无 SD_DRIVE_LETTER/SD_DRIVE_INDEX/SD_PF_LETTER 常量、无
  fopen/fread/fwrite/fsfirst/fsnext/fsync；`dir_has` 用 `drive_is_allowed(dev)` 和 A..Z
  PF 范围；acquire 中 PF_MISMATCH 赋值不再存在、存在 `pf = letter` 回退；新诊断字段
  copy/glue/marker literal 全部检查；每 acquire 的 Fsys 调用计数不变。
- 布局测试更新：init_diag 160 B（新 offset 140..156）、smoke_detail 200 B（180..196）、
  marker 全字段 max **1241 B** 字节精确；marker buffer 2048。
- `run_armed_smoke.py --check-only` rc0（新 pin）。

### E) 风险 / 未验证

- **完全未经设备验证**；本轮未连接相机/USB/SD、未写 `/etc`，未改 host 脚本。
- 新扫描按用户明确指示会对**每个 set bit（包括 nflash 候选）**调用 Fsys get_drv/
  get_mutex/name/fs_type 读取；这是之前“绝不碰 nflash”规则的**有意放宽**，仅限这些校验
  读取和一次 unlock；**绝不对被拒候选做 fopen/fread/fwrite/fsfirst/fsnext**。只有在
  `drive_allowed`（`/dev/mmc*` + fs_type3）通过后才读 state/ctx。真实相机上 nflash 的
  get_drv/get_mutex 是否有副作用/耗时未知（R3 同样按名筛选，预期只是普通校验）。
- get_mutex<0 或释放失败仍按原语义 poison 并停止扫描（detail12/13）；只是普通拒绝
  （非 mmc/非 FAT3/state/ctx 等）才继续。若所有候选都失败 → detail11、`select_fail_step=6`；
  `acquire_letter/ACQ_*` 给出最后候选的观测值，帮助判断是 nflash 还是 SD 校验失败。
- 多个有效 `/dev/mmc*` FAT 候选时选**升序第一个**；双 SD/其它槽未设备验证。PF 若为
  非 A..Z 就回退盘符；若对象给了一个“合法但错误的字母”，路径会按它构建并可能失败——
  与 R3 规则相同，未设备验证。
- 设备成功后 `selected_letter/selected_pf` 应在 diag/marker 可见（如 B/F）；失败时可用
  `ACQ_LETTER/ACQ_NAME_LEN/ACQ_FS_TYPE/ACQ_PF/ACQ_MUTEX_ID` 判断最后拒绝对象。
  `g_init_diag` 新布局 160 B；root 的 /proc/mem 读取 offsets 见 C。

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
