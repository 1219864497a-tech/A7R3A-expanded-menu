# 机内双重曝光门控问题提示（暂缓处理）

> 状态：2026-12-31。按用户决定，**机内双重曝光已恢复**到 `feat/upstream-sync`（默认关闭、实验性），**门控失败暂缓/忽略**，先继续功能验证；本文件保存当前边界和后续修复提示。门控尚未修好，本阶段仍未实机通过，不进入发布，不合并 `main`。

## 当前已知问题（未修复）

- 门控代码位于 `local/modules/a7r3_double_exp.c` 的 `query_img_quality()` / `a7r3_dexp_can_enable()`：仍使用上游未经验证的 `DEXP_QUAL_RAW_ONLY = 0`，只拒绝 `qual == 0`。
- 实机初测失败：**单拍 + 纯 RAW 未被拒绝**。相机日志为 `DEXP_DRV=0x0`、`DEXP_QUAL=0x3`、`DEXP_ARMED`；连拍（`DEXP_DRV=0x1`）拒绝正常。
- 试验性改为 `{1,3,4}` 白名单并按查询失败 fail-closed 的候选（`upstream-sync-dexp-gatefix.so`，SHA-256 `006BFD8D…`）**同样失败**：纯 RAW 下仍能开启。该补丁已撤销，不在当前分支；仅作研究记录。
- 上游 Kevin `origin/main` 的 `a7r3_double_exp.c` 仍是同一 `DEXP_QUAL_RAW_ONLY=0` 占位判据，没有可直接抄用的修复。
- 结论：`model/CAMERA` 查询 `0x07` 的参数 `0x376` 在纯 RAW 下返回 `3`，不能用当前“0 为纯 RAW、1/3/4 为 JPEG”的假设区分文件格式。修复前不要继续猜测枚举值。

## 当前使用边界（门控暂缓期间）

- 仅在 **单拍 + JPEG 或 RAW+JPEG** 下手动开启 DEXP；**不要依赖门控自动拦截纯 RAW**。
- 保持 DEXP 默认关闭；不要把本功能记为已通过实机验收，不要合并 `main`、不要改 `prebuilt`/`dist`/发布哈希。
- 原候选 `upstream-sync-dexp.so`（2,933,376 B，SHA-256 `92278E709D775FE0595E8739FADC8ACCE6D60F8E1EB57E37CE5058483AC75BD6`）在单拍 + JPEG/RAW+JPEG 下已实拍生成有效 `DXP_0001.JPG`（7952×5304）和 `DEXP_IDX.TXT`；但浏览器、长按隐藏、清除第 1 张、多档位与完整旧功能回归仍待确认。
- 2026-12-30 的研究证据和失败过程见 [DEXP-RESEARCH.md](DEXP-RESEARCH.md)；工作区存档位于 `C:\dsh workspace\dexp-acceptance\`（含日志、DXP 样张、基线快照、`gatefix-attempt.patch`）。

## 下次修复门控可直接复制的提示词

```text
请继续 A7R3A 机内双重曝光的门控修复；本次只修门控，不重新实现或删除 DEXP，不合并 main。

工作目录：C:\Users\12198\Desktop\A7R3A-拓展菜单
分支：feat/upstream-sync。开始前完整读取 AGENTS.md、docs/DEXP-RESEARCH.md、docs/DEXP-GATE-PROMPT.md、docs/UPSTREAM-SYNC.md、docs/DEVICE-VERIFIED.md，并检查 git status、git branch -vv、git log --oneline main..HEAD、远端 origin/feat/upstream-sync。不要仅凭本提示假定工作树状态。

背景：DEXP 已恢复到 feat/upstream-sync（默认关闭），但门控失败暂缓修复。当前 local/modules/a7r3_double_exp.c 的 a7r3_dexp_can_enable() 仍用 DEXP_QUAL_RAW_ONLY=0，只拒绝 qual==0；实测单拍+纯 RAW 仍被允许开启（日志 DEXP_DRV=0x0、DEXP_QUAL=0x3、DEXP_ARMED），连拍拒绝正常。此前改为 {1,3,4} 白名单的尝试也失败，补丁在 C:\dsh workspace\dexp-acceptance\gatefix-attempt.patch，不得直接重放或继续猜枚举。

目标与步骤：
1. 先查清 A7R3A 的真实画质/文件格式判据：在单拍下分别设置纯 RAW、仅 JPEG、RAW+JPEG，采集当前参数值和必要的模型查询，确认 0x376 是否其实只是 JPEG 质量档，并找到能可靠判断“JPEG 会输出”的参数或判据；查询失败必须 fail-closed。不得凭空猜值。
2. 先向我报告实测映射、根因、修复范围、影响和回退边界，经我同意后再改 local/modules/a7r3_double_exp.c 和对应测试。保留单拍门控、默认关闭、失败只禁用 DEXP 自身；不要影响旧功能。
3. 构建新候选到 C:\dsh workspace\candidates\，不覆盖 prebuilt/dist、不改 main 与发布哈希；运行相关离线测试（test_double_exp_port、test_sd_file_port、生命周期/偏移检查等）并报告环境性失败。
4. 实机复测必须用新候选纯 RAM 注入：只使用现有 A7R3A FL4 ABI3 prebuilt\oneclick-a7r3a-20261226\a7r3_fl4_r3a.ko（34,652 B，SHA-256 A54701B4AEADFBA4928A505A352E43718741CA1F2625ECAF10C5362D1DE83978）；完整门 lut,grid,lutdetail,fnswipe,dcal；先校验候选大小/哈希。冷启动、USB=大容量存储、无旧模块；如需要管理员权限，明确告诉我需在管理员 PowerShell 执行的命令；只使用仓库驱动工具，不自行改用其他驱动方案。
5. 实机门控验收逐项请我确认：单拍+纯 RAW 开启被拒绝并提示；连拍开启被拒绝并提示；单拍+JPEG 和单拍+RAW+JPEG 可开启；默认关闭、关闭下无浮窗/重影/无 DEXP 写入；日志无 SDK_FAULT。日志只作证据，不能替代我的屏幕/按键/文件确认。出现死机/花屏/异常/原图被改/SD 写坏/驱动无法还原/菜单缺失立即停止、保留证据、安全卸载或冷启动并恢复原生 USBSTOR。
6. 测试成功并经我明确确认后，才在 feat/upstream-sync 提交并一次性推送，不要多次推送，不合并 main；若仍未解决，保留证据和根因并停止，不改 prebuilt/dist。

请先检查状态并用 1–2 句说明接下来做什么。
```

## 下次继续 DEXP 实机验收（暂不修门控）的简短提示

```text
请在 feat/upstream-sync 上继续 A7R3A 机内双重曝光实机验收，暂不修门控（按 docs/DEXP-GATE-PROMPT.md 记录：单拍+纯 RAW 门控失败暂缓/忽略）。开始前读取 AGENTS.md、docs/DEXP-RESEARCH.md、docs/DEXP-GATE-PROMPT.md 和当前文档，核对分支/工作树；纯 RAM 注入，不写 Flash/启动链/loader/etc，不 rmmod；只使用现有 FL4 ABI3（A54701B4…）与校验过哈希的新/旧候选；仅在单拍+JPEG 或 RAW+JPEG 下手动开启，默认关闭保持不动；逐项请我确认屏幕/按键/文件现象，日志不能替代确认；未确认前不改代码；出现异常立即停止并安全恢复，最后核对 USB 原生驱动与 SD 文件。
```
