# UI 60fps 加速（模块 `a7r3_perf_fix`）—— A7R3A V1.40

> 适用：ILCE-7RM3A fw 1.00 / build `37161_01.2021032401`
> 性质：纯用户态（只换 `.so`），全部是 `.got` 槽原子替换 + 一个结构体字段清零，
> **不改 `.text`，不动内核模块**；拔电池即恢复。

---

## 1. 它做什么

上游 v3.1 新增的 `src/modules/a7r3_perf_fix.c` 解掉三处 UI 节流：

| 手段 | 目标 | 实现 |
|---|---|---|
| 结构体字段 | `WidgetSystem` 的帧步长（每帧递增的节流值） | `set_enabled(1)` 时把 `*[WidgetSystem + 0x480]` 置 0，关掉时写回原值 |
| GOT 槽 | `InputService::SetKeyRepeat(key, stop, repeat0, repeat)` | 连发延迟夹到 `repeat0 <= 60`、`repeat <= 25` |
| GOT 槽 ×3 | `WidgetCmnAnimate::startAnimate/initAnimate`、`GEN_FlexItemMove::requestAnimation` | 过场动画帧数缩到 `2..4` 帧 |
| GOT 槽 ×3 | `GEN_GridList::reqScrollTo(dir…)/setScrollAreaPos/reqScrollTo(int,int,bool)` | 滚动插值系数（`+0x364`）从 `<= 0.5f` 提到 `0.65f` |

9 个钩子全部来自 `.got` / `.rel.plt`，可逐一还原（`a7r3_perf_fix_remove()`），
所以 `quit` 卸载是干净的。

## 2. 为什么是纯用户态

`im.elf` 里的 `libObj.so`、`viewUnified2.so` 都已经映射在进程内，钩的是它们
自己的 GOT 槽；`WidgetSystem` 实例也是进程内对象。因此：

- 不需要 `a7r3_fl4.ko`，LUT 页与 60fps 开关互不依赖；
- 出错最坏是 `im.elf` 段错误 → 看门狗重启 → `/tmp_bt` 清空，Flash 零写入；
- 不会改变画面管线（gamma/矩阵/网格），只改菜单/列表/动画的耗时。

## 3. 代码位置与接线

| 文件 | 作用 |
|---|---|
| `vendor/upstream-src/modules/a7r3_perf_fix.c/.h` | 上游 v3.1 原文（19 个偏移 `#define` 由重定基表改写） |
| `local/a7r3a_entry.c` | `native_tab7_install()` 之后 `install()`；`quit` 时在 `tab7_remove()` 前 `remove()`；preflight 加 2 行槽校验 |
| `local/modules/a7r3_native_tab7.c` | 第 1 页第 5 项「UI 60fps 加速」，proc id `0x7f18`；未就绪时置灰 |
| `local/a7r3a_stubs.c` | 6 个弱桩，保证 `-Core` / `-Release` 构建也能链接 |
| `build.ps1` | 默认（非 `-Core`、非 `-Release`）源列表加入 `modules\a7r3_perf_fix.c` |

默认**启用**（V1.50 起）：`install()` 只装钩子，入口随后调用 `set_enabled(1)`，日志 `SDK_PERF_DEFAULT=1`；菜单项可以随时关掉，
日志 `SDK_PF_SET=1`。

## 4. R3A 偏移（`tools/resolve_table.py` → `offsets_r3a.json` → `merge_port`）

`libObj.so` 函数入口（`.dynsym`，Thumb 位保留）：

| define | R3A 符号 | 值 |
|---|---|---|
| `LIBOBJ_WS_GET_INST` | `WidgetSystem::sys_getInstance()` | `0x005CC939` |
| `LIBOBJ_SET_KEY_REPEAT` | `InputService::SetKeyRepeat(int,bool,int,int)` | `0x003C0E81` |
| `LIBOBJ_ANIM_START` | `WidgetCmnAnimate::startAnimate(bool)` | `0x003D6101` |
| `LIBOBJ_ANIM_INIT` | `WidgetCmnAnimate::initAnimate(bool,uint,uint)` | `0x003D6433` |
| `LIBOBJ_FLEX_REQ_ANIM` | `GEN_FlexItemMove::requestAnimation(...)` | `0x00408679` |
| `LIBOBJ_GRID_SCROLL_DIR` | `GEN_GridList::reqScrollTo(WGT_MoveDirection,…)` | `0x003D6B67` |
| `LIBOBJ_GRID_SET_AREA` | `GEN_GridList::setScrollAreaPos(int,float,bool)` | `0x003D75ED` |
| `LIBOBJ_GRID_SCROLL_IIB` | `GEN_GridList::reqScrollTo(int,int,bool)` | `0x003D8E4B` |

`viewUnified2.so` 的 `.got` 槽（`.rel.plt` 符号名）：

| define | 值 |
|---|---|
| `VU2_GOT_SET_KEY_REPEAT` | `0x008CB164` |
| `VU2_GOT_ANIM_START` | `0x008CB7A4` |
| `VU2_GOT_ANIM_INIT` | `0x008CBC38` |
| `VU2_GOT_FLEX_REQ_ANIM` | `0x008CD064` |
| `VU2_GOT_GRID_SCROLL_DIR` | `0x008CCC78` |
| `VU2_GOT_GRID_SET_AREA` | `0x008CBB7C` |
| `VU2_GOT_GRID_SCROLL_IIB` | `0x008CC414` |

`libObj.so` 的 `.got` 槽：

| define | 值 |
|---|---|
| `LIBOBJ_GOT_ANIM_INIT` | `0x0121B110` |
| `LIBOBJ_GOT_GRID_SET_AREA` | `0x0121B03C` |

`PLT0`（`install_got_slot()` 用它判断"该槽尚未解析"）：

| define | 值 | 证据 |
|---|---|---|
| `LIBOBJ_PLT0_OFF` | `0x000FC450` | 未解析的 JUMP_SLOT 字面值 = `.plt` 起始 |
| `VU2_PLT0_OFF` | `0x00152C84` | 同上；与 `VU2_POPUP_OPEN_PLT0` 一致 |

> 解析结论见 `tools/verify_matrix.md`：19 条全部 `PASS` / `STRUCT_OK`。
> 注意：`LIBOBJ_SET_KEY_REPEAT` 名字里含 `KEY_`，`merge_port.py` 的通用
> "非偏移"提示词会误判，已用 `OFFSET_NAME_ALLOW` 显式放行。

## 5. 三个字段偏移的实证（capstone 反汇编）

| 常量 | 值 | 证据 |
|---|---|---|
| `PF_WS_FRAMESTEP_OFF` | `0x480` | `_ZNK2ux6wgtsys12WidgetSystem16sys_getFrameStepEv` @`0x005CC977` 首条即 `ldr.w r0,[r0,#0x480]` |
| `PF_ANIM_CNT_OFF` | `0x170` | `initAnimate` @`0x003D6433` 先 `add.w r8,r0,#0x16c` 再 `bl 0x3D6138`；该 helper 首条 `str r1,[r0,#4]`（= `this+0x170`） |
| `PF_GRID_INTERP_OFF` | `0x364` | `GEN_GridList::setFitInterpRate(float)` @`0x003D6D54`：`vldr s15`(scale) → `vmul.f32 s15,s14,s15` → `vstr s15,[r0,#0x364]`；构造函数 @`0x003D8B88` 写同一字段，`setItemFit` @`0x003D7474` 读它 |

三项都已在 R3A 固件上按指令核实，因此 60fps 的四个分支（帧步长 / 连发 / 动画 /
滚动插值）可以全开；`addon_pf_nogrid` 只用于运行时二分，不是必需项。

## 6. 运行期开关与日志

| 门文件 | 作用 |
|---|---|
| `/tmp_bt/addon_pf_nogrid` | 不装 3 个 `GEN_GridList` 钩子（怀疑滚动插值时用） |
| `/tmp_bt/addon_pf_noanim` | 不装动画/连发钩子（怀疑过场或连发时用） |

| 日志 | 含义 |
|---|---|
| `SDK_PF_INSTALL=<n>` | 实际装上的 GOT 槽数（0..9）；`0` 且能读到 `sys_getInstance` 也算就绪 |
| `SDK_PF_SET=0/1` | 菜单开关状态（1 = 已启用：帧步长清零 + 钩子生效） |
| `SDK_PF_REMOVED=1` | `quit` 卸载完成，全部槽已还原 |

## 7. 上机验收

1. 注入后 `addon.log` 应出现 `SDK_PF_INSTALL=`（>0 最好），且**画面无变化**
   （默认关闭）；
2. 第 7 大类第 1 页最后一项「UI 60fps 加速」→ `SDK_PF_SET=1`；菜单滚动、翻页、
   过场动画应明显更跟手；
3. 再关闭 → `SDK_PF_SET=0`，手感回到原厂；
4. 打开状态下拍照/回放/换 DISP 不崩；
5. `/tmp_bt/addon_quit` → `SDK_PF_REMOVED=1`，菜单恢复原厂；
6. 若出现异常：先建 `addon_pf_nogrid` 复测，再建 `addon_pf_noanim`，可定位到
   "滚动插值" 还是 "动画/连发"。

## 8. 回滚

- 换回 `dist/addon_lut.so`（V1.32）重新注入即可；`.ko` 未改动，无需断电；
- 极端情况拔电池：`/tmp_bt` 是 tmpfs，全部钩子与门文件随之消失。

## 9. 风险与已知限制

1. `WidgetSystem + 0x480` 写 0 是"解除 30fps 锁"的已知做法，但若某固件把它当
   除数/步进上限使用，可能表现为动画不动；本移植有 `set_enabled(0)` 原值回写，
   出问题先在菜单里关掉；
2. 动画帧数被压到 2–4 帧属于"能用但不好看"的取舍，属上游设计；
3. 钩子失效时模块自我降级（`install_got_slot` 的 `cur != real_va` 检查），
   最坏是"没效果"，不会写坏别人的槽；
4. 本模块与 LUT/内核模块完全解耦，可单独卸载、单独关闭。
