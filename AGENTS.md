# AGENTS.md — 工作约定（精简版，2026-12-29）

适用机型：**ILCE-7RM3A（A7R3A）**，fw 1.00 / build `37161_01.2021032401`；其它机型偏移不同，程序会拒绝注入。
项目性质：相机侧纯 RAM 注入，不写 Flash；拔电池约 10 秒即冷启动并清空扩展 RAM。

## 当前构建与验证

- 当前统一发布件：`prebuilt/oneclick-a7r3a-20261226/addon_lut.so`，2,298,164 B，SHA-256 `FF9B864D08CFFC099B4A3FB2B761EC7F95DEBA3C0DD896BC5906B29700315FC1`。
- 配套内核模块：`prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，ABI 3，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978`（必须冷启动后加载，先于 `.so`）。
- 该构建合并了 v2.4.4 LUT 细节、SA2 拍摄辅助（精简后保留延时摄影 / EV Hold / SD 参数记忆 / 定时 B 门 HDR）、经典对焦包围、B门选项（14-bit RAW + 定时 B 门 HDR）、触摸/遮罩修复、34 个自定义快门 WAV（63 槽）及国行自动 loader 的固化配置。
- 2026-12-29 菜单精简：固定 5 页、标题统一「拓展菜单」；EV 长按调曝光移到第 1 页 EV 屏蔽下方，版本信息移到第 5 页；删除焦点记忆 A/B、包围曝光·胶片包围、恢复拍摄辅助默认参数、第 5 页重复 EV 屏蔽、直驱对焦包围第 6 页、4:3 空操作遮罩项、旧独立 opt-in 门（addon_evdial/addon_config/addon_focus）和 LCD60 探针。画幅遮罩只需 `/tmp_bt/addon_grid`，触摸滑动超过 10px 不再当点击。
- **实机验证状态以 `docs/DEVICE-VERIFIED.md` 为唯一事实来源**；日志只是证据，不能替代屏幕/声音/镜头动作的用户确认。
- 架构与版本细节见 `README.md`、`docs/PORT-V1.82-CANDIDATE.md`、`docs/PORT-V2.4.4-20261228.md`、`docs/SA2-PORT-20261228.md`、`docs/TOUCHFIX-MERGE-20261228.md`。
- 本仓库通常**无法单独重建发布用 `.so`**：需要外部 P5 源码树、从自有相机提取的 sysroot glibc、`libcompiler_rt_pic.a` 与 zig。`sysroot/*.so` 已被 `.gitignore` 忽略，不得提交。

## 硬性安全规则

1. 不写相机 Flash / Backup / 启动链。运行期只允许 `/tmp_bt` 与显式 opt-in 的 SD `A7R3EXT\CONFIG.CFG`。持久化 loader 的 `/etc`（`nflasha10`）写入、替换或卸载必须单独明确授权。
2. 绝不 `rmmod` `a7r3_fl4.ko`；FL4 必须先于 addon 加载，只能靠冷启动清除。
3. 不要启用旧危险分支或把已删除的危险调用重新加回遮罩路径；不要凭旧文档判断当前默认门，以 `local/a7r3a_entry.c` 为准。
4. 卸载时只在 GOT/钩子仍属于本模块时恢复，不能覆盖外部钩子。
5. 不要无界读取相机 `/tmp_bt/addon.log`（尤其不要用会整文件 `cat` 的方式）；用有界读取。
6. 不要仅凭日志标记宣称功能成功：触摸、画面、对焦、快门声等必须有人眼/人耳确认。
7. 相机出现异常先停止操作、保存证据；能安全卸载就卸载，否则冷启动恢复。不要在未知状态下重复注入或写入持久化入口。
8. USB 驱动绑定/还原只使用仓库工具，需要管理员权限时由用户确认 UAC；测试结束恢复原生驱动。

## 构建与编辑

- 权威源码在 `local/*` 与 `tools/port_patches.py`；`build/src` 是 `build.ps1` 生成的中间树，不直接修改。
- 完整构建：`build.ps1`（查找 `ZIG_EXE` 或 `.toolchain\ziglang\zig.exe`；需要 P5 源码与 sysroot 依赖）。
- 离线测试：`py -3 -m unittest discover -s tests -p "test_*.py" -v`；C 生命周期/语法检查见 `tests/README.md` 与 `.github/workflows/offline.yml`。
- 干净 clone 下部分测试需要外部构建产物、`numpy`、`zig`；先区分环境缺失与真实回归，不要用跳过项宣称全绿。
- PowerShell 脚本必须保持 **UTF-8 BOM + CRLF**（Windows PowerShell 5.1 要求）；改动用 apply_patch/编辑器保持编码。
- 发布件哈希须与 `tools/check_release_hashes.py`、`prebuilt/oneclick-a7r3a-20261226/SHA256SUMS.txt` 及一键固化 pin 保持一致。

## 设备与驱动

- 相机正常枚举为大容量存储 `054C:0D99`；注入后停在 Service Mode（如 `054C:0336`）。需要 USB 设置为“大容量存储”，并用数据线直连。
- 注入顺序：临时绑定 libusb-win32 1.2.7.3 → FL4 → addon → 还原本机驱动。`test.ps1 -OneClick` 会自己处理；不带 `-OneClick` 时假定驱动已绑定。
- 当前进程无管理员权限时，可让用户在管理员 PowerShell 中执行代理生成的脚本（路径含空格必须加引号）。结束后用仓库工具 `-Restore` 还原驱动。
- 注入后读日志/卸载需要 libusb 访问；要读 SD 文件则需还原原生驱动并重新上电/插线。
- 同一次开机只允许一个 addon 实例；重注前先卸载，否则会被拒绝。普通关机可能保留 RAM，拔电池约 10 秒才是冷启动。
- 一键固化/国行自动 loader 会改 `/etc` 与 SD PERSIST；其自动版 loader 源码不在本仓库（只有二进制），不要用 `persist/port` 重新编译后声称等价。详见 `docs/ONE-CLICK-PERSIST.md`、`docs/AUTO-LOADER-CN-20261227.md`、`docs/A7R3A-AUTOLOADER-DESIGN.md`。

## 文档索引

- 当前状态：`README.md`、`docs/DEVICE-VERIFIED.md`、`docs/CHANGELOG.md`、`VERSION.txt`
- 功能与操作：`docs/FEATURE-MATRIX.md`、`docs/FAQ.md`、`docs/MOBILE-INJECT.md`、`docs/LUT-GUIDE.md` 及 LUT 系列说明、`docs/ONE-CLICK-PERSIST.md`、`docs/A7R3A-PERSIST-OPERATIONS.md`
- 版本移植与验证：`docs/PORT-V1.82-CANDIDATE.md`、`docs/PORT-V2.4.4-20261228.md`、`docs/SA2-PORT-20261228.md`、`docs/TOUCHFIX-MERGE-20261228.md`
- 技术参考：`docs/HARDENING.md`、`docs/P5_RECOVERY.md`、`docs/A7R3A-SYMBOL-FINDINGS.md`、`docs/MASK-LAYOUT-FINDINGS.md`、`docs/MASK-ANALYSIS.md`、`docs/LCD60-*.md`、`docs/PB-FOCUS-SHUTTER-AUDIT.md`、`docs/FL4-R3A.md`、`docs/STAPLE-R3A.md`、`docs/VIDEO-R3A.md`、`docs/ASPECT-R3A.md`、`docs/SUBMENU-UI.md`、`docs/ZPLOOK.md`
- 旧的按日期过程日志/交接/计划文档已精简；需要细节时查 Git 历史与 `docs/CHANGELOG.md`。
