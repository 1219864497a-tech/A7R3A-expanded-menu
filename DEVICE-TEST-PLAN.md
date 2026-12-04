# 实机测试准备与推进步骤（2026-12-05）

> 全程 **纯 RAM**：只有 `/tmp_bt`（tmpfs），不写任何 flash 分区、不碰启动链。
> 风险原则沿用《A7R3A 固化/刷机操作守则 v1.1》第 0 节：宁可不做、只读优先、一次只改一处、异常即停。

---

## 0. 今天离线做完了什么

### 0.1 代码侧

| 项 | 结果 |
|---|---|
| 底座 | 上游 HEAD（含 gesture / frame_mask / lut / fl4） |
| 偏移 | **85 VERIFIED · 94 CARRIED · 14 TODO** |
| 构建 | `addon_core.so` 409,772 B ／ `addon_all.so` 483,684 B |
| ELF | ET_DYN / ARM / DT_RELCOUNT=0 / DT_NEEDED=0 / 强未定义 0 |

SHA-256（前 32 位，用于注入前核对）：

```
addon_core.so   706FEDE0AD91CD73FB0CB3B501FAB0D4
addon_all.so    6ABB80E9F9C8C94BB53829945E858296
```

### 0.2 剩下 9 条构图网格偏移的处理

| 键 | 状态 |
|---|---|
| `VU2_PAS_GRID_SET_SIZE` | ✅ **已解决** `0x005447DC` —— 语义证据：函数把 r1/r2（两个 float）写进 `[this+0x1c8]` / `[this+0x1cc]`，再按上限钳制；位于 `PAS_Grid` 编译单元，紧邻 `PAS_Grid::cast 0x00544739` |
| `VU2_GRID_VT_DTOR1/DTOR0/UPDATE` | ❌ 未定。R3 的矩形指纹（dtor 对 + update 在 +0x140）在 R3A 有 70+ 命中，无法静态唯一定位 |
| `VU2_GRID_DTOR1/D0_REAL`、`UPDATE_REAL/IMPL`、`HAS_DIRTY` | ❌ 未定（依赖上面三个槽） |

**处置：`frame_mask` 默认不启动**，单独门文件 `/tmp_bt/addon_grid` 控制。
它自己的 install 里有一道校验：三处槽的现值必须等于 REAL 常量，否则 `return -3` 并打印
`SDK_MASK_MISMATCH=<实际值>`——**这道校验同时也是明天收集证据的探针**。

> 也就是说：即使误开门文件，最坏结果是"网格不出现 + 一行日志"，不会写坏内存。

---

## 1. 出发前（PC 侧，10 分钟）

```powershell
cd "C:\dsh workspace\port\a7r3a_port"   # 路径有空格，必须带引号

# 1) 产物完整性
Get-FileHash build\addon_core.so,build\addon_all.so -Algorithm SHA256

# 2) 驱动状态（不碰相机、不要管理员）
.\test.cmd -Status
```

> 依赖已经随包放在 `.toolchain\`（pyusb / keystone / pycryptodome），`test.ps1` 会自动加进
> `PYTHONPATH`，不需要 `pip install`。

**判据（必须逐字对上，否则停）**：

```
LIBC_SVC_OFF      = 0x00024f78
LIBDL_DLOPEN_OFF  = 0x00000bb1     <- A7R3A
LIBDL_DLERROR_OFF = 0x00000ded     <- A7R3A
```

> 若打印 `0xbc9 / 0xe05`（A7R3 的值）→ **停止**，说明注入器回落到上游常量，注入必崩。
> 这三行在每次注入的开头都会打印一次，等于每次自动复核。

**相机侧前置**：
- 电量 ≥ 60% 或假电池；卡里没有不可重来的照片；
- MENU → 设置 → USB 连接 → **大容量存储**；USB 线直连电脑；
- 相机不处于任何异常状态（能进菜单、能拍、能回放）。

**驱动：** 不用 Zadig，也不用每次装/卸。libusb-win32 的绑定是按 VID/PID 存进驱动库的，
装一次就一直有效。本机现状（`.\test.cmd -Status` 可复核）：

```
oem43.inf (PID=0x0D99, ILCE-7RM3A)   <- 大容量存储
oem45.inf (PID=0x0336, Sony USB Device) <- 服务模式
```

两条都已装好 → 明天直接注入即可。只有换电脑、或显式 `-Restore` 之后才需要 `.\test.cmd -Arm`。

---

## 2. 设备端推进：P0 → P4

每步的固定节奏：**注入 → 读日志 → 跑 `addon_log.py` 判定 → 记录 → 才走下一步**。
任何一步 FAIL，**停在该步**，不要"再试一次"。

### P0 只读探针（不装任何钩子）— 目标：确认注入通道本身

| 项 | 内容 |
|---|---|
| 动作 | 直接注入 `addon_core.so`（入口会先跑 preflight，只写日志） |
| 命令 | `.\test.cmd`（默认就是 core） |
| 判据 | 出现 `SDK_A7R3A_PORT_ALIVE`、`SDK_PF_BAD=0`；菜单/拍摄/回放全部正常 |
| 若 `PF_BAD>0` | 日志里会有 `SDK_PF_BAD_AT=<名字> rc=<-n>`，说明该偏移在真机上不对 → 只读记录，停 |
| 回滚 | `.\test.cmd -Quit`（模块自己卸钩子，日志出现 `SDK_A7R3A_PORT_QUIT`） |

#### P0 附加：触摸标定读数（只读，3 秒）

入口还会打印固件 `InfraTp` 里的触摸标定参数——**这决定触屏要不要额外处理**：

| 日志键 | 含义 | 期望（A7R3A） |
|---|---|---|
| `SDK_TP_W` / `SDK_TP_H` | 固件认的**逻辑**屏幕尺寸 | 640(0x280) / 480(0x1E0) |
| `SDK_TP_SX` / `SDK_TP_SY` | 原始→逻辑 的比例（Q8） | 随面板变化，正常 |
| `SDK_TP_DX/DY`、`SDK_TP_RX/RY` | 偏移与原始原点 | 随面板变化，正常 |
| `SDK_TP_FLIP` | 两轴翻转位（bit0/bit1） | 0..3 |
| `SDK_TP_PTR_NULL` 等 | 没读到 InfraTp 对象 | **不出现** |

判读：

- `W=640/H=480` → 触摸坐标空间与模块假设一致，**不需要任何重定基**；
- `W/H` 是别的值（如 1024/768）→ 逻辑空间变了，菜单触摸的边界判断与缩放要按比例改（记为问题，不动手）；
- 出现 `SDK_TP_PTR_*` → 代码会退回 A7R3 的硬编码 `640×480 / 642×481`，R3A 上会偏，**触屏先不用**。

> 注：P0 与 P1 是同一个二进制，区别只在"看什么"。P0 看 preflight，P1 看功能。

### P1 核心 6 项 — 目标：换底座后原功能不回归

| 项 | 内容 |
|---|---|
| 动作 | 保持 P0 的模块不动，直接用菜单 |
| 检查 | ① 第 7 大类能打开、翻页/切换正常；② 触摸能点菜单项；③ 关掉菜单能回到拍摄；④ 拍一张 → 回放看图；⑤ 回放里左右翻 |
| 判据 | 全部正常，且日志里 `SDK_TAB7_MLT_HITS` 递增、无 `SDK_TAB7_INSTALL_ERR` |
| 重点 | **回放**是 P5 时代必崩的地方（GetDispType 绑错符号）；本版已删该钩子，应当平稳 |
| 异常 | 黑屏/重启循环 → 拔电池 30 s → 上电确认恢复 → 记录现象 → 停 |

### P2 新功能（gesture + LUT 只读）— 门文件 `addon_new`

```powershell
.\test.cmd -So build\addon_all.so -Gates new
```

| 检查 | 判据 |
|---|---|
| 双指/滑动 | 只在**菜单层**生效；拍摄界面不串手势 |
| LUT 只读 | 插一张放着 `.cube` 的卡，日志出现 LUT 条目数/名字；**不写任何东西** |
| 失败即停 | 判 FAIL 就 `.\test.cmd -Quit`，不要继续开新功能 |

### P3 构图网格（**只收集证据，不期待成功**）— 门文件 `addon_grid`

```powershell
.\test.cmd -So build\addon_all.so -Gates new,grid    # 日志自动落到 build\last.log
```

预期看到 `SDK_MASK_MISMATCH=<16 进制>`。把这一行发我 —— 它给出的是 R3 槽地址在 R3A 上的
**实际内容**，配合下面两条，就能把 9 条定死：

1. 这条日志（槽现值）；
2. 同一份 `--status` 里的 `/proc/<pid>/maps`（确认 vu2 基址）；
3. 若愿意，再跑一次把 `addon_grid` 去掉（P2 状态），确保不叠加。

> 这一步**不写内存**（校验失败直接返回），可以放心做。

### P4 LUT 写入 — 本次**不做**

`fl4` 的 5 个内核 VA 未验证，且写入改的是 DSP 侧数据。等 P3 的只读结果出来、
`lut_probe` 在真机上确认布局之后再单独排期。

---

## 3. 日志判读（不要肉眼扫，跑工具）

```powershell
# 注入后 test.ps1 已自动导出 build\last.log
& $py tools\addon_log.py log.txt      # 0=PASS 1=WARN 2=FAIL
```

| 键 | 含义 | 期望 |
|---|---|---|
| `SDK_A7R3A_PORT_ALIVE` | 模块启动 | 必须出现 |
| `SDK_PF_BAD` | preflight 失败数 | **必须 0** |
| `SDK_PF_BAD_AT=<名> rc=<-n>` | 哪个槽、什么原因 | 不出现 |
| `SDK_TAB7_INSTALL_ERR` | 菜单装不上 | 不出现 |
| `SDK_FB_FAIL` | 帧缓冲打不开 | 不出现 |
| `SDK_MASK_MISMATCH` | 网格槽不匹配 | 仅 P3 允许出现 |
| `SDK_TAB7_MLT_HITS` / `SDK_MTOUCH_TAPS` | 钩子真的在被调用 | 操作后递增 |

`rc` 含义：`-1` 库没加载 · `-2` 被重定基标为禁用 · `-3` 槽不可读 · `-4` 槽里不是代码地址。

---

## 4. 熔断与回滚

| 现象 | 处置 |
|---|---|
| 黑屏 / 卡死 | 拔 USB → 拔电池 30 s → 空载上电；能恢复就记"异常但可恢复" |
| 重启循环 | 同上；恢复后**不再注入**，先看日志 |
| 相机发烫 | 立即断电，检查是否短接 |
| 连续两次同类异常 | **停止当天测试**，写记录 |

**回滚只有一条命令**，且始终有效（模块在 RAM 里）：

```powershell
.\test.cmd -Quit
```

拔电池 = 最彻底的复位；A7R3A 没有可重刷固件，所以**永远不碰 flash** 是硬约束，
本次流程里也没有任何一步会写 flash（`/tmp_bt` 是 tmpfs，deploy 有硬校验）。

---

## 5. 风险登记

| # | 风险 | 触发点 | 后果 | 缓解 |
|---|---|---|---|---|
| 1 | 注入器回落 A7R3 偏移 | `--check` | dlopen 跳错地址 → 崩 | 出发前必查 0xBB1/0xDED |
| 2 | 某条偏移在真机上不对 | P0 preflight | 该功能不生效 | preflight 只读报告 + 模块 fail-closed |
| 3 | 菜单钩子与原生 UI 冲突 | P1 | 卡菜单 | `--quit` 立即卸载；不写任何持久状态 |
| 4 | 手势串到拍摄界面 | P2 | 误触 | 单独门文件，可去掉 `new` 重注 |
| 5 | 网格槽误改 | P3 | 理论上不会（有校验） | 校验失败即返回，且单独门文件 |
| 6 | 误开 LUT 写入 | P4 | 改 DSP 数据 | 本次不排期 |

---

## 6. 明天的顺序（一句话版）

```
--check 对偏移  →  P0 注入 core 看 PF_BAD=0  →  P1 用一遍菜单/拍摄/回放
→ P2 开 new 试双指 + LUT 只读  →  P3 开 grid 只收 SDK_MASK_MISMATCH  →  收工
```

每一步之间都可以 `--quit` 归零；**任何 FAIL 就停在那一步**，把 `log.txt` 发我。




