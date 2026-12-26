# 2026-12-26：认证标识 → 一键固化（标签）

## 改了什么

冷启动后第 7 页原厂 `认证标识` 菜单项，在**扩展插件加载完成后**标题显示为 **`一键固化`**。
功能不变：点它仍是触发持久化 loader，从 SD 自动加载 FL4 与扩展插件菜单。插件尚未加载的
第一次冷启动界面上，它可能仍显示原厂 `认证标识`；点一次加载插件后就会改名。

当前**决定性改名路径在插件侧**（按 R3 同款原生 resource id 直接替换）；loader 的 getString
文字探测保留作选做尝试，但不再依赖它。

1. **新 ARMED loader**（`31b2145a…`，228,652 B；修复首版 `a9a164fb…` 的 GOT 等待门槛）
   - 以实机验证成功的最终 d6ed0491 loader 源码（git commit `cefbad7`）为基。
   - `/proc/self/maps` 解析增加 `libObj.so` 基址（`struct a7r3p_a7r3a_maps.obj_base`）。
   - 在 EXEC 触发等待循环里，用同一份可读/可写映射快照校验并挂钩
     `TextSprite::setString(unsigned)` 的 GOT：
     - GOT：`libObj + 0x0121ABB4`
     - 真实入口：`libObj + 0x005DBE89`
     - cstr 入口：`libObj + 0x005DC021`
     - getString：`libObj + 0x005DB00F`
     - PLT0：`libObj + 0x000FC450`
   - 钩子先调用真实 `setString(res_id)`，再读 `getString()` 返回的 `std::string` 数据指针，
     若真实文字等于 `认证标识`（UTF-8）则调用真实 cstr 入口改成 `一键固化`。
     **不写死 resource id**，避免因固件文字资源 id 不同改错别的文字。
   - 初始 GOT 只接受 `PLT0` 或真实入口；若已被别人挂钩则不改。标签钩子失败仅保留原文字，
     不阻断原 EXEC 触发/只读 arm/armed 流程。
   - **首版 `a9a164fb…` 实测未改字**：boot 早期 `libObj` 已映射但 GOT 尚未完成重定位，
     `cur==0`/raw addend 被首版误判为“别人已挂钩”并永久放弃。现已恢复 R3 的等待语义：
    GOT 为 `0`、raw `0x005DBE89` 或 raw `0x000FC450` 时返回 0 继续轮询；只有 relocated
     `base+真实入口` 或 `base+PLT0` 才装钩。修法只影响标签钩子，不改变触发状态机。
   - **但装好 `31b2145a…` 后用户仍看到原文字**。说明 loader 侧的 `getString()` 对象/文字
     假设或钩子实际生效情况还不能依赖；仅凭离线测试不能证明该可选路径生效。因此 v3 不再
     依赖它，改为插件侧按原生 resource id 直接替换（见下）。
   - host 编译时该逻辑不编入，原有 EXEC 状态机和测试不受影响。

2. **带直接 resource-id 改名的插件**（`addon_lut_zh_label.so`，最初 2,132,428 B；2026-12-26 相册手势修复后重建为 2,132,592 B，见 `docs/GESTURE-PLAYBACK-20261226.md`）
   - 以特性源码 `5eaae44`（中文 LUT 名、持久保存、默认关闭的包围对焦）为基重建。
   - **最终生效修法**：`tab7_text_setstr_hook` 在入口直接判断
     `res_id == 0x0204ECBA`（Sony 设置页 CertificationLogo 标题的原生字符串 id；与 R3
     `a7r3_entry_cert.c` 中 `STR_ID_CERT_LOGO` 相同），随即调用已验证可用的真实
     `TextSprite::setString(const char*)` 入口写入 `一键固化` 的 UTF-8 文本并返回。
   - 这个 TextSprite 钩子本来就在正常工作（中文名称、原生 LUT 名等均靠它显示），因此不需要
     猜测 loader 的 `getString()` 返回对象布局，也不受 loader 侧 GOT 安装时序影响。
   - `local/modules/a7r3_native_tab7.c` 的 `tab7_text_setstr_hook` 对普通（非合成）资源 id
     不再直接调用原厂真实函数，而是**先调用安装前 GOT 中的前一个钩子**（如果它不是 PLT0）。
   - 这样 addon 的 TextSprite 钩子不会绕过 loader 的标题钩子；其合成菜单 ID 仍走自己的
     UTF-8 表并直接调用真实 cstr。
   - 如果换回旧版 `addon_lut_zh.so`，旧插件既会覆盖 loader 的 TextSprite GOT，又不含上述
     `0x0204ECBA` 的原生 string id 替换分支，标题会重新显示成 `认证标识`。请用本次随包的 label 插件。
     函数，标题会重新显示成 `认证标识`。这是预期的：**请用本次随包的 label 插件**。

## 产物与校验值

位于 `prebuilt/oneclick-a7r3a-20261226/`：

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `a7r3_persist_preload_worker_port_armed_smoke.so` | 228,652 | `31b2145a4e0ca22e4937767eca225dbdb58d0dfb27f007129c2f5eb10a6baecf` |
| `addon_lut_zh_label.so`（含相册手势修复） | 2,132,592 | `5c80f41a321cea40c6f06d6393f99cc8e935655eed8e6edf4b652ad9d6c8aaea` |
| `a7r3_fl4_r3a.ko` | 34,620 | `b8dc9419048b5939cdc1adde2e287e31a3a8589571fdd61ba40f589a665d78d7` |
| `SHA256SUMS.txt` | 287 | 三个文件的 SHA-256 列表 |

新 loader 的 MD5：`7038141014f5e53e17db63472002158a`。旧 d6ed loader（223,436 B）与旧
`addon_lut_zh.so`（2,038,912 B）仍在 `build/` 留作备份。

## 验证

- 新 loader 源码：`tests/test_persist_port.py` **103 项通过**（更新 runner pin 到新 DSO 后；
  含 ARM 编译、host fake、源码安全审计）。
- 新 loader 是 ARMv7 Thumb 构建；静态符号表可见
  `a7r3p_a7r3a_pre_text_setstr_hook`、`a7r3p_a7r3a_text_hook_progress`，反汇编确认先调用
  原 setString、再调用 getString、比较后再调 cstr；二进制中同时含原/新两个 UTF-8 标签。
- 新插件：原特性相关静态测试 **63 项通过**；全量构建通过，强未定义符号 0（弱引用 3）。
- 一键脚本：**14 项通过**；使用新默认包对临时 SD 目录做 dry-run 成功。
- **尚未实机验证新文字显示**（本章是离线构建结果）。

## 如何生效

直接在项目目录双击 **`一键固化.cmd`**：

1. 它会看到 SD 当前正常槽是旧插件，把新 label 插件写入另一槽（更高 seq，旧槽保留）。
2. 它会看到相机 `/etc` 的旧 loader，属于已知升级：先完整备份 `nflasha10`、保存旧 loader 到
   `/etc/A7R3PRE.PREV`，再原子替换成新 loader。
3. 完成后按脚本提示拔 USB、SD 插回相机、**拔电池 10 秒冷启动**，看第 7 页文字。
4. 如新文字/加载异常：用 `python -u host\oneclick_persist_a7r3a.py --restore-prev`
   可恢复升级前 loader（会先完整备份）；或 `--uninstall` 恢复原厂启动。不要手动乱改 `/etc`。

## 可重复构建依据（源码不在回退基线工作树）

- loader 基准树：`git show cefbad7:persist/port/a7r3a_port.c` / `.h` / `run_armed_smoke.py`；
  改动：maps 增 `obj_base`、parser 识别 `libObj.so`、新增文本 GOT 钩子及 ARM-only 进度调用。
- 插件基准树：`git show 5eaae44:local/modules/a7r3_native_tab7.c`；改动：
  `tab7_text_setstr_hook` 的普通资源分支调用前一个 GOT 钩子而非直接调用真实入口，
  安装时保存前一个钩子（PLT0 情况回落真实入口）。
- 两项改动都以独立临时 worktree（`build/loader-label-work`、`build/addon-label-work`）编译；
  未把整份回退掉的历史源文件重新带回 `feat-r3a固化` 分支。
