# 二级菜单与触摸翻页（V1.2）

> 范围：只在菜单/触摸层，不动内核模块，不改 LUT 与快门音效的计算。
> 三个改动文件：`vendor/upstream-src/modules/a7r3_native_tab7.c`、
> `a7r3_menu_touch.c`、`core/a7r3_input.c`（+ `a7r3_input.h`）。

---

## 1. 菜单结构

第 7 大类从「3 页平铺 16 项」改为「2 页 11 项 + 2 个原生二级菜单」：

```
拓展菜单（PAS_MenuListTab, 2 pages）
├─ 第 1 页（6 项）
│    EV 屏蔽 / 双显 / 回放对焦框 / 触摸 / 画幅遮罩 / 遮罩样式
└─ 第 2 页（5 项）
     快门音效设置 ── style 3 ──> 子页（5 项）
     │                            模式 / 选择 / 音量 / 试听 / 刷新
     LUT 参数调整 ── style 3 ──> 子页（4 项）
     │                            强度 / 对比度 / 饱和度 / 褪色
     LUT 风格（style 0 列表，19 项）
     刷新 SD 卡 LUT 包
     恢复全部默认
```

实现要点：

- 二级菜单项用 `DECL_SUBMENU_ITEM`（`0x0c = 3`），子页节点用同一 `node_vptr`，
  子页 props 只有一条 `{0x0b,1,2u}`——与上游 v3.0 完全一致；
- 两个新 proc id：`0x7f13`（音效）/ `0x7f14`（LUT），`PROC_ID_EXT_MAX` 同步扩到 `0x7f14`；
- 新增 4 个合成字符串 id（`0x7f010039..0x3c`）；
- 原来挂在 p1/p2/p3 上的项目只是换了父节点，**proc id 与处理函数都没变**。

## 2. 触摸模型

| 场景 | 命中 | 动作 |
|---|---|---|
| state 1 / level 2 | `mlt + 0x0f7c8` 的 popup | 点行 → 步进高亮 → ENTER |
| state 5 / level 4 | `cat + 0x0baa8` 的 popup | 同上（二级菜单里的列表） |
| state 5 / level 3 | 分类列表（无弹窗） | 点行 → ENTER |
| 任意 | 弹窗外 或 右下角 `(480..640, 430..480)` | 发 MENU：关弹窗 / 退一级 |
| 任意 | 竖直滑动 ≥40px 且竖 > 横×2 | 二级弹窗内翻 6 行，不发 ENTER |

滑动判定用的是 `a7r3_input_poll_touch_tap_ex()`：输入层在原来的 tap 事件里
多存了「第一落点」，`dx/dy` 就是整段手指位移，不需要第二条手势队列，
也不影响回放的左右滑页/双指缩放（它们走独立的 gesture ring）。

翻页是**连发 6 次 UP/DOWN**（每次 16ms 按住、等 120ms 看高亮是否移动）：
固件的列表只在高亮移动时滚动，所以这就是"翻页"；到首/尾会自动停。
一次翻页 ≈ 0.2–0.3s。

## 3. R3A 常量（2026-12-06 实机验证后定稿）

| 常量 | 值 | 状态 |
|---|---|---|
| `VU2_CAT_POPUP_OFF` | `0x0baa8` | 实机可用（分类弹窗能开、能点选） |
| `VU2_POPUP_TOP_REL` | `0x630c` | **首行**；`convHltPosToItem` = `*(u8)(self+0x630c) + offset` |
| `VU2_POPUP_HLT_REL` | `0x630d` | **高亮行**；`getHltPos` → `ldrb [r0,#13]` |
| `VU2_POPUP_OPEN_REL` | `0x630e` | open 置 1 / close 清 0 |
| `VU2_POPUP_ROWS` | `6` | `+0x6300` 不是行数（是 0/1 标志），行数固定 6 |
| `VU2_POPUP_GET_CNT_REAL` | `0x0053BFC5`（CARRIED） | **只在 mlt popup 上调用**；cat popup 不调用，避免错指针崩溃 |

> **踩过的坑**：`0x630c` 与 `0x630d` 极易取反。取反后短列表（top=0）一切正常，
> 一旦滚动 top≠0，点选就整体偏移 top，表现为"点哪都不对且没规律"。

## 3.1 两次实机问题复盘

**（1）SFX 子页一进就 SIGSEGV**

`SDK_FAULT_ADDR = 0x10652ade`，减 `0x15ad6` 得 `0x104FD008` —— 就是崩溃瞬间的
`g_last_mlt`。分类子页打开后该 tab 指针已失效，`mlt+0x15ad6` 落进未映射页。
`lookup_synthetic_utf8` 里两处该探测已删除，改用同步标志 `g_scan_popup_opening`。
（SFX 子页里有"刷新音效列表"行才会触发；LUT 子页没有，所以只有 SFX 崩。）

**（2）滚动后点选错行**

第 k 行 = `top + k`，代码错用了 `hlt + k`。已按固件 getter 换回，
并把"跳行"整条路径删除，`hook_cat_nav` 恢复直通。

## 4. 上机验收

1. `.\test.ps1 -So build\addon_lut.so`（先内核模块，后 .so）；
2. 按 MENU → 第 7 大类：应为 **2 页**，第 2 页 5 项，其中前两项带二级箭头；
3. 点「快门音效设置」：进入 5 项列表；点第 4 项「试听」应立即出声；
4. 点弹窗外 / 右下角：回到第 2 页，模式不变；
5. 点「LUT 风格」：列表 19 项；**向上滑一次**应跳到第 7 项以后（高亮不确认），
   再点一行生效；
6. 主列表点右下角：退回取景；
7. 日志对照：
   - `SDK_MTOUCH_TAP=` / `SDK_MTOUCH_RES=`：`RES` 的 bit24=1，
     `state<<16 | level<<8 | acted`；
   - `SDK_MTOUCH_SCROLL=`：高 8 位方向，低 8 位实际翻了几行；
   - `SDK_MTOUCH_SWIPE=`：位移与方向；
   - `SDK_TAB7_POPUP_HIT=`：2 = 音效刷新，1 = 音效选择。

## 5. 回滚

二级菜单只是 tab7 的节点树 + 触摸分支：

- 只想回到平铺菜单：把 `build/addon_lut.so` 换回 `build/addon_lut.so.bak-v11`；
- 想保留二级菜单、关掉滑动：删掉 `a7r3_menu_touch_tick()` 里的 `ay >= 40` 分支即可。
