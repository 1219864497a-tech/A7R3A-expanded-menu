# persist/ — A7R3A 全自动开机加载的**离线原型**

状态：**主机可测试原型 + freestanding 编译骨架；没有连接相机、没有上传、没有写
Flash//etc、没有在 ARM 上执行任何东西；不是可上机产品。**

设计与风险全文见 [`docs/A7R3A-AUTOLOADER-DESIGN.md`](../docs/A7R3A-AUTOLOADER-DESIGN.md)。
P1 修订后要点：`OK` 仅表示同步加载返回成功 + `grace_wait` 真实等满（默认 30 s，返回
int，EINTR 补剩余）+ 显式 `health_check()` 返回 0；**不是完整健康保证**。断路器仍挡不住
loader 早期崩溃、SD 的 TRYING 丢写、OK 之后的延迟/异步故障。

## 文件

| 文件 | 说明 |
|---|---|
| `persist_format.h/.c` | SD 固定 160 B manifest / 96 B state 的解析、编码、严格字段校验；plugin/FL4 ELF 头 + phdr 表边界 + vermagic 字节子串（结构检查，**不是 ABI 验证**）；`a7r3p_device_name_allowed()` 严格名字白名单；`a7r3p_drive_allowed()` 名字 + 正面确认 FAT fs_type（当前**未确认 → 默认全拒**，TNTFS 0x10 拒） |
| `persist_policy.h/.c` | 主机状态机：入口 `__atomic_exchange_n` 认领 → `drive_is_allowed` → `path_exists(DISABLE)` → STATE → A/B manifest → payload 验证 → TRYING 写回读 → gate 重查 → FL4 → DLOPEN → int `grace_wait` → int `health_check` → OK；所有 I/O/风险动作走 `struct a7r3p_port` |
| `sha256.h/.c` | 无 libc/malloc 的 SHA-256 |
| `host/persist_sim.c` | 主机模拟器：目录作假 SD；真实单调时钟等待 `--grace-ms`（默认 30000）；`--health-fail`/`--grace-fail`/`--drive-denied`/`--drive-name`/`--drive-fs`/`--twice`/`--race`（两线程同 boot 对象）/`--gate`/`--sha256`/其原有故障注入 |
| `preload/a7r3_persist_preload.c` | freestanding ARM preload 骨架：constructor 严格检查 `/proc/self/comm`，默认 gate-only；worker 构建含 `EINTR` 补剩余的 sleep + 弱 `pthread_create` + 返回 `-38` 的 stub。**不包含 SD/Fsys/FL4/dlopen 端口代码** |
| `persist_sd_layout.py` | 离线 SD 布局工具（构建 manifest/state、install/disable/enable/recover/show）；只在指定本地目录读写。P1：`write_slot`/`install` 默认拒绝覆盖已存在槽（除非 `--force`），seq 必须严格递增（force 也不绕过）；`recover` 对 OK/无效/会重装同版本 TRYING 默认拒绝 |

## 快速验证（全部离线）

```powershell
# 60 个新测试；会在 build/persist-loader/host/ 用 Zig 编译并运行主机模拟器
python -B -m unittest tests.test_persist_loader -v

# 全仓离线测试（P1 本轮 413 tests OK）
python -B -m unittest discover -s tests -p 'test_*.py' -q
```

主机模拟器可单独运行，例如（DIR 是假 SD 的 `A7R3EXT\PERSIST` 目录）：

```powershell
build\persist-loader\host\persist_sim.exe --sd <DIR> --grace-ms 25 --twice
build\persist-loader\host\persist_sim.exe --sd <DIR> --grace-ms 25 --health-fail   # FAIL_HEALTH, state stays TRYING
build\persist-loader\host\persist_sim.exe --sd <DIR> --grace-ms 25 --crash-before-ok  # exits 97, leaves TRYING
build\persist-loader\host\persist_sim.exe --gate /dev/mmcblk0p1 16               # NAME ALLOW / GATE DENY (TNTFS/unconfirmed)
build\persist-loader\host\persist_sim.exe --gate /dev/nflashb0 0                 # NAME DENY / GATE DENY
```

构造测试用 SD（仅本地目录；不要指向相机挂载点）：

```powershell
python -B persist\persist_sd_layout.py install --sd <DIR> --slot A --seq 1 `
    --plugin build\addon_lut.so --fl4 build\a7r3_fl4_r3a.ko
python -B persist\persist_sd_layout.py show --sd <DIR>
python -B persist\persist_sd_layout.py disable --sd <DIR>   # 建 DISABLE 空文件
python -B persist\persist_sd_layout.py recover --sd <DIR>   # 有安全保护；必要时才加 --force
```

## 没有做的事（详见设计文档 §12–§14）

- 没有任何设备端口（真实 libInfraFsys/Fsys SD 读写、偏移/边界检查、`/tmp_bt` 校验、
  `libdl+0xBB1` dlopen、`init_module` FL4 加载、ABI3 探针、WAIT 时序测量）。
- **FAT fs_type 正面数值未确认**：`A7R3P_FS_TYPE_CONFIRMED_FAT` 目前是哨兵
  `0xFFFFFFFF`，`a7r3p_drive_allowed()` 拒绝所有 8-bit fs_type（fail closed）；主机
  sim 默认允许只是测试替身。设备端口启用前需先确认该值。
- 没有写 `/etc`、`/etc/ld.so.preload`、nflasha10 或任何 flash；也没有持久入口安装工具。
- 没有签名（SHA-256 只防损坏）；没有自动回滚/取消/硬超时。
- `build/persist-loader/*.so` 用本机 Zig 0.17.1 离线编译，编译参数里用了
  `-mcpu=cortex_a9`（该 Zig 版本不接受 `-march=armv7-a` 的写法）与 `-mfloat-abi=soft`；
  只做了 ELF 静态导入/字符串检查，**未在 ARM 上运行**。

## 关键主机测试结果（2026-12-22，P1 修订后）

- `tests/test_persist_loader.py`: **60 tests OK**；全仓：**413 tests OK**。
- gate-only preload 构建无任何 undefined import / `DT_NEEDED`，只含 `/proc/self/comm`；
  worker 骨架唯一 undefined import 是弱 `pthread_create`。两者均无 SD/dlopen/init_module 路径。
- A/B good 保留、坏哈希/截断 manifest、DISABLE（含 4096/5000 B 长 marker）、无 SD、
  同 boot 不二次尝试（串行 + `--race` 两线程）、真实短 `--grace-ms 60` 等待计时、
  `--health-fail`/`--grace-fail` 不写 OK、crash before OK → 下次 `REFUSE_STATE_TRYING`、
  驱动门（nflash/路径穿越/TNTFS/未确认 FAT 拒绝）、ELF phdr 越界、离线安装
  覆盖保护/seq 严格递增/`recover` 保护等均由真实 C 状态机和主机工具验证。
