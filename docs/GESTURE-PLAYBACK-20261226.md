# 2026-12-26：持久化默认配置下相册左右滑动失效

## 现象

一键固化后（无 `/tmp_bt/addon_iN` 等显式门，loader 只放 `addon_arm`）：

- 相册回放仍能用原厂方式双击/双指放大照片；
- 扩展手势的单指左右滑却没有上一张/下一张，日志应为 `SDK_GES_CTX=0` 而非 `2`。

## 根因

持久化默认配置里 `full_features=1`，所以菜单触摸及 `gesture` 会安装并启用；
同时为了避开已记录的崩溃，`pb_focus` 是被明确跳过的（`SDK_PB_SKIPPED_DEFAULT`）。

`gesture` 的 `fire_swipe()` / `fire_pinch()` 通过 `a7r3_pb_focus_in_playback()`、
`a7r3_pb_focus_in_enlarge()` 判断当前是否处于未放大的单张回放。旧实现的公共读取函数
`read_pb_flags()` 第一行要求 `g_pb_installed && g_vu2_base`；非默认配置跳过
`pb_focus_install()` 时这两个变量从未赋值，因此：

- `in_playback()` 恒为 0，`fire_swipe()` 直接走 `SDK_GES_CTX=0` 返回；
- `in_enlarge()` 也恒为 0，双指放大/缩小注入同样失去上下文。

原厂的触摸放大不依赖本插件的这个分支，所以会出现“能双击/双指放大，但不能滑动翻页”。

## 修法

只改 `local/modules/a7r3_pb_focus.c` 的只读上下文读取：

1. `read_pb_flags()` 不再以 `g_pb_installed` 为前提。`g_vu2_base` 有值（显式安装了
   `pb_focus`）就沿用；否则用已有的 `a7r3_mod_base("/viewUnified2.so")` 查找模块基址。
2. 每次读取前仍调用 `a7r3_pm_readable()` 校验 `VU2_CUR_PB_BASE_OFF` 起 0x30 字节映射；
   查找/映射失败返回 0，保持 fail-closed。
3. `in_playback()`、`in_enlarge()`、`is_liveview()` 统一走该读取函数。`fire_swipe()`
   只在未放大、无隐藏 OSD 的单张回放里注入 `A7R3_KEY_LEFT` / `A7R3_KEY_RIGHT`，
   原有放大状态下不翻页的行为不变。
4. 不安装、不启用任何 `pb_focus` 钩子，不调用原厂播放函数，不写内存；只读取回放状态
   字段。`fire_group_tap()` 等有依赖 `g_pb_group_type` 的路径在 `pb_focus` 跳过时仍为
   0（分组状态只有 `pb_focus_tick()` 才会更新），不凭空猜测。

这不是把 `pb_focus` 默认打开，也不影响 `pb_wave` 的显式门。

## 产物

用 `5eaae44` 工作树（`build/addon-label-work`，已有原生标签改名改动）重建默认插件：

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `prebuilt\oneclick-a7r3a-20261226\addon_lut_zh_label.so` | 2,132,592 | `5c80f41a321cea40c6f06d6393f99cc8e935655eed8e6edf4b652ad9d6c8aaea` |

旧标签插件 `2,132,428 B / 2b2b6b22…7a97e6` 仍是旧行为，不再被一键脚本接受。
`host/oneclick_persist_a7r3a.py` 的 `PLUGIN_SIZE/PLUGIN_SHA256`、
`prebuilt/.../SHA256SUMS.txt` 和测试 pin 已同步；loader 与 FL4 未改。

## 验证

- 离线单测：`tests.test_gesture_vertical` 17 项通过；新增/更新断言覆盖
  “`read_pb_flags` 不依赖 `g_pb_installed`、有 `a7r3_pm_readable` 校验、三个上下文
  查询共用回退读取、手势仍使用这些查询注入左右键/变焦键”。
- 全量 Python 回归：645 项测试 OK；重建插件 `2,132,592 B`，强未定义符号 0
  （弱引用 3）；构建日志 `build/addon_gesturefix_build.log`、测试日志
  `build/gesturefix_full_tests.log`。
- 本次修复的根因定位和构建是离线完成的。随后相机以 Windows 原生 `USBSTOR / USB Mass Storage`
  连接时，系统枚举出相机内 SD 为 `F:`（同时有 `I:`、`J:` 等卷），脚本的固定目录标记
  正确选中了 `F:\A7R3EXT\PERSIST`。已用一键脚本只更新 SD（`--skip-camera`）把修复版写入
  B 槽 `seq=6`；只读校验 B 的 `PLUGIN_B.SO` 为 2,132,592 B、SHA-256 `5c80f41a…c8aaea`，
  `STATE.BIN` 仍是旧 A 槽 `seq=5 / OK`，A 槽保持 2,132,428 B 旧插件作回滚保险。
- **实机行为仍待冷启动复测**：拔 USB、拔电池 10 秒后开机，执行一次「一键固化」加载，进相册
  单张回放：未放大时左右滑应 `SDK_GES_CTX=2` 并切到上一张/下一张；`addon.log` 不应出现
  `SDK_PB_HOOKS=1`（本次未启用 `pb_focus`）。loader 校验 B 新槽后 `STATE` 应切换到 B/seq6。
  若日志仍是 `SDK_GES_CTX=0`，需再查触摸是否被原厂消耗/上报。
