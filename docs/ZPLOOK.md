# `.zplook`（ZPLOOK01）支持说明

> 版本：V1.50 ｜ 内核 ABI v2 ｜ 纯 RAM

## 1. 一句话

`.zplook` 是另一套社区格式（nolan2628/ZVE10-Plugin，GPL-3.0）。它的条目里多数存的是
**相对矩阵**（"在原厂风格上再怎么变"），而本包的 `ZVLOOK01`（`.bin`）存的是**绝对矩阵**。
V1.50 起两种格式都能读：`.zplook` 的条目在加载时被转码进合并目录，相对矩阵由内核在
coord 钩子里乘上当时的原厂矩阵。

## 2. 两种容器

| | `ZVLOOK01`（`.bin`） | `ZPLOOK01`（`.zplook` / `.zpl`） |
|---|---|---|
| 头 | 20 B（magic `ZVLOOK01`，版本 1） | 24 B（magic `ZPLOOK01`，版本 1） |
| 条目 | **2156 B**：id(32) + 名称(64) + mask@96 + grid_en@100 + matrix@112 + coef@132 + gamma96@148 + grid@532 + CRC32 | **2604 B**：id(32) + 名称(64) + mask@112 + flags@116 + matrix@120 + coef@156 + grid@192 + gamma(u16×96)@2196 + CRC32 |
| 矩阵语义 | 绝对：直接替换 | **相对**（`flags` bit1 = `MATRIX_MUL`）时：`final = rel × stock` |
| 校验 | 整包 CRC32 + 每条目 CRC32 + 名称/数值范围 | 同左（本包按同强度校验） |
| 数量 | ≤ 64 | ≤ 64（本包上限一致） |

`.zplook` 每条目 gamma 是 16-bit 值，转码时按 `(y16 + 32) >> 6` 压到 10-bit 并保证单调。
`.cube` 不在支持范围内（那是给转换工具用的输入格式，见第 6 节）。

## 2.5 现成素材（上游仓库自带）

nolan2628/ZVE10-Plugin 的 `assets/lut/` 里就有 3 个 `.zplook` 包，**可以直接拷到卡的 `LUT\` 用**：

| 包 | look 数 | 大小 | 下载 |
|---|---|---|---|
| `zvp_default.zplook` | 56 | 145,852 B | <https://raw.githubusercontent.com/nolan2628/ZVE10-Plugin/main/assets/lut/zvp_default.zplook> |
| `zvp_fuji12.zplook` | 12 | 31,276 B | <https://raw.githubusercontent.com/nolan2628/ZVE10-Plugin/main/assets/lut/zvp_fuji12.zplook> |
| `zvp_arri10.zplook` | 10 | 26,068 B | <https://raw.githubusercontent.com/nolan2628/ZVE10-Plugin/main/assets/lut/zvp_arri10.zplook> |

- 目录页：<https://github.com/nolan2628/ZVE10-Plugin/tree/main/assets/lut>
- 许可：该仓库整体 **GPL-3.0**，素材随仓库分发；本包只做格式兼容，不内置、不再分发这些文件。
- 这些包的矩阵是**相对值**，正好走本包的 `rel × stock` 路径；拷卡后在「刷新 SD 卡 LUT 包」里
  选它，再在「LUT 风格」里挑 look 即可。

## 3. 兼容性（重点）

- **旧 `.bin` 完全不变**：magic/CRC/条目长度/多包合并/包选择器/刷新流程一行没改；
  6 个随包 `.bin`（60 look）不需要重新打包。
- **混放可以**：`LUT\` 或 `ZVC\` 里 `.bin` 与 `.zplook` 可以同时存在，每个文件仍是一个
  可选包（「SD 卡 LUT 包」选择器里按文件名区分）。合并列表里两种条目共存。
- **`.ko` 与 `.so` 必须同版本**：ABI v2 把强度从 4 bit 扩到 5 bit，并新增 `FD_ABI`。
  用户态启动时会探测内核版本：
  - `SDK_LUT_ABI=2`：全功能；
  - `SDK_LUT_ABI=1`（旧内核）：自动降级为 10 档强度，菜单里 110%–200% 置灰，
    同时记 `SDK_LUT_ABI_MISMATCH=2` —— **LUT 仍然可用**，不会因为版本不匹配而整个失效。
  发布包里 `dist/addon_lut.so` 与 `dist/a7r3_fl4_r3a.ko` 始终成对；手机注入器若单独
  从 GitHub 拉 SO，也要一起拉 KO。

## 4. 相对矩阵怎么算

coord 钩子里（`kmod/fl4/fl4.c`）：

1. 读当前管线里的矩阵（`b3+0x50`）作为 stock；
2. 若上一帧写回的值还在原位（原生代码没重写），用缓存的 stock 副本，避免 `rel × 自己`；
3. `final[r][c] = Σ rel[r][k] × stock[k][c]`，Q10 缩放（`+512 >> 10`），饱和到 ±32767；
4. 写回 `b3+0x50` 与镜像块 `t+0xae`（按 `tidx` 转置），与绝对矩阵走同一条写入路径。

强度/对比度/饱和度等仍照旧作用在 `live.matrix` 上，所以 150% 强度就是"相对变化再放大 1.5 倍"。

## 5. 排查

| 现象 | 看什么 |
|---|---|
| 列表里看不到 `.zplook` | 文件是否在卡根 `LUT\` 或 `ZVC\`；扩展名是否 `.zplook`/`.zpl` |
| 能列出但选了没变化 | 内核是否 ABI v2（`SDK_LUT_ABI=2`）；`fl4ctl stat` 的 `mul=` 是否在涨 |
| 选择后画面偏色 | 该包本身就是相对矩阵包，先确认原厂风格（S-Log/HLG 会自动旁路，`pp=1`） |
| 旧内核 + 新 SO | 日志 `SDK_LUT_ABI_MISMATCH=2`，强度只剩 10 档，功能其余正常 |

## 6. 不在本轮范围

- `.cube` / `.zplook` → `ZVLOOK01` 的**离线转换工具**（第 8 项待开发）；
- 相对矩阵包在 S-Log/HLG 下的表达（当前 PP 自动旁路，直接不套 LUT）。
