# 画幅遮罩：静态分析结论与后续路线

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

## 三、尚未确定的关键点

1. `act_grid + 0x1BC` 处那个对象的**确切类**（有独立 vptr，位于 vu2 数据段）；
2. `lines` 到底是不是 `pas_grid + 0x1D4` —— `gd1` 只在 `lines_set_num` 里就冻死，说明这个假设**仍然存疑**；
3. `+0x1D4` 与 `+0x3C4` 这对成员的真实语义（现在只看到它们被一起初始化）。

## 四、继续的正确方法（不用再赌）

1. **用 Ghidra/IDA 打开 `viewUnified2.so`**，从 `0x5447C8` 这一族方法向上找**构造函数**（写 `vptr = 0x89BB78` 的那个），读它的 `str` 序列 → 得到 `Pas_Grid` 完整布局；
2. 或者从 `0x001021A8`（`lines_set_num` 的真正实现）反推线条容器的类，再在 `Pas_Grid` 里找该类型的成员；
3. 布局定死之后，改 `a7r3_frame_mask.c` 的 `PAS_GRID_OFF_*`，**一次上机验证**即可。

> 现有代码里的所有探测门（`griddraw` / `griddraw2` / `gridsize` / `gd1` / `gd2` / `gd3` / `gridnodraw` / `gridnohook`）都保留着，定位到具体调用后可以逐个放行。
