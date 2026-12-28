# 2026-12-28 拉取 A7R3A-customized v2.4.4 与移植记录

参考仓库 `D:\opencode\elser3a\A7R3A-customized` 已 `pull --ff-only`
（Schannel 握手失败后改用 `git -c http.sslBackend=openssl` 成功）：

- 拉取前 `84ca590`（`V1.80-DisplayCal-v2.4.2`）→ 拉取后 **`50e67a8`**
  （`V1.80-DisplayCal-v2.4.4`）。新增提交 `1cdc1e9`（v2.4.3）、
  `fa7ea1c`（文档/默认值对齐）、`50e67a8`（v2.4.4）。
- 远端只有 `main` 一条分支；没有第五页/额外菜单。v2.4.4 的菜单表仍是
  第 1–3 页 × 6 行（18 项），5 个二级菜单：相册显示增强 / 快门音效设置 /
  实时取景画幅遮罩 / LUT 参数调整（内含「LUT细节」行）/ 屏幕校色。
  这些我们在 V1.82 都已移植（另把「LUT细节」放在本工程 Tab7 第 4 页，
  因为本工程第 3 页已被额外项目占满）。

## 上游 v2.4.2 → v2.4.4 的实际代码差异

1. **v2.4.4 新默认七元组**（`local/modules/a7r3_lut.c` 静态初值 + reset、
   `local/a7r3a_stubs.c` weak getter、`kmod/fl4/fl4.c` static `detail`、
   `kmod/fl4/fl4_abi.h` `a7r3_lut_detail_default()`）：
   **Level -7 / Mode Auto / VH 0 / B/W Type1 / Limit 0 / Crisp 0 / Hi 0**。
   - bits **`0x00000200`**
   - state / copyB 7 字节 **`00 f9 00 00 00 00 00`**
   - UI 索引 `(level, mode, vh, bw, limit, crisp, hi) = (0, 0, 2, 0, 0, 0, 0)`
   - B 语义不变：每次**实际切换 LUT** 重置；同 LUT 重选保留手动值。
2. **v2.4.3 latch 修复**：`detail_reassert_fail >= 16` 原为单向 latch；
   成功 `detail_apply_state` / `detail_restore_state` / `FD_DETAIL SET`
   后清零。`fl4_abi.h` 默认值在 v2.4.3 被对齐为当时发布的 ko，
   v2.4.4 再统一为新默认。

## 本工程实际改动（主树 `feat-r3a固化`）

- `local/modules/a7r3_lut.c`：`g_detail_mode_idx` 1→0（Auto），
  `g_detail_bw_idx` 2→0（Type1）；静态初始化与 `a7r3_lut_detail_reset()`
  两处同步。其余默认（level 0=-7、vh 2=0、limit/crisp/hi 0）本来就是 0。
- `local/a7r3a_entry.c`：`A7R3A_LUTDET_WEAK a7r3_lut_detail_get_bw()` 回退值
  2→0；其余 weak getter 默认已与新默认一致。
- `kmod/fl4/fl4.c`：
  - `static A7r3Detail detail = { -7, 0, 0, 0, 0, 0, 0 };`
  - `detail_restore_state()` 三通道写回全部成功的分支加
    `detail_reassert_fail = 0;`（原来只有 `detail_apply_state()` 与热路径
    `detail_reassert_locked()` 成功时会清）。
  - `control()` 在 `publish_locked()` 之后，对成功（`prc == 0`）的
    FD_DETAIL 显式 SET/RESET 清 `detail_reassert_fail`。
  - `detail_arm/disarm`、两重 gate、owner 锁、签名门控等本工程加固未动。
- `kmod/fl4/fl4_abi.h`：`a7r3_lut_detail_default()` body 改为
  `A7r3Detail d = { -7, 0, 0, 0, 0, 0, 0 };` 与上游 v2.4.4 完全一致
  （测试逐字对照 donor 的 helper body），注释同步。
- 测试：
  - `tests/test_lut_detail_userland.py`：默认元组/打包值/静态初值/reset
    断言改为 v2.4.4；weak ABI 检查改为新默认；reset 测试改名 v244。
  - `tests/test_lut_detail_kernel.py`：打包示例、内核默认值断言、C harness
    `_STATE_START` 锚点、C harness 默认值检查（`0x200`）；新增
    `test_v244_latch_rearms_on_clean_restore_and_explicit_detail_success`
    覆盖 v2.4.3 的两处新增清零。
  - 其余 LUT Detail / CS / gate / owner 锁等测试未改，继续通过。

## 构建产物（2026-12-28）

| 产物 | 大小 | SHA-256 |
|---|---:|---|
| `build/addon_v244.so` = `build/addon_lut.so` | 1,987,028 B | `56BE0CBD72363DAD0CE3FD70BC55D771D3B0F9CFABCFF15036D71EC57F4721B5` |
| `build/a7r3_fl4_r3a.ko` | 34,652 B | `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978` |
| `build/a7r3_fl4_r3a_probe.ko` | 31,040 B | `879634964000BB805D034CE009EA388CBA815C9D1830F4C44D9AF06C25F507C8` |

- 构建前旧产物备份在 `build/pre-v244/`（addon 1,987,060 B `E793A3DA…`、
  FL4 34,620 B `B8DC9419…`、probe 31,024 B `7DBEA300…`）。
- addon 用仓库 `build.ps1 -Out build\addon_v244.so`（Zig，log
  `build/addon_v244_build.log`）后复制为 `build/addon_lut.so`；强未定义 0。
- FL4 用 `kmod/fl4/build.cmd` 的同一源码/参数，但沙箱不允许写
  `kmod/fl4/build/`，所以把 `kmod/fl4/*` 复制到 `build/fl4-v244/` 后在那里
  编译（产物 `build/fl4-v244/build/*.ko` 再复制到 `build/`）。源码与
  `kmod/fl4/` 中提交的改动一致。
- 测试：`python -B -m unittest discover -s tests -p 'test_*.py' -q`
  → **Ran 654 tests … OK**（log `build/v244_full_tests.log`）。

## 状态与边界

- **未上机验证**。本轮没有连接相机（`F:` 不在，Sony USB 设备不可见），
  没有写 SD、没有加载到相机。
- 预期真机现象：加载新 FL4（需冷启动）+ 新 addon + `/tmp_bt/addon_lutdetail`
  后选中 LUT，LUT 细节七项默认应显示 **-7 / 自动 / 0 / Type1 / 0 / 0 / 0**；
  切换 LUT 后仍回这组默认；同 LUT 重选保留手动值。
- 上游说明：Mode=Auto 下的画面 A/B 未重测（旧 -7↔+7 画面证据是 Manual 下）。
- 主树**没有** focus bracket 测试构建里的那些改动（它们只在
  `build/addon-label-work` worktree）。若从旧 test8 切换到本次 `build/addon_lut.so`，
  focus bracket / SFX 默认 BOTH 等测试改动会消失（变回主树行为）。
  v2.4.4 默认值尚未同步进 worktree；如果还要继续用 focus bracket 测试构建，
  需要先把同一组改动搬过去再构建。
