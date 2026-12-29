# A7R3A 画幅遮罩：`PAS_Grid` / `GEN_Lines` 实机布局静态分析

> **2026-12-29 产品化更新**：绘制路径的 `griddraw` / `griddraw2` / `gd1` / `gd2` / `gd3` /
> `gridnodraw` / `gridnohook` / `gridsize` 调试门已全部删除，最终实现以
> `local/modules/a7r3_frame_mask.c` 为准；现在只需 `/tmp_bt/addon_grid` 即可安装并绘制。
> 下文保留的是当时逐步定位过程的历史记录，不代表当前仍需要这些门。

> 2026-12-21，**纯离线**分析。没有接触相机标 USB、没有部署、没有改运行时源文件。
> 输入（只读，MD5 与当时实机记录一致）：
> `build/fw_r3a/viewUnified2.so` = `1fa57a6d951dc022fb91839e1fa24449`（10,752,440 B），
> `build/fw_r3a/libObj.so` = `f9b0e2f6ad4e8a88e626b49b8bce4a16`（19,484,036 B）。
> 反汇编用 `arm-none-eabi-objdump -d --no-show-raw-insn`；两个库的代码 LOAD 段
> `Offset == VirtAddr`，所以下文地址就是模块内偏移（运行时再加模块基址）。
> 分析临时文件在 `build/analysis_mask/`（未跟踪，未提交）。

## 0. 结论摘要（先看这里）

1. **当前代码里 `lines` 一族偏移其实是对的**：`act_grid+0x1BC` 是内嵌的
   `PAS_Grid`；`PAS_Grid+0x1D4` **就是内嵌的 `GEN_Lines` 对象本身**（不是指针、
   不是容器指针）；`+0x15C` 是 `GEN_Lines` 内嵌 `Sprite` 的起点
   （= `lines+0x15C = pas_grid+0x330`）；`+0x1EC` 是 `GEN_Lines` 的 `uint8` 线数。
   `PAS_Grid+0x15C` 是另一个字段：`LayoutableWidgetBase::m_dispState` 字节。
   上一轮 `docs/MASK-ANALYSIS.md` 的「+0x1D4 存疑」可以**排除**。
2. **`g_pas_grid_set_size = 0x005447DD` 名不副实**：它是 `PAS_Grid` 虚表
   `+0x1C0` 的 **area setter**（只写 `+0x1C8/+0x1CC` 两个 float，按
   `Widget::getWidth/getHeight` 钳制）；**不是 `PAS_Grid::setSize`**。
   真正的 `PAS_Grid::setSize` 是 **`0x00544DB4`**（虚表 `+0x2C`），它才调用
   `Widget::setSize(w,h)` 并转发 `GEN_Lines::setSize(w,h)`。
   不过 0x5447DC 是**真实存在的原生函数**，原生代码在 `0x52CDC8` 就是拿
   640.0f/480.0f 直接调它（`r0 = act_grid+0x1BC`）。所以「指针/ABI 写错导致空指针」
   这个解释是**错的**（详见 §5）。
3. **已由反汇编证明的危险点是 `gd0`**：`fm_set_num()` 的 gd0 分支只写
   `GEN_Lines+0x1EC` 计数字节、**不调** `GEN_Lines::setLineNum`（即不调
   `Widget::initSprite(&lines->sprite, n)`）。而 `GEN_Lines::drawLine` 会继续
   `Sprite::setRectPos/Size`，`Sprite` 自带 `max_rect_num`（`sprite+0x8E`）
   范围检查：一旦 idx ≥ capacity，先 `Log::write(... invalid argument <UX_LOG_ERROR>)`
   再 `bl 0x61DC1C`，**随后不返回地继续用 `[sprite+0x88]` 的旧/空数组指针做
   `+ idx*0x2C` 访问**。2026-12-20 23:24 那轮启用了 `gd0+gd2+gd3` 而**没开 `gd1`**，
   这是一条静态上已成立的冻结候选路径（gd0 在 gd1 之前 `return`，就算开了 gd1
   也不会执行）。
4. **`griddraw` 单独（只多加 0x5447DC）导致冻结的确切机理仍未由静态分析证明**。
   已证明：该函数目标、对象指针、ABI、被调 vtable 槽（0x24/0x28 经 R_ARM_ABS32
   重定位到 `Widget::getWidth/getHeight`）都合法。剩下的可疑点只能落实到
   「调用上下文/状态前置条件」：遮罩只在 hook 里单独调了 area setter，没按原生
   `0x52CDC8→…` 的配套顺序调用（`0x544894`、`0x54493E` 等），也可能与 hook 的
   applied 早退路径改变原生 update_impl 节奏有关。**在证明前不要上机。**
5. **默认无 gate 时绘制封装全部是 no-op**（`addon_griddraw/griddraw2/gd0..3`
   文件都不存在），只有 `grid` 安装本身安全；`port_patches.py` 的顺序修复已生效，
   三个 wrapper 里调用的是 `g_lines_*` / `g_sprite_set_color` 而不是自己。

---

## 1. 类身份（RTTI 证实）

| 对象 vptr | vtable 头 | typeinfo → 类名 | 证据 |
|---|---|---|---|
| `0x0089BB78` | `0x0089BB70`（[0]=0，[4]=0x89BB60） | `16ACT_IconGridLine` | `0x0089BB78` 存 `0x0048C501`（D1）/`0x0089BB7C` 存 `0x0048C54D`（D0）；`GET_EVENT_ID`/`update` 槽 `+0x140`=`0x89BCB8`=`0x0052DC69` |
| `0x008B63B0` | `0x008B63A8`（[0]=0，[4]=0x8B639C） | `8PAS_Grid` | `0x008B63B0` 存 `0x00544E0D`（D1）/`+4`=`0x00544E65`（D0） |

- `ACT_IconGridLine` 构造 `0x48C55C`：`add.w r4,r5,#0x1bc; mov r0,r4; bl 0x544FA8`
  （即构造内嵌的 `PAS_Grid`）；析构 `0x48C500`：`add.w r4,r0,#0x1bc; …; bl 0x544E0C`。
- `PAS_Grid` 构造 = **`0x544FA8`**（Thumb 指针 `0x544FA9`）；`0x544FAE` 起从
  GOT `0x8CD9B8`（文件内值 `0x8B63A8`）取 vtable 头、`adds #8` 后存 `[this]`。
  故 `PAS_Grid` 对象 vptr = `0x008B63B0`。
- `PAS_Grid` 析构 `0x544E0C`（D1，另有 `0x544E64` D0）：
  `this+0x3C4 → GEN_Icon::~GEN_Icon`（`blx 0x155624`），
  `this+0x1D4 → GEN_Lines::~GEN_Lines`（`blx 0x158F9C`），
  然后 `deleteOwnList` +基类析构。**这是「+0x1D4 是 GEN_Lines 对象起点」的最强证据。**

> 设备日志交叉验证（`build/device_after_draw_ev_attempt_tail.log`）：
> `SDK_BASE_VU2=0x15008000`、`SDK_BASE_OBJ=0x5dca000`；
> `SDK_MASK_VPTR=0x8a3b` 是 `(k=0, (v>>8)&0xffff)=0x8A3B`：
> `0x15008000+0x89BB78=0x158A3B78 → 0x8A3B` ✓；
> `SDK_MASK_VPTR=0x1bc8be3` 的 `k=0x1BC` 部分是
> `0x15008000+0x8B63B0=0x158BE3B0 → (>>8)=0x8BE3` ✓；
> `SDK_MASK_LHDR=0x6fbaf` 是 `(*(u32*)lines>>8)&0xffffff`，`lines=act+0x1BC+0x1D4`
> 的 vptr = `0x5dca000+0x11F0F38=0x6FBAF38 → 0x6FBAF` ✓（`GEN_Lines` 的 vtable 在
> libObj `0x11F0F38`，见 §3）。**实机读到的三个 vptr 与静态布局逐位吻合。**

## 2. `PAS_Grid` 实机布局（相对 `pas_grid = act_grid + 0x1BC`）

构造 `0x544FA8` 的写入序列（节选）：
`vptr→+0`；清零 `+0x1BC,+0x1C0,+0x1C4,+0x1C8,+0x1CC,+0x1D0`；
`r8=this+0x1D4; r0=r8; blx 0x15A390 (GEN_Lines::GEN_Lines)`；
`r6=this+0x3C4; r0=r6; blx 0x156800 (GEN_Icon::GEN_Icon)`；
`+0x5E4=0; +0x5E8=3; +0x5EC=0; +0x5F0..5F2=0`；
三个 `Vector2`（`+0x5F4/+0x5FC/+0x604`）清零；`+0x60C=-1; +0x610=0`（`mov r3,#-1; adds r3,#1` 后 `strb`）；
`setParent(this+0x1D4,this)`、`setParent(this+0x3C4,this)`；
`0x545058: bl 0x544DB4 (this,0,0)`；`setMode(this+0x3C4,3)`；`createOwnList`。

| 偏移 | 类型/含义 | 证据地址（viewUnified2） |
|---:|---|---|
| `+0x000` | vptr → `0x008B63B0` | `0x544FB6..0x544FC4`（GOT `0x8CD9B8`→`0x8B63A8`，`+8`） |
| `+0x15C` | `uint8` `LayoutableWidgetBase::m_dispState` | libObj `0x400B0C`: `ldrb r0,[r0,#348]`；`0x400CC2 setDispState`: `strb r5,[r4,#0x15c]` 后调 `vptr+0x144`/`+0x150` |
| `+0x1BC` | **float 线宽**（2.0f 常用值） | setter `0x5447C8`（虚表 `+0x1B0`）=`str r1,[r0,#0x1BC]`；原生 `0x52D21E/0x52D24C/0x52D27A` 写 `r1=0x40000000`；绘制 `0x54496E` 以 `vldr s15,[r0,#0x1BC]; vcmpe #0; bls return` |
| `+0x1C0` | float（钳制到 `getWidth`）| `0x544764` = `str r1,[r4,#0x1C0]`；`+0x1C4` = `str r2,[r4,#0x1C4]`；读 `vptr[0x24]` 后钳制 |
| `+0x1C4` | float（钳制到 `getHeight`）| 同上 |
| `+0x1C8` | **float 区域 W**（`GW`）| `0x5447E8: str.w r1,[r4,#0x1C8]`；按 `vptr[0x24]=Widget::getWidth` 钳制（`0x5447F8` 起） |
| `+0x1CC` | **float 区域 H**（`GH`）| `0x5447F0: str.w r2,[r4,#0x1CC]`；按 `vptr[0x28]=Widget::getHeight` 钳制（`0x544818` 起） |
| `+0x1D0` | u32 标志/值（当前绘制代码未见用途） | setter `0x5447D2`（虚表 `+0x1B4`）=`str r1,[r0,#0x1D0]` |
| **`+0x1D4`** | **内嵌 `GEN_Lines` 对象起点**（大小 `0x1F0`，到 `+0x3C3`） | ctor `0x544FBA..0x544FE0`→`blx 0x15A390`；dtor `0x544E32 → blx 0x158F9C`；`0x544A34/0x544C66/0x544D90/0x544D94` 均 `add.w r0,r4,#0x1D4` 后调 `GEN_Lines::drawLine/setColor` |
| `+0x3C4` | **内嵌 `GEN_Icon`**（到 `+0x5E3`） | ctor `0x544FE4..0x544FEA`→`blx 0x156800`；dtor `0x544E2C → blx 0x155624`；`0x545048 setParent(this+0x3C4,this)` |
| `+0x5E4` | int，原生 setter 会折 `2→1` 并调 `vptr+0x1F4` | setter `0x544872`（`ldr/str [r0,#1508] @0x5E4`，`cmp r1,#2; ite…`） |
| `+0x5E8` | int（ctor=3） | setter `0x544894`（`ldr [r0,#1512]`） |
| `+0x5EC` | int（0/非0；绘制函数里与 #2 比较） | setter `0x544868`；`0x5449BE cmp r3,#2` |
| `+0x5F0` | uint8，线数参数 | setter `0x54484E`；原生 `0x52D22A/0x52D288` 写 3/4 |
| `+0x5F1` / `+0x5F2` | uint8 线数参数 | setter `0x544840`（`strb r1,[r0,#0x5F1]; strb r2,[r0,#0x5F2]`）；原生 `0x52D268/0x52D26A` 写 4/6 |
| `+0x5F4` | `Vector2`（x,y float） | setter `0x54493E`（`add r5,#0x5F0; adds #4`） |
| `+0x5FC` | `Vector2` | setter `0x544918`（`+0x5F0+12`） |
| `+0x604` | `Vector2` | setter `0x5448F2`（`+0x600+4`） |
| `+0x60C` | u32 颜色/资源 id（ctor=-1） | setter `0x544DA0`: `str r1,[r0,#0x60C]` 后 `GEN_Lines::setColor(this+0x1D4, r1)` |
| `+0x610` | uint8 标志 | ctor=0；`0x5450A0`：`r1==0 或 2 → 1`，否则 0 |

`PAS_Grid` 虚表关键槽（relocation-aware dump，基址 = 对象 vptr `0x008B63B0`）：

| vtable 槽 | 地址 | 含义 |
|---:|---|---|
| `+0x000/+0x004` | `0x544E0D / 0x544E65` | D1 / D0 |
| `+0x024/+0x028` | R_ARM_ABS32 → `Widget::getWidth` / `Widget::getHeight` | 由 `0x8B63D4/0x8B63D8` 的导入重定位在加载时填好（文件里字面为 0） |
| **`+0x02C`** | **`0x544DB5`（`PAS_Grid::setSize`）** | 见下 |
| `+0x0F4` | `0x5448AF` | 把 `this+0x1D4`、`this+0x3C4` 两个 own-list item 压入：`blx 0x15A5F8 pushOwnListItem`（GOT `0x8CD484`） |
| `+0x144/+0x150` | `0x2CE153 / 0x2CE499` | `setDispState` 改状态后调的两个基类虚函数 |
| `+0x1AC` | `0x544DA1` | set `+0x60C` + `GEN_Lines::setColor` |
| `+0x1B0` | `0x5447C9` | set `+0x1BC`（线宽） |
| `+0x1B4` | `0x5447D3` | set `+0x1D0` |
| `+0x1B8` | `0x54484F` | set `+0x5F0` |
| `+0x1BC` | `0x544841` | set `+0x5F1/+0x5F2` |
| **`+0x1C0`** | **`0x5447DD`（当前代码误叫 SET_SIZE）** | 写 `+0x1C8/+0x1CC`，按 `getWidth/getHeight` 钳制 |
| `+0x1C4` | `0x54493F` | set 向量 `+0x5F4` |
| `+0x1C8` | `0x544869` | set `+0x5EC` |
| `+0x1CC` | `0x544765` | 写 `+0x1C0/+0x1C4` 并按 `getWidth/getHeight` 钳制 |
| `+0x1D0` | `0x544919` | set 向量 `+0x5FC` |
| `+0x1D4` | `0x5448F3` | set 向量 `+0x604` |
| `+0x1D8` | `0x544873` | set `+0x5E4` |
| `+0x1DC` | `0x544895` | set `+0x5E8` |
| `+0x1E0` | `0x5448CB` | GEN_Icon mode / 触发 `vptr+0x1F4` |
| `+0x1E4` | `0x544CC1` | 按网格类型设置 `GEN_Lines::setLineNum(n)`（n 来自 `+0x5F0..+0x5F2/+0x5EC`）；原生 `0x52DB28` 调它 |
| `+0x1E8` | `0x544859` | `ldr r4,[vptr,#0x1EC]; blx r4`（转发到 +0x1EC） |
| `+0x1EC` | `0x544B71` | 画内格线（参数为整数行/列数，`vdiv` 用 `+0x1C8/+0x1CC` 求间距） |
| `+0x1F0` | `0x544965` | 画格线（读 `+0x1BC` 线宽、`+0x1C8/+0x1CC`、`+0x5F4..+0x604`；调 `drawLine`） |
| `+0x1F4` | `0x544E75` | 更新 GEN_Icon 图片/裁剪，使用 `+0x1C8/+0x1CC` 与 `+0x3C4` |

**`PAS_Grid::setSize`（0x544DB4）**：`w<=0||h<=0` 时对 `this` 调 `Widget::setSize(0,0)`
并把 `this+0x1D4` 调 `GEN_Lines::setSize(0,0)`；否则先 `Widget::setSize(w,h)`
（`blx 0x1546B0`），再 `vldr s17/s16` 原样 `GEN_Lines::setSize(this+0x1D4,w,h)`。
原生设置路径 `0x52DBD8(act_grid, mode)`：写 `[act_grid+0x7D0]=mode`；通过
`ACT_IconGridLine` 虚表 `+0x2C` 调 `Widget::setSize(640,480)`；然后
`r0=act_grid+0x1BC; r1=640.0f; r2=480.0f; bl 0x544DB4`；尾调 `update_impl`。
字面量就是 `0x44200000/0x43F00000`（`0x52DC08/0x52DC0C`）。

## 3. `GEN_Lines` / `Sprite` 实机布局（libObj）

符号确实存在：`GEN_Lines::drawLine` @ `0x40921C`、`setLineNum` @ `0x4093A4`、
`setColor` @ `0x4092B4`、`setColorDirect` @ `0x4092E0`、`setSize` @ `0x4092A8`、
`GEN_Lines::GEN_Lines` @ `0x409354`、`~GEN_Lines` @ `0x40930C`。
**`GEN_Lines` 的 vtable 在 `0x011F0F38`**（`0x11F0F38` 的 R_ARM_ABS32 指向
`_ZN9GEN_LinesD1Ev 0x40930D`；dump 还见 `+0x4` → `0x409345`、`+0x14` →
`setColorDirect`、`+0x18` → `setColor`、`+0x1C` → `drawLine`）。

| 偏移 | 含义 | 证据（libObj） |
|---:|---|---|
| `+0x000` | vptr → `libObj+0x11F0F38` | ctor `0x409360..0x40936E`（GOT→vtable 头 `+8`） |
| `+0x15C` | **内嵌 `ux::gfxeng::Sprite`**（不是指针） | ctor `0x409366: add.w r5,r4,#0x15C; r0=r5; blx 0x0FDE00 Sprite::Sprite()`；`drawLine 0x40927E: add.w r4,r4,#0x15C` 再 `Sprite::setRectPos/Size` |
| `+0x1EC` | **uint8 线数** | `setLineNum 0x4093AC: strb.w r1,[r3,#0x1EC]`；ctor `0x40937A` 清 0；`drawLine 0x409230: ldrb r3,[r0,#0x1EC]` |

- `GEN_Lines::setLineNum(this, n)`（`0x4093A4`）：
  `strb r1,[this+0x1EC]` → `add.w r1,this,#0x15C` → `b.w 0x1021A8`
  （PLT → `ux::wgtsys::Widget::initSprite(Sprite&, unsigned short)`，
   定义 `0x5C978C`，最终 `tail 0x5E1DA2`）。
- `GEN_Lines::drawLine(this, u8 idx, Vector2 pos, float w, float h)`（`0x40921C`）：
  ABI 实测：`r0=this, r1=idx, r2/r3=Vector2(x,y)`（`stmia.w r7,{r2,r3}`），
  `[r7,#0x28]=w`、`[r7,#0x2C]=h` 由调用者栈上传（`0x544A34..0x544A48` 的
  `str [sp,#0] / str [sp,#4]` 与 `ldmia r3,{r2,r3}` 可证）。
  流程：`count=[+0x1EC]; if (count < idx) return;`（即 idx==count 也放行）→
  `vptr[0x24]=Widget::getWidth`/`vptr[0x28]=Widget::getHeight` 检查 `w,h` 非负且
  `<= getWidth()/getHeight()` → `Sprite::setRectPos(this+0x15C, idx, &pos)`
  （`blx 0x102F5C`）→ `Sprite::setRectSize(this+0x15C, idx,w,h)`（`blx 0xFFFFC`）。
- `Sprite::setRectColor(u16 idx, const stella::CColor&)` @ `0x5E1BE4`
  （就是源码里的 `OBJ_SPRITE_SET_COLOR 0x005E1BE5`）。`GEN_Lines::setColor`
  （`0x4092B4`）对 0..count-1 逐个调用它。
- `stella::CColor` 是 4 字节（`CColorC1Ehhhh @0x7A14FE` 的构造参数顺序未细核）。
  `struct stella_ccolor {r,g,b,a}` 的大小对 ABI 是对的；字段顺序仍需对
  `CColor(uchar,uchar,uchar,uchar)` 构造器确认（**未完成的小项**）。

### 3.1 `Sprite` 的容量字段与 `initSprite`（冻结证据链）

- `Sprite::Sprite` @ `0x5E1A1C`：`+0x88=0`（rect 数组指针），`+0x8C=0`
  （当前 rect 数），`+0x8E=0`（**max rect 容量**）。
- `GEN_Lines::setLineNum(n)` 最终经 `Widget::initSprite(sprite,n)`（`0x5C978C`）
  → `0x5E1DA2` ⇒ 先 `0x5E1CAC(sprite, n)`（n==0 会 `Log::write`；否则
  `malloc(n*0x2C)`、复制旧内容、`free` 旧指针、`strh n,[sprite+0x8E]`、
  `str ptr,[sprite+0x88]`），然后 `Sprite::setCurRectNum(n)` @`0x5E1A64`。
- `setCurRectNum`：`ldrh r3,[r0,#0x8E]; cmp r1,r3; bls ok`，否则
  `Log::write(0x40000000, "cur_rect_num <= m_max_rect_num: invalid argument <UX_LOG_ERROR>")`
  再 `bl 0x61DC1C`。
- `setRectPos`（`0x5E1AA8`）开头同样 `ldrh r3,[r0,#0x8E]; cmp r3,r1; bhi ok`，
  否则 `Log::write(... "rect_index < m_max_rect_num: invalid argument <UX_LOG_ERROR>")`
  再 `bl 0x61DC1C`。**之后不返回**：`0x5E1ACC: ldr r3,[r4,#0x88];
  mla r1, #0x2C, idx, r3`，把 `旧数组指针+idx*44` 交给 callee 去读写。
  `0x61DC1C` 是一个「全局回调指针非空则 `blx` 之」的小函数
  （`ldr r3,[pc,…]; ldr r3,[r3]; cbz → pop; blx r3`），是否致命取决于运行期
  是否注册了 handler，但**越界索引与空数组指针写入已经成立**。
- `setRectSize` @`0x5E20BC`、`setRectColor` @`0x5E1BE4` 也做同一
  `max_rect_num` 检查。

## 4. libObj 里遮罩用到的函数的实际符号/ABI

| 源码常量 | 值 | 真实符号 | ABI 备注 |
|---|---:|---|---|
| `OBJ_GET_EVENT_ID` | `0x400A09` | `LayoutableWidgetBase::GetEventId() const` @`0x400A08` | 读 `[this+0x174]` 的 Event，`getId()`，再经 `[this+0x160]` 转发；hook 以 `act_grid` 调，与原 update 一样 |
| `OBJ_SET_DISP_STATE` | `0x400CC3` | `LayoutableWidgetBase::setDispState(bool)` @`0x400CC2` | 写 `[this+0x15C]`；状态变化时调 `vptr+0x144`、`vptr+0x150`（PAS_Grid 表里两项有效） |
| `OBJ_LINES_DRAW` | `0x40921D` | `GEN_Lines::drawLine(unsigned char, Vector2, float, float)` @`0x40921C` | r0=lines,r1=idx,r2/r3=x,y；w,h 在栈 `[sp],[sp+4]`。**与 C 里的 `(void*,unsigned,u32,u32,u32,u32)` 逐寄存器一致（softfp 位传递）** |
| `OBJ_LINES_SET_NUM` | `0x4093A5` | `GEN_Lines::setLineNum(unsigned char)` @`0x4093A4` | r0=lines,r1=n；内部 `initSprite` 重建 rect 数组容量 |
| `OBJ_SPRITE_SET_COLOR` | `0x5E1BE5` | `ux::gfxeng::Sprite::setRectColor(unsigned short, const stella::CColor&)` @`0x5E1BE4` | r0=sprite(=`lines+0x15C`),r1=idx,r2=&CColor；按 `[sprite+0x8E]` 检查 |
| `VU2_PAS_GRID_SET_SIZE` | `0x5447DD` | `PAS_Grid` 虚表槽 `+0x1C0` 的函数 @`0x5447DC` | r0=pas_grid, r1=float bits W, r2=float bits H；按 `getWidth/getHeight` 钳制。**不是 setSize** |

`0x5447DC` 反汇编（证实 R_ARM_ABS32 重定位后的语义，不是空槽）：
```
5447e4: ldr  r3,[r0]            ; vptr
5447e8: str.w r1,[r4,#0x1C8]    ; W
5447f0: str.w r2,[r4,#0x1CC]    ; H
5447f8: ldr  r3,[r3,#0x24]      ; Widget::getWidth (0x8B63D4 ABS32)
5447fa: blx  r3
544800: vcmpe.f32 s17,s15
544808: blt 544816              ; if W<getWidth keep W
54480a: …ldr r3,[r3,#0x24]; blx r3; str [r4,#0x1C8]  ; else W=getWidth()
54481a: ldr  r3,[r3,#0x28]      ; Widget::getHeight (0x8B63D8 ABS32)
…
```
（`0x8B63D4/0x8B63D8` 的 `R_ARM_ABS32` 符号分别
`_ZNK2ux6wgtsys6Widget8getWidthEv` / `...getHeightEv`，所以运行期槽位非 0。）

## 5. 为什么“griddraw 单独冻结”不能直接归因于该指针

- `0x5447DC` 是合法的 `PAS_Grid` 虚函数；原生代码 `0x52CDC8` 在
  `r0=act_grid+0x1BC` 上以 `r1=640.0f, r2=480.0f` 调它（寄存器值来自
  `0x52D034=0x44200000`、`0x52D038=0x43F00000`；见 `xref_52cd.txt`）。
- 该函数内只读 vptr 槽 `0x24/0x28`（`Widget::getWidth/getHeight`，已解析）并写两个
  float 字段，没有回调、分配、循环。**静态看不到它会直接死机。**
- 但遮罩只单独调了它；原生 `0x52CDC8` 那一段前后还调了
  `0x5450A0(pas_grid,2)`、`0x544894(pas_grid,fp)`、`0x54493E(pas_grid,0,0)`，
  并在特定触摸/尺寸条件下执行；而遮罩的调用位于 `g_real_grid_update()` 之后的
  hook 里。**是否存在“必须先有 0x544DB4 把 Widget/GEN_Lines 的 size 设为 640x480”
  这类前置条件，静态分析未证明。** 若 `Widget::getWidth()` 为 0，
  该 setter 会把 `+0x1C8/+0x1CC` 钳成 0（不崩溃，但后续
  `GEN_Lines::drawLine` 的 `w<=getWidth()` 会全部 return，即画不出来）。
- 另一个**已观察到的状态机差异（未证明与冻结有关）**：首次 apply 成功后
  `slot->applied_ratio==ratio` 的早退分支只调 `g_real_grid_update()`，不再执行
  `if (!sony_will_run) g_grid_update_impl(act_grid)`；未 apply（gate 关）时每个事件
  都会强制调一次 `update_impl`。启用 gate 后这条“每帧强制 impl”的节奏会消失。
- 因此：**「0x5447DD/ABI 是错的」不成立；「它就是 grid-only 冻结的直接原因」也没有
  证据。** 仍需专门静态追查（见 §8），在证明前不得开任何绘制 gate。

关于 2026-12-20 23:24 的 `griddraw+griddraw2+gd0+gd2+gd3` 一轮：
`gd0` 的计数写入 + `gd2` 的 `drawLine`（先于 `gd1`、且 gd1 根本没开）构成
§3.1 的越界路径，这是**这一轮冻结的合理静态解释**；但该轮同样带
`griddraw/griddraw2`，不能反过来把整轮冻结只归给 gd0。

## 6. 当前 `build/src/modules/a7r3_frame_mask.c` 的问题清单

已证实 / 高置信：

1. **名称与语义错误**：`g_pas_grid_set_size`/`VU2_PAS_GRID_SET_SIZE=0x5447DD` 实际是
   `PAS_Grid` 槽 `+0x1C0` 的 area setter（写 `+0x1C8/+0x1CC`），不是
   `PAS_Grid::setSize`。真正的 `setSize` 是 `0x544DB4`（槽 `+0x2C`）。
   若目标是“像原生一样定尺寸”，只调 `0x5447DC` 不等价。
2. **`gd0` 直接写 `lines[0x1EC]` 不安全**：跳过 `setLineNum → initSprite`，
   `Sprite` 的 `[+0x8E]` 容量与 `[+0x88]` 数组仍为旧值（grid 关时是 0）；
   随后 `gd2` 的 `drawLine` 会 `Sprite::setRectPos` 越界，先
   `UX_LOG_ERROR` + `0x61DC1C` 回调，再**不返回地**用 `指针+idx*0x2C`。
   `fm_set_num()` 里 `gd0` 判断在 `gd1` 之前并 `return`，**只要 gd0 存在，
   gd1 永远不会执行**。这条路径在修正前绝不能再上机。
3. **几何被硬编码为 `gx=0,gy=0,gw=640,gh=480`**（第 436–442 行）。实测字段就是
   `+0x1C8/+0x1CC`（float），面板实为 640x480（`SDK_TP_W=0x280/H=0x1e0`）。
   之前“读出来是 0”并不是偏移错，而是这些字段只有 area setter
   （0x5447DC）写过才有值；只调 `PAS_Grid::setSize` 不会写它们。若要读真实
   区域，应在 setter 之后读 `pas_grid+0x1C8/+0x1CC`（当前 `PAS_GRID_OFF_GW/GH`
   常量值本身是对的）。
4. **持久性存疑（静态可推）**：apply 之后下一次 Sony `update_impl` 走到
   `0x52DB28: 0x544CC0(pas_grid, …)` 时会重新
   `GEN_Lines::setLineNum`（`0x15A384`），把线数改回 Sony 的值；
   `slot->applied_ratio==ratio` 的 early-return 使 hook 不再重加。
   这不是崩溃证据，但说明“加完计数/画完后长期有效”很可能不成立。

低风险 / 代码质量：

5. `fm_draw_lines(..., float x,float y,float w,float h)` 的参数是 `float`，调用点却传
   `i32_to_f32()` 的 `uint32_t` 位模式，wrapper 里又传给 `uint32_t` 形参的
   `g_lines_draw`。C 会做 `uint32→float→uint32` 数值转换；经枚举验证，对
   0..2000 的所有 `i32_to_f32` 位模式往返**逐位一致**（float 的 24-bit 尾数刚好
   容纳这些位模式），所以目前不是数值 bug；但这是脆弱的 ABI 写法，建议把
   wrapper 形参改成 `uint32_t`（与 `lines_draw_fn` 一致）以显式保留位模式。
6. `orig_disp` 在 `g_real_grid_update` 之后读取；若 Sony 在 update 中改了
   dispState，记录到的 baseline 可能和下次 restore 时不一致（未证明有实例）。
7. `fm_applied >= 12u` 的静态上限、以及 `*(u32*)(act_grid+0x7D0)==1` 的
   “disabled”判断：`+0x7D0` 实际是原生 `0x52DBD8` 写入的 **grid mode（0..2）**，
   并非严格的 disabled 位（原生 `update_impl` 里 mode==1 确实会跳过一段逻辑）。
   遮罩把它当“disabled==1”是猜测，语义可能反/可能错。

## 7. gate 与 wrapper 复查（问题 5）

`build/src/modules/a7r3_frame_mask.c` 的当前生成结果：

- `fm_set_num` 内：`if (gd0) { *(u8*)(lines+0x1EC)=…; return; }` / `if (gd1)
  g_lines_set_num(lines,n);`
- `fm_draw_lines` 内：`if (gd2) g_lines_draw(lines,idx,x,y,w,h);`
- `fm_set_color` 内：`if (gd3) g_sprite_set_color(spr,idx,col);`
- 安装处仍是 `g_lines_draw = ...; g_lines_set_num = ...; g_sprite_set_color = ...;`
  （`BULK` 只替换带左括号的调用名，不碰赋值）。
- `tools/port_patches.py:864-881`：先 `BULK` 替换真实调用点，再插 `WRAPPERS`；
  且仅在 `"static void fm_set_num("` 不在文本时执行 → 幂等。**顺序修复正确**，
  生成源码里没有自递归（与 2026-12-20 之前 reduced 版本里
  `fm_*` 调用自己形成对比）。
- 产品默认：`/tmp_bt/addon_griddraw`、`addon_griddraw2`、`addon_gd0..gd3` 都不存在
  ⇒ 所有 wrapper 都是空操作，只有 `grid` 安装钩子。`grid` 单独安全与这些一致。
- 注意 `gd0` 分支优先级**高于** `gd1`（见 §6.2）。

## 8. 尚未证明 / 下一步最安全的静态实验（不上机）

1. **追 `vtable+0x1F4`（0x544E75，GEN_Icon 裁剪）的触发条件**：它读
   `+0x1C8/+0x1CC`，并在 `+0x1C8/+0x1CC <= 资源图尺寸` 时会走
   `GEN_Icon::setSize + setImageClipScaling` 的计算。若 grid-off 状态
   `+0x5E4/+0x5E8` 的 setter 会在某次 update 里调用它，而遮罩又把 `+0x1C8/+0x1CC`
   改成 640/480，则可能出现与原生不同的裁剪参数。需要静态读
   `0x544E74` 的调用者（虚表 `+0x1F4` 的 xref）确认是否有界。
2. **确认 `griddraw`-only 冻结是否等于 “调 0x5447DC 时 Widget size=0”**：
   用静态方式求 `0x52DBD8` 是否在 grid mode 0（Sony grid 关）时也被调用
   （其调用者 `0x362B72` 在 `getViewConfig` 的上下文里），以及 grid 关时
   `ACT_IconGridLine` 是否已经 `setSize(640,480)`。若没有，0x5447DC 会把
   `+0x1C8/+0x1CC` 钳成 0；再核对随之而来的 `GEN_Icon` 裁剪/`drawLine` 检查
   是否会留下不一致状态。仍只是静态因果，不直接上机。
3. **静态核对 `applied` 早退分支**：与未 apply 时相比，缺少
   `if (!sony_will_run) g_grid_update_impl(act_grid)`。需要看原生 `update_impl`
   的调用频率是否被某状态机依赖（可能解释“apply 后过了一段时间才 dead”）。
4. **对 `CColor` 字段顺序**：反汇编 `0x7A14FE` 构造器确认 `r,g,b,a` 偏移（小项，
   只影响颜色不影响崩溃）。
5. 在 1–3 有结论前：**所有绘制 gate（`griddraw`、`griddraw2`、`gd0..3`、
   `gridsize` 仅日志）继续禁用；只允许 `grid` 安装级验证。不要提出/执行任何
   设备探测。**

## 9. 建议的源码修正（**仅为提案，未改运行时源码**）

> 这些修改的方向来自上述静态事实；在 §8 未完成前，**不要**因此去上机开 gate。

```c
/* 正确命名；两者不是同一个函数 */
#define VU2_PAS_GRID_SET_AREA  0x005447DDUL  /* slot +0x1C0: writes +0x1C8/+0x1CC, clamped */
#define VU2_PAS_GRID_SET_SIZE  0x00544DB4UL  /* slot +0x02C: Widget::setSize + GEN_Lines::setSize */
/* 若要在 hook 里复制原生定尺寸，原生先用 ACT_IconGridLine 虚表 +0x2C 把 640x480
   设到外层，再调 0x544DB4(pas_grid, 640,480)。单独 0x5447DC 只是设面积。 */

/* 显式保留位模式，别再用 float 形参中转 */
static void fm_draw_lines(void *lines, unsigned idx,
                          uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (a7r3_file_exists("/tmp_bt/addon_gd2"))
        g_lines_draw(lines, idx, x, y, w, h);
}

/* 删除 gd0 分支：不要绕过 GEN_Lines::setLineNum / Widget::initSprite */
static void fm_set_num(void *lines, unsigned n)
{
    if (a7r3_file_exists("/tmp_bt/addon_gd1"))
        g_lines_set_num(lines, n);
}
```

另建议：读几何时用 `f32_to_i32(*(u32*)(pas_grid+0x1C8))` /
`...0x1CC`（而不是完全硬编码 640x480），并把 `+0x7D0==1` 的“disabled”判断改成
对真实 grid mode 语义的注释，避免继续误用。

## 10. 证据文件索引（均在 `build/analysis_mask/`，未跟踪）

- `pas_grid_family.txt`  `0x544700–0x544A80`（setter 群 + draw 开始）
- `pas_grid_ctor.txt`    `0x544C00–0x545100`（含构造 `0x544FA8`、析构 `0x544E0C`、setSize `0x544DB4`）
- `gen_lines_family.txt` libObj `0x4091E0–0x409520`（GEN_Lines 构造/方法）
- `sprite_family.txt` / `sprite_region.txt` / `initSprite.txt`（Sprite 容量与范围检查）
- `libobj_state_fns.txt`（`GetEventId 0x400A08`、`getDispState 0x400B0C`、`setDispState 0x400CC2`）
- `update_impl_full.txt` / `update_impl_ctx.txt` / `xref_52cd.txt`（原生 update/size 调用）
- `dump_vtable.py` / `dump_vtable_reloc.py` / `elf_util.py`（可复现的 vtable/reloc dump 脚本）
- `vu2_full.txt`（viewUnified2 全文反汇编；只用于 xref 搜索，约 84 MB）

## 12. 2026-12-21 实机闭合（candidate applied）

按 §11 的安全候选修好并逐级放行后，设备结果如下：

1. 只开 `addon_griddraw`（已删除 area-setter 调用）不再冻结；HITS/APPS 到 `0x2b`。
2. 再开 `addon_griddraw2`：`DRAW=0x202801e0`，HITS `0x50`，无 fault。
3. 再开 `addon_gd1`：HITS `0x58`，无 fault；真实 `setLineNum→initSprite` 通过。
4. 再开 `addon_gd2`：HITS `0x77`，无 fault；`drawLine` 通过。
5. 再开 `addon_gd3`：HITS `0x11b`，无 fault、无冻结，但**屏幕不可见**。
6. 恢复 `if (!orig_disp) g_set_disp_state(pas_grid,1)` 后：用户确认看到 1:1 半透明遮罩。
   日志 `DRAW=0x202801e0`、`DISP=0x400`（orig_disp=0、当前 line count=4）、`FAULT=0`。

结论与对 §11 的修正：
- §11 中“don't force g_set_disp_state, let native update manage”这条实测不成立；
  原生 update 后 dispState 保持 0，必须保留最终 `g_set_disp_state(pas_grid,1)` 才可见。
- 其它候选（删 gd0、删 area setter、无 early-return、每次 reapply、uint32 参数）保留。
- 修复源码在 `local/modules/a7r3_frame_mask.c`（完整本地 overrides，重建时覆盖 patched build/src）。
- 实测构建：`build/addon_lut.so` 1,858,156 B，
  SHA-256 `814D50826813FA0EE4B1A9F7C08AAF77CFD11210770B20363EB60B66EA4A63A5`。
  该实测仍需五条绘制 gate 同时存在：`griddraw,griddraw2,gd1,gd2,gd3`（外加 `grid`）。
  这些 gate 尚未折叠进正式 `addon_grid` 路径；要交付前需做这个折叠。
- 4:3 用 640×480 全屏几何会算成 0 条遮罩（因为面板本身就是 4:3）；用户反馈“4:3 这个比例不太行”。
  这是几何基准限制，不是冻结。今后若要做有效 4:3，需改用实际 3:2 取景区域（例如 640×426，x=0,y=27）
  再重新验证 1:1/2.35:1；用户已同意暂时保持现状。

---

## 11. 续查（2026-12-21）：§8 三项静态检查

> 仍为纯离线；没有接触相机/USB，没有开任何 gate，没有改运行时源码。
> 结论先行：**三项检查都没有找到新的“必然崩溃”路径；`griddraw` 单独冻结的
> 机理仍未证明。** 但得到了两个可用来收窄的硬事实：(a) 原生 `+0x1C8/+0x1CC`
> 在非触摸-拖角路径下从不为非零，遮罩的 area setter 是唯一的写入者；
> (b) 应用后 early-return 使 hook 从“每个 no-event tick 强制 `update_impl`”
> 立刻变成“只在原生事件上 `update_impl`”，而这个差异恰好与 `griddraw` 生效同刻发生。

### 11.1 `vtable+0x1F4`（`0x544E74`）GEN_Icon clip path —— 未找到危险点

- 虚表 `+0x1F4` 的全部读取点都在 `PAS_Grid` 方法内：
  * `0x54488C`：setter `0x544872`（值变化时才走到）。该 setter 写 `+0x5E4`
    （`r1==2` 先折成 `1`，`cmp r3,r1; beq` 同值跳过），然后 `ldr r3,[r0]; str r1,[r0,#0x5E4];
    ldr r3,[r3,#0x1F4]; blx r3`。
  * `0x5448A6`：setter `0x544894`（写 `+0x5E8`，同值跳过）。
  * `0x5448E0`：`0x5448CA(pas_grid, r1)`，当 `r1!=0` 时先
    `GEN_Icon::setMode(this+0x3C4, 2)`（`blx 0x15A2BC`）再 `vptr[0x1F4]`；
    `r1==0` 时只 `setMode(3)` 不走 clip。
- 这些 setter 的原生调用者：
  * `update_impl` `0x52DA8A: mov r0,r4; bl 0x52CD4C` → `0x52CD4C` 读
    `[act+0x7D0]`，只有值为 0/1/2 才尾调 `0x544872(pas_grid, value)`（2→1）。
    即每次 `update_impl` 都会“尝试”把 `+0x5E4` 同步为 grid mode；只有变化时才进 clip。
  * 网格类型配置 `0x52D1FC` 的 case 1/2/3 分别调 `0x5448CA(pas_grid, 0/0/1)`
    （`0x52D234/0x52D25E/0x52D28E`）→ **case3 会触发 clip**。
  * 右下角拖拽函数 `0x52CD6C` 里也有 `0x544894`/`0x5448CA` 调用（触屏路径）。
- clip 本体 `0x544E74`：
  ```
  0x544ECC: ResourceManager::sys_getInstance(); getImageSize(resId, &imgW@[r7+6], &imgH@[r7+4])
  0x544EDC: s14 = [+0x1C8] (float); s15 = (float)imgW
  0x544EE8: vcmpe s14,s15; bgt 0x544F8E    ; if areaW > imgW → return
  0x544EF4: s14 = [+0x1CC]; s15 = (float)imgH
  0x544F00: vcmpe; bgt → return
  0x544F16: GEN_Icon::setLocalPos(this+0x3C4, this+0x5F4)
  0x544F24: GEN_Icon::setSize(this+0x3C4, areaW, areaH)
  0x544F2E: GEN_Icon::setImage(this+0x3C4, resId, 0)
  0x544F82: GEN_Icon::setImageClipScaling(this+0x3C4,
            (imgW-areaW)*0.5, (imgH-areaH)*0.5, areaW, areaH, 0, 0, areaW, areaH)
  ```
  没有任何循环、索引、容器容量或回调；全是有限 float 与 GEN_Icon 的普通 setter。
- 把 area 从 0 改成 640/480 的效果只有两种：选中资源的图片 `<640x480` 时
  **提前 return**（不比原来更危险）；图片 `>=640x480` 时让 GEN_Icon 以 640x480
  的尺寸/裁剪参数更新（普通 widget setter）。**无法从这条路径推出冻结。**
- `0x5447DC` 本身不调 `vptr+0x1F4`（只读 `vptr+0x24/+0x28`）；所以遮罩写 area
  不会让 clip 自动重跑，只有后续 mode/setter 值变化才会。

### 11.2 Widget size / `PAS_Grid::setSize` 缺失？—— 证据不支持“size=0 导致”

- `0x544DB4`（`PAS_Grid::setSize`）的**全部**直接调用点只有两个：
  `0x545058`（构造器，`(0,0)`）与 `0x52DBF8`（`(640,480)`）。
- `0x52DBD8` 的唯一调用者是 `0x362B72`，位于按 widget 应用视图配置的回调函数
  `0x362A4C` 中（它的 Thumb 指针 `0x0362A4D` 在 `.data.rel.ro 0x8694D0` 的参数
  处理函数表里；同一回调 `0x362AB2` 还调用 `LayoutableWidgetBase::setDispState`）。
- `0x52DBD8(act_grid, r1)`：
  ```
  52DBD6: cmp r1,#2 ; bhi → return           ; r1>2 直接返回
  52DBD8: push …; r4=r0
  52DBE2: ldr r3,[r0]; str.w r1,[r0,#0x7D0]  ; grid mode
  52DBE8: r2=0x43F00000 (480.0f); r1=0x44200000 (640.0f)
  52DBE2..52DBEE: ldr r3,[r3,#44] (0x2C); blx r3  ; ACT_IconGridLine 的 setSize
  52DBF0: r0=act_grid+0x1BC; r1=640.0f; r2=480.0f; bl 0x544DB4
  52DBFC: tail 0x52D9F0 (update_impl)
  ```
- 因此正常的 live-view 配置路径（mode 0/1/2，走 `0x362A4C` 这个配置回调）会把
  `ACT_IconGridLine` 和 `PAS_Grid`/`GEN_Lines` 的 Widget size 都设为 640x480；
  此后 hook 里的 `0x5447DC(640,480)` 写入的就是同一对值，不会触发钳制。
- 反过来，如果（假设）size 一直是 0：`getWidth()==0` 时 setter 只会把
  `+0x1C8/+0x1CC` 写成 0（本来就是 0），**不是崩溃**。
- 另外，**原生唯一会写 `+0x1C8/+0x1CC` 的地方就是右下角拖拽分支**：
  `0x52CD9C: sub.w sl,r8,#636; cmp sl,#8; bhi 0x52CDDA`  &&
  `0x52CDA6: sub.w r3,r5,#476; cmp r3,#8; bhi` 都通过（`r3∈[636,644]`,
  `r2∈[476,484]`）才在 `0x52CDBE..0x52CDC8` 调 `0x5450A0(pg,2)`、
  `0x544894(pg,fp)`、`0x5447DC(pg,640,480)`、`0x54493E(pg,0,0)`。
  所以没有用户拖角时 `+0x1C8/+0x1CC` 一直是 0 —— 与之前“读出来是 0”的实测一致。
- 结论：**「缺了原生 setSize，Widget size=0，遮罩 setter 因此炸」这一假说没有
  静态证据**；正常配置路径已经做过 setSize(640,480)。`0x5447DC` 的可疑之处只剩
  「它只会在原生拖角序列里出现，遮罩单独调用它的上下文与原生不同」。

### 11.3 `applied` early-return 的状态机差异（有差异，但不直接解释冻结）

- `LayoutableWidgetBase::GetEventId`（libObj `0x400A08`）：无 Event
  （`[self+0x174]==0`）时返回 `0x400A28` 处的字面量 **`0x11012004`**
  （不是小值！之前把该字面量误读成 4 的猜测已由读取原文件纠正）。
  即 **no-event tick 的 ev = 0x11012004**：`>5` 且 `!=0x17004001`，
  所以原始 `update`（`0x52DC69`）在这些 tick 上直接返回、不调 `update_impl`；
  hook 里 `sony_will_run == false` → 会执行 `if (!sony_will_run) g_grid_update_impl(act_grid)`。
- 未 apply（gate 关或还没有 apply 过）：每个 no-event tick 都强制跑一次
  `update_impl`（`0x52D9F0`）；`grid`-only 的安全日志里 `SDK_MASK_HITS` 增长而
  从未 apply，就是这个状态。
- 一旦 `slot->applied_ratio` 被写入，early-return 分支只调 `g_real_grid_update`，
  **不再强制 `update_impl`**：此后只有 `ev<=5` 或 `0x17004001 && has_dirty`
  才跑 `update_impl`。这是 hook 与原始 update 行为完全一致的状态。
- 判断：这个差异真实、而且与 `griddraw` 第一次生效同一时刻发生，但
  “停止额外强制调用、回到 Sony 原生行为”本身难以解释崩溃；它更直接的影响是
  **持久性**：下一次事件驱动的 `update_impl` 会在 `0x52DB28` 调
  `0x544CC0`→`GEN_Lines::setLineNum`（`0x15A384`）把线数改回 Sony 值，
  而 early-return 让 hook 不再重加，遮罩会消失。
- 另外，强制路径可能在同一次事件里出现“原始 update 已调过 impl，hook 又调一次”
  的双跑；没有证据表明它有害，但这是实现上的冗余。

### 11.4 目前最安全的**具体代码改动候选**（未应用，不上机）

按证据强度排序：

1. **删除 `gd0` 分支**（§6.2 已证明 OOB），`fm_set_num` 只留
   `if (gd1) g_lines_set_num(lines, n);`。
2. **从 hook 里删掉 `g_pas_grid_set_size(pas_grid, F32_640, F32_480)` 调用**，
   并且不要安装/调用 `g_pas_grid_set_size`（保留宏/注释即可）。依据：
   - `GEN_Lines::drawLine` 的范围检查用的是 `GEN_Lines` 自己的
     `Widget::getWidth/getHeight`（由原生视图配置路径 `0x52DBD8 → 0x544DB4`
     设成 640x480），**不是** `+0x1C8/+0x1CC`；遮罩传的是绝对坐标 rect，
     完全不需要设置 area；
   - `+0x1C8/+0x1CC` 只服务原生拖角几何，遮罩改它们只会扰动原生状态；
   - 它是 `griddraw` 门打开后**唯一**新增的外部调用（其余新增语句都是局部
     读/算/写静态变量）。删掉它后，`griddraw` 单独开启就只剩纯记账逻辑，
     可以无风险地把“冻结是否来自这次 area setter 调用”与其它因素分开。
3. `gx/gy=0, gw/gh=640/480` 的硬编码**保留**，不要改成读 `+0x1C8/+0x1CC`
   （它们在没有拖角时就是 0）。
4. 不主动 `g_set_disp_state(pas_grid, 1)`：让原生 `update_impl` 自己管理
   disp state（`0x52DB4C` 一带的 setDispState）；这也是 `griddraw2` 路径里
   除画线外的新增调用之一，建议移除。
5. 持久性（功能、非崩溃）：不要用 early-return 跳过 re-apply；在每轮
   `update_impl` 之后（无论事件来源）重新 `setLineNum/drawLine/setColor`，
   或者每次先 restore 再 apply。

最小、最保守的候选 patch 就是 (1)+(2)：删除 `gd0` 分支、删除 area setter 调用。
在进一步静态/审查确认前，**不要因此上机开 gate**；这里只给出候选，不作为
“已经安全”的结论。
