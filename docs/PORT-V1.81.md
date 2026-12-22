# V1.81 移植记录（2026-12-19，离线构建）

依据：[docs/ELSER3A-REUSE-ANALYSIS.md](ELSER3A-REUSE-ANALYSIS.md) 的五路审计。
本轮把 **A7R3A 同机型已验证的修正** 与 **屏幕校色模块** 接入当前加固树；
没有整树替换，也没有操作相机/USB。**以下全部是离线验证，没有上机。**

## 1. 改了什么

### 1.1 纠正旧 P5 恢复值

`tools/recovered_p5/offsets.h` 与 `tools/offsets_r3a.json` / `include/a7r3a_offsets.h`：

- `MPR_FEACORE_VPTR_OFF`: `0x009F93C8` → **`0x009F93D0`**
- `shutter_sfx` 的 STOP / RESUME / SUSPEND 三对 slot/real：改为
  `0x011E0CB8/0x002928BD`、`0x011E0CD8/0x002927A1`、`0x011E0CDC/0x002925F1`
- `frame_mask` 8 个 vtable/helper：改为 `0x0089BB78/0x0089BB7C/0x0089BCB8`、
  `0x0048C501/0x0048C54D`、`0x0052DC69/0x0052D9F1/0x0052DC11`
- `VU2_PAS_GRID_SET_SIZE`: `0x005447DC` → **`0x005447DD`**（补回 Thumb 位）

证据来自 `A7R3A-customized` 的槽等值校验、旧 MD3 运行探针和实机日志，见审计文档第 3 节。
旧 `.so` 的立即数只证明旧程序用了它，不证明是真 ABI；因此此前“53 个恢复常量都已证明”的
说法不成立。**这些纠错仍不等于相关模块已经实机安全**：`pb_focus`、`shutter_sfx`、`pb_wave`
默认仍跳过；`frame_mask` 仍需 `addon_grid`。

### 1.2 LUT SD 扫描修复

`local/modules/a7r3_lut.c` 同步 `A7R3A-customized` 的修复：

- `acquire_drive()`：`g_fsys_get_drv()` 成功后按 `mutex` 持有；在拿到有效 `mutex_id` 后，
  不可读 / `/dev/nflash` / state 指针不可读 / state 命中屏蔽位等拒绝路径都
  `g_fsys_unlock_dev()`。若 `g_fsys_get_mutex()` 本身失败，我们没有 id 可传给 unlock，
  这是仍未解决的“已持锁但未知 id”状态，记录 `SDK_LUT_ACQ_FAIL/SDK_LUT_LOCK_NOID` 并失败，
  不能伪称已解锁；
- 从设备返回的 mount mask 枚举（`0x3` fallback），包含 A 盘；不再按 26 个字母硬探；
- 增加 `SDK_LUT_DRV/ACQ/ACQ_FAIL/UNLOCK/SKIP_*/STATE/TRY_RET` 诊断；
- 安装时不再立即扫 SD（避免无卡/慢卡阻断 worker）；改为用户首次点「SD 卡 LUT 包」或
  空列表点「LUT 风格」时显式同步扫描；扫描失败将越界 `g_pack_sel` 归 0；
- `is_ready()` 用已安装标志，列表可以更早出现并提示扫描。

`local/modules/a7r3_native_tab7.c` 的 `NODE_LUT_PACK` 打开时若 `a7r3_lut_count() <= 1`
先 `rescan_sd_sync`，并同步 pack/look 两个节点 count。

### 1.3 Dual HUD 的 A7R3A 配置

- `tools/port_patches.py` 对生成的 `a7r3_dual_hud.c`：`WID_HISTOGRAM` 从 R3 的
  `0xc96d8ddc` 改为 A7R3A **`0xd9d2f364`**（fork 日志有 `HUD=1/MODE=4/ROUTE=1`，用户确认同屏）。
- 增加可选编译期内嵌 fallback：`local/dual_hud_payload.b64`（2380 B 原始 payload 的
  ASCII base64，SHA-256 `bc3c2a74…ef070`、FNV `0x03ea05d8`，来自 `A7R3A-customized/dist/dual_hud_payload.bin`
  去掉 12 B DHUD 头）。`build.ps1` 在复基后解码生成 `build/src/modules/a7r3_dual_hud_payload.local.h`。
  runtime `/tmp_bt/dual_hud_payload.bin` 仍优先；没有 runtime 才用内嵌。
- **保留**当前加固：8 个 RecordPtr 槽满不再覆盖（`slot_ok`）、卸载先恢复 W0、
  route slot 不匹配仍 `return -3` fail-closed。没有搬 fork 的 `SDK_DUAL_ROUTE_TAKEOVER`。

### 1.4 屏幕校色（新功能，显式 opt-in）

来源：`A7R3A-customized/expanded-menu/local/modules/a7r3_display_cal.{c,h}` 与 `a7r3_display_cal_data.h`。

- 当前 `local/modules/a7r3_display_cal.c` 为完整实现；旧的 `a7r3_display_cal_compat.c` 已删除。
- 只写 `/dev/mem` 映射的 VPH `0xF3445000` 页：CCM A `+0x300`、3×33 点 1D LUT `+0x400+ch*0x50`；
  识别 LCD/EVF 并重施，禁用/卸载写回 stock。不写 Flash/Backup，不碰 FB。
- 6 预设、5 参数（色温/色调/饱和度/对比度/伽马，−30..+30）、61 档菜单；2 页校色子菜单
  加到第 7 类第 3 页第 5 行，不可用时灰显。
- **默认不安装**。只有完整构建且 `/tmp_bt/addon_dcal` 存在（例如 `-Gates dcal`）时才尝试；
  显式 `iN` 局部 mask 不启用它。安装失败（`/dev/mem` 不可用或显示模式暂不识别）**只关闭校色**
  （`a7r3_display_cal_remove` 清除 DCAL 生命周期位，日志 `SDK_DCAL_DISABLED`），不拆掉已装好的
  其它菜单/模块；入口正常 teardown 时仍先移除 TAB7、再移除校色。
- 与 fork 的差异：fork 的无界 pthread worker 不搬；改为由入口主 worker 每轮调用
  `a7r3_display_cal_tick()`（内部 50 ms 限流）。因此不存在第二个线程与卸载竞态；
  `remove()` 仍不 munmap，跟当前 FB 的 no-unmap 原则一致。
- 数学保持 fork 的 double 实现，因此完整构建需链接 `sysroot/libcompiler_rt_pic.a`
  （1,283,594 B，SHA-256 `38B2322D…1C7388`，Apache-2.0 WITH LLVM-exception；从
  `A7R3A-customized/expanded-menu/sysroot` 复制到本机 sysroot）。缺失时 `build.ps1`
  在完整构建前报错；`-Core`/`-Release` 不需要该归档。
- 构建的菜单版本从 `V1.80` 升为 `V1.81`；`PROC_ID_EXT_MAX` 扩到 `0x7f37`，串 res 上限扩到
  `0x7f0102ff`。Core/Release 用 `a7r3a_stubs.c` 中的 weak 占位编译。
- 行生命周期新增 `A7R3A_LIFE_DCAL`（bit 17），`A7R3A_LIFE_ALL=0x3ffff`，teardown 顺序在
  `TAB7` 之后、其它可选模块之前。

## 2. 构建与离线验证结果

| 产物 | 大小 | SHA-256 |
|---|---:|---|
| `build/addon_lut.so`（完整 V1.81） | 1,858,156 B | `814D50826813FA0EE4B1A9F7C08AAF77CFD11210770B20363EB60B66EA4A63A5` |
| `build/addon_release.so`（Release 验证输出） | 550,144 B | `6D408C3A77493FCBD22045C6834F44C434FFB365F3ADFBE14F471B13377786CC` |
| `build/addon_core_v181.so`（Core 验证输出） | 550,144 B | `6D408C3A77493FCBD22045C6834F44C434FFB365F3ADFBE14F471B13377786CC` |
| `build/a7r3_fl4_r3a.ko`（本轮未改） | 26,320 B | `3F80489F69E44F5B7EBC71620C2A780068A6AB08E7CE60A99C6633EB295479B4` |
| `build/a7r3_fl4_r3a_probe.ko`（本轮未改） | 22,828 B | `E792EC05E6DF0076DAF3E8396E3D878ECFD8902B06367A800ECC0735EF380696` |

- `build.ps1` 完整构建：rebase、`port_patches.py` strict gate 19 条通过、Zig 编译、DT_RELCOUNT→DT_DEBUG、
  `undef_check`：**强未定义 0，弱引用 3**。
- 完整 `.so` 含真实 `a7r3_display_cal_*` 符号（非 weak stub）、`SDK_DCAL_READY`、
  `SDK_DCAL_INSTALLED`、`SDK_WANT_DCAL`、`SDK_DUAL_PAYLOAD_EMBED`、`SDK_LUT_SKIP_NFLASH`
  字符串；`validate_arm32_shared_elf` 通过。
- `-Core`、`-Release` 均成功编译；Core/Release 不含真实 dcal（用 weak stub 满足菜单引用）。
- Python 测试：**120 项通过**（新增 `tests/test_port_integration.py` 36 项静态回归）；
  C 生命周期测试（host GCC，新增 DCAL 位/顺序）通过；`build.ps1` PowerShell parser 0 错误；
  `git diff --check` 无错误（只提示 CRLF 转换）。

### 尚未验证 / 边界

- **新 `.so` 没有在相机上注入**，不能声称校色/双显/LUT/SFX/遮罩在真机已通过；fork 的验收
  只说明旧 fork 产物的现象。
- 屏幕校色是 `A7R3A-customized` 的 6 预设、5 参数实现，只针对机背 LCD/EVF，不含 HDMI/RAW/
  视频，也不是色度计测量；VPH 寄存器写错的最坏影响需冷启动恢复，当前只做了静态门控。
- 本轮没有改变 `pb_focus`/`shutter_sfx`/`pb_wave` 默认禁用，也没有把 `frame_mask` 改成默认。
- 下一轮若要实机：先只读/dry，用户确认后再在备用机逐项冷启动验证；先默认最小功能集，
  `-Gates dcal` 只测校色，逐项记录 `SDK_DCAL_*`、`SDK_DUAL_*`、`SDK_LUT_*`。

## 3. 首轮审查后的补强

- Dual HUD 内嵌 payload：`build.ps1` 现在同时校验长度 2380 与完整 SHA-256
  `bc3c2a74c332aa2ba294103c4f0f0212f05be3f17c85275053ca20bb443ef070`；生成到源码中的
  `dual_load_embedded_payload()` 运行期再算 FNV-1a 必须等于 `0x03ea05d8`，否则拒绝用坏数据。
- `display_cal` 安装失败不再 `abort_init` 拆掉整棵 addon：只清理并清除自己的生命周期位，
  其余模块继续安装，菜单中的校色保持灰显（`SDK_DCAL_DISABLED`）。
- `-Core`/`-Release` 源列表与入口 `full_features` 门对齐：
  Core 不再编入永不安装的 `perf_fix.c`；Release 不再编入永不安装的 `gesture.c`。
  两者仍链接真实 `pb_focus`/`shutter_sfx`，只供显式 `i4/i5` gate；无默认安装变化。
  因此 Core 与 Release 验证产物大小/哈希相同，都是 539,376 B。
- 修订 `build.ps1` 会清理 `build/src/modules/a7r3_display_cal_compat.c` 旧生成物；
  `merge_port.py` 自身不清理生成树，显式源列表也不编它。
- 在 LUT 的 `get_mutex` 失败分支增加 `SDK_LUT_LOCK_NOID` 与明确注释，并把文档承诺收窄为
  “拿到有效 id 后所有拒绝路径都 unlock”；无 id 的极端状态不伪称可解锁。
- 恢复 A7R3A-customized 的**画幅遮罩二级菜单**（原第 2 页第 6 行）：比率 4:3/1:1/2.35:1
  和三种样式现在有正式入口，但仅在 `addon_grid` 安装成功后可用，否则灰显；
  `a7r3_frame_mask_is_ready()` 只报告本地安装状态，不新增库地址。偏移已纠正但仍需实机验收。
