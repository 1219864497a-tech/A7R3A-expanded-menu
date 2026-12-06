> **状态（2026-12-06 更新）：已完成。** A7R3A 的 FL4 内核模块已移植并通过实机验证
> （`prebuilt/a7r3_fl4_r3a.ko`），`n3:/av-cam.bin` 的 5 个挂钩点全部写入；
> 第 7 大类第 3 页 LUT 可选，**预览与直出 JPEG 均生效**。
> 本文以下内容为 V1.00 时期的历史记录：其中 `VA = 0x635B5E00 + n3.bin 偏移` 的基址口径，
> 以及“`+0x11ECC` 能整体重定基”的推测结论，均已被 [FL4-R3A.md](FL4-R3A.md) 取代，勿再作为依据。
>
> **补充（同日）**：本文第四节“R3A 没有等价 `b.w` 站点（GAMMA_SITE）”的结论**是错的**。
> 社区在 issue #1 指出真实站点为 `0x63DC41CA`（+0x11EF2，`b.w 0x63BDE354`），我们已在镜像上复核通过；
> 详见 [ISSUE-1-LUT-GAMMA-SITE.md](ISSUE-1-LUT-GAMMA-SITE.md)。本项目仍采用两处内联拷贝的实现，
> 未使用该站点。

# LUT 进度（V1.00 收尾时的状态）

> 目标：把 `a7r3_fl4.ko`（内核侧）移植到 A7R3A，让 LUT 真正作用到画面。
> 当前结论：**用户态已全部打通，内核侧卡在最后一步**。

---

## 一、已完成（用户态，全部实机验证）

| 项 | 结果 |
|---|---|
| SD 卡扫描 | ✅ 走 `prfile` 通道读到 `B:\LUT\default-18.bin` |
| bundle 解析 | ✅ `SDK_LUT_LOADED=0x126715ff`（18 个 look） |
| 菜单列表 | ✅ 可列出、可选中、可记忆 |
| 关键修复 | `fsys_GetDriveInfoFromPath` 是 `int(path, void**out)`；`fsys_GetDeviceMutexId` 是单参数、**返回值就是 id**。上游两处 ABI 都写错了，导致"每个盘都拿不到" |

> 说明：V1.00 发布版**故意把 LUT 页从菜单移除**（避免出现"能选但不生效"的死项）。
> 需要列表功能时，把 `want_lut` 打开并重新编译 `addon_all`。

---

## 二、内核侧已完成

| 项 | 结果 |
|---|---|
| 加载未签名内核模块 | ✅ `insmod a7r3_lut_probe.ko` → `RC_0`，内核不崩 |
| 相机内核 | `Linux 3.0.27_nl-rt106+`（gcc 4.5.1） |
| 自己编译 .ko | ✅ zig 交叉编译 + 内联 `.modinfo`（vermagic 完全一致） |
| 内核符号 | ✅ `kallsyms_lookup_name` 可用；`probe_kernel_read=0x6017fa60`、`_stext=0x60108160`、`_etext=0x60478024` |
| 自编工具 | `kmod/scan_probe.c`（按指令扫描）、`kmod/branch_probe.c`（按分支目标扫描）、`kmod/dump_probe.c`（读内存） |

### 已定位的三个站点（实机扫描 + 离线交叉验证）

| 站点 | R3A 实际地址 | A7R3 原值 | 位移 | 校验 |
|---|---|---|---|---|
| grid | **`0x63d926f2`** | `0x63d80826` | +0x11ECC | ✅ 12 字节逐字节一致 |
| pgamma | **`0x63dbacd2`** | `0x63da8dcc` | +0x11F06 | ✅ 14 字节逐字节一致 |
| coord | **`0x63d8fbde`** | `0x63d7dd12` | ≈+0x11ECC | ✅ 后 8 字节一致；首条 `bl` 立即数不同（重定位所致） |

### 文件 ↔ 地址映射（两处独立验证）

```
VA = 0x635B5E00 + n3.bin 文件偏移
```

（`grid` 在 `n3.bin` 偏移 `0x7DC8F2`，`pgamma` 在 `0x804ED2`，两处都吻合。）

---

## 三、卡点（下次从这里接着做）

上游的 **gamma 站点**是一条 `b.w`，**跳回内核 text（`0x6096cc`）**；模块把这条跳转改写到 cave，再由 cave 跳进自己的处理函数。

而在 A7R3A 上：

- 对 `0x63000000–0x64000000`（16 MB）做**离线全反汇编**（capstone），
  **没有任何一条 `b.w`/`bl` 的目标落在内核 text**；
- 说明 R3A 的 av-cam 代码是**完全自包含链接**的，不存在这个"跳回内核"的入口。

**结论**：上游"改一条固定指令 → 跳 cave"的方案在 R3A 上结构上不成立，不是地址算错。

---

## 四、下次的可行路线（纯离线，不需要相机）

1. 在 `n3.bin` 里反汇编 `pgamma`（文件偏移 `0x804ED2`）所在函数，看它**被谁调用**、何时触发；
2. 找 R3A 上真正的 gamma 应用点（可能是间接调用 / 函数指针表），确认是否存在等价可 patch 位置；
3. 若存在：替换 5 个常量 + 自选一个 cave（可直接用模块自身的可执行内存，不必找内核空洞），
   重编 `a7r3_fl4.ko`；
4. 先做**只读 6/6 校验版**（与 `a7r3_lut_probe.ko` 同思路），确认无误后再谈写入。

---

## 五、现有可用工具

| 文件 | 用途 |
|---|---|
| `prebuilt/a7r3_lut_probe.ko` | 上游探针，检查 6 个站点是否 MATCH（R3A 上 1/6） |
| `prebuilt/lut_scan.ko` | 按指令序列扫描内核内存，输出命中地址 |
| `prebuilt/lut_br.ko` | 按"分支目标落在 text"扫描 |
| `prebuilt/lut_dump.ko` | 读取指定地址 32 字节，用于核对 |

加载方式（走注入器同一条会话，自动挂载 `/tmp_bt`）：

```powershell
$env:PYTHONPATH = "$PWD\.toolchain;$PWD\host;$PWD\host\vendor"
python host\r3a_inject.py --kmod prebuilt\lut_scan.ko
python host\r3a_inject.py --cmd "/bin/busybox dmesg | /bin/busybox grep lut_scan"
```

---

## 六、安全边界（务必遵守）

- 内核模块**只从 `/tmp_bt`（tmpfs）加载**，不写 flash，拔电池即消失；
- 现有一切模块都**只读**，没有写过内核内存；
- 一旦要"真正写入内核指令"，务必先做只读校验版，并在**单次开机、单次尝试**的前提下进行。
