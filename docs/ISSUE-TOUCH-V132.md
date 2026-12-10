# V1.32「LUT 版触摸失效」报告核对（2026-12-10）

> 对象：外部 issue《A7R3A(fw 1.00) 用 V1.32 / V1.31 的 `addon_lut.so`，注入全部成功但触摸完全失效》
> 结论先行：**"这个二进制坏了"不成立**；报告里两条代码级推断都是**读错了日志字段**。真正需要用户补一条日志才能定位。

---

## 1. 一句话结论

| 报告的说法 | 核对结果 |
|---|---|
| v1.31/v1.32 的 `addon_lut.so` 必然触摸失效，除非换 V1.1 | ❌ 反证：本仓库自己在 2026-12-07 用**同一个 506,132 B 的 V1.31 LUT 构建**跑出过触摸滑动日志（见 §2.1） |
| LUT patch 在触摸表初始化之后，把 TP 对象/vtable 换掉了 | ❌ `SDK_LUT_TRY=0x42004c` 不是地址，是「盘符+目录首字母」；用户层根本没有 patch AV-CAM 的代码（见 §2.2） |
| 只有 LUT 版含 `MTOUCH_SCROLL/SWIPE/PCNT`，两套手势互相干扰 | ❌ `a7r3_menu_touch.c` 两种构建都编译；upstream 版本里也有这些字符串（见 §2.3） |
| `-Quit` 之后 `addon_live` 没删 → 下次注入被拦 | ✅ 真，已修（§3.1） |
| 嵌入版 `python312._pth` 让 `PYTHONPATH` 失效 → `import usb` 失败 | ✅ 真，已修（§3.2） |
| 「实际必须 Python 3.12」 | ❌ 本机 3.11.15 + 随包 `.toolchain` 实测 `import usb / keystone` 正常（§2.4） |
| 型号门误判 → `exit 4` | ⚠️ V1.70 已改成"重绑驱动"而不是放宽门禁，不放宽是有理由的（§2.5） |

---

## 2. 逐条核对

### 2.1 "V1.31/V1.32 的 LUT 构建触摸一定是坏的"

`docs/DEBUG-LOGS.md` 第 7 行写明那批日志的模块是
`addon_lut.so 506,132 B（V1.31 补丁）`，而 §3.2/§3.3 里记录了：

```
SDK_MTOUCH_SCROLL=0x106
SDK_MTOUCH_PCNT=0x3d0036      ← 61 条列表，当前第 54 条
```

`SDK_MTOUCH_SCROLL` 只在 `a7r3_menu_touch_tick()` 里打印（`local/modules/a7r3_menu_touch.c` 的 tick，
处理滑动分支），也就是说**tap 事件到达了、回调跑了、还驱动了二级菜单翻页**。
同一个 506,132 B 构建在本机触摸是好的，所以"该二进制必然失效"这个前提不成立，
故障一定与**那台机器的运行状态**有关，而不是与 `.so` 的字节有关。

### 2.2 `SDK_LUT_TRY` / `SDK_LUT_MUT` 不是代码地址

`local/modules/a7r3_lut.c:1073` 打印的是：

```c
a7r3_log_hex("SDK_LUT_TRY=",
    ((unsigned long)(unsigned char)('A' + d_idx) << 16) |   /* 盘符 */
    (unsigned long)(unsigned char)dirs[dir_i][0]);          /* 'L'(LUT) / 'Z'(ZVC) */
```

于是 `0x42004c` = 盘符 `0x42`='B' + 目录首字母 `0x4c`='L' → **B:\LUT**；
`0x42005a` = B:\ZVC；`0x43004c` = C:\LUT。同理 `SDK_LUT_MUT=0x420002`
（`a7r3_lut.c:882`）= 盘符 'B' | mutex id 2。

这行日志说明的是"正在扫哪张卡"，与"改写显示对象"无关。
另外，`a7r3_lut_install()`（`a7r3_lut.c:1125-1168`）整个函数只做三件事：
解析 `libInfraFsys` / `libInfraMediaCommon` 的函数指针、扫卡读 `.bin`、把目录上传给内核模块。
**它一笔都不写 VU2/TP 的代码或对象**。真正改 AV-CAM 的是内核模块 `kmod/fl4/fl4.c`，
而它在两种构建里都是同一份。

### 2.3 字符串差不能证明"两套手势代码"

`a7r3_menu_touch.c` 位于 `build.ps1:121` 的公共源列表里，`-Release` 与默认（LUT）构建都会编译它；
upstream 原始文件里同样有 `SDK_MTOUCH_SWIPE`（`vendor/upstream-src/modules/a7r3_menu_touch.c:1062`）。
两个构建真正的差集只有 gesture / frame_mask / lut / lut_view / bulb14 / staple / perf_fix
（`build.ps1:129-152`），对应的是 `SDK_LUT_*`、`SDK_GESTURE_*`、`SDK_PERF_*` 这些前缀，
不是 `SDK_MTOUCH_*`。所以"只有 LUT 版有这三段"要么是拿错了对照文件
（比如 `-Core` 构建、或别的包里的 `addon_release.so`），要么是看串了别的字符串。
—— 结论：**这条证据不能用来支撑"手势代码互相干扰"**。

### 2.4 "必须是 Python 3.12"

`.toolchain\` 里没有带 ABI tag 的编译扩展依赖（`usb` 是纯 pyusb，`keystone` 走 `keystone.dll` + ctypes，
`libusb_package` 只提供 `libusb-1.0.dll`），实测：

```
py 3.11.15 / pyusb 1.3.1 / keystone ok / libusb pkg: True
```

也就是说 **3.8+ 都能跑**，`import usb` 失败的唯一原因是 `_pth` 让 `PYTHONPATH` 失效（见 §3.2），
不是版本问题。README 那句"3.8+"不用改成"必须 3.12"，否则会把能用的环境排除掉。

### 2.5 型号门：不该按报告的建议放宽

报告建议 `if ($m -match 'ILCE' -and $m -notmatch 'Temp libusb|Service Mode')`。
按这个改，`Sony ILCE-7RM3 MSC (Temp libusb)` 会被当成"读不到型号"直接放行，
交给注入器在线校验 —— 但注入器的校验只要求字符串里含 **`ILCE-7RM3`**（`host/deploy_ram.py:191`），
**A7R3 也满足**。PnP 名字是这条链路上唯一能区分 `7RM3` 与 `7RM3A` 的环节，
放宽它等于把 A7R3 也放进来（偏移不同，会异常）。

V1.70 采用的是更稳的做法（`test.ps1:183` 起）：临时驱动名（`Temp libusb` 且不含 `7RM3A`）
不判失败，而是**按 `ILCE-7RM3A` 重绑一次驱动**再校验。报告遇到的情况（v1.32 时代）
那段逻辑还不存在，所以属于**已解决**。本次只把失败提示改成"下一步该重绑"，不动门禁。

---

## 3. 已改动

### 3.1 `-Quit` 之后自动清标记（对应报告 (b)）

`host/r3a_inject.py` 的 `--quit` 分支在写完 `addon_quit`、等模块卸载后，追加：

```
rm -f /tmp_bt/addon_live /tmp_bt/addon_quit /tmp_bt/addon_off
```

理由：`addon_live` 是模块自己写的（`local/a7r3a_entry.c:384`），`addon_quit` 留着会让**下一次**
注入加载起来的模块立刻自杀，`addon_off` 会让它直接不启动。三个都必须清，清完就能直接再注入，
不必拔电池。`README.md` / `docs/FAQ.md` 的"拔电池"说法一并改了。

### 3.2 便携版 Python 自动补 `_pth`（对应报告 (c)）

`test.ps1:54` 新增 `Update-EmbeddedPth`：解析到解释器后，如果同目录有 `python*._pth`，
就把 `.toolchain` / `host` / `host\vendor` 三行插到 `import site` 之前（幂等，首次改动留 `.bak`）。
只在这一种布局下动手，普通安装版 Python 不受影响。

### 3.3 `-Build` 切换构建（对应报告 (d) / 方案 B4）

```powershell
.\test.ps1 -OneClick -Build lut       # build\addon_lut.so（默认）
.\test.ps1 -OneClick -Build v11-lut   # prebuilt\addon_lut_v1.1.so（529,676 B / D8C72181…）
.\test.ps1 -OneClick -Build release   # build\addon_release.so（无 LUT，用来对照）
.\test.ps1 -OneClick -Build core      # build\addon_core.so
```

`-So` 显式给的路径永远优先；`-Kmod` / `-Gates` 同理（以前 `-OneClick` 会把它们写死覆盖）。
V1.1 那份 529,676 B 的构建已入库为 `prebuilt\addon_lut_v1.1.so`
（SHA256 `D8C721818FA6AB63…`，与 issue 里作为"能用的那份"完全一致），
用户不必再自己翻旧版本。

---

## 4. 还没定位的那一步（需要用户补一条日志）

报告的四份日志里**没有一条 `SDK_MT_EN`**。这个字段由 worker 主循环每秒打印一次
（`local/a7r3a_entry.c:545`），而 `SDK_TAB7_SET` 是 UI 线程的钩子打的
（所以"第 7 类能点、方向键能动"与"worker 没在跑"完全不矛盾）。

两种可能，二选一即可定案：

| 日志表现 | 含义 | 下一步 |
|---|---|---|
| **没有** `SDK_MT_EN`、也没有 `SDK_NEW_LUT_AFTER` / `SDK_LUT_READY` | worker 卡在 `a7r3_lut_install()` 里（扫卡：`a7r3_lut.c:1066` 对 A:..Z: 各探两个目录，全走 libInfraFsys）。tap 在 worker 的 tick 里轮询，worker 不转就 0 事件 | 把扫卡挪到"首次进 LUT 页"再做，或先用 `addon_nolut` 关掉 LUT 验证 |
| **有** `SDK_MT_EN` 但没有 `SDK_MTOUCH_TAP` | 事件钩子没收到 TP 消息：多半是二次注入留下的旧副本把它顶掉了（`.so` 无法 dlclose，旧副本的 remove 会还原 GOT 槽） | 冷启动后只注入一次；`-Quit` 现在的清理逻辑正是为此 |

> 本仓库最新一次实机日志（V1.71，`build\last.log`）里
> `SDK_NEW_LUT_AFTER` / `SDK_LUT_READY` / `SDK_MT_EN` 都在，
> 说明"卡在扫卡"只在 v1.32 那次环境里出现过，当前代码没有复现。

请求用户回一行即可：

```powershell
python host\r3a_inject.py --cmd "/bin/busybox grep -aE 'SDK_MT_EN|SDK_NEW_LUT_AFTER|SDK_LUT_READY' /tmp_bt/addon.log | /bin/busybox tail -5"
```

---

## 5. 给 issue 的回复要点（可直接粘贴）

- 先谢谢报告：`-Quit` 不清标记、`_pth` 两条都确认是 bug，已在仓库修掉；
  现在 `-Quit` 会顺手删三个标记，卸载完可以直接再注入。
- `SDK_LUT_TRY=0x42004c` 不是地址，是 `B:\LUT`（盘符<<16 | 目录首字母）；
  `SDK_LUT_MUT=0x420002` 是 `B:` + mutex id。用户层没有"LUT patch 改显示对象"的代码，
  那部分在内核模块里，两种构建是同一份。
- V1.31 那个 506,132 B 的构建在本机（2026-12-07）是能滑动的（`SDK_MTOUCH_SCROLL/PCNT`），
  所以不认为二进制本身失效；请帮忙回一条 §4 里的 grep 结果，好确认是"worker 卡住"还是"钩子被顶掉"。
- 想马上用：`.\test.ps1 -OneClick -Build v11-lut`（已知可用的 V1.1 版，已随包）。
- 手机端先别急着换：等根因确定后桌面/APK 一起换，`assets` 里的 `.so` 与桌面同源。
