# 触摸优化（touchfix candidate31）并入记录 — 2026-12-28

## 来源与限制

用户分享包：

`D:\opencode\A7R3A-touchfix-candidate31-share-20261228 (1)\A7R3A-touchfix-candidate31-share-20261228`

包内**只有编译好的 `addon_touchfix_candidate31.so`、README、校验和、持久化升级脚本**，
没有 `A7R3A-touchfix-work` 的源码、diff 或 patch（DEBUG 路径指向另一台机器的
`C:/Users/ZhuanZ/Documents/deepseek-harness/default-workspace/A7R3A-touchfix-work`）。
原二进制已归档为 `build/addon_touchfix_candidate31.so`，
SHA-256 `78753e8f31b16134068f8489f459198bd5fffea63222ef1ef35bf60714f16763`（与分享包一致）。

该 candidate31 不含 SA2、也不含当前菜单优化，不能直接替换当前 `addon_lut.so`。
因此本次是按 **README 列出的行为 + 反汇编确认的常量/函数**，在当前源码里重做了同一批
触摸优化（**不是逐字复制原 touchfix-work 源码**）。原候选的 SELFTEST/屏幕分类状态机等
调试代码没有搬入。

## 已并入的触摸改动

### 1. 返回热区收回到右下角 120×50

`local/modules/a7r3_menu_touch.c` 的 `is_bottom_right_back()`：
`x >= 480` → **`x >= 520`**，即 x=520..639、y=430..479。原来 160px 宽的右下角
不再盖住菜单最后一级右侧的内容。

### 2. 返回键一次 MENU（60ms）+ 等界面变化，不自动补发

新增 `send_menu_back_and_wait(vsm)`：

- `a7r3_input_send_key_click(A7R3_KEY_MENU, 60u)`（原为 20ms）；
- 记录 `state/level/cat/page/row`，最多等 500ms 看这些字段或 `setting_view_valid`
  是否变化；变化写 `SDK_MTOUCH_BACK_RX=1`，等不到写
  `SDK_MTOUCH_BACK_NOEFFECT=1`；
- **只按一次 MENU，绝不自动再补按**，避免界面慢时一次退两级；
- 用于 `handle_popup_tap` 的外侧返回，以及 `process_one_tap` 的右下返回；
  WB 页面右下返回用 `send_menu_back_and_wait(NULL)` 只发 60ms MENU。

### 3. 菜单打开时原始触摸不再重复送给原生 UI

`local/core/a7r3_input.c` / `.h`：

- 新增 `g_menu_touch_swallow` 和 API `a7r3_input_set_menu_touch_swallow(int)`；
- 触摸事件在 tap 环、gesture 环捕获完成后，如果该标志开且能 `g_osal_free_msg`，
  就释放消息并 `continue`，不再交给原生处理；
- `a7r3_menu_touch_tick()` 每次根据 `g_cur_setting_view && setting_view_valid()`
  设置/清除这个标志；`a7r3_menu_touch_set_enabled(0)` 与 `a7r3_menu_touch_remove()`
  也会清零。

### 4. 顶部标签不合并点击

`a7r3_menu_touch_tick()` 的 350ms 同位置去重仍保留，但 **y < 65 的顶部类别标签**
不再参与该去重：快速第二次点同一标签也会被传递（标签页切换仍等原生重绘，不是瞬间切换）。

### 5. 极短触摸的孤立抬起恢复 + 250ms 同位置去重

`local/core/a7r3_input.c` tap 捕获：

- 若在 `g_tap_down == 0` 时收到 release，且仍有可用的 raw 坐标，就生成一个
  x0=y0=释放点的 tap（孤立抬起恢复）；
- 记录该孤儿触摸的屏幕 xy 与时间；250ms 内同位置再来一个正常 tap 时把它吞掉
  （`g_tap_orphan_pending`），避免一次触摸触发两次返回。

### 6. LUT 卡自动扫描只在进入第 7 类时触发

`local/modules/a7r3_native_tab7.c` 的 `tab7_mlt_update_hook()`：

- 读取 `self+0x1d4` 的当前分类为 `cur_cat_now`；
- 自动扫描条件加 `cur_cat_now == 7 &&`；不再在任何其他类别的 MLT 重绘上扫描；
- 原有的 8 次有界重试、成功才 latch、更新 LUT select/pack 节点计数等逻辑不变。

### 7. 未改动的相关行为

持久化环境的「认证标识 → 一键固化」标题钩子仍在原处；原生重绘、菜单体绘制、
LUT 选择本身没有改动。

## 构建 / 测试

| 产物 | 大小 | SHA-256 |
|---|---:|---|
| `build/addon_touchmerge.so` = `build/addon_lut.so` | 2,327,832 B | `556FDB3C4DEA854D87AF40539B46AC874289DDA9C6586D66615946AEC7A67AAE` |
| `build/addon_touchmerge_core.so` | 690,096 B | 强未定义 0 |
| `build/addon_release.so` | 690,096 B | 强未定义 0 |
| `build/addon_touchfix_candidate31.so`（原候选归档） | 2,158,024 B | `78753E8F…F16763` |

654 项 Python 测试全过（`build/touchmerge_full_tests2.log`）。**仍未上机**；
与 candidate31 原二进制的行为不是逐指令等价（原源码未提供），上机前需重点验证：
菜单内所有触摸（原始触摸被吞后仅剩我们的 tap 合成路径）、返回一次只退一级、
右下角热区、极短触摸、顶部标签快速连点、进入 Tab7 后 LUT 自动扫描。
