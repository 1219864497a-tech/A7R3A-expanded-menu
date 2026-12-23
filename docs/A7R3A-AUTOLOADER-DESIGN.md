# A7R3A 全自动开机加载：离线原型与设计评审稿（2026-12-22，P1 修订）

> **状态：离线设计 + 主机可运行原型。未连接相机、未上传、未写任何 Flash//etc、
> 未执行任何 ARM 产物，也没有把任何文件安装到相机的 `/etc`。**
> 本文和 `persist/` 是给评审用的 A7R3A 专用原型：主机侧状态机真的可以编译运行，
> freestanding preload 只是编译通过的门禁骨架；它 **不是可上机产品**。
> “固化入口本身”（把 loader 写进 `nflasha10` 的 `/etc` 并放 `/etc/ld.so.preload`）
> 不在本轮范围，也没有实现或尝试。
>
> **重要限制（先看）**：本原型的 `OK` 仅表示“同步加载回调返回成功 + 至少等满
> grace 时长 + 端口显式 `health_check()` 当时返回健康”；不是完整健康/长期稳定保证。
> 断路器仍挡不住 **loader 自身在写 TRYING 前崩溃**、**SD 的 TRYING 写入掉电后未持久**
> 和 **OK 之后的延迟/异步故障**（详见 §8.3、§14）。固定等待是未测量的启发式，不是
> 精确就绪证明；没有做过任何设备验证。
>
> **2026-12-23 增补（EXEC 触发，仍仅离线）**：设计已演进为 R3 风格 EXEC 触发；当前实现、
> 新 pin、诊断与残余风险见 `persist/port/README.md` §6.12，A7R3A 槽位/stock 值离线证据见
> `build/exec-hook-re/FINDINGS.md`。仅 `A7R3P_PRELOAD_ARMED==1` 构建的 worker 会先等
> `viewUnified2.so`、校验 A7R3A CertificationLogo 两槽的 relocated stock 值后安装 RAM
> hook，用户按 EXEC（hook 置 flag）之后才进行 `wait_init/ensure_tmp_bt/boot`；在那之前
> 不调用 Fsys/SD/FL4/dlopen。本文 §1、§5 中“不依赖 R3 EXEC/vtable 触发、固定等待后
> 自动尝试”的早期描述已被该实现取代。**仍然没有设备验证，不得据此上机或安装 `/etc`。**
>
> **2026-12-23 续（EXEC 后主动 mount 实验，仍仅离线）**：设备结果 EXEC hook 已命中
> （EXEC_HIT=1）但 EXEC 本身不会唤醒 SD（init 仍等到 USB 连接才 A ready）。离线 RE
> `build/sd-mount-re/FINDINGS.md` 找到正常顶层 Fsys_Mount（fsys_base+0x17121）；现仅
> 在 EXEC 后、完整 init 失败 detail10 的 light wait 且 A 缺失时，做一次显式 A-only
> `/dev/mmcb` mount（flags 0x41000100）。**mount 已移到 early get_drv probe 之前**
> （设备首测发现 early probe 会阻塞/成功后 mount 不可达，2026-12-23 排序修正）。
> 第二次设备反馈：首次 full init 失败常为 detail11（只进 light_mode2），故 mount 现提前到
> **每次 full init 失败 detail10/detail11 的失败处理处**（仍先于 light_mode 选择/重试），
> 并追加 FIRST_FAIL_DETAIL/FIRST_LIGHT_MODE/LIGHT_MODE1_ROUNDS/LIGHT_MODE2_ROUNDS 诊断。
> 评审修正：helper 入口自己读 fresh mask，A 已存在即 skip（不记录/不调用/不消耗
> one-shot）；light_mode2 的 select_drive 返回 detail10 时也在该转换处立即尝试 mount。
> **正常 mount 可能写 FAT metadata**；该实验未经设备验证，详见
> `persist/port/README.md` §6.13。

---

## 1. 结论先行

- 用户选择的目标是 **完全自动开机加载**。本设计不依赖 R3 的 EXEC 按键/vtable 触发。
- 持久层将来只应放一个 **极小 preload loader**（构造成本：非 `im.elf` 只读
  `/proc/self/comm` 后立刻返回）；功能负载在 SD。本轮只给出这个 loader 的
  **编译骨架**（`persist/preload/a7r3_persist_preload.c`）。
- 真正的决策、SD 格式、A/B 槽选择、SHA-256/长度/ELF 结构检查、`TRYING → OK`
  崩溃循环断路器的**有限**保护、原子进入的单次尝试，全部在一个可移植 C 核心里实现，
  并由主机测试实际执行：
  `persist/persist_policy.c`、`persist/persist_format.c`、`persist/sha256.c`。
- SD 上只写两个东西：`STATE.BIN`（`TRYING` / `OK`）和用户自己放的负载；loader
  **不会**写 `nflashaB0`、分区表、`/etc`、`/dev/mem`、`nflash*`、`/tmp`
  或任何 flash 后端路径。`/tmp_bt` 只有在确认是 tmpfs 后才允许作为临时插件/日志位置
  （设备端口 TODO，本原型未接）。
- **FL4 自加载尚未实现**：本文第 9 节给出接口/伪代码，`persist/preload` 中的设备动作
  是一个返回 `-38 (ENOSYS)` 的 stub。没有任何离线证据证明在 `im.elf` 内调用
  `init_module` / `write(0x7E5F)` / `dlopen` 可行。
- 离线验证（P1 修订后）：`tests/test_persist_loader.py` **60 tests OK**；全仓 Python
  测试 **413 tests OK**（见 §13）。ARM 骨架两种编译产物只做了编译 +
  静态导入/字符串检查，**没有运行**。

---

## 2. 只读审计：借鉴了什么，明确没有照搬什么

### 2.1 R3 `origin/feat/persistent-entry-flash`（只读 `git show`，未改）

读过 `src/loader/a7r3_flash_loader.c`（474 行）、`src/loader/a7r3_loader_check.c`，
并只读核对了当前 A7R3A 的 `build/src/core/a7r3_sys.c`、
`build/src/modules/a7r3_lut.c`、`local/modules/a7r3_config.c`（与
`build/src/modules/a7r3_config.c` 相同）及 `kmod/fl4/fl4.c` / `fl4_meta.S`。

可借鉴的工程点：freestanding preload DSO、`/proc/self/comm` 进程门禁、固定缓冲、
只从 `/dev/mmc*` 读 SD、写临时插件后逐字节回读、`dlopen(RTLD_NOW)`、
ELF32/EM_ARM 头检查、弱符号 `pthread_create`（`__attribute__((weak))`）。

明确不照搬：

| R3 做法 | 本原型 |
|---|---|
| 由 `viewUnified2.so` CertificationLogo vtable `+0x48` / `+0x68` 的 EXEC 桩调用 `a7r3_loader_trigger()`，补丁 VA `0x0088D898` / `0x0088D8B8`，stock addend `0x004371B9` / `0x004371AD` | **完全不使用**任何 R3 vtable/CertificationLogo/viewUnified2 偏移；改为 constructor 起 worker、固定等待后自动尝试 |
| libdl `dlopen` 偏移 `0xBC9`；`/libInfraFsys` 等全是 R3 值 | 只使用当前 A7R3A 代码继承的 A7R3A 值（见 2.2） |
| 读 SD 直接 `mmc`、`/tmp_bt` 不存在就 `mount` 16M tmpfs | 不自行 mount；`/tmp_bt` 必须是已有 tmpfs 才可写（设备端口 TODO） |
| 只查 ELF 头，无版本/哈希/回滚/循环保护；插件失败下次按键重试 | 固定 manifest 格式、版本/长度/SHA-256/ABI/ELF/vermagic 校验；A/B 槽；`STATE.BIN` TRYING 断路器 |
| `dlopen` 后没有 grace | `dlopen` 返回后等 30,000 ms 才把 SD 状态写成 `OK` |
| R3 preload 在非 im 进程用 `/etc/a7r3_off` 关闭 | 本原型用 SD 的 `DISABLE` 标记；**没有**把任何 `/etc` 关闭文件当作安全阀 |
| R3 的 loader 调 `a7r3_sys.h` / `a7r3_log_*` 等现有 addon 辅助 | 本骨架自带最小的直接 ARM EABI syscall 包装（open/read/close/nanosleep）；不链接 `a7r3_sys.c`，无 libc、无 malloc |

R3 的 loader 触发与完整逻辑只用于理解；本仓库 `persist/` 中没有复制它的 R3 常量。

### 2.2 从当前 A7R3A 代码继承的事实（均为“假设”，不是本原型重新验证的结论）

下列值来自本次只读审计的源码；设备端口若将来实现，必须重新核对实际内存可读性再解引用
（现有 `a7r3_lut.c` / `a7r3_config.c` 用 `a7r3_pm_readable` / `a7r3_pm_writable`
做这种检查）。本原型 **没有任何设备端口**，主机模拟器不接触这些东西。

| 项 | 继承的值 / 位置 | 来源与备注 |
|---|---|---|
| `fsys_GetDriveInfoFromPath` | “调用地址” `0x00016AF1`（源码注释函数起点 `0x16af0`，Thumb 位 +1） | `a7r3_lut.c`、`a7r3_config.c`；`g_fsys_get_drv(root,"dir", &drv)` 成功会**持锁** |
| `fsys_GetDeviceMutexId` | `0x00016A11` | 传入 `drv+0x954` 设备字符串；返回 mutex id（<0 失败时无可解锁 id，现有代码有一处未解决持锁风险） |
| `fsysDep_UnlockDevice` | `0x00024F09` | 每条成功路径都要解锁一次；绝不能双解锁 |
| `Fsys_GetMountDrives` | `0x00017D71` | 返回驱动器位图；现有代码在返回 0 时曾回退 `0x3`（A/B），这是未证实的假设 |
| `Fsys_Context` | `0x0002501D` | 参数 `*(void**)(drv+0x250)` |
| `pf2_fopen/fread/fclose` | `0x0002CB85` / `0x0002CC31` / `0x0002C9F9` | SD 读路径；参数顺序见 `a7r3_lut.c` / `a7r3_config.c` |
| `pf2_fwrite/fsync/mkdir` | `0x0002CD75` / `0x0002CD55` / `0x0002CF71` | **只**用于 SD `A7R3EXT\CONFIG.CFG` 的写路径，见 `a7r3_config.c`；写 `STATE.BIN` 设计上走同一组 |
| `prfile_fsfirst/fsnext` | `0x0002033D` / `0x00020531` | LUT 目录枚举；本协议为固定平坦文件名，不需要目录枚举 |
| TNTFS `opendir/closedir/readdir/fopen/fread/fclose` | `0x0001A2B1` / `0x0001A3B5` / `0x0001A471` / `0x0001AA89` / `0x0001ABB1` / `0x0001AC6D` | LUT 的 TNTFS 读路径有使用；**`a7r3_config.c` 的 SD 写路径明确跳过 `fs_type==0x10`**。但“不是 0x10”不能证明是 FAT：当前代码/文档没有找到 PRFILE/FAT 的**正面** fs_type 数值，所以原型不做 `!=0x10` 的宽泛放行（见下） |
| Driver 字段 | `+0x954` 设备名字符串（如 `/dev/mmc*`、`/dev/nflash*`）、`+0x920` `fs_type` 字节、`+0x135c` state 指针、`+0x250` ctx 指针、`+0x0a` pf 字符 | 分别来自 `a7r3_lut.c`（`0x980` 可读范围检查、`state_ptr & 0x140` 判定）、`a7r3_config.c`。新端口必须逐字段边界检查，不能直接信这些偏移。**fs_type：只确认 0x10=TNTFS；PRFILE/FAT 的数值未确认 → `a7r3p_drive_allowed()` 默认拒绝所有 8-bit 值（fail closed），见 §3/§14 TODO** |
| libdl | base 用 `/libdl-2.11.2.so` 在 maps 中查得；`dlopen = base + 0xBB1`，`dlerror = base + 0xDED` | `docs/MOBILE-INJECT.md`、`host/deploy_ram.py`；`sysroot/libdl-2.11.2.so` 仅本地核对。`RTLD_NOW=2` |
| FL4 | `build/a7r3_fl4_r3a.ko`：34,620 B，ABI 3，ELF32 ARM ET_REL；`FD_ABI=0x7E5F` 返回 3，`FD_STAT=0x7E59` | `kmod/fl4/fl4_abi.h`、`fl4_meta.S`、`build/src/modules/a7r3_lut.c` 的 `kmod_query_abi()`；现有 addon 已实机验证 ABI3 的 FL4，但**不是**由本 loader 加载的 |
| `libpthread` | `sysroot/libpthread-2.11.2.so`；R3 用弱符号 `pthread_create` | 本骨架沿用弱符号；A7R3A `im.elf` 中符号解析/线程创建时机未验证 |
| `/tmp`、`/etc` | 都在 `nflasha10` 上（vfat rw）；`/tmp_bt` 是在主机挂载之后才见到的 tmpfs | `docs/PERSISTENCE-FEASIBILITY.md` §1/§7；**不能**把 `/tmp` 当日志或 staging 目录 |
| syscall | ARM EABI open=5 read=3 close=6 nanosleep=162；`build/src/core/a7r3_sys.c` 用内联 `svc #0` | 本骨架同类内联；容器门禁只读 `/proc/self/comm` |
| `a7r3_comm_is_im()` | 现有代码 open/read `/proc/self/comm` 并比较前 6 字节 `im.elf` | 本骨架改成严格比较 `im.elf`（6 B）或 `im.elf\n`（7 B）；不接受前缀 |

**没有验证的“已知”**：`/etc/ld.so.preload` 在 A7R3A 的 `ld.so` 上是否生效目前仍是强推断
（`PERSISTENCE-FEASIBILITY.md` §10）；本原型也没有读写 `/lib/ld-linux*`。

**ELF 检查的定位**：`a7r3p_check_plugin_elf()` / `a7r3p_check_fl4_elf()` 只做 ELF32
头字段、`e_phoff + e_phnum*e_phentsize <= len` 等结构边界以及 FL4 vermagic 的字节子串
搜索（**不是** `.modinfo` 节区解析）。manifest 的 `loader_abi=1` / `fl4_abi=3` 只是版本
标签；这些都不是 ABI 兼容性验证——真正的兼容性由内核 `init_module` / 动态链接器运行时
决定，而本原型没有接入它们。

---

## 3. 不变量与威胁模型

1. **只读/写 SD，不碰内部 flash**：设备端口必须先回答 `drive_is_allowed()`，策略核心
   在**任何读写/状态访问之前**调用它，拒绝即 `NOOP_DRIVE_DENIED` 且不读不写。
   `a7r3p_drive_allowed()` 的名字部分是严格白名单：`/dev/mmc` 后只能跟 ASCII 字母数字
   （拒绝 `/`、`\\`、`.`、空格、NUL 等，因而拒绝路径穿越与 `nflash*`）；fs_type 部分是
   正面白名单：只接受编译期明确确认的 FAT 值（当前 **尚未确认，默认哨兵拒绝所有 8-bit
   fs_type**，TNTFS 0x10 亦拒绝）。设备端口绝不允许 `open()` 任何 `nflash*`、`/dev/mem`、
   分区表或 `/dev/block/*`；`nflashaB0` 绝不 open/read/write。
2. **持久状态只在 SD 的 `STATE.BIN`**：不是 `/tmp`（nflasha10）、不是 `/etc`、不是 WBI、
   不是 `/setting`、不是 `/usr`。`/tmp_bt` 只用于临时插件和可选日志，且必须先证明
   `/proc/mounts` 中该挂载是 tmpfs。
3. **SD 不可用 / 无 `DISABLE` 也没有有效槽 → no-op**：不写 STATE、不加载、不重试。
4. **一个 im.elf 进程生命周期最多一次进入**：`attempt_started` 由入口的
   `__atomic_exchange_n` 原子认领且不复位，因此并发两线程共享同一 boot 对象也只能一个
   进入；另一次（以及之后的普通重复调用）直接 `NOOP_ALREADY_ATTEMPTED`。即使第一次只是
   因 DISABLE/无 SD 而 no-op，认领也已消耗。**新进程不保证**：进程内 latch 随重启消失，
   跨启动必须靠 SD 上 `STATE.BIN` 的 TRYING/OK 记录与“只应有单个 im.elf / 单个 worker”
   的运行时假设。
5. **SD 上 `DISABLE` 优先于一切**：`path_exists(DISABLE)` 在打开 STATE 之前检查，
   **内容长度无关**（再长的 marker 也算存在）；带着 marker 不读槽、不写状态。
6. **`TRYING` 或无效状态是粘性拒绝**：不自动回退到旧 good 槽、不重写 STATE、不自动清理。
   只有用户离线删 `STATE.BIN`（以及修坏/移除坏槽）才会重新武装。
7. **`OK` 语义是有限的**：`OK` 仅表示同步 `load_fl4`/`dlopen_plugin` 返回成功、
   `grace_wait(ms)` 完整等满请求时长且未报错、随后端口显式 `health_check()` 当时返回
   成功。它**不**表示插件/相机完整健康、长期稳定、不会异步失败或挂起，也不覆盖 > grace
   的延迟崩溃。它也不表示“以后不再加载”：下一次 im.elf 冷启动仍要重新加载当前好槽，
   每次新 boot 仍先写 `TRYING`。
8. **没有签名**：SHA-256 只防传输损坏/半写，不防能改 SD 的人。manifest、payload 都由
   用户提供；不信任“能改 SD 的攻击者”。
9. **不改 foreign code**：loader 不 patch 任何函数/vtable/hook，不 `dlclose`，不
   `rmmod`；它调用将来由 addon/FL4 自己管理的加载路径。失败时 loader 不做回滚写
   （FL4 的 `init_module` 自身有失败回滚逻辑，但不在本原型验证范围）。

---

## 4. 状态机（与 `persist/persist_policy.c` 一一对应）

`a7r3p_boot(boot, port)` 的顺序：

```
caller/worker WAIT                       (outside the C core; heuristic only)
  -> entry: atomic claim on boot->attempt_started
  -> DRIVE_GATE -> CHECK_DISABLE -> READ_STATE -> VALIDATE
  -> TRYING -> LOAD_FL4 -> DLOPEN -> GRACE -> HEALTH -> OK
       |            |         |         |         |
       +------------+---------+---------+---------+--> REFUSE / FAIL (STATE stays TRYING)
```

`WAIT` 在 worker/调用者里，不在 C 核心里；`BOOT` 是调用入口。每个阶段：

| 阶段 | 动作 | 返回值 / 状态 |
|---|---|---|
| BOOT | 检查全部 port 回调齐全（含 drive/path/health）；用 `__atomic_exchange_n` 认领 `boot->attempt_started` | `INVALID_PORT`；`NOOP_ALREADY_ATTEMPTED` |
| DRIVE_GATE | **任何文件读/写/存在检查之前**调用 `port->drive_is_allowed()`；只有返回 1 才继续 | 否则 `NOOP_DRIVE_DENIED`（不读不写） |
| WAIT | im.elf worker 自己的等待（骨架默认 20 s，**未测量、非精确就绪证明**）后调用核心。非 im.elf 不启动 worker | 不进入核心 |
| CHECK_DISABLE | `port->path_exists(DISABLE)`（只看存在，与内容长度无关）；>0 → 立即 no-op；**此时还没打开 STATE.BIN** | `NOOP_DISABLED`；`<0` → `NOOP_NO_SD` |
| READ_STATE | 无 STATE → clean；96 字节且自校验通过且为 `OK` → 继续；`TRYING` → 拒绝；其他（长度/魔数/字段/SHA 不对）→ 拒绝 | `REFUSE_STATE_TRYING` / `REFUSE_STATE_INVALID` |
| VALIDATE | 读 A、B 两个 160 B manifest 并严格校验（§6）；按 good/seq 排候选；对每个候选读 plugin + FL4 到固定缓冲，校验长度、SHA-256、ELF 头+phdr 边界、vermagic 子串；失败换下一个候选 | 全失败 → `NOOP_NO_VALID_SLOT`（不写 STATE） |
| TRYING | 编码 96 B `STATE=TRYING(chosen,seq,manifest_digest)`，写 SD（端口负责 fsync）并读回逐字节相等；不等 → 不加载 | `REFUSE_STATE_WRITE`（之后 STATE 可能是 TRYING/无效，下次拒绝） |
| LOAD_FL4 | 重新检查 `DISABLE` 不存在且选中 manifest 字节未变；调 `port->load_fl4(已验证 FL4 字节)`；返回非 0 → 不 dlopen、不 rmmod、不重试 | `REFUSE_GATE_CHANGED` / `FAIL_FL4`；STATE 留 TRYING |
| DLOPEN | 再检查 gate；调 `port->dlopen_plugin(已验证 plugin 字节)`；0 只表示同步调用返回了非 NULL handle | `REFUSE_GATE_CHANGED` / `FAIL_DLOPEN`；STATE 留 TRYING |
| GRACE | `grace_ms = boot->grace_ms ? boot->grace_ms : A7R3P_GRACE_MS`（默认 30000）；`port->grace_wait(ctx, grace_ms)` 必须等满至少 `grace_ms` 才返回 0；非 0 → `FAIL_GRACE`，不调用 health、不写 OK | STATE 留 TRYING |
| HEALTH | `port->health_check()` 显式检查；返回非 0 → `FAIL_HEALTH`，不写 OK | STATE 留 TRYING |
| OK | 再检查 gate；编码 `STATE=OK(chosen,seq,digest)`，写 SD 并读回逐字节相等 | `REFUSE_GATE_CHANGED` / `FAIL_OK_WRITE`；成功 `OK`（语义仅限上述条件） |

说明：

- `port->read_file` / `write_file` 的契约：读不静默截断（文件大于 cap 必须报错）；写必须
  flush/fsync 后才返回；读回比较由核心自己做。主机 harness 用磁盘文件 + `_commit`/`fsync`
  实现该契约；这恰好能模拟“写 TRYING 后在 grace 掉电”的持久化。
- **grace_wait 返回 int**：0 只在自调用起至少等满 `ms` 之后返回；实现必须对 EINTR
  循环补足剩余时间（不能提前返回成功）；非 0 表示等待失败/被中止。主机 sim 用单调时钟
  真实等待（Windows QPC+Sleep 循环；POSIX `nanosleep`，`EINTR` 时按目标时刻重算剩余），
  测试用短 `--grace-ms 20/60` 并断言 `GRACE_END_US - GRACE_START_US >= ms*1000` 且
  `STATE_OK_VERIFIED` 在其后；默认仍是 30000 ms。`boot.grace_ms == 0` 表示“采用默认
  30000”，**不是** 0 秒等待；测试不用 0 做“快速不等待”，而是用短的正值做真实等待。
- **health_check 返回 int**：在 grace 成功后、写 OK 前显式调用，返回 0 才算通过；
  NULL 回调使 port 不完整（`INVALID_PORT`），不会跳过。它只代表该回调在那一刻的结论；
  `OK` 不代表相机/插件完整健康或不会稍后异步失败、挂起。
- `drive_is_allowed` 被策略核心真正调用，且位于任何 `path_exists`/`read_file`/`write_file`
  之前；失败即 `NOOP_DRIVE_DENIED`，不触碰 SD 上的任何文件。设备端口实现里它必须使用
  `a7r3p_drive_allowed()` 的严格名字+FAT 正面白名单（默认 FAT 未确认 → 全部拒绝）。
- `port->event` 只是可选日志回调；核心自身不打开日志。设备端口若实现日志，只能在确认
  `/tmp_bt` 为 tmpfs 后写那里；否则丢弃。`/tmp` 和 `/etc` 均不可写日志。
- 核心不调用 libc、不 malloc。大块静态缓冲为
  `A7R3P_PLUGIN_MAX=3 MiB` + `A7R3P_FL4_MAX=256 KiB`（共约 3.25 MiB BSS），这是原型
  的固定 cap，不代表已验证的设备内存预算；真正 loader 应改为流式哈希/写入以免在
  每个 preload 进程中预留这么大 BSS。
- 返回码（`a7r3p_result_name`）：`OK`、`NOOP_DISABLED`、`NOOP_ALREADY_ATTEMPTED`、
  `NOOP_DRIVE_DENIED`、`NOOP_NO_SD`、`NOOP_NO_VALID_SLOT`、`REFUSE_STATE_TRYING`、
  `REFUSE_STATE_INVALID`、`REFUSE_STATE_WRITE`、`REFUSE_GATE_CHANGED`、`FAIL_FL4`、
  `FAIL_DLOPEN`、`FAIL_GRACE`、`FAIL_HEALTH`、`FAIL_OK_WRITE`、`INVALID_PORT`。
- 重入/并发：`attempt_started` 是 32 位原子（`__atomic_exchange_n`）。同一 boot 对象
  无论串行还是两个线程并发调用，只允许一个进入核心；另一个立即
  `NOOP_ALREADY_ATTEMPTED`。**入口认领即使最终是 no-op 也已消耗**（如 DISABLE、无 SD、
  无有效槽）。它绝不重置。**新进程**（新 boot）没有这个内存 latch，只能靠 SD 的
  STATE.TRYING/OK 记录和“只有一个 im.elf / 一个 worker 负责调用”的运行时假设。

---

## 5. 自动触发与 WAIT（尚未在设备上测量）

### 5.1 进程门禁（骨架的真实代码）

`a7r3_persist_preload.c` 的 constructor：

```c
if (!a7r3p_comm_is_im()) return;   /* 严格 == "im.elf" 或 "im.elf\n" */
#if A7R3P_PRELOAD_ENABLE_WORKER
    ... weak pthread_create; atomic one-shot latch; start worker ...
#endif
```

- 非 `im.elf`：最多 3 个只读 syscall（open/read/close `/proc/self/comm`）后返回，
  不写任何文件、不调 pthread、不调 dlopen/libInfraFsys。默认构建里连这些函数的引用都
  **被编译掉**。
- 默认 `A7R3P_PRELOAD_ENABLE_WORKER=0`：gate-only 构建的构造函数在通过 comm 检查
  之后也直接返回；`build/persist-loader/a7r3_persist_preload_gate_only.so` 的
  `.dynsym` 只有空符号、无 `DT_NEEDED`、无 undefined import（测试 ELF 解析确认）。
- `-DA7R3P_PRELOAD_ENABLE_WORKER=1`：编译出 worker 骨架；`pthread_create` 是唯一
  weak undefined 符号，`a7r3p_device_attempt()` 在内置 stub 中返回 `-38 (ENOSYS)`。
  该产物也是 **compile-only**，不能接触 SD、FL4 或 dlopen。真正端口需要另行实现和评审。

### 5.2 WAIT 的取值依据与风险

- 设计选择：worker 构建里 `a7r3p_worker` 调用 `a7r3p_sleep_ms(A7R3P_PRELOAD_WAIT_MS)`
  （默认常量 `20000 ms`）；它对 `nanosleep` 的 `EINTR` 用内核返回的剩余时间继续等，
  其他错误则不调用设备端口；等完后再次确认 comm，再调用设备端口（stub 目前直接返回）。
  这只是“至少睡满一个写死常量”的启发式，**不是**“im 已精确稳定/就绪”的测量或保证；
  调度延迟、系统时钟调整/挂起等都会影响实际时间，20 s 也没有任何 A7R3A 实测依据。
- **依据很弱**：目前没有 A7R3A `im.elf` 启动到各插件库/`libdl`/`libInfraFsys` 可用
  的时间测量。已有事实只是主机侧注入脚本在 UI 起来后成功 dlopen；R3 的轮询等待
  是另一个平台/offset，不能当 timing 证据。
- 未来真实端口应做的更稳妥方案（**TODO，未在骨架实现**）：在固定下限（如 20 s）之后
  轮询 `/proc/self/maps`，确认 `/libInfraFsys.so`、`/libInfraMediaCommon.so`、
  `/libdl-2.11.2.so` 均已映射，且有界（例如最多再等 60 s），每 500 ms 检查一次。
  这只提高“库已加载”的概率，不证明 UI/线程状态安全。也可考虑选用户无操作的时段。
- 风险：太早 → 映射/全局构造尚未完成，dlopen/线程可能崩；太晚 → 用户已开始拍照/改设置，
  addon/FL4 与 UI 线程竞争；完全没有 UI/marker 反馈，用户不知道正在发生什么。
  固定等待对慢启动、不同 SD 卡、热/冷启动差异都不自适应。**在有人用备用机测过时间线之前
  不应启用 worker 构建，更不能写入相机。**
- `pthread_create` 由弱符号解析（R3 做法）。`sysroot/libpthread-2.11.2.so` 存在且
  `libdl` 的 `dlopen` 入口已知，但“preload DSO 在 im.elf 构造期能否成功调用
  libpthread 的 `pthread_create`”没有实机证据；解析失败/线程创建失败时骨架只是返回，
  no-op。真实端口要把失败作为 no-op 并记录（但不得写 flash）。

---

## 6. SD 目录与磁盘格式

### 6.1 目录（相机上 FAT，`A7R3EXT\PERSIST\`；主机用同名文件）

```
A7R3EXT\
  PERSIST\
    DISABLE            可选；存在即禁用（内容任意，0 字节也行）
    STATE.BIN          96 B 自校验状态（仅 loader 写；用户只能删除）
    SLOT_A.MF          160 B manifest A
    PLUGIN_A.SO        slot A addon（ELF32 ET_DYN EM_ARM）
    FL4_A.KO           slot A A7R3A FL4 ABI3（ELF32 ET_REL EM_ARM）
    SLOT_B.MF          B 槽，同上
    PLUGIN_B.SO
    FL4_B.KO
```

文件名全部大写 8.3 风格、扁平（不需要目录枚举/建子目录）；SD 上 `A7R3EXT` 目录已用于
`CONFIG.CFG`、`LUT\`，请只用新的 `PERSIST\` 子目录，不要覆盖它们。
`persist/persist_sd_layout.py install --sd <本机上的 SD PERSIST 目录>` 可离线生成；
它先写 payload、最后写 manifest（manifest 是提交标记），**不在相机上运行**。

### 6.2 `SLOT_x.MF`：固定 160 B、little-endian

| off | size | 字段 |
|---|---|---|
| 0 | 8 | magic `A7R3EXT\0` |
| 8 | 2 | `format_version` = 1 |
| 10 | 2 | `header_size` = 160 |
| 12 | 1 | `slot_id`：0=A，1=B |
| 13 | 1 | `loader_abi` = 1 |
| 14 | 1 | `fl4_abi_required` = 3 |
| 15 | 1 | `flags` = 0（必须 0） |
| 16 | 4 | `slot_seq`（≥1） |
| 20 | 4 | `plugin_size`（4096 ≤ N ≤ 3 MiB） |
| 24 | 4 | `fl4_size`（1024 ≤ N ≤ 256 KiB） |
| 28 | 4 | `flags2` = 0（必须 0） |
| 32 | 32 | `plugin_sha256` |
| 64 | 32 | `fl4_sha256` |
| 96 | 32 | reserved，必须全 0 |
| 128 | 32 | `manifest_sha256 = SHA-256(bytes[0:128])` |

校验（`a7r3p_manifest_parse`）：文件必须恰好 160 B；magic/版本/header_size/slot_id/
loader_abi/fl4_abi/flags/flags2/保留区/`slot_seq≥1`/两个 size 上下界/自 SHA-256 全部通过；
并且 MANIFEST 文件自身放在哪个槽必须与 `slot_id` 一致。
然后每个候选 payload 还要：文件长度**精确等于** manifest 中的 size（read 不静默截断）、
SHA-256 等于 manifest 字段、plugin 为 ELF32 LSB ET_DYN EM_ARM 且
`e_phoff + e_phnum*e_phentsize <= len`、`e_phnum` 在 1..64、`e_phentsize==32`、
`e_phoff>=52`；FL4 为 ELF32 LSB ET_REL EM_ARM，其 phdr（若有）满足同样边界，并包含
`vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 ` 的字节子串（子串搜索，不解析
`.modinfo` 节区）。这些只是 ELF **结构检查**，不是 ABI 验证。任何一项失败该候选无效。

### 6.3 `STATE.BIN`：固定 96 B、little-endian

| off | size | 字段 |
|---|---|---|
| 0 | 8 | magic `A7R3ST01` |
| 8 | 2 | `format_version` = 1 |
| 10 | 2 | `state_size` = 96 |
| 12 | 1 | state：1=`OK`，2=`TRYING`（0 不允许写） |
| 13 | 1 | `slot_id` 0/1 |
| 14 | 1 | `loader_abi` = 1 |
| 15 | 1 | reserved = 0 |
| 16 | 4 | `slot_seq`（≥1） |
| 20 | 12 | reserved，全 0 |
| 32 | 32 | `manifest_digest`（= 选中槽 manifest 的 128..160 自摘要） |
| 64 | 32 | `state_sha256 = SHA-256(bytes[0:64])` |

`STATE.BIN` 不存在 = clean；存在但任何校验不对 = 无效 → 拒绝；`TRYING` → 拒绝。
它不含任何 key/明文；只需要 `manifest_digest` 就能把状态绑定到确定的那一版 manifest。

### 6.4 写入安全感

`TRYING`/`OK` 各一次：`pf2_fopen(...,"w") → pf2_fwrite(完整 96 B) → pf2_fsync →
pf2_fclose`，然后**重新打开读 96 B 逐字节比较**。当前证据只有 `a7r3_config.c` 对
`CONFIG.CFG` 的写路径（实机验证写/冷启动读回）：PRFILE/FAT、`fs_type==0x10` 跳过、
`g_fsync` 后 fclose；它的 `write_file` 只检查写入字节数，不检查错误 rc 全部；本协议要求
设备端口检查所有返回值和回读。**没有 rename/原子替换**：fat 上等价没有验证；写到一半
掉电会留下无效/截断 STATE → 下次拒绝（这是故意 fail-closed）；但“fsync 后掉电仍保留”
这一持久性在本相机上未验证（见 §8、§14）。`open("w")` 清空旧状态的瞬间掉电也是无效状态，
仍然只会拒绝、不会错误加载。

---

## 7. A/B 槽选择、更新与回滚

“good 槽”定义：`STATE.BIN` 为 `OK`，且 `STATE.slot_id/slot_seq/manifest_digest`
与某个**当前仍通过 manifest 校验**的槽完全一致。规则（`persist_policy.c`）：

1. **先读 A、B 两个 manifest**（各 160 B，静态校验；不因另一个坏了写任何东西）。
2. 有 good 槽时：
   - 另一槽 manifest 有效且 `slot_seq` 更高 → 候选顺序 **[另一槽, good 槽]**；
   - 否则 → **[good 槽, 另一槽]**；另一槽只有在 good 槽的 **payload** 校验失败时才被尝试。
3. 无 good 槽（clean、STATE 不存在、或 STATE OK 但对应 manifest 已不存在/变了）时：
   所有 manifest 有效的槽按 `slot_seq` 降序；相同 seq 时 A 优先。
4. 按候选顺序读完整 payload 并做 §6 的全部校验；第一个全部通过的成为 selected。
   若新槽 payload 坏 → 继续尝试 good 槽；若最终没一个通过 →
   `NOOP_NO_VALID_SLOT`，不写 STATE，不改坏槽，不删任何东西。
5. 选中后写 `TRYING(selected...)` 并读回，再 FL4 → dlopen → grace → `health_check`
   → gate 重查 → `OK(selected...)`。只有 `grace_wait` 返回 0 且 `health_check` 返回 0
   才会写 OK；`OK` 语义见 §3 第 7 条（不是完整健康保证）。

更新流程（相机断电拔卡，在 PC 上操作 SD）：

1. 当前 good 槽（假设 A，seq=5）保持不动。
2. 在**另一个槽** B 写 payload，再写 manifest（`seq=6`）——`persist_sd_layout.py install`
   默认会检查“不要覆盖当前 good 槽”，除非显式 `--force`。
3. 插入 SD 冷启动：STATE=OK(A,5)，B valid 且 seq 更大 → 先校验 B → TRYING(B,6) →
   FL4 → plugin → grace 30 s → OK(B,6)。以后每次冷启动继续加载 B（RAM 插件每次重装）。
4. 如果 B payload 校验失败（半写/坏哈希）：按 §7 规则回退 A，并写出 OK(A,5)；**good 不清、
   不降级删除**；B 文件保持原样。
5. 如果 B 在加载/grace 中崩溃/失败：STATE 留在 TRYING(B,6)；下次启动直接拒绝，**不**
   自动回退到 A、不重试。恢复见 §10。
6. 回滚 = 写一个 seq 更高的旧内容到另一槽（“新序号装旧版本”）或走 §10 的手动清理。
   相同 seq 不会让新槽抢走 good；seq 更低的槽也不会被优先。没有自动“上一版好槽”回滚，
   因为 `TRYING` 时必须无条件拒绝以降低再次自动重试的风险（不是完整防循环保证）。

---

## 8. 崩溃循环断路器的有限作用与残余风险

**先说结论**：下面的机制只覆盖“已经成功写下持久 TRYING 之后、在 FL4/dlopen/grace
30 s/health 检查内失败”的这一类循环。它 **不是** 完整的“防循环/安全”保证，也挡不住
loader 早期崩溃、TRYING 写入没有真正持久化、OK 之后的延迟/异步故障；这些限制在 §8.3
显式列出，不能从本原型的测试通过推断上机安全。

### 8.1 机制

- 在任何风险动作（FL4 `init_module`、plugin `dlopen`）**之前**，在 SD 上写
  `STATE=TRYING(选中 slot, seq, digest)`，fsync、关闭、重新打开回读 96 B 精确相等。
  写或回读失败 → 根本不加载。
- FL4 加载成功 → 再校验 gate → dlopen 插件。任何一步非 0 或 gate 变化 → 不继续、
  不再尝试；STATE 已经是 TRYING。
- 同步 `load_fl4` / `dlopen` 都返回 0 之后不是立刻写 OK：先 `grace_wait(grace_ms)`
  必须完整等满（默认 30,000 ms，返回 0），再显式 `health_check()` 返回 0，再重新检查
  gate，才写 OK 并回读。`grace_wait` 返回非 0（`FAIL_GRACE`）或 `health_check` 返回
  非 0（`FAIL_HEALTH`）都不写 OK，STATE 留 TRYING。
- 下次启动：`STATE=TRYING` 或 STATE 无效 → **直接 REFUSE_STATE_TRYING/INVALID**：
  不读/不校验槽（实际代码：TRYING 检查在 VALIDATE 之前）、不写 STATE、不调 FL4/dlopen、
  不 fallback；仅调用可选的易失事件日志。
- 每个 im.elf 进程的入口用 `__atomic_exchange_n` 认领 `attempt_started`，最多一个调用
  进入（并发/串行都是）；其余/后续调用直接 `NOOP_ALREADY_ATTEMPTED`，失败后也不复位。
  **新进程没有这个内存 latch**：跨启动只能靠 SD 的 STATE.BIN 与“单个 im.elf/worker”
  的运行时假设。grace 结束后写 OK 失败也留 TRYING。
- 恢复只能由用户离线动作完成：加 `DISABLE`、删除/修复坏槽、删除 `STATE.BIN`。
  loader 自己永远不删 STATE、不把 TRYING 改回 OK、不清 good。

### 8.2 它在“TRYING 已持久 + loader 自身没有先崩”的前提下能挡住的失败

- 坏/不兼容插件在 `init_module` / dlopen / grace 30 s 内崩溃：下一 boot TRYING → 拒绝；
  在 TRYING 确实留在 SD 上的前提下，之后每次 boot 都拒绝，直到用户修卡；这个路径不会
  “每 boot 自动再试”。（不适用于 loader 自身早期崩溃或 TRYING 丢写，见 §8.3。）
- 同样适用于 FL4 init 失败、dlopen 返回 NULL、dlopen 后 30 s 内掉电：下一 boot 拒绝。
- `init_module`/dlopen 返回错误而非崩溃：STATE 仍 TRYING，下一 boot 拒绝；同 boot 不重试。
- 写完 TRYING 后掉电导致 STATE 截断/半写：解析失败 → 拒绝。
- 写完 OK 自身掉电导致 STATE 无效：拒绝（偏保守，但不会盲加载）。
- 反复成功后又换坏版本：只有在“上一 boot 已经写 OK”的前提下，下一 boot 才允许再尝试
  一次（这是必须有行为，因为 RAM 插件已随冷启动消失）；如果这次尝试 bad → TRYING →
  再下一 boot 拒绝。即在这个路径里 **OK 之后的崩溃最多再多一次尝试**；它不覆盖
  loader 自身早期崩溃/持久化丢写造成的循环。
- 带 DISABLE 标记：no-op，不写状态；拔掉 SD：无 SD → no-op。

### 8.3 它挡不住/未证的残留风险（必须如实告知）

1. **loader 自身在写 TRYING 之前就崩**（例如 constructor 的 pthread/FSys 访问、某个库
   尚未加载，或坏的 manifest 解析导致 DSO 崩溃）：每 boot 都会重复，因为 SD 状态从未
   变成 TRYING。`ld.so.preload` 进的是**每个动态进程**，如果 DSO 在别的进程也崩，
   可能先失去 busybox/usb shell 的救援路径。唯一缓解是：loader 极小、非 im 只读
   comm 就返回、写 TRYING 前的路径只做只读有界校验；但这不是形式化保证。**SD 旁路
   对“constructor 自己就崩”的坏 loader 无效**（拔 SD 只能跳过 SD 加载）。
2. **fsync 持久性未证**：回读只证明当前内核页缓存/驱动缓存里的内容，不证明掉电后仍在。
   若 SD 驱动/卡在掉电时丢了 TRYING 写入，下一 boot 会看到旧 OK 或 clean 而重试，
   理论上可能循环。必须在设备上验证该 Fsys 的 write+fsync+掉电语义。
3. **OK 只是有限语义，不覆盖延迟/异步故障**：写完 OK 之后（>30 s）崩，下一 boot 仍会
   允许一次尝试（然后如果 30 s 内再崩就 TRYING → 拒绝）。所以一个有延迟的致命 bug
   最多两次，不是零次；grace 时间本身是启发式；`health_check()` 只检查端口当时实现的
   那一点东西，不能证明插件/相机完整健康、不会异步失败或挂起。`OK` 不是健康认证。
4. **TRYING 期间无法取消**：一旦进入 TRYING，用户改回好版本并不会被自动接受；必须走
   §10 的清理，否则一直拒绝。
5. **不是完整防循环或安全边界**：manifest 无签名；能写 SD 的人可写任意 plugin。这里只
   降低§8.2 所列有限失败下的自动重试风险，不防恶意 SD，也不保证所有崩溃情形。
6. **只覆盖 im.elf**：非 im 进程不做任何加载，但 preload loader 的 constructor 本身
   仍会被载入每个动态进程；其正确性是前提，不是本原型验证的结论。

---

## 9. FL4 自加载与加载顺序（设计；**未实现**）

当前 addon 没有 SD→FL4→`init_module` 路径；主机 `host/r3a_inject.py --kmod` 才加载 FL4。
在纯 RAM 的固化目标里，FL4 也必须由 loader 从 SD 自动加载（不写 flash）。设计如下，
仅接口/伪代码；`persist/preload` 里没有这些代码，真实端口 TODO。

```
gate_clear?  (DISABLE absent, manifest unchanged)
if (!gate_clear) return REFUSE_GATE_CHANGED;

/* FL4 image is the RAM buffer already checked by policy: ELF32 ARM ET_REL
   structure/phdr bounds, manifest fl4_abi_required=3 tag, vermagic substring,
   SHA-256. These are structural checks, NOT ABI validation.
   Do NOT load from the SD path or /tmp. */
long rc = syscall(128 /* __NR_init_module on ARM EABI */, fl4_ptr, fl4_len, 0);
if (rc != 0) return FAIL_FL4;          /* never dlopen after failed FL4 */
long abi = syscall(4 /* __NR_write */, 0x7E5F, 0, 0);
if (abi != 3) return FAIL_FL4;          /* wrong ABI/unknown module: leave TRYING */
long st = syscall(4, 0x7E59, 0, 0);
if (st != 0) return FAIL_FL4;           /* STAT sanity */

gate_clear?  (again)
if (!gate_clear) return REFUSE_GATE_CHANGED;

/* stage verified plugin in /tmp_bt only after verifying tmpfs in /proc/mounts */
if (!tmp_bt_is_verified_tmpfs()) return FAIL_DLOPEN;
write("/tmp_bt/a7r3_persist_addon.so", plugin_bytes, plugin_size);
fsync, close; reopen; read back and memcmp against the same verified bytes;
if (!tmpfs_readback_equal) return FAIL_DLOPEN;

void *h = dlopen_at(libdl_base + 0xBB1)("/tmp_bt/a7r3_persist_addon.so", RTLD_NOW /*2*/);
if (!h) return FAIL_DLOPEN;
if (grace_wait(30000) != 0) return FAIL_GRACE;   /* must really wait >= ms */
if (health_check() != 0) return FAIL_HEALTH;     /* port-specific explicit check */
gate_clear?                                      /* else REFUSE_GATE_CHANGED */
write_state_OK_and_readback();                   /* by policy core; see §4 */
```

依据与注意：

- A7R3A 内核是 `3.0.27_nl-rt106+`，ARM EABI `init_module` 号为 128；该内核没有
  `finit_module`（3.8+）。模块本身（`kmod/fl4/fl4_meta.S`）写死了
  `vermagic=3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 `，且 `__this_module`
  的 exit 槽为 0（设计为不能/不应 rmmod；与 AGENTS“never rmmod a7r3_fl4.ko”一致）。
- 现有已验证流程是主机侧上传 FL4 到 `/tmp_bt` 后 `insmod` 再由主机 dlopen addon；
  **没有** im.elf 进程内直接 `init_module` 的证据。需要确认：im.elf 是否有
  CAP_SYS_MODULE/root 权限、调用时的锁/RT 线程上下文是否允许 `stop_machine`、
  装载耗时是否会卡 UI、模块 init 的 `kallsyms_lookup_name`/补丁流程是否正常。
  任何一点失败最坏是相机死机/重启，只能备用机 + 可恢复（拔电池重来）验证。
- FL4 `init_module` 返回非 0 时：按其源码它会尝试回滚已 patch 的站点；loader 不
  `rmmod`、不试图自己写回 camera 代码、**不继续 dlopen**。返回 0 但 ABI 探针不对：
  同样拒绝 dlopen，STATE 留 TRYING；下次 boot 拒绝；FL4 仍驻留 RAM 直到冷启动。
- 加载顺序硬约束：FL4 必须先于 addon（否则 LUT_READY=0 且不重试，见 AGENTS）。
- addon staging：`RTLD_NOW=2`、`libdl_base+0xBB1`；插件文件必须从**已校验的 RAM 字节**
  写到 `/tmp_bt`（tmpfs 已确认）再回读；不把 SD 路径直接给 dlopen（VFS 上 SD 没有普通
  POSIX 路径）；也不写 `/tmp/a7r3_plugin.so`（`/tmp` 是 nflasha10）。`dlclose` 不调用。
- 超时：`init_module`、`dlopen` 是同步调用，**没有安全可用的抢占/超时**；看门狗线程
  也无法撤销已经打到内核的补丁。本设计只对等待/读取有界，并用“一次尝试 + TRYING”
  防止重复；这不是硬实时超时保证。设备端口 TODO。
- 日志：只有确认 `/tmp_bt` 为 tmpfs 后才可写 `/tmp_bt/a7r3_persist.log`（或复用/新文件）；
  否则丢弃事件，不写任何文件。SD 上不设 `STATUS.LOG`，减少需要证明的写路径。

---

## 10. 旁路、卸载、更新与恢复（用户操作，全部离线改 SD）

### 10.1 禁用 / 卸载

- **临时禁用（推荐）**：相机断电，把 SD 插到 PC，在 `A7R3EXT\PERSIST\` 建一个名为
  `DISABLE` 的文件（内容任意，0 字节或数 MB 均可）。插入 SD 开机：
  `path_exists(DISABLE)` 只看存在 → `NOOP_DISABLED`，不读 STATE、不读槽、不写任何东西。
  想恢复：删除 `DISABLE`。
  也可以直接拔掉 SD 开机：读不到 SD → no-op。
- **卸载功能**：删除 `PLUGIN_*.SO` / `FL4_*.KO` / `SLOT_*.MF`，或整个 `PERSIST\` 目录。
  只删一边槽的 payload 会让该槽校验无效，另一槽若 valid 仍可能加载；要完全不让它加载，
  用 `DISABLE` 或把两个槽都清掉。删除当前 good 槽后，若另一槽有效，下一 boot 可能按
  §7 选它（hash/ELF 都过才会），所以别把“删一个文件”当唯一保险。
- 相机上已经运行的 addon/FL4 不会被卸载（loader 不 dlclose、不 rmmod）；需要冷启动
  （拔电池约 10 s）清 RAM；普通开关机可能保留 RAM。
- 这不会移除将来写到相机 `/etc` 的 preload 入口本身（本轮根本没写）；要彻底去除
  持久入口是另一个需要明确授权、备份/恢复通道的话题。

### 10.2 正常更新（A/B）

见 §7。PC 上推荐用：

```
python -B persist/persist_sd_layout.py show --sd <SD 的 A7R3EXT\PERSIST>
python -B persist/persist_sd_layout.py install --sd <同目录> --slot B --seq 6 \
    --plugin build/addon_lut.so --fl4 build/a7r3_fl4_r3a.ko
```

（P1 保护：`install` / `write_slot()` **默认拒绝覆盖任何已存在文件的槽**——不论 STATE
是 OK 还是 TRYING、也不论该槽是否仍有效——除非显式 `--force`；`--force` 只解除覆盖
保护。**新的 `slot_seq` 必须严格大于所有现存有效 manifest 与可解析 STATE 的最大 seq，
`--force` 也不能绕过**，否则拒绝且不写任何文件。manifest 最后写。违反时 `install`
返回非 0，slot/STATE 字节不变。）
之后冷启动；失败请按 10.3 恢复，不要反复冷启动同一个坏版本。

### 10.3 从 `TRYING` / 拒绝中恢复

`REFUSE_STATE_TRYING` 是粘性：拔插 SD 或再次冷启动都不会解除，必须离线修卡。
建议步骤：

1. 相机断电，拔 SD。
2. PC 上在 `PERSIST\` 放 `DISABLE`（保险；若 loader 正常走到禁用检查则 no-op，但挡不住
   loader 自身在检查前崩溃）。
3. 删除刚试的坏槽三个文件（`SLOT_B.MF`、`PLUGIN_B.SO`、`FL4_B.KO`），或把它们替换成
   已验证的旧版本/新 seq 版本。
4. 使用有保护的 `python -B persist/persist_sd_layout.py recover --sd <dir>`（P1 后不是
   裸删除）：
   - STATE 为 **OK** → 默认拒绝（会丢失 good 记录），除非显式 `--force`；
   - STATE **无效** → 默认拒绝（不知道旧 good 是什么），除非 `--force`；
   - STATE **TRYING** 且同一 slot/seq/digest 仍通过完整校验并是 clean-boot 最高 seq
     胜者 → 默认拒绝（删 state 会再次选中同一坏版本）；
   - 只有坏槽已被移除/修好（TRYING 版本不再胜出）、或用户显式 `--force` 才删除。
   loader 自己从不删除/重写 STATE。
5. 删除 `DISABLE`（如果希望重新自动加载）。
6. 插卡冷启动。clean + 剩余 good 槽 → 重新走一次完整验证/TRYING/grace/OK。

注意顺序：若坏槽文件还在却只删 `STATE.BIN`，clean 会选择最高 seq 的坏槽再次 crash。
所以必须先修/移除坏槽，`recover` 的安全检查就是在挡这个；不要绕过检查。若把
`STATE.BIN` 改坏/写垃圾，仍然是拒绝、不会加载——用户不要手写 STATE。

---

## 11. 安全阀清单（与实现对应）

| 要求 | 实现位置 / 行为 |
|---|---|
| 非 im.elf 立即返回 | `persist/preload/a7r3_persist_preload.c` ctor 第一句（严格 comm）；编译产物 gate-only 无 import |
| 固定缓冲、无 malloc/libc | 核心：静态数组 + 自写 SHA-256；骨架：仅 stdint/stddef 类型、内联 svc、`-nostdlib -ffreestanding -fno-builtin` |
| 先查 SD DISABLE/marker | `port->path_exists(DISABLE)`（只看存在，与内容长度无关）在 READ_STATE 之前；之后在 FL4 前、DLOPEN 前、OK 前重查 `a7r3p_gate_clear` |
| 先过设备门 | 核心在任何 read/write/path_exists **之前**调用 `port->drive_is_allowed()`；失败 `NOOP_DRIVE_DENIED`。`a7r3p_drive_allowed()`：名字 `/dev/mmc`+仅 ASCII 字母数字（拒 nflash/路径穿越/点/分隔符），fs_type 只允许编译期确认的 FAT 值（当前未确认→默认全拒，TNTFS 0x10 拒）；本原型没有任何块设备代码 |
| 不覆盖 foreign code | 无任何 hook/vtable 写；不 dlclose/rmmod；加载器不 patch 现有库 |
| 只有一个 attempt | `__atomic_exchange_n(&boot->attempt_started,1)` 在入口原子认领、不复位；并发/后续调用都 `NOOP_ALREADY_ATTEMPTED`（即使首次 no-op 也消耗；新进程靠 SD STATE + 单 worker 假设） |
| 长度 | manifest/state 精确长度；plugin/FL4 manifest 声明长度必须与实读相等且在 cap 内；cap 反超报错不截断 |
| 版本 | manifest `format_version=1`、`loader_abi=1`、`fl4_abi_required=3`；state 版本/ABI；`slot_id` 与文件名一致 |
| SHA-256 | 纯 C SHA-256；manifest 自摘要 + payload 摘要；state 自摘要；host 测试用 hashlib 独立对照 |
| ELF/架构（仅结构检查） | plugin ELF32 LSB ET_DYN EM_ARM，phdr 表 `e_phoff+e_phnum*e_phentsize<=len`、`e_phnum` 1..64、`e_phentsize==32`；FL4 ELF32 LSB ET_REL EM_ARM + 同边界 + vermagic 字节子串（不解析 `.modinfo`）；**不是 ABI 验证** |
| A/B 两槽 + good 优先 | 两侧 manifest 都读；payload 候选按 good/seq；验证失败不写状态、不清 good；只有校验通过的槽才可被加载 |
| 断路器（有限） | TRYING 先写+回读；`grace_wait` 返回 int，等满（默认 30 s，`EINTR` 补剩余）后还要显式 `health_check()` 返回 0 才写 OK；TRYING/无效 → 拒绝；不自动回退、不重试、不改写；挡不住早期崩溃/丢写/OK 后异步故障 |
| 离线工具保护 | `write_slot`/`install` 默认不覆盖任何已存在槽，除非 force；seq 必须严格递增（force 也不绕过）；`recover` 拒绝在 OK/无效/同版本 TRYING 会重装时删 STATE（需 force 或先修槽） |
| 超时/一次 | 对端口读取/写入由 cap 与调用方有界；无阻塞调用硬超时（明确 TODO/风险） |
| 日志位置 | 核心只调可选 `event` 回调（内存）；设备端口只能在验证过的 `/tmp_bt` tmpfs 写；绝不 `/tmp`、`/etc`、`nflasha*` |

---

## 12. 本轮实际实现的代码 vs 仍未实现（TODO）

### 已实现（可离线运行/编译）

| 文件 | 内容 |
|---|---|
| `persist/sha256.h/.c` | 纯 C SHA-256（无 libc/malloc）；主机 hash 向量与 `hashlib` 对照通过 |
| `persist/persist_format.h/.c` | manifest/state 编解码与严格校验；plugin/FL4 ELF 头+phdr 表边界检查 + vermagic 字节子串（**不**称 ABI 验证）；`a7r3p_device_name_allowed()` 严格名字白名单；`a7r3p_drive_allowed()` 名字 + 正面确认 FAT fs_type 白名单（FAT 值未确认 → 默认全部拒绝，TNTFS 0x10 拒）；槽文件名 |
| `persist/persist_policy.h/.c` | 主机状态机：入口原子认领→`drive_is_allowed` →（path_exists）DISABLE → STATE → A/B 验证 → good 选择 → TRYING 写+回读 → gate 重查 → FL4 → DLOPEN → int `grace_wait` → int `health_check` → gate 重查 → OK；所有结果码；OK 语义限定为“同步成功+等满 grace+显式 health 通过” |
| `persist/host/persist_sim.c` | 主机模拟器：目录假 SD，磁盘文件 + fsync 读写；假 `load_fl4`/`dlopen`；真实单调时钟等待（`--grace-ms`，默认 30000）；可注入 `--fl4-fail`/`--dlopen-fail`/`--health-fail`/`--grace-fail`/`--drive-denied`/`--drive-name/--drive-fs`/`--crash-before-ok`/`--crash-in-fl4`/`--disable-during-grace`；`--twice`；`--race`（两线程同一 boot）；`--gate`；`--sha256` |
| `persist/preload/a7r3_persist_preload.c` | freestanding ARM 门禁骨架：严格 comm 检查、直接 syscall、无 libc；默认 gate-only；可选 worker 骨架（固定等待，`EINTR` 用内核剩余时间补足；`pthread_create` 弱符号 + ENOSYS stub；**不接触 SD/dlopen/init_module**） |
| `persist/persist_sd_layout.py` | 离线 SD 布局构造/解码/CLI（install/disable/enable/recover/show）；不访问相机/块设备；先 payload 后 manifest；P1 保护：不覆盖已存在槽（除非 force）、seq 严格递增（force 也不绕过）、recover 有安全检查（OK/无效/同版本 TRYING 默认拒绝） |
| `tests/test_persist_loader.py` | 60 个离线测试：原有场景 + 真实短 grace 计时、health/grace 失败不写 OK、并发单进入、长 DISABLE、drive gate 接入（nflash/穿越/TNTFS/FAT 未确认）、ELF phdr 越界、安装/recover 保护/seq 递增等；Zig 时可做 preload 产物 ELF 导入检查 |
| `docs/A7R3A-AUTOLOADER-DESIGN.md` | 本文 |

### 仍未实现（不能声称是产品功能）

- **A7R3A 设备端口**：`a7r3p_port` 的真实实现（libInfraFsys GOT/base 解析、
  `get_drv`/mutex/unlock/ctx、逐字段可读性边界检查、读 SD 文件、PF2 写+fsync+回读、
  tmpfs 验证、错误映射）——完全没有写。所有偏移是继承事实，未由本原型重新验证。
- **FAT fs_type 正面数值**：当前代码/文档只命名 `0x10 = TNTFS`；PRFILE/FAT 的数值未确认。
  `a7r3p_drive_allowed()` 因此用哨兵 `A7R3P_FS_TYPE_CONFIRMED_FAT=0xFFFFFFFF`，对任何
  8-bit fs_type 都返回拒绝（fail closed），`drive_is_allowed()` 的设备端口实现也
  必须先确认该值再启用。主机模拟器的“默认允许”是显式的测试替身，不代表设备值。
- **真实 SD `STATE.BIN` 写入路径**：只由 `a7r3_config.c` 的 CONFIG.CFG 写路径类推出设计；
  在 `A7R3EXT\PERSIST\*` 上未实机写/读。TNTFS 被排除。
- **preload 的 WAIT/就绪检测细节**：固定 `20000 ms` 是未测启发式；`/proc/self/maps`
  轮询、库就绪判断、把 event 日志写入经验证的 tmpfs 都未实现。worker 骨架只是
  stub `-38`，不可用来加载。
- **FL4 自加载**：`init_module(128)`、ABI 3 探针 `write(0x7E5F)`、权限/线程上下文、
  失败后的 RAM 残留处理都未实现（§9 伪代码）；`a7r3p_device_attempt` 目前直接返回 ENOSYS。
- **plugin staging + dlopen**：验证 tmpfs、写临时文件/回读、`libdl base + 0xBB1` 调用、
  构造/析构和加载时序全部 TODO。
- **超时/取消/看门狗**：对阻塞的 init_module/dlopen 没有；`health_check` 是同步的一次
  回调，不能发现之后的异步失败或挂起；只保证同一 boot 对象最多一个进入到达原子认领
  （新进程没有这个内存 latch）。
- **上机安装/恢复工具**：没有写 `/etc`、`/etc/ld.so.preload`、nflasha10 的内容；
  没有恢复写入器；本轮不触碰这些。也没有把 `persist/` 接入 build.ps1/addon 构建。
- **签名/防篡改**：只解决损坏，不解决恶意 SD。
- **在真实相机上验证任何时间、内存、线程、文件系统或 ABI 行为**：零次连接/上传/执行。

---

## 13. 离线验证与复现（本轮实际结果）

- 新增测试（P1 修订后）：`python -B -m unittest tests.test_persist_loader -v` →
  `Ran 60 tests ... OK`。
- 全仓：`python -B -m unittest discover -s tests -p 'test_*.py' -q` →
  `Ran 413 tests ... OK`（不含连接相机；全部是既有离线套件 + 新测试）。
- 另外手工用**当前真实的** `build/addon_lut.so`（1,987,060 B）和
  `build/a7r3_fl4_r3a.ko`（34,620 B）经 `persist_sd_layout.py install` 生成假 SD，
  主机模拟器对它们完成 manifest/长度/SHA-256/ELF/vermagic 校验并模拟 FL4→dlopen→OK
  （只调用主机回调，不执行 ARM 代码；`--twice` 的第二次返回 `NOOP_ALREADY_ATTEMPTED`）。
  这证明格式检查接受现有真实字节，**不**证明 loader 能在相机上加载它们。
- 主机模拟器（Zig 0.17.1 本机 uv cache 的 `zig.exe`）：
  `build\persist-loader\host\persist_sim.exe`，237,056 B，SHA-256
  `81f92c0bc64e43af335845d19ab360329bb930785ef316ab8b39236706a236d2`
  （每轮测试会按源码重建；大小/hash 可能因 Zig 版本/缓存略变）。
  编译命令等价于：`zig cc -std=c11 -O2 -Wall -Wextra -Werror -I persist
  persist/host/persist_sim.c persist/persist_policy.c persist/persist_format.c
  persist/sha256.c -o build/persist-loader/host/persist_sim.exe`（Windows 上目标
  `x86_64-windows-gnu`）。
- freestanding ARM 骨架两种构建（**只编译，不运行**）用
  `zig cc -target arm-linux-gnueabi -mcpu=cortex_a9 -mfloat-abi=soft -shared -fPIC
  -nostdlib -ffreestanding -fno-builtin -fno-stack-protector
  -fno-asynchronous-unwind-tables -fno-unwind-tables -fvisibility=hidden -O2`：
  - `build/persist-loader/a7r3_persist_preload_gate_only.so`：4,932 B，SHA-256
    `4982ea31a7cdc94ed29a6dd3589c689535693370a7f080d1baa5fc6e9894c0e8`。
  - `build/persist-loader/a7r3_persist_preload_worker_skeleton.so`：6,536 B，SHA-256
    `e792810a0ed1b1f44185ced947a372c415102ff039080d556e67c6dbfd584e73`。
  - 注意：本机 Zig 0.17.1 对 `-march=armv7-a`/`-mcpu=cortex-a9` 报 unknown CPU；
    接受的写法是 `-mcpu=cortex_a9`，并加 `-mfloat-abi=soft`。这与 A7R3A 的
    ARMv7-A soft-float ABI 目标一致（无 FP 代码），不是新的设备事实。
  - ELF 静态检查（测试中真实解析 ELF32 section）：
    * gate-only `.dynsym` 只有 null 符号（undefined imports = 0）、`DT_NEEDED` = 0；
      二进制中没有 `/dev/`、`pthread_create`、`dlopen`、`init_module`、`/tmp`、`/etc`、
      `STATE.BIN`、`A7R3EXT` 等字节；只含 `/proc/self/comm`。
    * worker 骨架的 undefined imports 恰好是 `["pthread_create"]`（weak），
      `DT_NEEDED` = 0，仍没有 SD/dlopen/init_module 路径。
  - 反汇编观察（`-S` 到 `build/persist-loader/preload_gate_only.s`）：gate-only 的
    `a7r3p_preload_ctor` 被优化为直接尾跳 `a7r3p_comm_is_im`；后者只执行
    open/read/close `/proc/self/comm` 的 svc。**没有任何高风险调用。**
    这是静态证据，不是行为证据；没在 ARM 上执行。
- 新测试覆盖的关键场景（对应文件内方法名；P1 新增项见下一条）：
  `test_clean_boot_valid_slot_loads_once_then_ok`、`test_no_attempt_twice_in_same_boot`、
  `test_next_fresh_boot_reloads_same_slot_once`、`test_disabled_is_full_noop_even_with_valid_slot_and_ok_state`、
  `test_no_sd_is_noop_and_writes_nothing`、`test_missing_marker_manifest_is_noop_without_state_write`、
  `test_truncated_manifest_is_rejected`、`test_manifest_self_digest_flip_is_rejected`、
  `test_bad_plugin_hash_is_rejected`、`test_bad_fl4_hash_is_rejected`、
  `test_crash_before_ok_leaves_trying_and_next_boot_refuses`、
  `test_crash_during_fl4_leaves_trying_and_never_dlopens`、
  `test_fl4_failure_blocks_dlopen_and_locks_next_boot`、
  `test_dlopen_failure_locks_next_boot_and_no_second_attempt_same_boot`、
  `test_trying_refuses_even_when_an_older_ok_slot_is_present`、
  `test_corrupt_state_refuses_without_loading_or_writing`、
  `test_disable_added_during_grace_prevents_ok`、
  `test_good_ok_then_next_new_version_loads`、
  `test_validation_failure_of_new_slot_keeps_loading_good_slot`、
  `test_drive_name_whitelist_is_strict`、
  `test_drive_gate_fs_type_is_positive_whitelist_fail_closed`、
  `test_sha256_matches_hashlib`、`test_gate_only_has_no_imports_needed_or_external_calls`、
  `test_worker_skeleton_only_weak_import_is_pthread_create`。
- P1 新增测试（部分）：`test_health_failure_after_grace_does_not_write_ok`、
  `test_grace_wait_failure_does_not_run_health_or_write_ok`、
  `test_grace_wait_is_real_and_ok_comes_only_after_it`（`--grace-ms 60`，断言
  `GRACE_END_US-GRACE_START_US>=60000` 且 wall>=60 ms）、`test_default_grace_remains_30000`、
  `test_concurrent_calls_admit_exactly_one`（`--race` 两线程）、
  `test_entry_claim_consumed_even_by_a_noop_call`、`test_long_disable_marker_is_noop_regardless_of_length`、
  `test_long_disable_marker_keeps_existing_state_untouched`、
  `test_policy_calls_drive_gate_before_any_read_and_denies`、
  `test_elf_program_header_table_bounds_are_enforced`、`test_fl4_program_header_bounds_are_enforced`、
  `test_write_slot_refuses_overwrite_until_force`、
  `test_write_slot_rejects_non_increasing_seq_without_partial_files`、
  `test_install_cli_protects_good_slot_even_under_trying_state`、
  `test_install_cli_rejects_non_increasing_seq_for_new_slot`、
  `test_recover_refuses_ok_state_without_force`、`test_recover_refuses_to_rearm_same_trying_version`、
  `test_recover_invalid_state_requires_force`、
  `test_user_recovery_refuses_to_rearm_trying_slot_then_recovers`。
- 说明：主机 harness 用磁盘目录模拟 SD；其 `write_file` 使用 flush+fsync（Windows
  `_commit`）后返回，因此 `--crash-before-ok`（在 grace 中 `_exit(97)`）和
  `--crash-in-fl4`（在 load_fl4 回调里 `_exit(96)`）能真实测试“TRYING 已持久、OK 没写”
  的状态转移。这是主机文件系统上的持久性，不是相机 SD/Fsys 的持久性。

---

## 14. 上机前必须解决的未验证风险（按优先级）

1. **持久入口机制本身**：A7R3A `ld.so` 是否读取 `/etc/ld.so.preload`、写 nflasha10
   （`/etc`/preload 文件）的恢复通道、冷启动是否生效——本轮零验证、零写入。真正固化
   需要单独明确授权、已验证备份恢复；本文不授权也不尝试。
2. **loader DSO 的构造期安全**：在每个动态进程（busybox/shell 等）中只读 comm 就返回的
   行为需实机逐进程验证；弱 `pthread_create` 解析、线程创建时机、优先级/锁与 `im.elf`
   UI 线程共存、DSO 的 TLS/重定位/init_array 顺序——全部未测。任何“先写 TRYING 前”崩溃
   都绕过断路器（§8.3）。
3. **WAIT 时序**：20 s 固定等待没有任何测量依据；库是否已映射、UI 是否已稳定未证。
   计划中的 `/proc/self/maps` 轮询也未实现。上机前先测时间线，考虑更保守的时机/可选
   手动窗口；不要直接启用 worker 构建。
4. **Fsys SD 读写端口**：6 个 Fsys 偏移、lock/unlock 规则、`get_mutex<0` 的未解决持锁
   语义、drive mask 0/0x3、PRFILE/FAT 路径、`/tmp_bt` 是否在 constructor 时已挂载/是否
   tmpfs、硬编码路径/8.3 名是否可被 fopen、`pf2_fwrite` 返回/短写/fsync/重开读取语义、
   TNTFS 不支持——未写未测。**不要把这些 offset 直接当常量搬到设备上。**
5. **掉电持久性**：sd 写入/fsync 在突然断电/拔卡下是否保留 TRYING/OK 未验证；若 TRYING
   丢失，坏插件会循环。需要专用测试设计（不能拿主相机冒险）。
6. **FL4 自加载**：`init_module` 从 im.elf 内调用的权限、锁/RT 上下文、耗时与 `stop_machine`
   风险、模块已加载（软重启）时重试失败、ABI 探针 `write(0x7E5F)` 是否在装载后立即可用、
   失败后 FL4 驻留 RAM 的处理。全部未验证；**FL4 失败后不 dlopen** 是设计，不是实机结果。
7. **dlopen 路径与线程**：`/tmp_bt` 写插件/回读/`libdl base+0xBB1` 调用在 im.elf 中、
   在 UI 运行期间从后台 worker 调用是否安全未验证；addon 构造/析构与 gate 时序未验证。
   R3 能从线程 dlopen 不等于 A7R3A 能。
8. **资源/超时**：3.25 MiB 静态 BSS 在每个 preload 进程中是否可接受（即使不 touch）；
   阻塞调用没有硬超时；无取消/看门狗；30 s grace 是固定值，没有依据说对所有 addon 足够。
9. **回滚/更新语义**：本设计没有自动回滚 good；失败后恢复依赖用户手工删 STATE/坏槽。
   P1 后离线工具已有保护：`install`/`write_slot` 拒绝覆盖任何已有槽（除非 `--force`），
   seq 必须严格递增（`--force` 也不绕过）；`recover` 对 OK/无效/同版本 TRYING 会重装时
   默认拒绝，需先修槽或显式 `--force`。这些是离线 PC 工具的保护，不是设备端护栏；
   用户仍应把 §10 当操作手册，**不要用 `--force` 绕过自己不懂的检查**。
10. **签名/安全**：无签名，不防恶意 SD；manifest 自摘要不是认证。
11. **FAT fs_type 未确认**：当前只确认 `0x10=TNTFS`；PRFILE/FAT 的正面数值未找到。
    `a7r3p_drive_allowed()` 默认对全部 8-bit fs_type 拒绝（fail closed）。设备端口
    必须先在真实 FAT 卡上确认该值，再填 `A7R3P_FS_TYPE_CONFIRMED_FAT`；在那之前
    “允许 mmc 卡”只是主机 sim 的测试替身，不能带到相机。
12. **grace/health 仍非完整健康**：`grace_wait` 返回 0 只证明端口等满了配置时长，
    `health_check` 只是端口当时实现的同步检查；它们不防异步失败、挂起或 >grace 的延迟
    崩溃。阻塞的 `init_module`/`dlopen` 仍无硬超时；不要把 `OK` 当健康认证。

**结论：以上未解决之前，`persist/` 只能作为离线评审和主机测试原型；不能声称“已经能
全自动开机加载”，也不能把任何字节写入相机持久区。**
