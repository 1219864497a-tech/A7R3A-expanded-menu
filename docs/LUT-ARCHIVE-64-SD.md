# 64 个 `.cube` 转成相机 SD 预设：安装与使用教程

日期：2026-12-23。来源：`C:\Users\yu610\Downloads\lut-archive-64-luts`。
本页只针对这批已转换的归档；通用 LUT 说明见 `docs/LUT-GUIDE.md`。

## 1. 已生成的文件

已经离线转换完成，可直接放到相机 SD：

```
build\lut-archive-64\sd-root\LUT\A7R3-lut-archive-64.bin
```

- 格式：`ZVLOOK01`（A7R3A 原生 LUT 包格式）
- 数量：**64 个 look**，单包
- 大小：**138,008 字节**
- SHA-256：`c3c4fe9c3cb42b1cf90e62f683e17b3fc04860838e7b55c9b1933ac2fa61ab42`
- 每个条目同时有 matrix / coef8 / gamma96 / 5×9×9 grid，grid 全启用，
  matrix 存的是相对矩阵（byte110=2；当前 loader 支持）。
- 名称使用 `looks.json` 的英文显示名（例如 `Cream Highlight`、`Cinema Teal`）。

也有打包好的 ZIP（解压到 SD 根目录即可；内部是 `LUT\...bin` + 本说明）：

```
build\lut-archive-64\A7R3A-lut-archive-64-sdcard.zip
```

本次机器没有挂载可移动 SD 盘，所以文件只生成在工作区；需要你自己用读卡器复制，
或把 SD 盘符告诉我后再复制。

## 2. 放到 SD 卡

1. 相机正常关机，取出 SD 卡，插到电脑读卡器。
2. 备份并**移走 SD 根目录 `LUT\` 与 `ZVC\` 里原有的 LUT 包**（`.bin` / `.zplook` / `.zpl`
   都算）。这一步对这批 64 个是必要的，见下面限制。
3. 在 SD 卡根目录建 `LUT` 文件夹（若没有），把
   `A7R3-lut-archive-64.bin` 放进去：

```
<SD 根>\
├─ A7R3EXT\          ← 相机插件/持久布局（保持不动）
├─ LUT\
│   └─ A7R3-lut-archive-64.bin
```

4. 安全弹出 SD，插回相机。

### 为什么必须清掉旧的 LUT 包

当前 loader 会把 `LUT\` 和 `ZVC\` 里所有可识别包（`.bin` / `.zplook` / `.zpl`）合并成
一个目录，**合并后最多 64 个 look**。这个新包已经正好 64 个。项目原来那 6 个随包
`.bin` 共 60 个 look；如果它们还留在卡里，60+64 会超限，不能指望这 64 个全显示。
一个旧包都不要同时保留；`.zplook` 工作文件也不要一起复制，避免重复。

## 3. 在相机里加载

1. 先按日常工作方式加载扩展菜单（当前有持久 EXEC loader：冷启动不接 USB → 按
   “认证标识”/CertificationLogo EXEC，等菜单出现；具体见
   `docs/A7R3A-PERSIST-OPERATIONS.md`）。
2. `MENU` → 第 7 大类 → **第 3 页 LUT**。
3. 在 **SD 卡 LUT 包** 中确认能看到 `A7R3-lut-archive-64`（或“全部”）。
   若列表没有，选择/点击 **刷新 SD 卡 LUT 包**。
4. 在 **自定义 LUT 风格** 里选具体 look。列表第一项「关闭」恢复原生色彩。
5. 选中即生效；可用同页的 强度/对比度/饱和度/褪色 和 LUT 浮窗。

## 4. 这批文件的转换方式与可信度边界

- 原文件 64 个 `.cube` 已逐个验证：全部 33×33×33、DOMAIN 0..1、无缺失/越界/重复。
- 转换采用公开的 A7R3/A7R3A 风格硬件模型做 3 轮 OKLab 拟合：
  `33^3 cube → 96点 gamma + 绝对/相对矩阵 + coef8 + 5×9×9 grid`。
  使用了 A7R3 的公开硬件标定（R_grid/limited BT.601 等）和 A7R3A 的 96 点 stock gamma；
  A7R3A 的矩阵/grid 端到端色差**没有实机标定**，因此预期接近但不保证和桌面
  Resolve/Premiere 中看到的 `.cube` 一模一样。
- 离线拟合指标：平均 ΔE00≈0.82，中位≈0.50，最大≈2.62（模型内 holdout，不是相机测量）。
  强风格（黑白/胶片模拟等）误差通常会更大一些。
- 第一次建议只设一个 look（如 `Cream Highlight` / `Film Classic`）与「关闭」对比，
  确认没有偏色/过曝，再逐个使用。若某个 look 在机内异常，先选「关闭」，不要同时改
  其他设置。
- 当前转换/校验脚本和中间文件在 `build\lut-archive-64\`（build 不入 git）：
  `convert.log`、`finalize.py`、`finalize.log`、`...manifest.json`。
  最终 `.bin` 已按 A7R3A loader 的约束逐项检查：包 CRC、每条 CRC、mask、矩阵/系数范围、
  gamma 单调、grid 7-bit 掩码、名称 UTF-8/长度全部通过。

## 5. 许可提醒（不要忽略）

原归档的 `LICENSE-LUTS.txt` 是自定义 **MIT + NO CLAUDE License (MITNC-1.0)**，
不是普通 MIT/GPL；它把 Anthropic/Claude 相关主体列为排除方并限制使用/修改/再分发。
这些 `.cube` 和由它们转换出的 `.bin` 仅供你本机自用，**不要提交到本仓库或再分发**。
本教程和转换脚本留在 build（不入 git）；若需公开发布请先自行确认许可条款。
