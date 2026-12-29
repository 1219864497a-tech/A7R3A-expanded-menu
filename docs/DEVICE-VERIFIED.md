# 实机验证记录（A7R3A / ILCE-7RM3A，fw 1.00 build 37161_01.2021032401）

> **状态：中间记录（2026-12-29 修复前基线）**  
> 本文件是实机验证状态的唯一事实来源。只有“屏幕/声音/镜头动作”被用户确认，
> 或对应日志/文件证据被明确读取并记录，才算已验证；日志标记不能替代视觉/听觉确认。
> 最终修复构建与 B1–B5 补测完成后会更新本文件。

## 构建与测试对象

| 项 | 值 |
|---|---|
| 测试日期 | 2026-12-29 |
| addon | `prebuilt/oneclick-a7r3a-20261226/addon_lut.so`，2,326,724 B，SHA-256 `691A6450F08B2F1AAC47C64EF6B388ABDDB5F87FEB2AF98DD5EF06E1198B3A93` |
| FL4 | `prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，ABI 3，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`（冷启动后先于 addon 加载） |
| 自动 loader | `prebuilt/oneclick-a7r3a-20261226/a7r3_auto_preload_cn.so`，225,952 B，SHA-256 `DD718A0EEFB5E8FEEC99C1EE43AC68D7982FB24192FC09E1231988B4F9D50B14` |
| 证据来源 | 相机 `/tmp_bt/addon.log` 的有界读取 + 用户对屏幕/声音/动作的确认；本轮未读 SD 卡 |

## 默认配置（gates=`lut`）

| 项目 | 结果 | 证据 |
|---|---|---|
| 菜单 5 页结构、第 4/5 页项目、经典对焦包围子菜单、版本 V1.82 | 已验证 | 用户确认；无第 6 页/直驱项（该构建默认隐藏） |
| 经典对焦包围实拍 3 张并回起点 | 已验证 | 用户确认成功；日志出现两次 `SDK_FB_FINISH`，无 FAULT |
| 快门音效 | 已验证（范围见备注） | SD 识别 34 个 WAV；用户确认列表/9 个中文别名/试听/快门播放正常；日志 `SDK_SFX_SD_CNT=0x22`、多次 `SDK_SFX_PLAY`/`SDK_SFX_TRIG` |
| 焦点记忆 A/B | 用户反馈“应该正常” | 未做逐项详细记录 |
| 经典对焦包围与 SA2 互斥 | 用户反馈“回到 menu 会自动退出当前拍摄任务，可接受” | 非逐项日志验证 |
| 定时 B 门 HDR | 已验证 | 用户确认正常 |
| B1 EV Hold | **未测** | 待补测 |
| B2 EV 包围 | **未测** | 待补测 |
| B3 LUT 包围 | **未测** | 待补测 |
| B4 延时摄影 | **未测** | 待补测 |
| B5 SD 参数记忆 | **未测** | 待补测 |

## opt-in 配置

| 项目 | 结果 | 证据 |
|---|---|---|
| LUT 细节 | 已验证 | 需先在「SD 卡 LUT 包」/「LUT 风格」中选中 look，才会从灰色变为可用；选中后用户确认正常。日志 `SDK_LUT_SEL=0x10/0xf/0x11`、`SDK_LUT_DETAIL_RESET=1`、`SDK_LUT_DETAIL=0x200`，改 Level 有 `SDK_LUT_DETAIL_LEVEL` 变化 |
| 屏幕校色（dcal） | 已验证（部分） | 用户反馈“B11 正常”；4 页菜单/9 轴/蓝增益/Fn 对比等，未逐项记录数值 |
| Fn 上下滑（`addon_fnswipe`） | 已验证 | 门开启时用户确认正常（B12） |
| 画幅遮罩 | **部分验证 / 有缺陷** | 仅开 `addon_grid`（或再开 griddraw/griddraw2）时切换无效果；同时开启 `grid,griddraw,griddraw2,gd1,gd2,gd3` 后用户确认正常（日志 `SDK_MASK_RATIO/STYLE` 有变化、`SDK_MASK_APPS` 非 0）。隐藏调试门是待修复问题 |
| 直驱对焦包围（`addon_sa_dof`，第 6 页） | 用户确认正常 | 未给出镜头/序列细节日志；默认隐藏 |
| 国行自动 loader / 一键固化 | 沿用 2026-12-28 历史用户确认 | 本轮未重新验证 |

## 已知问题（待修复/回归）

1. **触摸滑动误触菜单项**：滑动有概率被当作点击进入菜单项。根因方向：`a7r3_menu_touch.c`
   的 tap 轮询只对竖向 swipe 做了分支，其他带位移触摸抬起仍进入 `process_one_tap()`。
2. **画幅遮罩按文档开启方式无效**：源码要求 `griddraw`、`griddraw2`、`gd1`、`gd2`、`gd3`
   等隐藏调试门，README 却宣称只开 `addon_grid`。

## 未验证 / 环境缺口

- **B1–B5 全部未测**（见上表）。
- **SD 卡核验未做**：照片数量、`A7R3EXT\CONFIG.CFG`、`SHUTTER_SFX` 文件未从卡上复核。
- 离线测试（2026-12-29 修复前）：600 项，15 failures / 5 errors / 2 skipped。
  - 5 个失败缺 `numpy`（`convert_cube_luts`）。
  - 其余为缺 gitignored 的 `build/` 探测/冒烟产物或 Windows 平台差异，不能当作代码回归。
  - C 生命周期 `tests/test_lifecycle.c` 通过；`local/a7r3a_entry.c` 语法检查通过；
    `kmod/fl4/fl4.c` 在 Windows MinGW 下的 `_Static_assert` 布局检查失败（Ubuntu CI 才可，环境限制）。
  - `tools/check_release_hashes.py` 通过；PowerShell 脚本 BOM/语法检查通过。
