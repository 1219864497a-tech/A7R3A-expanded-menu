# LUT 四条管线实机认证记录

> 日期：2026-12-07 ｜ 机型：ILCE-7RM3A ｜ 固件：1.00 / build `37161_01.2021032401`
> 内核模块：`prebuilt/a7r3_fl4_r3a.ko`（16,344 B）｜ 用户态：`addon_lut.so` + `LUT\default-18.bin`
>
> **结论：四条数据管线（色彩矩阵、系数、gamma、3D 网格）实测同时生效；
> `photoA`（`0x63B7ABE2`）全程不触发，拍照 gamma 由 `photoB`（`0x63B7CFF6`）承载。**

---

## 1. 为什么要做这次认证

在此之前，能拿出来的只有两个间接证据：

- `en=11111`：5 个站点**写入并读回校验**成功；
- `byp=913`：预览 gamma 钩子每帧运行（直通计数）。

再加上"关 / 开 LUT 各拍一张，JPEG 不同"。这些能证明**装上了**，但证明不了四条管线**都在写**：

| 容易误读的点 | 实际情况 |
|---|---|
| `mask=f` | 只是**使能位**，等价于放行许可，不表示已经写过 |
| `en=11111` | 只表示内存里的跳转装好了 |
| "画面有变化" | 只能证明**至少一条**管线进了画面（最可能是 gamma） |
| 矩阵 / 系数 | 和 coord 共用**一个**站点，`B+0x0C` 链不对时会静默什么都不做，dmesg 里看不出异常 |

所以才需要一次**能按管线分开看**的运行时取证。

## 2. 判定方法

模块的 STAT 只有在有人 `write()` 到 fd `0x7E59` 时才会 `printk`。相机上只有菜单 `.so` 会这么做，
而且只在安装阶段打一次——这就是为什么旧日志里 `gen=1 sel=0` 之后再也没有新数据。

取证用的办法：用一个约 6 KB 的静态 ARM 小程序（`fl4ctl`）直接对控制 fd 发 `write()`，
让 STAT 按需落到 dmesg：

| 命令 | 等价于 | 作用 |
|---|---|---|
| `fl4ctl stat` | `write(0x7E59, 0, 0)` | 模块 printk 一行 `gen/sel/mask/cat/en/app/byp/hooks`，另打 `pseg` / `cseg` |
| `fl4ctl sel N` | `write(0x7E57, 0, N)` | 选第 N 个 look |
| `fl4ctl mask N` | `write(0x7E58, 0, N)` | 设置管线掩码 |

判定依据：

- `hooks[i]` = 该站点**最后一次运行时看到的快照代数**（gen），不是调用次数；
- 选中 look 会让 gen +1；
- 因此 **`hooks[i] >= 选中后的 gen`** 就说明该站点在选中之后跑过；
- `app[0]` / `app[1]` 是预览 / 拍照**真正替换**的次数，`byp[*]` 是直通次数。

## 3. 步骤与原始输出

前置：`insmod prebuilt/a7r3_fl4_r3a.ko`，注入 `addon_lut.so` 并加载 `LUT\default-18.bin`（`cat=18`）。

三个阶段各抓一次 STAT，原始输出：

```
# 1) 基线：未选 look（sel=0）
gen=7 sel=0 mask=f cat=18 en=11111 app=1424,0 byp=15294,0 hooks=6,0,7,7,0

# 2) fl4ctl sel 3 之后
gen=8 sel=3 mask=f cat=18 en=11111 app=1425,0 byp=15336,0 hooks=6,0,8,8,0

# 3) 半按对焦 + 实拍一张 JPEG 之后
gen=8 sel=3 mask=f cat=18 en=11111 app=1995,1 byp=15336,0 hooks=8,0,8,8,8
pseg=2,2,4,3,4,4,3,3,4
cseg=2,2,4,3,4,4,3,3,4
```

`hooks` 五位的顺序是 **coord, photoA, preview, grid, photoB**。

## 4. 逐管线判定

| 管线 | mask | 站点 | 证据（第 1 → 第 3 次抓取） | 结论 |
|---|---|---|---|---|
| 色彩矩阵 | `0x1` | coord `0x63D8FBDE` | `hooks[0]` 6 → **8** | ✅ 在线 |
| 系数 | `0x2` | coord 同上（写 `blk+0x36` / `aux+0x6A`） | 同一站点，一起写入 | ✅ 在线 |
| gamma 预览 | `0x4` | pgamma `0x63DBACD2` | `app[0]` 1425 → **1995**（+570） | ✅ 在线 |
| gamma 拍照 | `0x4` | photoB `0x63B7CFF6` | `app[1]` 0 → **1**，`hooks[4]` 0 → **8** | ✅ 在线 |
| gamma 拍照（同组） | `0x4` | photoA `0x63B7ABE2` | `hooks[1]` 全程 **0** | ⚠️ 不触发 |
| 3D 网格 | `0x8` | grid `0x63D926F2` | `hooks[3]` 7 → **8** | ✅ 在线 |

补充观察：

- `pseg` 与 `cseg` 都是 `2,2,4,3,4,4,3,3,4` —— 预览与拍照看到的是**同一规格的 9 段轴**，
  说明拍照 gamma 确实落进了同类表里，而不是打到野缓冲；
- `app[1]` 恰好 +1，与"只拍了一张"吻合；
- `byp` 从 15294 涨到 15336（选中之前的直通帧），选中后不再增长，符合 `sel != 0` 的预期。

## 5. 结论与影响

1. **四条管线同时在线**，`mask=f` 名副其实：矩阵、系数、预览 gamma、拍照 gamma、3D 网格都在写；
2. **拍照 gamma 只由 `photoB` 承载**，`photoA` 是无效补丁点（留着无害，但不要指望它，
   也不要用它解释任何拍照现象）；
3. 因此社区 issue #1 提出的"拦提交 `0x63BDE354` + cave"方案，对"四条管线"这件事**不是必需的**——
   现有 5 点方案已经四条全通。它只在 `photoA` / `photoB` 双双失效时才有价值
   （见 [ISSUE-1-LUT-GAMMA-SITE.md](ISSUE-1-LUT-GAMMA-SITE.md)）；
4. 这次也纠正了一个早期的措辞：文档里"两处内联拷贝"应理解为"两处都打了补丁，但只有一处生效"。

## 6. 如何复现

取证工具已经随仓库提供：

| 文件 | 作用 |
|---|---|
| `抓取四管线STAT.cmd` | 双击即用：确保 `fl4ctl` 已上传 → 基线 STAT → 选 look → 提示半按+实拍 → 逐管线判定 |
| `host/fl4_stat.py` | 同上，命令行版（`--sel N`、`--wait N`、`--diag`、`--selftest`） |
| `host/fl4ctl.c` + `host/build_fl4ctl.cmd` | 相机端静态 ARM 小程序（`host/fl4ctl` 已预编译，只有改源码才需重编） |

步骤：

1. 冷启动 → 用「一键注入」把 `.ko` 与 `.so` 都装上，确认 look 目录已加载（`cat=18`）；
2. 双击 `抓取四管线STAT.cmd`，按提示做：**半按对焦 + 实拍一张 JPEG** → 回车；
3. 脚本打印逐管线判定，并把三次快照存成 `fl4_stat_<时间>.txt`。

只看原始证据（不选 look、不拍照）：`python host\fl4_stat.py --diag`。

触发 STAT 的最小条件就是一次 `write(0x7E59, 0, 0)`（需要 root）——`fl4ctl stat` 做的就是这件事。

## 7. 本次仍然未知

1. 405 个网格字的排列顺序**没有实机标定**，`default-18.bin` 的颜色映射仍不可信
   （这次只证明"网格管线在写"，不证明"颜色对"）；
2. 9 段轴白名单仍然没启用，PP / HLG 等非常规 gamma 下也会被 LUT 覆盖；
3. 本次用的 `.ko` 是较早的构建，没有 `calls=` 计数，只能用命中代判断"跑没跑"，
   测不到"每次写入是否真的落到了像素上"；
4. 没有做端到端色差测量（电脑预览 vs 机内 JPEG）。

## 8. V1.31 多包验证（2026-12-07）

V1.31 把相机端改成"扫描并合并 `LUT\` / `ZVC\` 下所有 `.bin`"，内核目录上限提到 64，
并新增 `CATALOG RESET` 指令。验证用的是随包的 6 个包（`lut/`，共 60 个 look）。

相机端日志（合并 + 上传）：

```
SDK_LUT_PACK=0xf0f    ← kodak 15 个，累计 15
SDK_LUT_PACK=0xc1b    ← fuji 12 个，累计 27
SDK_LUT_PACK=0xc27    ← leica 12 个，累计 39
SDK_LUT_PACK=0x52c    ← panasonic 5 个，累计 44
SDK_LUT_PACK=0x632    ← ricoh 6 个，累计 50
SDK_LUT_PACK=0xa3c    ← sony 10 个，累计 60
SDK_LUT_RC_BEGIN=0x3c0000   ← 60 个，返回 0（冷加载成功）
SDK_LUT_LOADED=0x3ce24b9a   ← 高字节 0x3c = 60
SDK_LUT_PACKNUM=0x6
SDK_LUT_READY=0x1003c       ← kmod 就绪 + 60 个 look
```

内核侧 STAT：

```
gen=3 sel=0 mask=f str=10 cat=60 en=11111 app=0,0 byp=1832,0
calls=0,0,1832,1833,0 (coord,photoA,preview,grid,photoB) gen=0,0,3,3,0
```

结论：

1. 6 个包全部被扫描并合并，`cat=60`，`en=11111`；
2. 菜单第 2 页出现 **SD 卡 LUT 包**（`全部` + 6 个包名），**自定义 LUT 风格** 按包过滤；
3. 四条管线在 60 look 目录下仍然在线（本次 `sel=0`，只验证了钩子未失效；
   单 look 的四管线验证见 §4）；
4. 旧内核不认 60 个 look（会 `-16`/截断），**新 `.so` 必须配 V1.31 的 `.ko`**。

已知前提：`g_find_info` 必须是 **2112 字节**（与音效扫描一致）。给 128 字节时
`fsnext` 在第一个文件之后就失败，现象是"只读到卡里第一个包"。
