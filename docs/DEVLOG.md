# 开发日志

> 只记录开发过程与遗留项；使用说明见 [README](../README.md)，完整版本史见 [CHANGELOG](CHANGELOG.md)。

---

## 2026-12-13 · 修复包围对焦菜单整页空白（V1.79，本地累计版，未推送）

### 现象（V1.78 实机反馈）

> 第三页第五行是有二级箭头的行，但**标题空白**；点进去，二级菜单里**每一行标题全空**。

功能代码本身是对的（13 条偏移都验过），只是**一个字都显示不出来**。

### 根因：合成串 id 漏出了钩子窗口

`tab7_text_setstr_hook()` 是唯一的翻译入口，它的闸门写死了一个上界：

```c
if (res_id >= STR_SYN_BASE && res_id <= 0x7f0101ffu && ...) {   /* V1.78 及以前 */
        utf8 = lookup_synthetic_utf8(res_id);
        if (!utf8) utf8 = "?";                                  /* 未知 id 至少显示 ? */
        g_real_text_setstr_cstr(sprite, utf8);
```

V1.78 的包围对焦串分配在 `0x7f010220..0x25b` —— **整段在窗口外**，于是走的是 else 分支：

```c
    g_real_text_setstr_id(sprite, res_id);      /* 原样交给固件 */
```

固件的资源表里没有 `0x7f010220` 这个号，`setString(id)` 于是画出空串。**不崩、不打日志**，
所以上机只能看见"空白行"。

### 为什么连备用文字都没有

钩子里本来有 `if (!utf8) utf8 = "?";` 这层兜底，但它只在窗口**内**才走到。窗口外直接透传，
兜底自然失效 —— 这也是为什么"整页空白"而不是"问号"。

### 编译器还帮了倒忙

`res_id <= 0x1ff` 与 `res_id >= 0x220` 是互斥条件，编译器据此把整段 FB 查表、以及
`fb_shots_labels` / `fb_step_labels` 两张标签表全部判定为死代码删除。铁证：

| | 大小 |
|---|---|
| V1.78（缺陷版）`addon_lut.so` | 768,548 B |
| V1.79（修复版）`addon_lut.so` | 771,952 B |
| 差 | **+3,404 B** = 被删掉的那段 |

也就是说：**功能"编译进去了"这件事不能靠肉眼读代码确认**，要看二进制的体积有没有按预期增长。

### 修复

1. 新增窗口上界常量，替换掉魔法数字：

```c
#define STR_SYN_BASE 0x7f010000u
#define STR_SYN_END  0x7f010400u   /* 上界不含 */
...
if (res_id >= STR_SYN_BASE && res_id < STR_SYN_END && g_real_text_setstr_cstr) {
```

2. 把「id 必须在窗口内」变成**编译期**约束：

```c
_Static_assert(STR_SYN_FB_GRP_G < STR_SYN_END, ...);
_Static_assert(STR_SYN_FB_SHOTS_BASE + A7R3_FB_SHOTS_COUNT <= STR_SYN_END, ...);
_Static_assert(STR_SYN_FB_STEP_BASE + A7R3_FB_STEP_COUNT <= STR_SYN_END, ...);
_Static_assert(STR_SYN_WIFI5G_CH161 < STR_SYN_END, ...);
_Static_assert(STR_SYN_LUT_PACK_BASE + A7R3_LUT_MAX_PACKS + 1u <= STR_SYN_END, ...);
```

以后再加块（视频增强 0x260+、显校 0x2c0+ 之类）只要越界，构建就失败，不会等到上机才发现。

### 同类历史问题（同一个病根）

| 版本 | 现象 | 原因 |
|---|---|---|
| V1.73 | 「LUT 高光」标题空白 | 新 id 落在 LUT 行块 `0x100..0x140` 内，被当成 look 名越界返回空串 |
| V1.78 | 包围对焦整页空白 | 新 id 落在处理窗口 `<= 0x1ff` 之外，被透传给固件 |

两次都是"id 分配"出错，两次都**不崩不报**。所以这次不只修窗口，还加了静态断言。

### 上机验收

1. 第 7 大类 → 第 3 页第 5 行应显示 **「包围对焦设置」**（不再是空白行）；
2. 点进去 6 行标题齐全：开始包围对焦 / 拍摄张数 / 对焦步幅 / 步进方向 / 照片以组显示 / 拍完回原点；
3. 张数、步幅两项点开后标签是 `3张…99张` 与 `1 步…10 步`；
4. 其余功能（LUT 页、WiFi 行、版本行）照旧。

---

## 2026-12-13 · 包围对焦（V1.78，本地累计版，未推送）

### 上游实现

`a7r3_focus_bracket.c`（1278 行）自带一个 worker 线程：菜单只负责「开始/停止」和五个参数，
线程负责「等快门 → 推/拉焦点 → 再等快门」的循环。它做三件事：

1. 用 `CmnViewModelWrpStlRecCapture` 的 `StartStillCaptureFromUMRem` / `stopCapture` /
   `captureStatus` 触发并等待一次拍摄；
2. 用 `CmnViewModelWrpCameraWPHFocusDrive::setFocusWaterHousing(spd, dir)` 推/拉焦点，
   用 `CmnViewModelWrpCameraFocus::getFocusDistance()` 确认焦点真的动了（脉冲数按步幅查表）；
3. 用 libObj 上 `MprIf::PreRegisterDcfContentSync` / `EndContentGrouping` / `WriteStill`
   三个 GOT 槽把同一轮照片并成原生连拍组（「照片以组显示」）。

### 偏移：13 条，全部可证明

七个 viewUnified2 函数都能用 mangled 名在 R3A 的 `.dynsym` 里直接找到，三个 libObj 槽是
`JUMP_SLOT` 重定位、三个 libmpr 函数同样按名命中 —— 没有一条需要靠 delta 或猜：

```
PASS VU2_WPH_FOCUS_DRIVE   0x2E8F0D  (R3 0x2E8DED)
PASS VU2_GET_FOCUS_MODE    0x3D1ACD  (R3 0x3D19AD)
PASS VU2_SET_FOCUS_MODE    0x3D1A2D  (R3 0x3D190D)
PASS VU2_GET_FOCUS_DIST    0x3D1D45  (R3 0x3D1C25)
PASS VU2_STOP_STILL_CAP    0x3CE699  (R3 0x3CE579)
PASS VU2_CAPTURE_STATUS    0x3CE801  (R3 0x3CE6E1)
PASS VU2_START_CAP_UMREM   0x3CE851  (R3 0x3CE731)
PASS LIBOBJ_MPR_PREREG_DCF_GOT 0x121B6C0 / END_GROUP 0x121BDB4 / WRITE_STILL 0x121C2F4
PASS LIBMPR_PREREG_DCF_REAL  0x872BC1 / END_GROUP 0x86D609 / WRITE_STILL 0x86D56B
```

注意 `WriteStill` 有两个重载：`(WriteStillParam*, StillInfo*, ulong)` 与
`(WriteStillParam*, ulong)`。上游用的是三参数那个（`0x86D56B`），四参数名写错就会调到
另一个重载上——所以解析器里把完整 mangled 名写死，不靠前缀匹配。

**删掉的 4 个死宏**：`VU2_STEP_FOCUS_NEAR/FAR`、`VU2_START_STILL_CAP`、`VU2_SIRCS_CAPTURE`
在 v3.10 源码里各出现 **1 次**（就是 `#define` 那行）。前两个还没有符号可查，
留着等于给下一个维护者留一颗"看起来能用、其实从未验证"的雷，所以连同注释一起删了。

### 两处 R3A 适配（这是本轮唯一改上游行为的地方，都加了注释）

1. **快门心跳**：上游把 `g_shot_event_seq++` 放在 mode 判断**之外**，我们的 shutter_sfx
   当时是 `if (mode != OFF && msg && ...)` 包住整段。若照搬，用户不开快门音效时计数永远
   不动，包围对焦就永远等不到快门。所以把条件结构改成与上游一致（计数无条件、音效触发
   仍在 mode 分支里），并补 `a7r3_shutter_sfx_get_shot_seq()`。
2. **PLT 判据**：上游判「GOT 槽还没解析」用的是 `cur == plt0`。glibc ARM 实际上把**该符号
   自己的 PLT 桩**写进槽里，不等于 PLT0；我们的 libObj 也没有 `BIND_NOW`。所以改成
   「落在 `.plt` 窗口（0x8000 字节）内即视为未解析」，语义不变、判据更准。

### 落点

| 文件 | 改动 |
|---|---|
| `local/modules/a7r3_focus_bracket.c` / `.h` | 上游整文件；18 个地址换成 `#include "a7r3a_offsets.h"`，删 4 个死宏，加 PLT 窗口判据 |
| `tools/port_patches.py` | shutter_sfx 三条补丁（静态计数 / 钩子重构 / getter+声明），`STRICT` 增到 10 条、`ONCE` 4 条 |
| `tools/resolve_table.py` | 13 条（7 vu2 func + 3 libobj got + 3 libmpr func） |
| `local/modules/a7r3_native_tab7.c` | 第 3 页第 5 行「包围对焦设置」子菜单（6 行）、proc `0x7f22..0x7f28`、串 `0x220..0x25b`、get/set/exec、`do_reset_all` |
| `local/a7r3a_entry.c` | `a7r3_focus_bracket_install()` / `remove` |
| `local/a7r3a_stubs.c` | 16 个弱桩（`-Core` / `-Release`） |
| `build.ps1` | 完整版加 `a7r3_focus_bracket.c` + `-DA7R3_FB_ENABLE_TOAST=1`（仅完整版） |

### 踩到的编译坑（记一笔）

`DECL_TOGGLE_ITEM(g_fb_shots, …)` 会生成 `g_fb_shots_recs` / `g_fb_shots_props`，与
`init_seq_opt_table` 需要的「选项表」同名 → 类型冲突。上游用的是 `g_fb_shots_opt_*`，
改名后正常。以后加 `init_seq_opt_table` 的表，一律用 `<name>_opt_*`。

### 上机验收

1. 第 7 大类 → 第 3 页：**5 行**，第 5 行「包围对焦设置」，点进去 **6 行**；
2. 设张数 3、步幅 2、方向 近→远 → 点「开始包围对焦」→ 自动退回取景并出现提示框；
3. 对好焦点 → 半按+快门：应连拍 3 张，每张之间焦点明显前移；
4. 日志：`SDK_FB_READY=1`、`SDK_FB_SHOT=n/3`、`SDK_TAB7_FBSTART=1`；
5. 拍完（「回原点」开）→ 焦点回到起始位置；
6. 再点一次「开始」前，菜单标题应已变回「开始包围对焦」（运行中显示「停止包围对焦」）；
7. 运行中按 MENU → 立即中止，日志 `SDK_FB_CANCEL_KEY`；
8. 若显示未就绪或按开始没反应 → 把 `SDK_FB_READY=` 与最后几条 `SDK_FB_*` 发我。

> 已知：对焦包围依赖快门音效模块的 RecCnt 钩子做心跳（`addon_nosfx` 会让它退化）。

---

## 2026-12-13 · 5GHz WiFi 多信道（V1.77，本地累计版，未推送）

### 上游实现（读一遍再动手）

`a7r3_wifi5g.c`（371 行，v3.10）不碰固件文件，只做两件事：

1. **虚拟化 NVRAM 回读**：拦 Wi-Fi 栈自己调用的 `Backup_*` GOT 槽（`libWlanResource`
   两个、`libNetService` 两个、`libInfraNfc` 一个），按三个 backup id 返回"5GHz 已启用 /
   表索引 2 / 频段 0x02 + 信道"；写回则直接吞掉。
2. **改频段立即数**：`libNetService.so` 的 `NsP2PStartGroupOwner` 路径上三处
   `movs r0,#1` / `movs r1,#1`（2.4G），启动 5G 前置 `0x02`，关闭复位 `0x01`；
   改完 `mprotect` 复位 + 刷 icache。

### 偏移：三个"与 R3 相同"，两个"必须重解"

先把 13 个硬编码地址全部搬进 `tools/resolve_table.py`（新增 4 个库、9 条 got/func），
再让解析器给出 R3A 的值：

| key | R3 | R3A | 判定 |
|---|---|---|---|
| `LIBBKP_READ_REAL` | `0x1205` | `0x1205` | PASS（libbackup 与 R3 同） |
| `LIBBKP_READ_4B_REAL` | `0x1235` | `0x1235` | PASS |
| `LIBBKP_WRITE_REAL` | `0x1359` | `0x1359` | PASS |
| `LIBBKP_NREAD_REAL` | `0x169d` | `0x169d` | PASS |
| `WLR_BACKUP_READ_GOT` | `0x8210` | `0x8210` | PASS |
| `WLR_BACKUP_READ4B_GOT` | `0x8384` | `0x8384` | PASS |
| `NFC_BACKUP_NREAD_GOT` | `0xe360` | `0xe360` | PASS |
| `NS_BACKUP_READ_GOT` | `0xa7228` | **`0xa7288`** | PASS（**位置变了**） |
| `NS_BACKUP_WRITE_GOT` | `0xa7fb0` | **`0xa8010`** | PASS（**位置变了**） |

这正是施工单红线第 3 条要防的：`libNetService` 的 GOT 布局在 R3A 上整体后移了约
`0x60`，照抄 R3 会把两个钩子写到相邻符号的槽上——那种错误在日志里看不出来，
只会表现成"起了 5G 但信道不对/写回被吞"。

4 处 `.text` 位点没有符号可查，所以给解析器加了 **`kind="bytes"`**：给定期望字节
（`d3 4a 00 23` / `01 20` / `01 20` / `01 21`），在目标偏移逐字节比对，输出
`BYTES_OK` / `BYTES_MISMATCH`。四条全 `BYTES_OK`，说明该函数在 R3A 上与 R3 是同一份代码。

### 落点

| 文件 | 改动 |
|---|---|
| `local/modules/a7r3_wifi5g.c` / `.h` | 上游整文件；13 个地址换成 `#include "a7r3a_offsets.h"`，`BKP_ID_*` 留在文件内 |
| `tools/resolve_table.py` | +4 库、9 条 got/func、4 条 bytes、新增 `kind="bytes"` 分支 |
| `tools/gen_header.py` | 新库加入 `ORDER`/`LIBDOC`，生成独立段 |
| `local/modules/a7r3_native_tab7.c` | 第 2 页插入第 3 行「5GHz WiFi」六档（页 4→5 行）、proc `0x7f21`、串 `0x175..0x17b`、get/set hook、`do_reset_all` |
| `local/a7r3a_entry.c` | `a7r3_wifi5g_install()`（staple 之后）/ `remove` |
| `local/a7r3a_stubs.c` | 9 个弱桩（`-Core` / `-Release` 用） |
| `build.ps1` | 完整版加 `a7r3_wifi5g.c`（Release 不含：保守包保持原样，该行显示"未就绪"） |

### 失败闭环

`a7r3_wifi5g_install()` 逐项校验：`libbackup/libWlanResource/libNetService/libInfraNfc`
都存在 → 5 个 GOT 槽可写 → anchor 与三处 imm8 字节匹配，**全部通过才挂槽**。
任何一步失败：`SDK_WIFI5G_READY=0`，`ready=0`，菜单行说明变「Wi-Fi 模块未就绪」，
内存一个字节都没改。移除时按保存的原始值还原全部 GOT 槽。

### 默认值与持久化

默认「关闭」；没有 `CONFIG.CFG`，重新注入后回到关闭（`config` 模块落地后再接）。

### 上机验收

1. 第 7 大类 → 第 2 页：**5 行**，第 3 行「5GHz WiFi」；点开是 6 档；
2. 选「信道 149」→ 退出菜单 → 重开 Wi-Fi 传输 → 手机应看到 5GHz 热点（信道 149）；
3. 日志：`SDK_WIFI5G_READY=0x10000`、`SDK_WIFI5G_MODE=0x495`（mode 4 → ch 149）、
   `SDK_WIFI5G_HITS` 随连接请求增长；
4. 选「关闭」→ 重开传输 → 回到 2.4G；`SDK_WIFI5G_MODE=0x0`；
5. 拔电池 10 秒 → 完全恢复原厂（不写 Flash）；
6. 若显示「Wi-Fi 模块未就绪」→ 把 `SDK_WIFI5G_READY=` 与是否出现 `SDK_WIFI5G_MPROT=FAIL` 发我。

---

## 2026-12-13 · 去掉「Fn 触摸」状态行（V1.76，本地累计版，未推送）

### 起因

V1.74 加的那一行「Fn 触摸：已装载/未装载」是为了定位「选择栏在屏上却点不动」——
当时需要一眼看出 Fn 四个槽到底挂没挂上。V1.75 上机验收通过后，用户要求删掉。

### 改动（只动菜单层）

| 位置 | 之前 | 现在 |
|---|---|---|
| 第 2 页 | 5 行（音效子菜单 / STAPLE / 恢复默认 / 插件版本 / **Fn 触摸**） | **4 行**（去掉最后一行） |
| 「插件版本」状态行 | `内核 ABI x · Fn 触摸已装载/未装载 · 菜单触摸开/关` | `内核 ABI x · 菜单触摸开/关` |
| proc id | `0x7f20 = PROC_ID_EXT_FNSTAT` | 已删；`PROC_ID_EXT_MAX` 回到 `0x7f1f` |
| 合成串 | `0x7f010174 = STR_SYN_FN_T`（+ 32 字节 `g_fn_title` 缓冲） | 已删，**id 0x174 空出** |

节点数组同步收缩：`g_p2_nodes[5] → [4]`、页节点子数 `5 → 4`。

### 保留的东西（别一起删）

- `a7r3_menu_touch_fn_hooked()` 与 `SDK_FNTOUCH_VIEW/STATE/SUB/VALID` 诊断日志**照旧**：
  它们不在菜单里，是排查 Fn 触摸/ A5 的唯一证据链；本版只是不再把状态摆到菜单上。
- Fn 2×6 点选、A5 上半屏后拨轮的功能代码一行未动。

### 上机验收

1. 第 7 大类 → 第 2 页：**4 行**，最后一行是「插件版本 V1.76」；
2. 高亮「插件版本」：状态行只有 `内核 ABI x · 菜单触摸开/关`；
3. Fn 2×6 点选、A5 上半屏滑动仍正常（功能没删，只是不显示状态）。

### 产物

| 文件 | 大小 | 说明 |
|---|---|---|
| `addon_lut.so` | **657,292 B** | −1,568 B；SHA-256 `9efb293d…7c5d9e`；强未定义 0 |
| `addon_release.so` | **510,516 B** | −1,580 B；SHA-256 `40fdd880…0eeebb`；强未定义 0 |
| `addon_core.so` | 513,276 B | −1,564 B（三个配置同步缩小，符合"只删一个行/两段串 + 缓冲"） |
| `a7r3_fl4_r3a.ko` | 22,836 B | 未改 |

---

## 2026-12-13 · A5 上半屏滑动 = 后拨轮（V1.75，本地累计版，未推送）

### 起点

V1.74 的遗留项写着「A5 上半屏滑动=后拨轮未接（上游 `gesture.c` 有 61 行成品，
本仓 `a7r3_menu_touch_fn_dial_step()` 已实现，只差调用者）」。本轮把它接上。

### 上游差异（实测，不是推测）

| 对比 | 结果 |
|---|---|
| 本仓 `vendor/` 基线 | `f3254f5`（= 上游 LUT 那个提交） |
| 上游 v3.10 | `2deb2b4`；其中 `84d19d1 feat(touch): add Fn menu touch selection and upper-half swipe rear-dial control` 早于它、晚于我们的基线 |
| `vendor/gesture.c` → 上游 `2deb2b4` | **52 增 / 9 删**；9 条「删除」其实是 `GES_IDLE` 里原 9 行初始化被包进 `else` 后的缩进位移，不是删功能 |

所以这一段只能前向移植，不能靠刷新 vendor 拿到（vendor 是冻结基线）。

### 做法

7 条文本补丁进 `tools/port_patches.py`（常量 / 枚举 / statics / 复位 / `GES_IDLE` 分支 /
新 `case` / 抬指分支），排布照上游，只额外加两样：

- `static unsigned g_fn_steps;` + `SDK_GES_FNSTEP=` —— 上机验收要有证据，否则
  「滑了没反应」与「闸门根本没进」分不开；
- 两段注释，写明 `fn_belt_open()` 在本机语义是「上层面板已打开」。

### 验证（这次是可证明的）

把移植后的 `build/src/modules/a7r3_gesture.c` 与上游 `2deb2b4` 的同一文件逐行比对：

```
upstream lines=467  ours=476
ours-only=9  upstream-only=0        ← 上游一行不缺
  + 2 段注释（3 + 1 行）
  + static unsigned g_fn_steps; …
  + GES_IDLE 分支内 1 行注释
  + g_fn_steps++;  + SDK_GES_FNSTEP 日志
```

`upstream-only=0` 是这条移植的硬证据：行为与上游完全一致，不存在「少一条分支」。

### 构建硬化（顺带补的洞）

`port_patches.py` 原来的失配行为是 `print("!! pattern not found")` 然后**继续**，
`build.ps1` 又不看它的退出码 —— 锚点一旦漂移，会安静地产出「能注入、功能静默失效」的 `.so`。
本版补上：

1. `port_patches.py`：新增 `STRICT` 列表（7 个必需标记）与 `ONCE` 列表（2 条唯一性断言：
   同一段补丁若因半改状态被应用两次，`ONCE` 会以 `!! DUPLICATED 2x` 拦下），缺失时打印
   `!! REQUIRED not applied: <file>: <marker>` 并 `return 2`；
2. `build.ps1`：跑完 `tools\port_patches.py` 检查 `$LASTEXITCODE`，非 0 直接 `throw`。

后续每个移植批次都往 `STRICT` 里加自己的标记。

### 门本身的反向测试（两道都实跑过）

| 构造 | 期望 | 实测 |
|---|---|---|
| 取 vendor 原始 `gesture.c`，把枚举锚点改成 `GES_WAIT_ALL_UP\n} ;` | 补丁失配 → 退出 2 | `!! REQUIRED not applied: … '    GES_FN_SWIPE'` → **EXIT=2** |
| 先在干净树打完全部补丁，再把 `case GES_FN_SWIPE:` 改名（模拟半改状态）| 重复应用被拦 → 退出 2 | `!! DUPLICATED 2x: … dial_step(…)` → **EXIT=2** |
| 正常 `build/src` | 通过 | `strict gate: 7 required marker(s) present, 2 unique` → **EXIT=0** |

第一版 `ONCE` 曾经选错标记（拿 `case GES_FN_SWIPE:` 当唯一性锚点）：改名后重新应用会把标记
"恢复"成 1 次，测试静默通过。换成补丁体内部的 `dial_step(…)` 行才真正生效 —— 这也是把
反向测试跑一遍的价值。

### 产物

| 文件 | 大小 | 说明 |
|---|---|---|
| `addon_lut.so` | **658,860 B** | +1,528 B；SHA-256 `6c0cf5d4…f3007d`；强未定义 0 |
| `addon_release.so` | **512,096 B** | +1,544 B；SHA-256 `374c6f00…1e0744`；强未定义 0 |
| `addon_core.so` | 514,840 B | **与 V1.74 同大小**：Core 配置本就不编 gesture（反证改动只落在 gesture） |
| `a7r3_fl4_r3a.ko` | 22,836 B | 未改；复核 `e_flags = 0x05000200`、`.bss = 330,496 B` |

从当前源码连编两次，`addon_lut.so` 的 SHA-256 完全一致（可复现）。

### 失败模式

- 不打开 Fn 上层面板时，上半屏左右滑**仍走原厂滑动/翻页**（闸门要 `belt_open()`）；
- 关掉「菜单触摸控制」→ `fn_belt_open()` 直接返回 0 → A5 一起失效（触摸与 A5 同源，符合预期）；
- 若手感无步进：先看 `SDK_GES_FNSTEP` 是否出现，再看 `SDK_FNTOUCH_SUB` 是否有 2/3；
  两者都正常仍无步进，则是 `fn_dial_step()` 内部的 Fn action 注入没被固件接受。

### 上机验收清单

1. Fn → 选一项 → 打开上层面板 → 上半屏左右滑：参数应逐档变化；
2. `test.ps1 -Log` 里 `SDK_GES_FNSTEP` 递增，次数与手的滑动次数相当；
3. 同一面板**下半屏**滑动：不应步进（`y >= 304`）；
4. 关掉「菜单触摸控制」再试：完全无动作，也不误改参数；
5. 退出 Fn 后，回放里左右滑页 / 双指放大仍正常（原 gesture 状态机未被破坏）。

---

## 2026-12-13 · Fn 选择栏点击生效（V1.74，本地累计版，未推送）

### 实机日志（`test.ps1 -Log`，V1.73 注入后）

```
SDK_FNTOUCH_HOOKED=0x1        ← 4 个槽都挂上
SDK_FNTOUCH_HOOK=0x1
SDK_FNTOUCH_VIEW=0x2808da60   ← 视图对象确实出现（0x2813e7a8 / 0x89dd030 是重建后的）
SDK_FNTOUCH_STATE=0x1
SDK_FNTOUCH_STATE=0x2         ← 状态门槛能过
SDK_FNTOUCH_VALID=0x0
SDK_FNTOUCH_VALID=0x1         ← fn_view_valid() 至少一次为真
SDK_FNTOUCH_SUB=0x0
SDK_FNTOUCH_SUB=0x1           ← 从来没有 2 / 3
SDK_MTOUCH_TAPS=0x1 … 0x26    ← 点击确实进到轮询
（没有任何一条 SDK_FNTOUCH_TAP / _RES）
```

结论：钩子、视图、state 全对，**唯一不成立的是 `sub`（`+0x360`）**。

### 根因：`+0x360` 的语义

施工单 §3.4-5 让用 `fn_belt_open()`（`sub == 2 || 3`）做点击闸门。但原生 select 体
`0x1942C6` 里可以看到：

```
ldr.w r3,[r4,#0x360] ; cmp r3,#2 ; bne …   ← 2 表示"上层面板已经打开"
…（打开完全部东西后）
movs  r3,#1 ; str.w r3,[r4,#0x360]          ← 收尾时自己写成 1
```

即 **1 = 选择栏显示中，2 = 上层面板已打开**。所以 `sub==2/3` 是"上层开着"，不是"栏在屏上"，
闸门永远为假 → 点击被漏到最后那道 `process_one_tap()`（设置菜单未打开，什么都不做）。

上游真正的 tap 路径用的是 `fn_view_valid()`（vptr + `state==2`），`fn_belt_open()` 只给
"上半屏滑动模拟后拨轮"（A5）用。

### 改动

- `a7r3_menu_touch_tick()`：闸门 `a7r3_menu_touch_fn_belt_open()` → `fn_view_valid(&fn_vp)`，
  `handle_fn_tap()` 直接用这个指针；注释写清 `+0x360` 的真实语义。
- `a7r3_menu_touch_fn_belt_open()`：保留（A5 用），注释改为"上层面板已打开"。
- `try_hook_fn()`：`SDK_FNTOUCH_NO_VU4` 只打一次（tick 每 250 ms 探测，原来会刷屏）。
- 版本行：实测 **exec 行不渲染高亮说明行**（V1.73 的"高亮了没出现"就是这个），
  所以第 2 页新增第 5 行 **「Fn 触摸：已装载 / 未装载」**，状态写在标题里（每次渲染现拼）。

### 结构核对

`g_p2_nodes` 大小 `0xC8 = 5×40`、`g_p2_ptrs` `0x14 = 5 ptr`、`g_p2_fnstat_recs` `0x48 = 6×12`、
`g_fn_title` 32 B —— 版本行/状态行都在树里。

### 遗留（本轮明确不做）

- **上层选项面板没有触摸**。上游也只做了 2×6 这一层：整份 `a7r3_menu_touch.c` 里只有一个
  Fn 命中测试（`y 304..428`、`x/107`），上层只在选中后被 `open_upper`/`update_arrows` 打开。
  当前上层列表用机身方向键 / 后拨轮 / OK 操作；再点同一格或换一格仍可重新打开。
- **A5（上半屏左右滑 = 后拨轮）未接**。上游 `84d19d1` 的 `gesture.c` 已经有
  `FN_SWIPE_SPLIT_Y 304` / `FN_SWIPE_STEP_PX 46` / 冷却 55 ms 的 `GES_FN_SWIPE`；
  本仓 `a7r3_menu_touch_fn_dial_step()` 已实现（含 12 ms 键触发与 120 ms 结果等待），
  差的是手势侧的调用者。接法：整文件覆盖 `local/modules/a7r3_gesture.c`（不动 vendor）。
- **上层直点**（点第几行就选第几项）需要新一轮逆向：定位上层列表对象、行数 / 当前行 /
  每行 item id 的偏移，再像菜单弹窗那样合成 UP/DOWN+OK。未开始。

### 产物

`addon_lut.so` **657,332 B**、`addon_release.so` **510,552 B**、`addon_core.so` 514,840 B，
三者强未定义均 0；内核模块未改（仍 V1.71.2 / 22,836 B）。

---

## 2026-12-12 · 菜单显示插件版本号 + Fn 触摸诊断（V1.73，本地累计版，未推送）

### 起因

注入 V1.72 后实机反馈「Fn 触摸无效」，但无法确认相机里跑的是不是当前这一版 `.so`。
所以先加一条**只读版本行**把"版本对不对"变成一个可视事实，再加一组 Fn 专用诊断日志。

### 版本行（第 7 大类 → 第 2 页，第 4 行）

- 走现成的 `DECL_EXEC_ITEM`（style 4）+ 空子节点，模板与 V1.50 的「打开实时 LUT 浮窗」那一行完全相同；
  扩展 proc 在 `mgr_exec_hook` 里落到 `default: return 1`，所以按下去只在日志留一条
  `SDK_TAB7_EXEC=0x7f1f`，不改任何设置。
- 新 id：`STR_SYN_VER_T/G = 0x7f010172/0x173`（0x172..0x19f 是空档，避开 LUT 行块 0x100..0x140）、
  `PROC_ID_EXT_VERSION = 0x7f1f`（`PROC_ID_EXT_MAX` 同步 0x7f1f）。
- 标题由 `A7R3A_BUILD_VERSION` 拼出（当前 `"V1.73"`），说明行每次渲染时现拼：
  `内核 ABI x · Fn 触摸已装载/未装载 · 菜单触摸开/关`，所以它同时是一个运行状态读数。
- 结构改动只有：`g_p2_nodes[3]→[4]`、`g_p2_ptrs[3]→[4]`、页节点子数 3→4、多一个 `zero_node`。
  符号核对：`g_p2_nodes` 大小 `0xA0 = 4×40`、`g_p2_ptrs` 大小 `0x10 = 4 ptr`、
  `g_p2_ver_recs` `0x48 = 6×12`、`g_ver_title` 40 B、`g_ver_guide` 96 B。

> 构建时踩到一个"看不见但没坏"的坑：`"插件版本 "` / `"内核 ABI "` / `"V1.73"` 都是
> **10 字节以内的常量**，被 `-O2` 折叠成立即数写入了缓冲区，所以 `.so` 里**搜不到这些字节**；
> 而 `" · Fn 触摸"`、`"已装载"`/`"未装载"` 仍以字面量出现。判断功能是否编译进去要看符号
> （`g_p2_ver_props` / `g_ver_title` 等），不能只看 `strings`。

### Fn 触摸诊断日志

`a7r3_menu_touch_fn_report()`，由 entry 的 STAT 块每秒调用一次，**只有"尚未 hook"或
"Fn 视图指针非 0"时才输出**，平时不刷屏：

| 日志 | 期望 | 说明 |
|---|---|---|
| `SDK_FNTOUCH_VIEW` | 非 0 | Fn 视图指针；一直 0 ⇒ 事件钩子一次都没进过（EV 槽没命中或视图类不对） |
| `SDK_FNTOUCH_STATE` | `=2` | 对象 `+0x04`；`fn_view_valid()` 的门槛 |
| `SDK_FNTOUCH_SUB` | `=2/3` | 对象 `+0x360`；`fn_belt_open()` 的门槛 |
| `SDK_FNTOUCH_VALID` | `=1` | 综合判定 |

配合 `SDK_FNTOUCH_HOOKED` / `SDK_FNTOUCH_HITS` 就能区分四类原因：
版本不对（连版本行都没有/不是 V1.73）、vu4 没找到（`_NO_VU4`）、槽对不上（`_MISMATCH`）、
钩子进了但状态门槛不过（`VIEW` 非 0 而 `VALID=0`）。

### 产物

`addon_lut.so` **656,788 B**、`addon_release.so` **510,008 B**、`addon_core.so` 514,292 B，
三者强未定义均 0；内核模块未改（仍 V1.71.2 / 22,836 B）。

---

## 2026-12-12 · 取景页 Fn 菜单 2×6 触摸点选（V1.72，本地累计版，未推送）

### 来源

上游 v3.10 的 `84d19d1`（`src/modules/a7r3_menu_touch.c` +356 行 / `.h` +4 行）。
同一 commit 还改了 `a7r3_gesture.c`（上半屏滑动模拟后拨轮）——属 A5，**本轮不做**。
克隆到 `C:\dsh workspace\kevin-upstream`（`main` = `64ef59a`，`2deb2b4` 含该 commit）。

### 集成策略：追加块

`local/modules/a7r3_menu_touch.c`（本仓是上游老版本的分叉，1225 行）与上游新版差 600 行左右，
其中大量是 A7R3A 专有逻辑（categorized 二级弹窗、`handle_custom_cat_step`、`popup_scroll`、
`VU2_POPUP_ROWS` 修正、右下角返回）。整体替换会把这些全推掉（前两次返工就是这么来的），
所以：

- 顶部加 16 条 `#define` + 5 个函数指针 typedef + `FN_CMD_*` + 一整套 `g_fn_*` 状态；
- 在 `wait_int_eq()` 之后插入一个独立块：`clear_fn_refs` / `fn_sync_upper_label` /
  `hook_fn_d1,d0,ev,action` / `fn_view_valid` / `try_hook_fn` / `handle_fn_tap` /
  `a7r3_menu_touch_fn_belt_open` / `_fn_dial_step` / `_fn_hooked` / `_fn_hits`；
- `install()` 末尾调用 `try_hook_fn()`（**失败不影响既有菜单触摸**，Fn 只是子功能）；
- `remove()` 先解 4 个 Fn 槽；
- `tick()` 每 250 ms 探一次，并在**点击循环最前面**加互斥分支：
  `!setting_view_valid(&vp) && fn_belt_open()` → 走 `handle_fn_tap` → `drain_taps()` → `continue`。

### 偏移解析（16 条，`tools/resolve_table.py`）

解析器新增两类断言，避免"用 delta 推算"：

- `vptr`：对象 vptr → `[vptr-8] offset_to_top`、`[vptr-4] typeinfo*`、`[ti+4] 名称串`，
  要求 `offset_to_top == 0` 且名称等于期望类名；
- `code`：in-RX + Thumb 位 + （可选）槽值等于该地址 + （可选）角色特征（TBH 分派、
  指定区间内确有调用者）+ （可选）同 TU 内确有 BL/B.W 调用者；
- `vslot` 扩展 `real=`：槽值必须等于给定的 REAL，把 `*_REAL` 从"断言"变成"派生"。

定位链（全部落在本机 `rootfs_n15/lib` 上）：

1. 字符串表里有 typeinfo 名 `10ViewFnMenu` ⇒ 反查 typeinfo `0x2942A0` ⇒ 持有它的 vtable 组 `0x294118`；
2. `ViewFnMenu` 构造器 `0x18B2FC`（由工厂 `ViewFnMenuToInstance 0x18B8CD` 调 `operator new(0x398)` 后进入）
   把 `_ZTV+8 = 0x294120` 写进 `obj[0]`、把 `_ZTV+0x180 = 0x294298` 写进 `obj+0x28`
   ⇒ 对象 vptr = `0x294120`，且 `0x189680` 的 `sub r0,#0x28` 调整 thunk 与副 vptr 吻合；
3. 槽：`vptr+0x20/0x24` 是析构对（`0x1895F1` / `0x18966D`）、`+0xec` 事件（`0x18FB61`）、
   `+0xf8` action（`0x19447B`）——与 R3 的相对位置逐条相同，且每个目标都用代码特征复核：
   - `0x1895F0`：完整对象析构（重写 vptr 对、销毁 `+0x27C/+0x26C/+0x25C/+0x1C8`、调基类 dtor）；
   - `0x18966C`：调 D1 后 `operator delete`；
   - `0x18FB60`：`(self, ev, arg)`，`getEventId(ev)` + `switch(getState(self))` 的 TBH 分派；
   - `0x19447A`：`TBH [pc,r1]` 按 `action_id` 0..0x21 分派 34 个分支，id 0 汇入 `0x1942C6`；
4. 4 个匿名函数用"同 TU 内确有调用者"定案（R3 相对位置只做交叉检查）：
   `CHECKER1 0x18BD13`（调用者 `0x18FAEE`）、`UNHLT 0x18BEF5`（`0x193DDC` 等 4 处）、
   `OPEN_UPP 0x192091`（`0x193766`）、`UPD_ARW 0x18CCF5`（`0x18F3F8` 等 13 处）。

最终 `verify_matrix.md`：**16/16 PASS 或 STRUCT_OK，无 CARRIED / SUSPECT**。

### 对象布局（用原生代码确认，不靠探针猜）

原生 select 体 `0x1942C6` 直接可见：
`ldr.w r3,[r4,#0x14C]` → `add.w r2,r4,r3,lsl #3` → `ldr.w r2,[r2,#0x298]` → `cmn.w r2,#0xe1`。
⇒ 2×6 项表基址 `+0x298`、项距 **8 字节**、空位 **`-0xe1`**，与上游 `handle_fn_tap` 完全一致；
同一函数还读 `+0x360`（子状态）、`+0x1C4`（belt id）、`+0x1F1/1F2/1F3`（标志）、
`+0x1FC`（item_id）、`+0x130`（管理器）、`+0x148`（belt）⇒ 与 R3 对象布局同构。

### 构建

| 配置 | 大小 | 强未定义 |
|---|---|---|
| `-Out build\addon_lut.so` | **652,348 B** | 0 |
| `-Release` → `addon_release.so` | **505,592 B** | 0 |
| `-Core` → `addon_core.so` | 509,860 B | 0 |

`.so` 里已确认 8 条 `SDK_FNTOUCH_*` 字符串与 `hook_fn_action` 等符号。
内核模块本轮未改（`.ko` 仍 V1.71.2 / 22,836 B）。

> `-Release` 与 `-Core` 也编译 `a7r3_menu_touch.c`，所以 Fn 代码在这两个产物里同样存在，
> 不存在"需要补弱桩才能链接"的问题（实测两个配置都是 0 强未定义）。

### 上机验收（施工单 §3.7）

1. 取景按 Fn → 上半屏出现 2×6 栏；点某格 → 该格被选中并收起；点空格不动作；
2. 关掉「菜单触摸控制」→ Fn 触摸一起失效；
3. **回归必查**：7 大类直达、左右滑动翻页、行项点选、二级菜单弹窗、右下角返回照旧；
4. `STAT` 里 `SDK_FNTOUCH_HITS` 增长（`SDK_FNTOUCH_TAP` / `_RES` 也可看）；不崩、不误触、不跳行
   （崩溃有 `SDK_FAULT_MARK`，Fn 块的 mark 是 `0x51..0x55`）；
5. 拔电池重注入后仍正常。

### 已知风险

- `VU4_FN_UNHLT_REAL` 的语义证据弱于其余三条（代码形态是"按当前格复位显示"）。
  若上机看到"点新格后旧格仍高亮"，优先复查该键；解析器已用 `code` 断言 + 调用者证据把关。
- 命中框沿用上游 `viewFnMenu.uxc` 的 640×480 标定（y `304..428`、列宽 107）。
  若 R3A 的 Fn 栏位置不同，第一张实机截图即可判定，按截图微调常量（不动逻辑）。

---

## 2026-12-12 · LUT 强度 200% 端到端修复（V1.71.1，本地累计版，未推送）

### 现象

浮窗/菜单都能把 LUT 强度调到 200%，但 100% → 150% → 200% 画面没有可辨变化。

### 三条根因与证据

1. **菜单标签数组越界读（用户空间）**
   `local/modules/a7r3_native_tab7.c` 的 `lut_str_labels` 只声明 10 条，而同文件的范围检查
   （`res_id < STR_SYN_LUT_STR_BASE + 20u`）和选项表（`init_seq_opt_table(..., 20u, ...)`）
   都是 20 条。`lut_lvl_labels[13]` 在 `.rodata` 里紧跟其后，所以 `lut_str_labels[10..19]`
   读出的正是 `lut_lvl_labels[0..9]` = `-6,-5,-4,-3,-2,-1,0,+1,+2,+3`，与实机列表逐项吻合。
   这是越界读，不是文案问题。

2. **内核网格缓存每 bank 只有 10 档**
   `kmod/fl4/fl4.c`：`typedef uint32_t GridRow[10][405]`、`publish_grid[2]`、
   `publish_grid[next & 1u][strength - 1u]`。
   「一行 = 一个网格」由三处独立事实确认：`fl4_data.h` 的 `FL4_ZERO_GRID_1620[405]`、
   `scale_grid()` 的 `for (i = 0; i < 405; i++)`、`out->grid` 都指向 405 字。
   于是 bank 大小 = 10 × 405 × 4 = **16,200 B**；ABI v2 的 strength 是 1..20，第 11..20 档
   正好覆盖另一个 bank（或写出数组外，后面紧跟 `hot_staging`/`staged_catalog`/`snapshots`），
   `out->grid` 因此指向"上一次算出来的网格"。
   一条网格 look 的 200% 只能靠 `scale_s7()` 放大，而它按 7-bit 有符号钳到 ±64（硬件边界，
   不是 bug），所以网格型 look 在 200% 的增量小于纯矩阵型 look —— 这一条也写进了 ACCEPTANCE。

3. **用户态把强度索引夹到 9（=100%）— 本轮读代码新发现**
   `local/modules/a7r3_lut.c` 的 `current_adjust()` 里 `else if (ti > 9) ti = 9;`。
   `g_strength_idx` 是 0..19，`a7r3_lut_set_strength()` 也只夹到 `lut_strength_max()`（19），
   但 `current_adjust()` 又夹回 9 → `strength10 = ti + 1 = 10`。
   也就是说 **110%..200% 逐字节发出的都是 100%**；`SDK_LUT_ADJ2` 的末字节永远是 ≤ 10。
   前两条修好但没有这一条，任务一的验收（100→150→200 逐级变化）仍会失败。

### 改动

| 侧 | 文件 | 改动 |
|---|---|---|
| 内核 | `kmod/fl4/fl4.c` | `GridRow[A7R3_LUT_STRENGTH_MAX][405]` + `_Static_assert(sizeof(GridRow) == 20*405*4)`；注释 `10x405`→`20x405`；`publish()` 夹住 `strength`（<1 回落 10，>20 取 20） |
| 用户态 | `local/modules/a7r3_native_tab7.c` | `lut_str_labels[20]`（`10%..200%`）；强度描述 `(10%-200%)` |
| 用户态 | `local/modules/a7r3_lut.h` | 注释 `0..9 → 10%..100%` 改为 `0..19 → 10%..200%`（ABI 1 仍 0..9） |
| 用户态 | `local/modules/a7r3_lut.c` | `current_adjust()`：`ti > 9` 改为 `ti > lut_strength_max()` |

### 离线自检（构建即证据）

- 源码基线可复现：未改动源码重编的 `addon_lut.so` 与 V1.71 出货件 `.text/.data/.bss`
  **完全相同**（170,272 / 1,968 / 5,071,693）；文件大小差 1,164 B 只在 `.debug_line`/`.debug_str`
  （两次构建的 zig 补丁版本不同），与功能无关。
- 内核：`.bss` 298,096 → **330,496 B**（+32,400 = 2×20×405×4）；
  `arm-none-eabi-nm -S` 的 `publish_grid` 符号 size = **0xFD20 = 64,800 B**；
  `.ko` 22,484 → **22,532 B**（多出的几十字节是 clamp 代码）。
- 用户态：`.so` 636,592 → **635,864 B**，强未定义 0；`.rodata` 里 20 条标签字符串各出现 1 次，
  且存在一幅 **20 项的标签指针数组**（文件偏移 0x29C8C，依次指向 `10%`..`200%`）；
  旧文案 `(10%-100%)` 已消失。

### 构建环境备忘（本机）

- 本机 `zig.exe`（0.17.1）只能往 `C:\dsh workspace` 里写文件，往仓库（桌面）写会被拒
  （`ld.lld: cannot open output file ...: Permission denied`）；`arm-none-eabi-gcc` 无此问题。
  因此本轮 `addon_lut.so` 在 `C:\dsh workspace\a7r3a-build`（仓库镜像）里构建后拷回，
  `.ko` 仍在仓库内直接构建。
- `kmod\fl4\build.cmd` 里的 `python` 必须解析到真解释器：本机 PATH 上的
  `WindowsApps\python.exe` 是商店占位程序（静默退出 1），会让 `fix_flags.py` 被跳过。
  构建前把 `C:\Espressif\tools\python` 放到 PATH 前面。

### 追加：V1.71.2 强度 >100% 按 look 类型处理

V1.71.1 让 110%..200% 真正生效后，实机反馈「200% 不是风格更浓，而是饱和度下降」。
根因不在任务一的三条，而在 V1.50 定下的 >100% 语义：`blend` 是"look 相对原厂的偏移倍率"。

- **`.bin`（ZVLOOK01）是绝对 look**：矩阵直接替换管道里的原厂矩阵，`2M − I` 已经不是那个 look。
  实测 `Acros`：100% 把红 `(900,200,150)` 渲成 `(402,402,402)`（灰，正确），
  200% 渲成 `(0,605,655)`（青绿偏色）——因为 `2M−I` 破坏了"行和相等"，灰不再映灰。
  随包 60 个 look 里 9 个是单色，200% 必然出问题；胶片类 look（Fuji 系）则是"去饱和 + 抬黑位"被乘 2。
- **`.zplook`（ZPLOOK01）是相对 look**：矩阵 `flags=2`，coord 钩子做 `rel × stock`，
  放大差值才是有定义的语义（`docs/ZPLOOK.md` 原话："150% 强度就是相对变化再放大 1.5 倍"）。

离线模型（把 `.bin` 的 60 个与 `C:\dsh workspace\nolan-ref\assets\lut\*.zplook` 的 78 个按内核
同一套公式跑一遍）量出的旧行为：

| 指标（200%） | `.bin` 绝对 | `.zplook` 相对 |
|---|---|---|
| 黑位抬升 中位 / 最大 | +7 / +240 | +10 / +135 |
| 7-bit 网格被削 中位 / 最大 | 5 / 235 | 70 / 279 |
| 矩阵彩度变化 中位 / 最差 | +6.6% / −43% | +4.9% / −29% |
| 200% 时矩阵对角变负 | 9 个单色 look | 8 个（最差 `GR_HardMono` −1130） |

**改动（只动内核 `publish()` / `build_color()`）**

```c
blend_soft = blend <= 1024 ? blend : 1024 + ((blend - 1024) * 3) / 8;  /* 200% -> 1.375x */
mat_blend  = (look->flags & MATRIX_MUL) ? blend : min(blend, 1024);
```
矩阵额外钳进 ±4096（用户态校验盒），色调曲线/coef/网格用 `blend_soft`。

改后离线实测（200%）：

| 指标 | `.bin` | `.zplook` |
|---|---|---|
| 黑位抬升 中位 / 最大 | +3 / +90 | +4 / +51 |
| 网格裁切 中位 / 最大 | 0 / 103 | 14 / 102 |
| 矩阵彩度 | 锁 100%，不再变化（靠网格体现增量） | 差值外推，最差 −29% |

**取舍（写进交付说明）**：绝对 look 里没有 3D 网格的 7 个
（`Acros`/`VV2`/`FL`/`IN`/`SH`/`FL2`/`FL3`）在 >100% 只剩色调曲线的轻微变化。
绝对 look"超过自身"本来就没有定义，这是有意的：宁可增量小，也不要把作者的目标渲染推成另一个东西。
真想要"更强"，应该用 `.zplook` 相对 look。

**产物**：`a7r3_fl4_r3a.ko` 22,836 B（`.bss` 仍 330,496 B）、probe 20,912 B；
`addon_lut.so` 未改动（SHA 与 V1.71.1 相同），可只换 `.ko`。

### 上机验收

见 [ACCEPTANCE-V150.md](ACCEPTANCE-V150.md) 与施工单 §2.5（20 项列表、100→150→200 逐级变化、
浮窗/菜单同步、五轴与 PP 旁路回归、拔电池重注入）。验收结果回填在本节末尾。

---

## 2026-12-09 · STAPLE 追踪 AF 移植（P0–P4，功能已验证）

### 背景

上游 Kevin 的 STAPLE 实现在 `a7r3-ram-extension-menu` 的 **`feat/native-tab7-a1`** 分支
（commit `0a9cf284`），只针对 A7R3 v3.10。本机是 A7R3A（fw1.00），需要重新定位站点。

### 阶段与结果

| 阶段 | 内容 | 结果 |
|---|---|---|
| P0 | 离线把 13 个站点从 R3 换算到 R3A（代码区 **+0xEF54**），逐字节校验 | ✅ 9 个代码站点 + 1 个数据表项 + 16B 钩子全部命中 |
| P1 | 只读探针上机，核对运行镜像与离线镜像 | ✅ `sites orig=9 patch=0 other=0` |
| P2 | 启用/还原模块（`stop_machine` + 字节门 + 回读 + 回滚） | ✅ 11 处落地并回读，`rmmod` 干净还原 |
| P3 | 行为验证（人像 ⇄ 动物切换） | ✅ `human=70 animal=1216`，不崩 |
| P4 | 并入 FL4（`FD_STAPLE=0x7E63`）+ 菜单三页开关 | ✅ 菜单开关 → `staple=1 hits=12171,2178` |

### 关键地址（R3A，已实机验证）

| 项 | 值 |
|---|---|
| 代码站点 | `63B13858` / `63B157B2` / `63B16288` / `63B1BD6C` / `63B1BDCE` / `63B1346E` / `63B1B662` / `63B1660A` / `63B1C688` |
| API 表项 | `64715200`（`63B16061` BT → `63B15F81` STAPLE） |
| 16B 功能钩子 | `63B12B24`，恢复点 `63B12B35` |
| 宿主对象（固件静态） | guard `643C87F8` / face `643C8820` / animal `643C882C` |
| face ctor | `63B125F9`（Thumb） |

细节与证据见 [STAPLE-R3A.md](STAPLE-R3A.md)。

### 期间的两次返工

1. **宿主对象改错**：一开始把宿主编成 `0x643CA81C`（按数据段 delta 推算），实测那片是固件的
   `0x1C` 步长数组；随后改用 `__kmalloc` 自建对象 → **切到动物时相机崩溃**。
   最终确认固件本来就有静态对象（`guard/face/animal = 643C87F8/643C8820/643C882C`，
   间距与 Kevin 的 R3 布局完全一致），改回 Kevin 的结构后正常。
2. **USB 驱动**：项目自带 `wdi-simple` 装的 libusb-win32 **1.4.0** 在本机 `libusb_open` 一直
   Access denied（`\\.\libusb0-*` 符号链接不存在）；改用 **Zadig 2.8** 手动绑一次后正常。
   据此本轮改了驱动政策（见下）。

### 第二次返工：两个"上游没有"的改动导致开关失效

实机反馈：STAPLE 开一段时间后**菜单卡在「开」**；拔电池重新注入后**开不了**。
把 Kevin 的分支拉下来逐行比对后，发现是我加的两处上游根本没有的东西：

| 我的改动 | 上游 | 后果 |
|---|---|---|
| 改 API 表行 `0x64715200` | **改 BT 派发序言 `0x63B16060`**（`F0B5`→`8EE7`） | 表在 `.data`，**休眠恢复会被固件重置回 BT**，代码站点仍是补丁 → 混合态 → 拒绝切换 |
| `hosts_ready()` 要求 animal vptr 已就绪 | **没有这道检查** | 冷启动后 animal vptr 是 0 → 永远拒绝 → 开不了 |

修正（已对齐上游）：

- 站点 2 从"改 API 表"改成"改 `0x63B16060` 的序言"（`b 0x63B15F80`，编码 `8EE7` 与 R3 版相同，
  `verify.py` 解码断言）；
- 删除 `hosts_ready()` 及动物分支的空 vptr 跳过逻辑；
- 字节门只看 **10 个代码站点 + 16 B 钩子**（与上游 `probe_live` 一致，不再看 API 表）；
- 用户态：查询失败时不再保留旧值（原来会卡在「开」）。

**结果**：改回上游结构后实机确认正常 —— 冷启动可开关、休眠唤醒后仍可控制、人/动物切换不崩。
STAPLE 这一项闭环。

### 本轮改动清单

**内核**
- `kmod/fl4/fl4.c`：新增 STAPLE 段（站点表、trampoline、`stop_machine` 原子切换、回读/回滚），
  `STAT` 行追加 `staple=` 与 `hits=`；fd 放行范围扩到 `0x7E63`。
- `kmod/fl4/fl4_abi.h`：新增 `A7R3_LUT_FD_STAPLE (0x7E63)` 与 `CMD_OFF/ON/QUERY/HITS`。
- `kmod/fl4/a7r3_staple_data.h`：**新增**，站点表与安全逻辑（由离线工具生成）。

**用户态**
- `local/modules/a7r3_staple_track.c/.h`：**新增**，开关（与 `a7r3_bulb14.c` 同构）。
- `local/modules/a7r3_native_tab7.c`：菜单改三页；第 2 页加「STAPLE 增强」；`NODE_LUT_*` 指向第 3 页。
- `local/a7r3a_entry.c`：注入时登记 STAPLE 状态、`quit` 路径还原。
- `local/a7r3a_stubs.c`：加 STAPLE 弱桩。
- `build.ps1`：编译列表加入 `a7r3_staple_track.c`。

**驱动/脚本**
- `host/win_driver/zadig-2.8.exe`：**新增**，随包分发（Akeo 签名，见 README 许可）。
- `host/win_usb_driver.py`：`check-camera` 只检查不安装；MSC 未绑定时给 Zadig 指引；
  `zadig-path` 自检。
  （**没有**动 `A7R3_MSC_PID`：它本来就是 A7R3 的 `0x0BFF`，A7R3A 的 `0x0D99` 不参与选择逻辑，
  设备是按 class/service 匹配的。曾一度误改，已撤回。）
- `test.ps1`：`-OneClick` 改为「检查驱动」，不再自动装/还；`-Arm` 改为拉起随包 Zadig。

### 遗留 / 下一步

| 项 | 状态 | 说明 |
|---|---|---|
| **STAPLE 追踪 AF（含开关/休眠唤醒）** | ✅ 已验证 | 2026-12-09 用户实机确认正常；站点表见 [STAPLE-R3A.md](STAPLE-R3A.md) |
| STAPLE 主观对比（开/关跟踪稳定性） | ⏳ 可选 | 代码路径已确认在跑（`hits` 增长），是否"更稳"由实拍决定 |
| 画幅遮罩 / 原生 4:3 / GetDispType | ❌ 待返工 | 见下方"历史移植失败项复盘"的返工顺序 |
| 站点 11–13（AlgStaple，视频 work buffer） | ⬜ **待新会话从头研究** | 上一轮的研究记录已按要求全部删除；此处不留任何结论、地址或推测，避免误导下一次分析 |
| 手机端（`a7r3-toolkit`） | ⏳ 不同步 | 等再加几个新功能后一起对齐 |
| 两个仓库推送 | ⏳ 不推 | 本次全部改动只在本地 |
| `check-camera` 成功路径 | ⏳ 待验 | 验证时相机未连接，只验证了"未连接→返回 2" |

### 环境备忘

- 相机接入：USB 大容量存储在 **Zadig 2.8 绑定 libusb-win32** 后可用；
  Service Mode（`0336`）由注入器自动补绑（这条路仍用项目自带的 wdi-simple，实测可用）。
- 本次调试用的临时工具在 `C:\dsh workspace\staple\`（离线站点表、验证脚本、探针/启用模块），
  **未并入本仓库**，以后要复用可直接编译。

---

## 2026-12-09 · 历史"移植失败"项复盘

起因：STAPLE 的两次故障查明是"我加了上游没有的东西"。于是把此前标记为"失败/下线/未定位"
的项目逐个与上游（`Kevin2651486613/a7r3-ram-extension-menu`，已 clone 到本地对比）核对。

| 项目 | 上游 | 我们 | 性质 |
|---|---|---|---|
| **STAPLE** | 13 站点；改 `.text` 序言（`0x63b0710c` `f0b5`→`8ee7`）；**无**宿主校验 | 加了 `hosts_ready()`；把 `.data` API 表当补丁点 | **偏离上游结构**（已修） |
| **原生 4:3** | `a7r3_aspect43.c` 28,519 B，20+ 个 GOT / 节点树 / 尺寸表偏移 | **从未移植该文件**（`build/src/modules` 无、`build.ps1` 不编译）；自写用户态菜单 + 猜内核数据地址 → V1.70 下线 | **没移植上游实现** |
| **画幅遮罩** | `a7r3_frame_mask.c` 18,634 B，完整 | 已编译、实机钩子**确认被调用**（`SDK_MASK_HITS` 增长），且已解出 `Pas_Grid` 在 `self+0x1BC`、GW/GH 在 `+0x1C8/+0x1CC` | **半途而废**，非地址不可解 |
| **回放对焦框 GetDispType** | 表给出 `GOT 0x008CC9D4` / `REAL 0x003CDC45`（Thumb） | rebase 表判 `VU2_GET_DISP_TYPE_GOT` = **REJECT**、`REAL` = **CARRIED** 且注"mid-function"，用 `-DA7R3A_PB_NO_DISPTYPE` 关闭 | **偏移未按语义重解** |

### 结论

1. **没有一项是"固件结构不同"导致的**。对象布局、成员偏移、调用约定与 R3 一致。
2. 失败集中在两类：
   - **自己发明上游没有的中间层/校验**（结构偏离）；
   - **用 delta 代替语义定位**，解不出就放弃（偏移未按 R3A 重解）。
   不代表结构不同。
4. 规则已写进 [LESSONS.md](LESSONS.md) §三：结构照上游、偏移按 R3A 语义重解、
   delta 只用于验证、解不出就标未定位。

### 建议返工顺序

1. **画幅遮罩**（最接近完成：钩子已通、结构已解，只差绘制链最后一环）；
2. **4:3**（整份搬 `a7r3_aspect43.c`，按语义 rebase 20+ 个偏移）；
3. **GetDispType**（从 R3A 的 `ViewSinglePb` vtable 反查真实入口，弃用 CARRIED）；

