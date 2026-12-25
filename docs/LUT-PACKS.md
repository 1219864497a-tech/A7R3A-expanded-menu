# 随包 LUT 包：来源、状态与限制

> 素材本体在仓库 `lut/` 目录，安装方法见该目录的 `README.md`。
> 本文记录**来源、许可、正确性状态**，以及 V1.31 起支持的多包机制。

---

## 1. 来源

| 环节 | 仓库 | 说明 |
|---|---|---|
| 上游引擎与 look | [dino2048/ZV-E10-Custom-LUT](https://github.com/dino2048/ZV-E10-Custom-LUT) | Sony ZV-E10 机内自定义 LUT / 胶片模拟；硬件同样走 4 管线 ISP |
| 移植到 A7R3 | [YN-error/a7r3-toolkit](https://github.com/YN-error/a7r3-toolkit) | `prebuilt/lut/` 下的 6 个 `a7r3_looks_*.bin`，按 A7R3 的色彩响应重新映射 |
| 本项目 | 本仓库 `lut/` | 按原样分发，未改一个字节 |

**许可证**：两个上游仓库均为 **GPL-3.0**。这 6 个文件随其源项目以 GPL-3.0 发布，
本仓库因此按 GPL-3.0 一并分发（GPL-3.0 全文见仓库根 `LICENSE`）；
本项目的代码部分仍为 MIT（见 `LICENSE.md`）。

**未做修改**：`lut/` 里的文件与 YN-error 仓库 `prebuilt/lut/` 内容一致；许可与"仅限自用"的边界见
[../lut/NOTICE.md](../lut/NOTICE.md)。SHA-256 前缀：

| 文件 | 大小 | SHA-256（前 16 位） |
|---|---:|---|
| `a7r3_looks_fuji.bin` | 25,896 | `aea11c73fc5b6d1c` |
| `a7r3_looks_kodak.bin` | 32,364 | `f4d79cee2b5eeeec` |
| `a7r3_looks_leica.bin` | 25,896 | `138d6b676248da3f` |
| `a7r3_looks_panasonic-s5m2-classic.bin` | 10,804 | `b76634d2310d1e10` |
| `a7r3_looks_ricoh.bin` | 12,960 | `630eb3deb861b3c7` |
| `a7r3_looks_sony.bin` | 21,584 | `985ce1ae9c02ea51` |

旧示例包 `default-18.bin` 已从 V1.31 起随包移除（它只用于早期"能加载、画面会变"的验证，
颜色映射不可信）；现在的随包素材就是上面 6 个包。

## 2. 正确性状态（重要）

- 上游 YN-error 在 **A7R3** 上验证；
- **本项目没有在 A7R3A 上验证颜色正确性**；
- A7R3 / A7R3A 是同款传感器（约 4240 万像素 BSI），理论上映射一致，
  但**没有做端到端色差测量**（电脑预览 vs 机内直出）；
- 因此请把它当作**可用素材**，而不是"已校准的 LUT"。

已知未标定项：

1. 405 个网格字在 A7R3A 上的排列顺序（当前沿用来源平台的顺序）；
2. 9 段 gamma 轴白名单未启用 —— 打开图片配置文件 / HLG 时 LUT 也会照样套上去；
3. 未做 diff 式色差统计（只做过"关/开 LUT 各拍一张，JPEG 明显不同"这种定性确认）。

## 3. 多包机制（V1.31 起）

V1.31 之前，相机端只读取 `LUT\` 里的**第一个** `.bin`，一次只能用一个包。现在：

- 扫描 `LUT\` 与 `ZVC\` 下**所有** `.bin`，逐包校验后合并成一个目录；
- 菜单第 2 页新增 **SD 卡 LUT 包**：`全部` 或单个包；
- **自定义 LUT 风格** 按当前包过滤（选「全部」= 所有 look）；
- 切换包不需要重新上传：内核一次性持有合并后的目录（≤64 个 look），
  切包只是换菜单视图；「刷新 SD 卡 LUT 包」会重新扫卡并重载目录。

上限：

| 项 | 上限 | 说明 |
|---|---:|---|
| 单个包 look 数 | 64 | 容器字段上限，且受读取缓冲约束 |
| 合并后 look 数 | 64 | 内核 `A7R3_LUT_MAX_DYN_LOOKS` / `VISIBLE_LOOKS` |
| 菜单可见包数 | 8 | `A7R3_LUT_MAX_PACKS` |
| 包名长度 | 31 UTF-8 字节 | 默认取自文件名（去 `a7r3_looks_` 前缀与 `.bin`）；原生菜单可选「原版 / 纯中文」显示，随包 6 个包有中文别名，见 [LUT-ZH-NAMES.md](LUT-ZH-NAMES.md) |

## 4. 端到端验证记录（2026-12-07）

| 检查 | 结果 |
|---|---|
| 扫卡合并 | 6 行 `SDK_LUT_PACK=`，末值 `0xa3c` → 60 个 look |
| 上传内核 | `SDK_LUT_RC_BEGIN=0x3c0000`（60 个，rc=0） |
| 目录落地 | `SDK_LUT_LOADED=0x3ce24b9a`、`SDK_LUT_READY=0x1003c` |
| 内核确认 | `cat=60`、`en=11111`、`mask=f` |
| 四条管线 | 矩阵/系数、gamma 预览、gamma 拍照、3D 网格全部在线（见 `LUT-VERIFICATION.md`） |
| 包选择界面 | 全部 + 6 个包名，切换即换列表 |

## 5. 想自己做 look

见 [LUT-GUIDE.md](LUT-GUIDE.md) §4/§5：容器格式、校验规则，以及 `.cube` → `ZVLOOK01`
生成器的待办（目前仍缺）。注意本包固件只认 `ZVLOOK01`，`.zplook` / `.cube` 不能直接放卡上。
