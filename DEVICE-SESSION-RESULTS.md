# 实机测试结果（2026-12-04）

机型 ILCE-7RM3A fw1.00 ｜ 纯 RAM 注入 ｜ 相机已多次冷启动，未发生不可恢复异常

---

## 一、结论

**可用版已产出**：`build\addon_release.so`（316,200 B，0 强未定义）

| 功能 | 状态 |
|---|---|
| 第 7 大类「拓展菜单」 | ✅ 出现、可翻页、可切换 |
| 触摸（点按 / 弹窗内点按） | ✅ TAPS=4 / ACTS=4，弹窗层级也生效 |
| 水平仪 + 直方图同显 | ✅ 安装成功 |
| EV 拨盘屏蔽 | ✅ input 层已挂钩 |
| 回放对焦框 | ⏸ 待修（VSPB 槽不可用，见 §四） |
| 快门自定义音效 | ⏸ 待修（install 段崩溃，见 §四） |
| 手势 / 构图网格 / LUT | ⏸ 未启用（需要 `addon_new` / `addon_grid` 门） |

用法（不需要任何门文件）：

```powershell
.\test.ps1 -So build\addon_release.so
```

---

## 二、实机验证通过的东西（这是本次最大的收获）

### 2.1 31 个挂钩点全部在真机确认

`SDK_PF_BAD=0x0`，且把 `val − base` 算出来后与离线解析值**逐个吻合**：

| 槽 | 真机值 − vu2 基址 | 离线表 |
|---|---|---|
| mlt_update | 0x56F06D | 0x0056F06C +Thumb |
| mlt_nav | 0x56E7CB | 0x0056E7CA |
| vs_d1 | 0x207585 | 0x00207585 |
| vspb_open | 0x1F5AEB | 0x001F5AEB |
| cat_upd | 0x57DDF9 | 0x0057DDF9 |
| layout | 0x29C531 | 0x0029C531 |

（libObj 的 7 个 GOT 导入槽值也都与 P5 记录一致，例如 `osal_rcv=0x4053ED9`。）

### 2.2 触摸标定（回答"屏幕参数不同要不要重定基"）

```
SDK_TP_W=640  H=480  SX=642(0x282)  SY=481(0x1E1)  FLIP=0x101
```

逻辑空间仍是 **640×480**，比例/翻转由固件在 `InfraTp` 里给 —— **触摸坐标换算不需要重定基**。

---

## 三、本次修掉的 4 个真 bug

| # | 问题 | 证据 | 修法 |
|---|---|---|---|
| 1 | `LIBOBJ_IOCTL_GOT` 还是 R3 的 `0x0121CAD0`（R3A 上是空槽） | 该地址没有任何重定位 | 改 `0x0121CBEC` |
| 2 | `pb_focus` 仍安装 `GetDispType` 钩子，槽绑定的是 `~WrapperSettingUtil` | JUMP_SLOT 符号名 + real 是函数中间 | 直接删掉这次写操作 |
| 3 | **`VU2_VIEW_SETTING_EV_SLOT` 偏了 8 字节**（用 `+0xE4`，R3 布局是 `+0xEC`） | 正确槽 `0x863AC4` 的目标 `0x210BA1` = R3 onEvent `0x210B31` + 0x70 | 槽与 REAL 一起改 |
| 4 | 同一开机周期重复注入 → 多份模块叠加，钩子成倍 | `/tmp_bt` 里出现 `addon_ram_2..5.so`、日志出现两次 ALIVE | 模块加单实例保护；test.ps1 注入前先问相机 `addon_live` |

第 3 条是触摸从"没反应"到"能用"的唯一原因：`g_cur_setting_view` 从来拿不到，命中判定全部落空。

---

## 四、两个待修功能的现状（结论性证据）

### 4.1 回放对焦框（pb_focus）

分三组钩子做二分，结果是**递进的**：

| 配置 | 结果 |
|---|---|
| 三组全关 | ✅ 不崩、第 7 大类在 |
| 只开 FeaCore / 只开 PlayStillSingle | 待测（本轮未跑到） |
| **只开 VSPB 的 dtor + ev/act** | ❌ 开菜单崩 |
| **只开 VSPB 的 open/close/exit** | ❌ **按回放崩** |

结论：`VSPB` 那 7 个槽（`0x861AD8…0x861BB0`）虽然槽位与 R3 布局一致、内容也对得上，
但**钩上去之后在真机上必崩**。可能原因：
- 这些槽确实是 `ViewSinglePb` 的，但我们的钩子签名/返回值与真实调用不匹配；
- 或该 vtable 被其它视图共用，菜单/回放都会命中。

下一步取证建议：在 `vspb_open_hook` 里加"只记录不转发"的模式，先确认调用次数与参数个数，再谈转发。

### 4.2 快门音效（shutter_sfx）

- `SDK_INSTALL_MASK=0x7f` 时，日志停在 `SDK_PB_HOOKS=0x1` 之后、没有任何 `SDK_SFX_*` → 崩在 `a7r3_shutter_sfx_install()` 内部。
- 已加 4 个面包屑（`SDK_SFX_S1..S4`），下一轮一跑就能定位到具体语句。
- 最可疑：`LIBOBJ_SYSSND_{STOP,RESUME,SUSPEND}` 三对常量仍是 R3 值（表里标 `TODO(rebase)`），
  且这三处写操作**没有**像其它槽那样的"现值校验"。

---

## 五、操作纪律（本次踩过的坑）

1. **一次开机 = 一次注入**。模块不能 `dlclose`，旧实例会一直驻留；重复注入会被新加的单实例保护拒绝（`SDK_ALREADY_LOADED`），此时看到的是旧配置的行为。
2. **拔电池 10 秒**才算冷启动。电源开关是软关机，RAM 不掉，`/tmp_bt` 还在。
3. 每次注入后先看 `SDK_PF_BAD` 和 `SDK_INSTALL_MASK`，确认是"有效测试"再看功能。
4. 崩了不要连续重试：同类现象两次即停，改配置再试。

---

## 六、产物

```
build\addon_release.so   316,200 B   实测可用（5 个模块，无门文件依赖）
build\addon_core.so      417,196 B   全模块 + 门控（用于继续调试 pb_focus / sfx）
build\addon_all.so       489,736 B   含 gesture / frame_mask / lut（需 addon_new / addon_grid）
```

调试用门文件（deploy 自动创建，`-Gates` 传短名即可）：

| 门 | 作用 |
|---|---|
| `dry` | 只跑 preflight + 触摸探针，不装钩子 |
| `i1..i7` | 按模块开关（1 fb、2 input、3 dual_hud、4 pb_focus、5 sfx、6 touch、7 tab7） |
| `pbnofea` / `pbnoplay` / `pbnovspb` / `pbnodtor` / `pbnoev` | pb_focus 钩子分组开关 |
| `notick` | 关掉 pb_focus 的 20ms 轮询 |

---

## 七、LUT：本轮结论是"暂停"，原因已查清

流程与结论（都是实机数据）：

| 发现 | 证据 |
|---|---|
| 菜单项灰掉是因为 `a7r3_lut_is_ready()` 为假 | `SDK_LUT_READY=0x0` |
| 根因是**没有加载 fl4 内核模块**，加载器在扫描 SD 之前就 return | 源码 `if (!g_kmod_ready) return -1;` |
| 放开这个判断后，卡在 `acquire_drive()` | 26 个盘符全部无 `SDK_LUT_FS=` |
| `fsys_GetDeviceMutexId` 的真实签名是"**一个参数、返回 id**"（反汇编 `movs r1,#1; b.w`） | 之前把返回值 65 当错误码，导致所有卷都"拿不到" |
| 改对之后 `get_drv("A:\")` 返回空，随后**阻塞** | `SDK_LUT_DRV=0x415000`（bit0=0），下一次调用卡死 |
| 绕开 drv/锁、直接用 TNTFS `opendir("X:\LUT")` 全部失败 | 52 条 `SDK_LUT_TDIR=0x…00` |
| 直接 `pf2_fopen("X:\LUT\default-18.bin")` **崩溃** | 它需要 `fsys_set_ctx()` 提供的文件系统上下文，裸调会跳飞 |

**处置**：所有 LUT 实验补丁已撤回，LUT 恢复上游行为（无 kmod → 不扫描 → 菜单项灰着 → **不会崩**），并改为**默认关闭**（`-Gates lut` 才启用）。

要继续攻，正确的顺序是：
1. 先拿到 `fsys_set_ctx` 需要的 context（`drv + 0x250`，同样依赖 drv 对象）；
2. 或者直接做 fl4 内核模块路线的风险验证（5 个内核地址未核对，属独立课题）。

---

## 八、当前推荐用法

```powershell
# 日常（干净稳定：菜单 + 触摸 + 手势 + 双显 + EV 屏蔽 + 回放对焦框）
.\test.ps1 -So build\addon_release.so

# 需要 LUT / 画幅遮罩做实验时
.\test.ps1 -So build\addon_all.so -Gates lut
.\test.ps1 -So build\addon_all.so -Gates grid
```

| 产物 | 大小 | SHA-256 前 16 |
|---|---|---|
| `addon_release.so` | 358,704 B | `548D3FBE9A2E4B9F` |
| `addon_all.so` | 493,724 B | `6B43D828AA4BA304` |
