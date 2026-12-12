# FL4 内核模块（A7R3A）—— LUT 的内核侧实现

> 版本：V1.1 ｜ 适用：ILCE-7RM3A fw 1.00 / build `37161_01.2021032401`
> 性质：**纯 RAM**。模块从 `/tmp_bt`（tmpfs）加载，只改内存里已载入的 av-cam 代码；
> 不写 Flash，拔电池即完全恢复。

---

## 1. 它做什么

把 A7R3 的 4 管线 LUT 内核模块（`a7r3_fl4.ko`）移植到 A7R3A：在 av-cam 的 5 个位置写入跳转，
拦截色彩矩阵/系数、预览 gamma、拍照 gamma、3D 色彩网格，并把用户态（第 7 大类第 3 页 LUT）
通过 `write()` 下发的一组 look 实时替换进图像管线。

## 2. 实机验证结果（2026-12-06）

```
a7r3_fl4: site coord  @63d8fbde patched -> 5f55exxx
a7r3_fl4: site grid   @63d926f2 patched -> 5f55exxx
a7r3_fl4: site pgamma @63dbacd2 patched -> 5f55exxx
a7r3_fl4: site photoa @63b7abe2 patched -> 5f55exxx
a7r3_fl4: site photob @63b7cff6 patched -> 5f55exxx
a7r3_fl4: installed 5/5 hooks, write hook via probe_kernel_write (orig_write=601beb94)
```

- 5 个站点全部写入并读回校验通过（`en=11111`）；
- `sys_call_table` 可写，`write()` 控制通道工作；
- 预览 gamma 钩子**每帧**运行（`byp=913` / 约 15 秒 ≈ 60 Hz）；
- 相机上第 7 大类第 3 页 LUT 可列出、可选，选不同 look 画面变化不同。

### 2.1 四条管线的运行时证据（2026-12-07 补测）

上面的 `en=11111` / `byp=913` 只能证明**装上了**，不能证明四条管线**都在写**
（`mask=f` 只是使能位；矩阵/系数共用 coord 一个站点，链不对会静默跳过）。

按需触发 STAT 后，在「选中 look → 半按对焦 → 实拍一张」三个阶段各抓一次：

| 管线 | 站点 | 证据 | 结论 |
|---|---|---|---|
| 色彩矩阵 / 系数 | coord `0x63D8FBDE` | `hooks[0]` 6 → **8** | ✅ |
| gamma 预览 | pgamma `0x63DBACD2` | `app[0]` +570 | ✅ |
| gamma 拍照 | photoB `0x63B7CFF6` | `app[1]` 0 → **1** | ✅ |
| （同组） | photoA `0x63B7ABE2` | `hooks[1]` 全程 **0** | ⚠️ 不触发 |
| 3D 网格 | grid `0x63D926F2` | `hooks[3]` 7 → **8** | ✅ |

**四条数据管线实测同时在线；拍照 gamma 由 photoB 单独承载，photoA 是无效补丁点。**
完整快照、方法与复现步骤见 [LUT-VERIFICATION.md](LUT-VERIFICATION.md)。

## 3. 挂钩点（全部从本机 av-cam.bin 反汇编推导）

基址 `0x635C6000`（由 av-cam.bin 的 `ORIL` 容器头指针表反推）。

| hook | VA | 文件偏移 | 长度 | 作用 |
|---|---|---:|---:|---|
| coord | `0x63D8FBDE` | `0x7C9BDE` | 12 | 色彩矩阵 / 系数（`B+0x0C` 块的 `+0x50`/`+0x36`） |
| grid | `0x63D926F2` | `0x7CC6F2` | 12 | 5×9×9 3D 网格指针与使能（`dest+0x14`/`+0x18`） |
| pgamma | `0x63DBACD2` | `0x7F4CD2` | 14 | 预览/取景 96 项 10-bit gamma |
| photoa | `0x63B7ABE2` | `0x5B4BE2` | 12 | 拍照参数上下文 `ctx+0x1D7C` 的 gamma+轴 |
| photob | `0x63B7CFF6` | `0x5B6FF6` | 12 | 同上（另一条调用链） |

续接地址（由站点上的 `bl`/`b.w`/`blx` 解码，不是加偏移）：

| 名称 | 值 |
|---|---|
| coord 助手 | `0x63AD770C` |
| coord 尾块 | `0x63D8FE04` |
| pgamma 返回 | `0x63DBACE4` |
| photoa 返回 | `0x63B7ABF2` |
| photob 返回 | `0x63B7D006` |

## 4. 安全设计

1. **逐站点字节门**：每个站点先与本机镜像逐字节比对，不匹配就跳过并在 dmesg 点名（不写）。
2. **写入用 `probe_kernel_write`**：目标页只读时返回 `-EFAULT` 而不是 oops；
   5 个站点全写失败 → 回滚并返回 `-5`。
3. **控制通道失败自动还原**：`sys_call_table` 不可写时，模块把已写入的 5 个站点**全部还原**再退出，
   不会留下"跳到已释放模块内存"的悬挂补丁。
4. **无卸载函数**：`sel=0` 时所有钩子直通，相当于透明；要彻底清掉就冷启动。
5. 只从 `/tmp_bt` 加载，不碰 Flash。

## 5. 排查

模块只在内核日志里说话：

```powershell
python host\r3a_inject.py --cmd "/bin/busybox dmesg | /bin/busybox grep a7r3_fl4 | /bin/busybox tail -6"
```

`STAT` 行字段：

| 字段 | 含义 |
|---|---|
| `gen` | 快照代数（每次发布 +1） |
| `sel` | 当前选中的 look（0 = 未选，全部直通） |
| `mask` | 启用的管线位（1 矩阵 / 2 系数 / 4 gamma / 8 网格） |
| `cat` | 内核里的 look 数量（V1.31 起随包 6 个包 = `60`） |
| `en=11111` | 5 个站点的补丁状态（1 = 已写入） |
| `app` | 真正替换的次数（预览, 拍照） |
| `byp` | 旁路（直通）次数（预览, 拍照） |
| `calls` | `coord,photoA,preview,grid,photoB` 的调用次数 |
| `pseg/cseg` | 观测到的 9 段 gamma 轴（与 A7R3 标准轴一致） |

> 注：`prebuilt/` 里的 `a7r3_fl4_r3a.ko` 是较早的构建，STAT 打的是 `hooks=h0..h4`
> （各站最后一次命中时的 gen），没有 `calls=` 那一行。两种字段的语义见
> [LUT-VERIFICATION.md](LUT-VERIFICATION.md) §2。
>
> 模块只在安装时自动打一次 STAT。需要**按需**再拉一次时，双击仓库根目录的
> `抓取四管线STAT.cmd`，或 `python host\fl4_stat.py --diag`。

只读探针（不写任何字节，用于确认运行镜像与离线镜像一致）：

```powershell
python host\r3a_inject.py --kmod prebuilt\a7r3_fl4_r3a_probe.ko
```

## 6. 重新构建

源码在 `C:\dsh workspace\fl4port`（`src/` + `tools/build.cmd`），产物：

| 文件 | 说明 |
|---|---|
| `prebuilt/a7r3_fl4_r3a.ko` | 正式模块（16,344 B，首次实机验证用的就是这一份） |
| `prebuilt/a7r3_fl4_r3a_probe.ko` | 只读探针（14,468 B，只报 MATCH/MISMATCH） |

构建要点：`arm-none-eabi-gcc -march=armv7-a -marm -mfloat-abi=soft`，
vermagic `3.0.27_nl-rt106+ SMP preempt mod_unload ARMv7 `，`__this_module` 0x13C，
重定位类型与实机已验证的 `lut_scan.ko` 同类（ABS32 / CALL / MOVW_ABS_NC / MOVT_ABS）。

## 7. 已知限制

1. **直出 JPEG 已实测带 LUT**（2026-12-06 补测：同场景关/开各拍一张，JPEG 明显不同）。
   早期版本写的"JPEG 待确认"作废。
2. `photoa/photob` 是按"96×10bit gamma + 9 word 轴"拷贝语义推断的站点，不是逐字节同源证据。
   2026-12-07 实测：**photoB（`0x63B7CFF6`）会触发并承载拍照 gamma，photoA（`0x63B7ABE2`）
   全程 0 次**。拍一张 JPEG 后 `app[1]` 恰好 +1，说明拍照 gamma 只用 photoB 一处就够。
   见 [LUT-VERIFICATION.md](LUT-VERIFICATION.md)。
3. 社区在 issue #1 报告了**另一个**照片 gamma 站点：`0x63DC41CA` 的 `b.w 0x63BDE354`
   （提交路径，需要 cave，回调必须 `0x63BDE355`）。本项目没有采用它（我们用两处内联拷贝），
   两套方案缓冲不同、互不冲突。核对与对比见 [ISSUE-1-LUT-GAMMA-SITE.md](ISSUE-1-LUT-GAMMA-SITE.md)。
4. 取消了 A7R3 版的"9 段轴白名单"：本版只要选了 LUT 就替换（`pseg/cseg` 会打印实际轴值，
   便于以后收紧）。
5. 一次开机只能 `insmod` 一次；重复注入会 `File exists`，需冷启动。

## 8. V1.31 变更（2026-12-07）

| 项 | V1.1 | V1.31 |
|---|---|---|
| 目录容量 | 18 个 look（`VISIBLE_LOOKS`） | **64**（`MAX_DYN_LOOKS` = `VISIBLE_LOOKS` = 64） |
| 网格缓存 | 每个 look × 10 档强度预缩放（24 look ≈ 388 KB BSS） | 每代一份**双缓冲**（2 × 16.2 KB），发布时现算；BSS 298,000 B |
| 目录重载 | 只能热重载，且必须报出旧 digest；`/tmp_bt/a7r3_lut.dig` 丢失即永久 `-16` | 新增 **`CATALOG RESET (0x103)`**：丢弃目录与选择，随后可重新冷加载 |
| 暂存位图 | `1u << count`（count > 31 是 UB） | 字节数组 + 计数，支持到 64 |
| hot 重载的 vmalloc 网格银行 | 上限 8 次，用尽返回 `-28` | 已移除，重载不再受次数限制 |

实测（同日晚）：相机端扫描 6 个包合并成 60 个 look，`cat=60`、`en=11111`、
四条管线仍在线；切换「SD 卡 LUT 包」不需要重新上传目录。

源码现在随仓库：`kmod/fl4/`（`build.cmd` 可复现同一个 .ko）；用户态改动在
`local/modules/`，构建时覆盖 `build/src`。

## 9. 构建一致性（V1.40）

这一版把"两份 ABI 头"合一，原因是 `CATALOG RESET (0x103)` 只在 `kmod/fl4/fl4_abi.h`
里，而用户态 `local/modules/a7r3_lut.c` 原来包含的是 `vendor/upstream-src/kmod/a7r3_fl4_abi.h`
（旧 A7R3 版，`MAX_DYN_LOOKS 24`、无 CATALOG RESET）。干净构建会直接报
`use of undeclared identifier 'A7R3_LUT_CATALOG_RESET'`。

现在 `build.ps1` 在 rebase 之后把 `kmod\fl4\fl4_abi.h` 覆盖到 `build\src\kmod\a7r3_fl4_abi.h`，
两侧（`.ko` 与 `.so`）编译同一份定义：

- `kmod\fl4\fl4_abi.h` 是唯一源：内核 `kmod\fl4\fl4.c` 直接包含它；
- 用户态经 `build\src\kmod\a7r3_fl4_abi.h` 得到同一份；
- 结构体布局仍有 `_Static_assert` 兜底（slot 偏移、adjust 6 字节）。

同一轮补了 `local/a7r3a_stubs.c` 里缺的 LUT 弱桩（`pack_count` / `pack_name` /
`get_pack` / `set_pack` 以及新高光/阴影接口），修好 `-Release` 构建的强未定义
（`addon_release.so` 从"链接失败"回到 0 强未定义）。
## 10. V1.50 变更

| 项 | V1.40 | V1.50 |
|---|---|---|
| ABI | v1（强度 4 bit = 1..10） | **v2**：强度 5 bit（1..20，10%–200%）+ 新增 `FD_ABI(0x7E5F)` 版本查询 |
| PP 旁路 | 无（选了 LUT 就替换） | **有**：9 段 gamma 轴白名单，S-Log2/3、HLG 自动直通 |
| 相对矩阵 | 无 | **有**：`.zplook` 的 `rel × stock`（coord 钩子内，带 stock/post 缓存） |
| STAT | `gen/sel/mask/str/cat/en/app/byp` | 追加 **`pp=`**；`.zplook` 诊断看 `mul=`（用户态日志 `SDK_LUT_ZPL=`） |
| 模块大小 | 15,992 B | **18,808 B**（探针 16,904 B） |

### 10.1 PP（Picture Profile）旁路

图像管线在 gamma 钩子里给出 9 段指数轴。本机实测标准创意风格的轴是：

```
pseg = cseg = 2,2,4,3,4,4,3,3,4
```

`kmod/fl4/fl4_data.h` 的 `FL4_KNOWN_SEGS` 收录了这组以及上游验证过的另外 4 组标准轴。
轴**不在**白名单里时判定为 S-Log2/S-Log3/HLG，`pp_active=1`：

- gamma：直接拷原生 96 项，不套 LUT；
- coord：不再写矩阵/系数（原生值保留）；
- grid：不替换 3D 网格。

`fl4ctl stat` 里 `pp=1` 就是当前处于旁路状态。想强制对比时把创意风格切回
「标准 / 生动」等普通风格即可（`pp=0`）。

### 10.2 强度 10%–200%

`strength10` 从 4 bit 扩到 5 bit（打包位移不变，值域 1..20）。内核里：

```c
blend      = (strength * 52429u + 256u) >> 9;          /* 1.0 ~ 2.0 in Q10 */
blend_soft = blend <= 1024 ? blend
                           : 1024 + ((blend - 1024) * 3) / 8;   /* 200% -> 1.375x */
mat_blend  = (look->flags & MATRIX_MUL) ? blend : (blend > 1024 ? 1024 : blend);
```

**V1.71.2 起 >100% 按 look 类型处理**（V1.71.1 及以前一律 2× 线性外推）：

| look 类型 | 矩阵 | 网格 / 色调曲线 / coef |
|---|---|---|
| `.bin`（ZVLOOK01，绝对矩阵） | `mat_blend` 锁在 1024（= 作者原样） | `blend_soft` |
| `.zplook`（ZPLOOK01，相对矩阵，`flags=2`） | 整段相对差值按 `blend` 放大（150% = 1.5×，200% = 2×），再钳进 ±4096 | `blend_soft` |

理由：绝对 look 的矩阵**就是目标渲染**，`2M−I` 已经不是这个 look，甚至会把单色 look 推成偏色
（`Acros` 在 200% 把红 `(900,200,150)` 渲染成 `(0,605,655)`）；相对 look 的矩阵是**差值**，
按 `docs/ZPLOOK.md` 的语义放大差值就是"同一个 grade 更浓"。

`scale_s7()` 自带 ±63 饱和，网格差值放大后仍会在 7-bit 值上裁切；3/8 软膝把 200% 从 2× 降到 1.375×，
把抬黑位从最大 +240 压到 +90、网格裁切中位从 5 降到 0（`.bin`）/ 70 降到 14（`.zplook`）。
**150% 以上高光/暗部仍会更早触顶**，这是 7-bit 管线的边界，不是 bug。

> 绝对 look 里没有网格的那 7 个（`Acros`/`VV2`/`FL`/`IN`/`SH`/`FL2`/`FL3`），>100% 只剩色调曲线的
> 轻微变化 —— 绝对 look "超过自身"本来就没有定义，这是有意的取舍。

### 10.3 `.zplook` 相对矩阵

见 `docs/ZPLOOK.md`。要点：条目 `flags` bit1 由用户态放进
`A7r3LookSlotPacket.flags`（原 `pad0`），内核 `publish()` 带进快照，
coord 钩子做 `rel × stock`；绝对矩阵（`flags=0`）走的还是原来那条写入路径。

### 10.4 B门 14-bit RAW（V1.50）

- ABI：`FD_BULB14 = 0x7E60`，`count` 0=查询 / 1=开启 / 2=关闭；STAT 追加 `bulb=-1/0/1`。
- 站点：VA `0x6391A56E`，96 字节。R3A 镜像上该块与 A7R3 v3.10 的原始字节**逐字节相同**
  （扫描结果见 `docs/ASPECT-R3A.md`），补丁只改 6 个半字。
- 安全：只允许在「stock」与「patched」两个已知状态之间切换；两者都不是就返回 `-22`，
  一个字节都不写。写入走 `stop_machine` + `probe_kernel_write` + 数据/指令缓存维护，
  写后整块读回校验。
- 无卸载函数（和 FL4 一样），关闭=逐字还原；拔电池彻底消失。

### 10.5 构建校验

`kmod/fl4/build.cmd` 会同时产出正式与只读探针两个 `.ko`；本轮两个都通过
`e_flags 05000000 -> 05000200` 修复，装载前请先用探针确认 5 个站点 MATCH。

