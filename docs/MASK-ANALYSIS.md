# 画幅遮罩：静态分析结论与后续路线

> **2026-12-29 产品化更新**：本文中的 `griddraw*` / `gd0..3` / `gridnodraw` / `gridnohook` /
> `gridsize` 都是历史探针门，现已从源码和生成器删除；当前产品门只有 `/tmp_bt/addon_grid`。
> 现行实现见 `local/modules/a7r3_frame_mask.c`。

> 本文只记录**已由重定位表/反汇编证实**的事实，供继续攻关时直接使用，避免重复试错。

## 一、已确认（可直接信任）

### 1. 挂钩点

| 项 | 地址 | 证据 |
|---|---|---|
| 虚表基址 | `0x0089BB78` | slot[0]/[1] 为相邻析构对（间距 `0x4C`） |
| `~dtor1` / `~dtor0` | `0x0048C501` / `0x0048C54D` | 槽内值 |
| `update` | `0x0052DC69`（槽 `+0x140`） | 槽内值 |
| `update_impl` | `0x0052D9F0` | 反汇编 `0x52DC68` 的 `b.w` 目标（我们表里存的是 `0x52D9F1`，Thumb 位） |
| `has_dirty` | `0x0052DC10` | 同上，`bl` 目标（表里 `0x52DC11`） |
| `get_event_id` | libObj `0x00400A09` | 已在实机验证（`PRECHECK` 全过） |

`update` 的结构（反汇编）：

```
ev = GetEventId(self)
if (ev <= 5) goto impl
if (ev != 0x17004001) return
if (HasDirty(self) == 0) return
impl: UpdateImpl(self)
```

我们的钩子镜像了这段逻辑，**实机确认钩子被调用**（`SDK_MASK_HITS` 随操作增长，约 2 次/秒）。

### 2. 对象关系

- `act_grid`（钩子收到的 `self`）**不是** `Pas_Grid`；
- `Pas_Grid` 是它的内嵌成员，位于 **`self + 0x1BC`**：
  - `update_impl` 里 `add.w r0, r4, #0x1bc; blx …` 反复出现；
  - `0x52D1FC` 里 `add r4, r4, #0x1bc; mov r0, r4; bl 0x5447C8`。

### 3. `Pas_Grid` 的成员（由方法族 `0x5447C8…0x544900` 的 `str/ldr` 得出）

| 偏移 | 含义 | 证据 |
|---|---|---|
| `+0x1BC` | 指向自身的父/回指字段 | `str.w r1,[r0,#0x1bc]` |
| `+0x1C8` / `+0x1CC` | **GW / GH**（float 位模式） | `setSize` 开头即 `str r1,[r4,#0x1c8]` / `str r2,[r4,#0x1cc]` |
| `+0x1D0` | 另一标志/计数 | `str.w r1,[r0,#0x1d0]` |
| `+0x1D4` | 一个子容器（与 `+0x3C4` 成对处理） | `add.w r1,r0,#0x1d4` → `blx 0x15a5f8`；随后 `add.w r1,r4,#0x3c4` |
| `+0x5E4` / `+0x5E8` | 两个子容器指针 | `ldr r3,[r0,#0x5e4]` → `ldr r3,[r3,#0x1f4]` → `blx r3` |
| `+0x5F0` / `+0x5F1` / `+0x5F2` | 三个标志字节 | `strb` 序列 |
| `+0x5EC` | 另一字段 | `str.w r1,[r0,#0x5ec]` |

### 4. "线条对象" 的 ABI（由 libObj 反汇编得出）

`lines_set_num(void *lines, unsigned n)` @ `0x004093A4`：

```asm
strb.w r1, [r3, #0x1ec]     ; 线条数写在 lines+0x1EC
add.w  r1, r0, #0x15c
b.w    0x001021A8           ; 转发（内部会动 lines+0x15C 处的容器）
```

`lines_draw(void *lines, unsigned idx, float x, float y, float w, float h)` @ `0x0040921C`：

```asm
ldrb.w r3, [r0, #0x1ec]     ; 同一计数
cmp    r3, r1 ; blo → 返回   ; idx 越界直接返回
ldr    r3, [r0]             ; lines 有 vptr
ldr    r3, [r3, #0x24]
blx    r3
```

→ 线条对象：**vptr 在 0，计数字节在 `+0x1EC`，颜色/精灵容器在 `+0x15C`**。

## 二、实机测试记录（每次都是拔电池复位）

| 开的口子 | 结果 |
|---|---|
| `grid`（只装钩子） | 不崩；`RATIO=3` 可设；钩子被调用（`HITS` 增长） |
| `+grIDdraw`（只有 `set_size`） | **卡死** |
| `+griddraw,griddraw2`（彼时 `set_size` 未加门） | **卡死** |
| `+griddraw,griddraw2,gd1`（只调 `lines_set_num`） | **卡死** |

### 2026-12-20 复核：修正递归包装后，实际调用仍会卡死

- 发现 `tools/port_patches.py` 先插入 WRAPPERS、再做 BULK 名称替换，会把包装函数
  内部的 `g_lines_set_num/g_lines_draw/g_sprite_set_color` 也替换成自己（未开探针门时
  什么都不做，开了探针门则递归）。已把顺序改为先替换真实调用点、后插入包装函数，并
  用构建源码确认包装函数调用的是原来的 g_* 函数指针。
- 随后在真机 A7R3A 上预创建 `griddraw,griddraw2,gd0,gd2,gd3` 并进入实时取景，
  相机出现“让我检查所连接设备”/卡死迹象，重新可见时已回 `0D99`，`/tmp_bt` 随 RAM
  清空、没有 `addon.log`。这与此前 `griddraw`/`gd1` 的卡死记录一致。
- 之前看到的 `SDK_MASK_DRAW=0x302801e0/0x312801e0` **只表示钩子走到日志行**；
  在 gd 门未开（或包装函数递归版本未开 gd 门）时，行数/画线/颜色调用可能是空操作，
  **不能作为“已可见绘制”的证据**。
- 结论：`grid` 仅安装（不设 `griddraw/griddraw2/gd*`）是安全的安装级证据；任何
  真正绘制探针门（`addon_griddraw*`、`addon_gd0..3`、`addon_gridsize`）都**禁止在
  未定死 `Pas_Grid`/lines 对象布局前启用**。目前画幅遮罩是未完成、默认不可见的功能，
  不得将 ratio/style 设置成功或 `SDK_MASK_DRAW` 日志当作验收通过。

### 2026-12-21 修复与实机可见性（已解决上述冻结）

- 完整证据与布局见 [MASK-LAYOUT-FINDINGS.md](MASK-LAYOUT-FINDINGS.md)。
- 根因已确认/修复：
  - `gd0` 仅写 count byte、跳过 `initSprite` -> `Sprite::setRectPos` 越界，已删除该分支；
  - `g_pas_grid_set_size(0x5447DD)` 只是 area setter，不是 setSize，且是额外调用，已从
    runtime path 完全移除（0x5447DD 定义保留，但不再调用）；
  - 删除 `fm_applied>=12` 与同比例 early-return，改为每次 grid update 后重新
    set_num/drawLine/setColor；坐标参数改为 uint32_t 位模式直传。
- `local/modules/a7r3_frame_mask.c` 是新的完整局部 override。
- 实机 staged：griddraw→griddraw2→gd1→gd2→gd3 全部无 fault/无冻结；
  只差最后可见性时发现原生把 dispState 留在 0；恢复 fork 原有
  `if (!orig_disp) g_set_disp_state(pas_grid,1)` 后，**用户确认画面上出现 1:1 半透明遮罩**。
  最终确认日志：`SDK_MASK_DRAW=0x202801e0`、
  `SDK_MASK_DISP=0x400`（orig_disp=0，当前 line count=4），SDK_FAULT=0。
- 已验证的是 1:1 半透明这一组合；其它比例/纯黑/仅框线仍需逐项目视确认。
  安全上仍建议只按需开已验证的 gate，不把未确认的比例当已完成。

## 三、尚未确定的关键点

1. `act_grid + 0x1BC` 处那个对象的**确切类**（有独立 vptr，位于 vu2 数据段）；
2. `lines` 到底是不是 `pas_grid + 0x1D4` —— `gd1` 只在 `lines_set_num` 里就冻死，说明这个假设**仍然存疑**；
3. `+0x1D4` 与 `+0x3C4` 这对成员的真实语义（现在只看到它们被一起初始化）。

## 四、继续的正确方法（不用再赌）

1. **用 Ghidra/IDA 打开 `viewUnified2.so`**，从 `0x5447C8` 这一族方法向上找**构造函数**（写 `vptr = 0x89BB78` 的那个），读它的 `str` 序列 → 得到 `Pas_Grid` 完整布局；
2. 或者从 `0x001021A8`（`lines_set_num` 的真正实现）反推线条容器的类，再在 `Pas_Grid` 里找该类型的成员；
3. 布局定死之后，改 `a7r3_frame_mask.c` 的 `PAS_GRID_OFF_*`，**一次上机验证**即可。

> 现有代码里的所有探测门（`griddraw` / `griddraw2` / `gridsize` / `gd1` / `gd2` / `gd3` / `gridnodraw` / `gridnohook`）都保留着，定位到具体调用后可以逐个放行。
