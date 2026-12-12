# 版本更新记录（完整历史）

> 适用：**ILCE-7RM3A（A7R3A）**，fw 1.00 / build `37161_01.2021032401`
> 最近几版在 [README](../README.md) 里，这里保留全部历史。

---

## V1.71.1（2026-12-12，本地累计版，未推送）

**修复：LUT 强度 200% 之前"能调但看不出变化"**

三处根因同时存在，缺一条都过不了验收：

1. **菜单标签越界读（用户态）** — `local/modules/a7r3_native_tab7.c` 的 `lut_str_labels` 只写了 10 条，
   而范围检查与选项表都是 20 条。`.rodata` 里紧跟 `lut_lvl_labels[13]`，所以 10%…100% 之后
   读出的其实是 `-6…+3`。改为 20 条 `10%..200%`，描述文案同步为 `(10%-200%)`。
2. **内核网格缓存每 bank 只有 10 档** — `kmod/fl4/fl4.c` 的 `GridRow[10][405]`。ABI v2 后强度是 1..20，
   第 11..20 档会写进另一个 bank 或直接写出数组外，网格型 look 因此"看不清变化"。
   改为 `GridRow[A7R3_LUT_STRENGTH_MAX][405]`，加 `_Static_assert` 锁住槽数，
   `publish()` 再夹一次 `strength`（坏包也不能越界）。
3. **用户态把强度索引夹到 9（=100%）** — `local/modules/a7r3_lut.c` 的 `current_adjust()` 里
   `else if (ti > 9) ti = 9;`，导致 110%..200% 实际都按 100% 下发。改为按 `lut_strength_max()` 夹取。

**产物（实测）**

| 文件 | 大小 | 备注 |
|---|---|---|
| `a7r3_fl4_r3a.ko` | 22,532 B | `.bss` 330,496 B（+32,400 = 2×20×405×4），强未定义 0 |
| `a7r3_fl4_r3a_probe.ko` | 20,608 B | 只读探针同步重建 |
| `addon_lut.so` | 635,864 B | 强未定义 0；`.rodata` 内含 20 条标签指针与 `(10%-200%)` |

**其它** — `dist/SHA256SUMS.txt` 重算；`docs/ACCEPTANCE-V150.md` 的 200% FAQ 改为真实根因；
网格型 look 的 200% 视觉增量小于纯矩阵型（`scale_s7` 的 7-bit ±64 钳位是硬件边界，不是 bug）。
本轮只做本地提交，未推送远端。

---

## V1.71（2026-12-09）STAPLE 追踪 AF + 菜单三页 + 驱动政策调整

**新增：STAPLE 增强（第 2 页）**
- 把主体跟踪从固件的 Bayes Tracker 换成 STAPLE（纯内存补丁，10 处代码 + 16 B 钩子（与上游同构））。
- 人像与动物两条路径都切换；实机计数 `human / animal` 可查（`STAT` 里的 `staple=` 与 `hits=`）。
- 关闭即逐字节还原，不需要断电。
- 站点表、证据与排查见 [docs/STAPLE-R3A.md](STAPLE-R3A.md)。

**菜单改成三页**
- 第 1 页：EV 拨盘屏蔽 · 双显 · 回放对焦框 · 菜单触摸 · UI 60fps · B门 14-bit RAW（不变）
- 第 2 页：**快门音效设置 · STAPLE 增强 · 恢复全部默认**
- 第 3 页：**LUT 参数与浮窗 · SD 卡 LUT 包 · LUT 风格 · 刷新 SD 卡 LUT 包**

**驱动政策调整（重要）**
- 一键注入**不再自动安装 USB 驱动**。项目自带的 libusb-win32 1.4.0 在部分机器上会让
  `libusb_open` 返回 Access denied（表现为"相机没反应 / 检测不到"）。
- 改为：随包附带 **Zadig 2.8**（`host/win_driver/zadig-2.8.exe`，Akeo Consulting 签名，
  FileVersion 2.8.782），**首次使用由用户手动绑定一次**，之后一键注入只做检查。
- **不再在结束自动还驱动**：相机绑定后不会作为磁盘出现；要读卡时运行 `test.ps1 -Restore`
  （会删掉驱动包，下次注入前再跑一次 Zadig）。
- Service Mode 节点（`054C:0336`）仍由注入器在等待时自动补绑。

**补丁（2026-12-10）：外部 issue 处理**

> 起因：一位 V1.32 用户的「触摸完全失效」报告。核对过程与结论见
> [ISSUE-TOUCH-V132.md](ISSUE-TOUCH-V132.md)。本次只动脚本与文档，**未改 `.so` 源码**。

- **`-Quit` 自动清标记**：`host/r3a_inject.py` 的 `--quit` 结尾会删
  `/tmp_bt/addon_live`、`addon_quit`、`addon_off`。以前卸载完还得拔电池（软关机不清 RAM），
  现在卸载完可以直接再注入。
- **便携版 Python 自动补 `_pth`**：`test.ps1` 解析到带 `python*._pth` 的解释器时，
  把 `.toolchain` / `host` / `host\vendor` 写进 `_pth`（幂等，留 `.bak`）。
  修掉「`PYTHONPATH` 被 `_pth` 忽略 → `ModuleNotFoundError: No module named 'usb'`」。
- **`test.ps1 -Build`**：`lut` / `all` / `release` / `core` / `v11-lut` 按名字选模块，
  `-So` / `-Kmod` / `-Gates` 显式参数不再被 `-OneClick` 覆盖。换 `.so` 不必再手动覆盖 `build\`。
- **`prebuilt\addon_lut_v1.1.so`** 入库（529,676 B，SHA256 `D8C721818FA6AB63…`）：
  `-Build v11-lut` 一条命令回退到已知可用的 V1.1 LUT 版。
- **型号门不放宽**：报告建议把临时驱动名当作"读不到型号"放行，但注入器在线校验只要求
  `ILCE-7RM3`（A7R3 也满足），PnP 名是唯一能区分 A7R3 / A7R3A 的环节，故仍保持严格门禁，
  只把失败提示改成"以管理员身份重绑一次"。
- 文档：`docs/ISSUE-TOUCH-V132.md`（核对过程 + 待补日志）、README / FAQ 的卸载与换构建说明。

---

## V1.70（2026-12-09）一键注入稳定化

- `一键注入.cmd` 自提权（全程一次 UAC），`test.ps1 -OneClick` 在同一提权进程里绑/还驱动，
  注入器把 `on_wait_senser` 接进等待循环 —— 相机换驱动后自己翻成 Service Mode（`0x0336`）的
  瞬间就补绑，不再出现 `No devices found`；枚举不到设备时先补绑再重试 6×1.5 s。
- 驱动/型号修正：临时 INF 名补上型号，旧占位名会被识别并按正确名字重绑；
  **型号门禁保持严格**（必须 `ILCE-7RM3A`）。
- live 模块探针不再触发 MSC→Service 切换，前两步从 10~30 s 降到 < 1 s。
- **原生 4:3 实验下线**：实机确认「能选到 4:3 尺寸、但可拍张数变 0」，根因在 R3A 尺寸/容量链
  （`GetStillSize` 表里没有 4:3 行），不在菜单层。

## V1.50（2026-12-09）

- **实时 LUT 浮窗**：取景页长按 Fn/MENU/C1~C4 弹出 168×416 侧边浮窗，一屏 7 行调
  「风格 + 强度/对比度/饱和度/高光/阴影/褪色」；OK 确认、MENU 取消并还原快照、
  半按 S1 可退出且对焦透传、可左右停靠；默认唤出键 = 长按 Fn。
- **LUT 内核增强（ABI v2）**：PP(S-Log/HLG) 自动旁路；强度 10%–200%（20 档）；
  `.zplook`（ZPLOOK01）相对矩阵；两种容器可混放，旧 `.bin` 完全不变。
- **画幅站点定位**：4:3 主站点与 B门 14-bit 补丁区已用原始字节序列精确定位，
  但按 fail-closed 原则本轮不进菜单。
- **UI 60fps 加速改为默认开**（第 1 页可关，`quit` 可卸载）。

## V1.40（2026-12-08）

- **UI 60fps 加速**（第 1 页开关，默认关、可卸载）。
- **LUT 高光 / 阴影**；对比度/饱和度/高光/阴影统一 **-6..+6 十三档**。
- **单色 look 保护**（饱和度自动归零）。
- **EV 拨盘去重**（修一次点击走两行）。
- 「恢复全部默认设置」改为**二次确认弹窗**（防误触）。

## V1.32

- 修复二级菜单下滑在列表末尾回绕（末尾几条选不到）：下滑前先读列表条数，到末尾停住。

## V1.31

- 支持**同时导入多个 LUT 包**：相机端扫描 `LUT\` / `ZVC\` 下所有 `*.bin` 合并成一个目录
  （上限 64 个 look / 8 个包），第 2 页新增「SD 卡 LUT 包」选择器。
- 内核目录上限 18 → 64，并新增强制重载指令（丢 digest 也能刷新）。
- 随包附 **6 个 LUT 包**（`lut/`，共 60 个 look，GPL-3.0）。

## V1.3

- 移除画幅遮罩两项（只有菜单、没有可用钩子，属死项）；列入待开发（TOBE）。
- 第 1 页现为 4 项。

## V1.2

- 新增 **2 个原生二级菜单**（快门音效设置 / LUT 参数调整）+ 触摸点选、
  上下滑动整页翻 6 行、右下角触摸返回，均已实机验证。

## V1.1

- 新增 **FL4 内核模块**（`prebuilt/a7r3_fl4_r3a.ko`）—— LUT 真正作用于画面。
- 内核侧见 [docs/FL4-R3A.md](FL4-R3A.md)，使用与制作见 [docs/LUT-GUIDE.md](LUT-GUIDE.md)。

## V1.00

- 把 [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu)
  （A7R3 v3.10）移植到 A7R3A：第 7 大类拓展菜单，纯 RAM 注入。
