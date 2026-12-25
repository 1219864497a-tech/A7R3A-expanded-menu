# 随包 LUT 素材（复制到 SD 卡使用）

这 6 个 `.bin` 是 `ZVLOOK01` 滤镜包，直接复制到内存卡根目录的 `LUT\`（或 `ZVC\`）即可。

| 文件 | look 数 | 内容 |
|---|---|---|
| `a7r3_looks_kodak.bin` | 15 | Kodak Portra 160/400/800、Gold 200、Ektar 100、UltraMax 400、ColorPlus 200、Ektachrome E100、2383、Tri-X 400、T-Max 100/400/P3200、Double-X、CineStill 800T |
| `a7r3_looks_fuji.bin` | 12 | Classic Chrome / Neg. / Nostalgic Neg.、Astia、Velvia、PRO Neg. Hi/Std、Provia、Reala Ace、Eterna、Eterna Bleach Bypass、Acros |
| `a7r3_looks_leica.bin` | 12 | M9 / M9 Embedded / M10-R / M8、D-Lux 7 Standard/Natural/Portrait/Vivid/Scenery/Monochrome 等 |
| `a7r3_looks_sony.bin` | 10 | Sony 机身风格 |
| `a7r3_looks_ricoh.bin` | 6 | Ricoh 风格 |
| `a7r3_looks_panasonic-s5m2-classic.bin` | 5 | Panasonic S5M2 Classic |

合计 **60 个 look**。可以只放其中几个，名字会自动出现在菜单里（包名 = 文件名去掉 `a7r3_looks_` 前缀和 `.bin`）。
新版菜单可在「第 7 大类 → 第 3 页 → LUT 参数调整 → LUT 名称语言」里选择 **原版**（默认，英文原名）
或 **纯中文**（这 6 个包名和 60 个 look 的全中文别名）。这是纯显示映射，`.bin` 内容、CRC 和颜色数据
都没有改，详见 [../docs/LUT-ZH-NAMES.md](../docs/LUT-ZH-NAMES.md)。不在映射表里的自定义包仍显示原文件名 /
原 look 名。原生菜单和实时 LUT 浮窗都跟随该选择，默认写入 SD `A7R3EXT\LUTNAME.CFG` 并在冷启动自动恢复。

## 来源与许可

- 素材来源：**[YN-error/a7r3-toolkit](https://github.com/YN-error/a7r3-toolkit)** 的 `prebuilt/lut/` 目录
- 它的上游：**[dino2048/ZV-E10-Custom-LUT](https://github.com/dino2048/ZV-E10-Custom-LUT)**（Sony ZV-E10 机内自定义 LUT / 胶片模拟）
- YN-error 把这些 look 从 ZV-E10 移植到 A7R3，并按 A7R3 的色彩响应重新映射
- 许可证：两个上游均为 **GPL-3.0**。本仓库**按原样分发**这 6 个文件，未做修改，也未重新打包；
  GPL-3.0 全文见仓库根目录 `LICENSE`

> 这些文件是"数据"（滤镜系数），但它们随上述 GPL-3.0 项目发布，因此按 GPL-3.0 一并分发。

## 正确性状态（请先读）

- 上游作者在 **A7R3** 上验证过；**本项目没有在 A7R3A 上验证颜色正确性**。
- A7R3 与 A7R3A 是同款传感器（约 4240 万像素 BSI），理论上色彩映射应当一致，
  但**没有做过端到端色差测量**（电脑预览 vs 机内直出）。
- 已知未标定项：405 个网格字的排列顺序、9 段 gamma 轴白名单（详见
  [../docs/LUT-PACKS.md](../docs/LUT-PACKS.md)）。
- 结论：请把它当作**可用素材**，不要当作"已校准的 LUT"。

## 安装

1. 卡根目录建 `LUT\`；
2. 把需要的 `.bin` 复制进去；
3. 相机第 2 页 → **刷新 SD 卡 LUT 包**；
4. 第 2 页 → **SD 卡 LUT 包** 选包（`全部` 或单个包）→ **自定义 LUT 风格** 选 look。

## 限制

- 单个包 ≤ 64 个 look；多个包合并后同样 ≤ 64（内核目录上限）
- 菜单最多显示 8 个包
- 只认 `ZVLOOK01` 容器（20 字节头 + N×2156 + CRC32）；`.cube` / `.zplook` 不能直接放进来
