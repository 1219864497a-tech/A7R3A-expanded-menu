# 功能拆散验收矩阵（一次只加一个）

> **重要：不同功能在**不同**产物里**
>
> | 产物 | 含哪些模块 | 用在哪 |
> |---|---|---|
> | `build\addon_release.so` | fb / input / dual_hud / pb_focus / touch / tab7 | 日常验收（干净版） |
> | `build\addon_core.so` | 上面 6 个 + **shutter_sfx** | 只用于调 sfx |
> | `build\addon_all.so` | 上面 7 个 + **gesture / frame_mask / lut / fl4_stub** | 手势、LUT、画幅遮罩都**必须用这个** |
>
> `-Core` 构建**不包含** gesture / lut / grid，它们的门会落到弱桩上（`install` 返回 -1、`set_enabled` 空操作），表现为"没反应"。这是本轮踩到的坑。

## 铁律

1. **一次开机只注一次**（模块不能卸载，叠加会伪造故障）；
2. **每次只加一个门**，其它一律不加；
3. 崩了就停，记录"最后一条 `SDK_*` 日志"，修完再进下一个；
4. 每次之间**拔电池 10 秒**（软关机不清 RAM）。

---

## 门一览

| 门 | 打开的功能 | 备注 |
|---|---|---|
| `i1` | 帧缓冲 + ioctl 钩子 | 基础，其它都依赖它 |
| `i2` | 输入层（OSAL / 触摸队列 / EV） | 触摸的前置 |
| `i3` | 双显（水平仪 + 直方图） | |
| `i4` | 回放对焦框 | 已修好（毒指针置 NULL） |
| `i5` | 快门音效 | **已知崩**，待定位 |
| `i6` | 菜单触摸 | V1.72 起同一开关也接管取景页 Fn 栏的 2×6 格点选（日志 `SDK_FNTOUCH_*`） |
| `i7` | 第 7 大类 | |
| `gesture` | 双指放大 / 滑动 / **A5 上半屏滑动=后拨轮** | 需要 `i2`；A5 还要「菜单触摸控制」开着（`fn_belt_open()` 与 Fn 点击同源），日志 `SDK_GES_FNSTEP` |
| `wifi5g` | **5GHz WiFi 六档**（V1.77） | 无独立门，随 entry 无条件 install；自校验失败即 `SDK_WIFI5G_READY=0` 且菜单行显示未就绪。日志 `SDK_WIFI5G_MODE` / `SDK_WIFI5G_HITS` |
| `focus_bracket` | **包围对焦**（V1.78） | 只在完整版编译；自校验 13 条偏移，失败即行显示未就绪。运行时日志 `SDK_FB_READY` / `SDK_FB_SHOT` / `SDK_FB_CANCEL_KEY`；依赖快门音效的 RecCnt 心跳（`addon_nosfx` 会退化） |
| `lut` | LUT 列表（只读） | 需要 `i1` |
| `grid` | 画幅遮罩 | **8 条偏移未定**，预期 `SDK_MASK_MISMATCH` |

调试用附加门：`notick`（关 pb_focus 轮询）、`pbnofea` / `pbnoplay` / `pbnovspb` / `pbnodtor` / `pbnoev`（pb_focus 钩子分组）。

---

## 执行表（按顺序，打勾）

| # | 功能 | 命令（`.\test.ps1 -So build\addon_core.so -Gates ...`） | 期望日志 | 屏幕判据 | 结果 |
|---|---|---|---|---|---|
| 0 | 基线 | `i1,i2` | `SDK_PF_BAD=0`，无崩溃 | 相机正常 | ☐ |
| 1 | 双显 | `i1,i2,i3` | `SDK_DUAL_HOOKS=0x1`、`SDK_DUAL_PAYLOAD_OK=0x1` | DISP 切到水平仪 + 直方图**同屏** | ☐ |
| 2 | 对焦框 | `i1,i2,i4` | `SDK_PB_HOOKS=0x1` | 回放出现红框 | ☐ |
| 3 | 触摸 | `i1,i2,i6` | `SDK_MTOUCH_HOOKS=0x1` | 菜单里能点（此组合无第 7 类，点原厂菜单项） | ☐ |
| 4 | 第 7 大类 | `i1,i2,i7` | `SDK_TAB7_INSTALLED=0x1` | 菜单出现第 7 类 | ☐ |
| 5 | **双指/滑动** | `i1,i2,i6,i7,gesture` | `SDK_WANT_GESTURE=0x1`、`SDK_NEW_GESTURE_AFTER` | 菜单里双指缩放、滑动滚动 | ☐ |
| 6 | **LUT** | `i1,i2,lut` | `SDK_WANT_LUT=0x1`、`SDK_NEW_LUT_AFTER` | 第 7 类里 LUT 项列出卡上 `.cube` | ☐ |
| 7 | **画幅遮罩** | `i1,i2,i7,grid` | `SDK_WANT_GRID=0x1`、`SDK_MASK_MISMATCH=0x…` | 不崩即可（功能预期不生效，等补偏移） | ☐ |
| 8 | **快门音效** | `i1,i2,i7,i5` | `SDK_SFX_S1…S4` 中最后一个 | 静音快门有声音（若通过） | ☐ |

> 第 5–8 项是目前唯四没验证过的；前 4 项已在本机通过组合验证，这里只是**单独复核**，可以跳过或抽查。

---

## 每项失败时怎么报

| 现象 | 记录 |
|---|---|
| 注入后立刻崩 | 记录 `addon.log` 里**最后一条** `SDK_*` |
| 按 MENU 崩 | 记录"第 7 类出现了没有" |
| 操作某项才崩 | 记录具体动作（点/双指/滑动/快门） |
| 不崩但功能没反应 | 记录对应 `SDK_WANT_*` 与 `SDK_*_AFTER` 是否存在 |

---

## 修的顺序建议

1. `gesture`（最可能直接可用，依赖已全部验证）
2. `lut`（文件层已全部 VERIFIED，属纯逻辑）
3. `sfx`（面包屑已就位，一次跑就能定位）
4. `grid`（需要实机取 `SDK_MASK_MISMATCH` 的值，再回填 8 条偏移）

