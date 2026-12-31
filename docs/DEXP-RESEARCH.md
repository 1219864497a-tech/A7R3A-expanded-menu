# A7R3A 机内双重曝光实机验收研究记录（2026-12-30 初测；2026-12-31 恢复、门控暂缓）

## 结论

> **2026-12-31 更新**：用户决定**恢复机内双重曝光**，门控失败问题**暂缓/忽略**，先继续实验性使用与验收。DEXP 代码已恢复到 `feat/upstream-sync`（默认关闭、实验性）；门控代码保持原样未修复，后续修复提示见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)。`main` 仍为 `6109234`，未合并、未替换稳定发布件；仍未实机通过，不进入发布。
>
> 2026-12-30 的历史过程（当时曾决定放弃并仅保留研究归档）保留在本记录下文，供追溯；以本更新为准。

## 测试对象与固定条件

| 项 | 值 |
|---|---|
| 机型/固件 | ILCE-7RM3A / fw 1.00 / build 37161_01.2021032401 |
| 分支 | `feat/upstream-sync`，测试时 HEAD `cc8084f`（最新代码提交 `84a2d8e`） |
| 主基线 | `main` = `6109234`（未改、未合并） |
| FL4 ABI3 | `prebuilt/oneclick-a7r3a-20261226/a7r3_fl4_r3a.ko`，34,652 B，SHA-256 `A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978` |
| 原测试候选 | `C:\dsh workspace\candidates\upstream-sync-dexp.so`，2,933,376 B，SHA-256 `92278E709D775FE0595E8739FADC8ACCE6D60F8E1EB57E37CE5058483AC75BD6` |
| 试验性门控修复候选（未采用） | `C:\dsh workspace\candidates\upstream-sync-dexp-gatefix.so`，2,933,360 B，SHA-256 `006BFD8D2CAB9A35368EBE0090E79DCFB1C4C8E0C411633F74B4D84ACC02F13D` |
| 完整门控 | `lut,grid,lutdetail,fnswipe,dcal` |
| 测试卡 | D: exFAT 63.8 GB（同一张卡，实测非唯一备份卡；基线含 900 个原文件） |

## 注入与 USB 驱动

1. 首次 OneClick（原测试候选）在自动绑定 `libusb-win32 1.2.7.3` 时超时，未进入 FL4/`.so` 注入，未向相机写入任何载荷。Windows PnP 在设备重启处卡死（`drvinst.exe` 挂起），拔线后仍无法还原。
2. 重启 Windows 后，在相机未连接状态下用仓库 `-Restore` 清除了残留 `oem95.inf` 和驱动所有权基线；随后冷启动相机、重连，恢复原生 `USBSTOR`。
3. 冷启动后重试原候选 OneClick 成功：FL4 installed 5/5、`SDK_INSTALL_MASK=0x7f`、`SDK_INSTALL_COMPLETE`、`SDK_DEXP_INSTALLED=1`、`SDK_SD_READY`、`VERDICT: PASS`、无 `SDK_FAULT`，结束时自动卸载临时驱动并恢复原生 `USBSTOR`。
4. 用户冷启动后注入门控修复候选成功：`FL4_READY_5_OF_5`、候选哈希 `006BFD8D…`、完整门控、`SDK_DEXP_INSTALLED=1`、`SDK_SD_READY`、`VERDICT: PASS`、无 `SDK_FAULT`；自动还原 `oem95.inf`/`oem98.inf`，回到原生 `USBSTOR`。
5. 驱动故障详细时间线见 `driver-bind-incident-20261230.txt`。根因是 Windows PnP 设备重启挂起，与相机侧注入无关；重启并清理残留驱动后恢复。

## 实机验收结果（仅按用户确认与直接文件证据记录）

| 项目 | 状态 | 证据/说明 |
|---|---|---|
| 注入与日志关键标志 | 通过（原候选及试验修复候选各一次） | `VERDICT: PASS`、`SDK_INSTALL_COMPLETE`、`SDK_DEXP_INSTALLED=1`、`SDK_SD_READY`、无 `SDK_FAULT`；`inject-log-20261230.txt` |
| 第 1 步：固定 5 页、第 4 页双重曝光子菜单、旧项正常显示、无灰显、遮罩仅 1:1/2.35:1 | 用户确认通过（原候选和新候选） | 未要求恢复 4:3 遮罩 |
| 第 2 步：默认关闭、关闭下无 DEXP 浮窗/重影、无 DEXP 写入 | 用户确认通过 | 原候选关闭下拍 `DSC01921.JPG/ARW`（33783808/43076096 B）；无新 `DXP_*`、无 `DEXP_IDX.TXT`。新候选用户确认默认关闭，但 SD 未出现新的普通照片文件；DEXP 索引/文件无变化 |
| 第 3 步：连拍时拒绝开启 | 用户确认通过 | 日志 `DEXP_DRV=0x1`，未 `DEXP_ARMED` |
| 第 3 步：单拍+纯 RAW 拒绝开启 | **失败** | 原候选与新候选均未拒绝；用户确认相机在接入电脑前已设为纯 RAW。新候选日志：`DEXP_DRV=0x0`、`DEXP_QUAL=0x3`、`DEXP_ARMED` |
| 第 3 步：切单拍+JPEG/RAW+JPEG 开启 | 原候选上用户实际成功开启并继续拍摄 | 新候选未完成该项确认；日志仅显示一次成功开启（单拍、QUAL=3）和一次连拍拒绝 |
| 第 4–5 步（部分）：单拍+JPEG/RAW+JPEG 拍摄与合成 | 用户确认“按下快门，无异常，合成正常”；仅作为部分现象，不记作整阶段通过 | 产生正常 `DSC01922/01923` ARW+JPG（4 个文件）；`DXP_0001.JPG` 11,299,676 B；`DEXP_IDX.TXT` 30 B 写入 `F:\DCIM\100MSDCF\DXP_0001.JPG`；900 个基线文件零改动 |
| DXP 文件可打开 | 已核实 | 复制件 `DXP_0001.JPG` 用 Windows 图像解码成功，7952×5304、24 位 RGB，预览 `DXP_0001_preview.jpg` 可见两张场景叠加 |
| 第 4 步其余项（长按 C4 隐藏/松开恢复、清除第 1 张） | 未测试/未确认 | 不记通过 |
| 第 6 步（浏览器、左右切图/关闭/触摸滑动、S1/S2 退出、五档混合/四档重影/三档画质/隐藏键） | 未测试/未确认 | 不记通过 |
| 第 7 步：旧功能回归 | 仅第 1 步菜单显示确认 | EV 长按/短按、示波器、机背 60fps、快门音 34 WAV/中文别名、遮罩、LUT、对焦包围、菜单触摸未在本轮逐项复测；不记通过 |
| 第 8 步：最终文件核对与冷启动无残留 | 文件级核对仅完成到本轮中断时；最终冷启动待用户执行 | 基线 900 个文件（446 JPEG/454 ARW）元数据未变；旧合成产物和索引已复制留证；DXP 索引路径为相机侧 `F:`，PC 上实际位于 `D:\DCIM\100MSDCF\` |

日期：2026-12-30；基线快照 `sd-baseline-dcim.json`（900 文件），旧候选产物后快照 `sd-before-gatefix.json`（907 文件，含 `DXP_0001.JPG`）。

## 失败根因研究

1. **硬编码判据本身未被验证**：`local/modules/a7r3_double_exp.c` 的 `DEXP_QUAL_RAW_ONLY` 固定为 `0`，只拒绝 `qual == 0`；代码注释已承认 RAW/RAW+JPEG/JPEG 的枚举映射未在实机确认。
2. **上游 Kevin 也未修复**：`kevin-upstream` 的 `origin/main`（含 `feat(double_exp)` 提交 `f112bea`）仍是同一 `DEXP_QUAL_RAW_ONLY = 0` 占位判据，没有可直接采用的更新判据；V2.10 只是照搬该实现。
3. **尝试的白名单修复仍失败**：根据 A7R3A `viewUnified2.so` 中读取 `model/CAMERA` 查询 0x07、参数 0x376 后判断 `{1,3,4}` 的代码，试验性改为只允许 `1/3/4` 并 fail-closed；实机纯 RAW 仍能开启。失败补丁在 `gatefix-attempt.patch`。
4. **实机值证明 0x376 不是简单 RAW/JPEG 标志**：用户确认纯 RAW 后，日志记录 `DEXP_DRV=0x0`、`DEXP_QUAL=0x3`、`DEXP_ARMED`；后续切换连拍记录 `DEXP_DRV=0x1` 被拒。即纯 RAW 下单拍查询值也是 `3`，无法用当前“0 为 RAW / {1,3,4} 为 JPEG”假设区分。
5. **需要但尚未做的后续研究**：在单拍下分别设置纯 RAW、仅 JPEG、RAW+JPEG 并记录 0x376 的对应值，确认它是否只是 JPEG 质量档；若确实不携带文件格式信息，应寻找真正的文件格式/JPEG 启用参数或备用判据，并保持查询失败 fail-closed。不要在未拿到映射前再次改门控或发布。
6. **旁证**：`DEXP_IDX.TXT` 写入的是相机侧盘符 `F:\DCIM\100MSDCF\DXP_0001.JPG`，而 PC 挂载为 `D:`；若恢复研究/实现，需要确认索引路径语义与浏览器寻址一致。
7. **日志体积现象**：抓取到的 `addon.log` 约 919 KB，绝大多数为 `SDK_MASK_HITS/APPS/LINES` 周期输出；DEXP 相关行仅 6 条。后续读取必须继续有界。

## 研究产物索引

| 文件 | 说明 |
|---|---|
| `DXP_0001.JPG` | 从 SD 复制的唯一合成产物，11,299,676 B，SHA-256 `349239B2ABB6433BE0E32DCCC79B32409EEA11304873A4CD121AF22CAD979242` |
| `DXP_0001_preview.jpg` | 合成图 1280×854 预览（由 Windows 图像栈解码生成） |
| `DEXP_IDX.TXT` | SD 索引复制件，30 B，`F:\DCIM\100MSDCF\DXP_0001.JPG` |
| `sd-baseline-dcim.json` | 测试前 900 个 DCIM 文件元数据基线 |
| `sd-before-gatefix.json` | 原候选测试后 907 个文件基线（含 DXP/新增 `_DSC`） |
| `camera-log-20261230-1356.txt` | 相机 `addon.log` 抓取（1,003,213 B，含 `DEXP_DRV/QUAL/ARMED`） |
| `inject-log-20261230.txt` | 本机 `inject-log.txt` 归档（含原候选与门控修复候选注入输出） |
| `gatefix-attempt.patch` | 已撤销的试验性门控修复补丁（仅研究，不再用于发布） |
| `driver-bind-incident-20261230.txt` | 首次注入驱动卡死与重启恢复记录 |
| `evidence-manifest.json` | 研究目录文件大小与 SHA-256 清单 |

## 清理状态

- 2026-12-31：DEXP 已恢复到 `feat/upstream-sync`，门控问题暂缓（见 [DEXP-GATE-PROMPT.md](DEXP-GATE-PROMPT.md)）；`research/double-exposure` 保留研究归档。
- `main` = `6109234`，`prebuilt/`、`dist/`、固化 pin 未动；`check_release_hashes.py` 通过。
- Windows USB 驱动已恢复原生 `USBSTOR`，无残留 libusb 包或驱动所有权基线。
- 相机 RAM 中的试验模块需要通过拔电池约 10 秒冷启动清除；最终检查时相机未连接、Windows 为原生 `USBSTOR` 且无 libusb 残留。
- 不把本阶段记为“实机通过”；未复测项目均保持未验证。
