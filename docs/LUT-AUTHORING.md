# 自己做 `.cube` 与相机 LUT（实操指南）

配套阅读：[LUT-CONVERSION.md](LUT-CONVERSION.md)（转换器完整说明书）、
[LUT-CONVERT-TUTORIAL.md](LUT-CONVERT-TUTORIAL.md)（自带示例，跟着做一遍转换）。

**最短答案**

- 想自己做风格：做一个 **`.cube` 文本文件**（调色软件导出，或本文 §3 的 Python 模板），
  然后丢给现有转换器。
- 想得到相机能读的 **`.bin`（ZVLOOK01）**：把 `.cube` 放进 `lut_cubes\`，双击
  `一键转换LUT.cmd` 即可；**不需要、也不建议手写 `.bin` 二进制**。
- 只是想用现成的转换后 LUT：仓库 `lut\` 里的 6 个 `.bin` 就是已经转好的包
  （60 个 look），直接复制到 SD 卡 `LUT\` 即可。

---

## 1. 两种文件是什么关系

| | `.cube`（源 LUT） | 转换后的 `.bin`（相机包） |
|---|---|---|
| 是什么 | 纯文本 3D LUT：列出每个输入 RGB 网格点对应的输出 RGB | `ZVLOOK01` 二进制包，相机第 7 大类第 3 页直接读 |
| 谁来产生 | 你 / 调色软件 / 别人的素材 | 本仓库的 `tools\convert_cube_luts.py` 从 `.cube` 拟合、转码、校验而来 |
| 放哪里 | 随便放；默认放 `lut_cubes\` | SD 卡根目录 `LUT\`（或旧名 `ZVC\`） |
| 能不能手改 | 可以（文本） | 不建议：要改字段、重算两级 CRC32，还要过相机校验 |

相机不直接读 `.cube`。所以流程永远是：

```text
你的调色/公式 ──► xxx.cube ──(一键转换LUT.cmd)──► LUT\xxx.bin ──► SD 卡 ──► 相机里选 look
```

> 已有 `.bin` 想改回 `.cube`：脚本**没有反向导出**功能。`.bin` 是拟合/量化后的
> 参数（96 点 gamma + 矩阵 + 系数 + 5×9×9 网格），不是原始文本；想继续改风格，
> 请保留自己原来的 `.cube` 母版。

---

## 2. 路线 A：用调色软件做出 `.cube`（最省事）

思路：在软件里把效果调到满意 → 导出 3D LUT 文件 → 交给本仓库转换器。

| 工具 | 大致做法 | 备注 |
|---|---|---|
| **DaVinci Resolve** | 调色页用曲线/色轮/Color Warper 等做好效果；右键片段或节点用 **Generate LUT / Export LUT**，选 `.cube`、33 点（或 65 点） | 不同版本菜单名略有差异；在 Rec.709/sRGB 工程里调 |
| **Photoshop**（较新版本） | 用调整图层 / Color Lookup 做好效果；**File → Export → Color Lookup Tables…**，格式选 `.cube`，选 3D、33 格 | 不要选 1D；导出的是当前效果查找表 |
| **3D LUT Creator / Lattice** | 在 3D 网格或图像对照里设计，导出 `.cube` | 商业软件；适合做复杂色彩偏移 |
| **LUTCalc** | 参数化生成转换/风格 LUT，导出 `.cube` | 适合色调/色域转换类计算 |
| 其它在线生成器 | 只要有「导出 3D `.cube`」即可 | 注意素材/网站条款 |
| Lightroom | 预设是 `.xmp`，**不是 `.cube`**，不能直接用 | 需要别的工具转制 |

导出时注意三件事：

1. 导出 **3D** LUT（不是 1D），点数 `33` 或 `65`（33 最常用）。
2. 这是给本转换器的 `std`（sRGB / Rec.709）输入用的。**不要把 S-Log / HLG 的 LUT
   当普通 `.cube` 丢进来**——包装脚本固定 `--source std`，不会自动识别。
3. 把导出的 `xxx.cube` 放进 `lut_cubes\`（或任意文件夹），跳到 §4。

---

## 3. 路线 B：从零写一个 `.cube`（Python，33×33×33）

`.cube` 是纯文本。一个 3D LUT 的意义是：把输入 RGB 的 0–1 空间切成
`N×N×N` 个网格点，对每个点记下「经过这个 look 之后应该输出什么 RGB」。

最小结构：

```text
TITLE "My Warm"
LUT_3D_SIZE 33
DOMAIN_MIN 0 0 0
DOMAIN_MAX 1 1 1
0.010000 0.004000 0.000000     ← 输入 (0,0,0) 的输出 RGB
0.038500 0.004000 0.000000     ← 输入 (1/32,0,0) 的输出 RGB
...
```

**最关键的是行的顺序：红色变化最快，然后绿色，蓝色最慢。**
也就是三层循环必须是 `for b → for g → for r`（`r` 在最内层），一行三个浮点数
是输出 `R G B`（不是输入坐标）。写反了会红蓝互换/颜色错乱。

下面这个 33³ 的例子会生成一个「略暖」的 look（**已实测**：33³ 共 35937 行，
约 1.0 MB；转换成功，manifest 报 `dE00=0.10 / OKLab=0.07 / skin=0.09`）：

```python
from pathlib import Path

SIZE = 33

def look(r, g, b):
    # 你的风格公式：输入输出都是 0..1 的 RGB。这里只是示例。
    r2 = r * 1.04 + 0.010   # 红多一点
    g2 = g * 1.00 + 0.004   # 绿微抬
    b2 = b * 0.94           # 蓝收一点 → 画面偏暖
    return tuple(max(0.0, min(1.0, v)) for v in (r2, g2, b2))

lines = [f'TITLE "My Warm"', f"LUT_3D_SIZE {SIZE}",
         "DOMAIN_MIN 0 0 0", "DOMAIN_MAX 1 1 1"]
for bi in range(SIZE):                 # 蓝最慢
    for gi in range(SIZE):             # 绿居中
        for ri in range(SIZE):         # 红最快（最内层）
            r, g, b = ri / (SIZE - 1), gi / (SIZE - 1), bi / (SIZE - 1)
            R, G, B = look(r, g, b)
            lines.append(f"{R:.6f} {G:.6f} {B:.6f}")

Path("lut_cubes").mkdir(exist_ok=True)
Path("lut_cubes/my-warm.cube").write_text("\n".join(lines) + "\n", encoding="utf-8")
```

保存为 `my_cube.py`（放仓库根运行），或直接把这段贴进 Python 跑。然后在仓库根：

```powershell
python -u tools\convert_cube_luts.py lut_cubes\my-warm.cube --name MyWarm
```

就会得到 `build\lut-converted\LUT\MyWarm.bin` 和 `MyWarm-sdcard.zip`。
（把公式换成自己的颜色变换即可；也可以先做一条 **identity**（输出=输入）验证流程。）

格式硬性要求（否则转换器/上游会拒绝）：

- 必须有 `LUT_3D_SIZE N`，`N ≥ 2`，并且恰好 `N³` 行数字（33³ = 35937 行）；
- 只支持 3D LUT；**1D LUT（`LUT_1D_SIZE`）不支持**；
- 输入输出按 0–1 域处理；`DOMAIN_MIN/MAX` 请保持 0/1（非 0–1 域不会被换算）；
- 数值用小数点文本（如 `0.123456`），每行三个；`#` 后是注释；`TITLE` 等字母行忽略；
- 文件用 UTF-8（带不带 BOM 都行）。

> 点数选多少：33 是最常用的平衡；17 更快更粗；65 更细但文件约大 8 倍、转换更慢，
> 而相机端最终只有 96 点 gamma + 5×9×9 网格的拟合表达能力，先试 33 即可。

---

## 4. 路线 C：在别人/自己的 `.cube` 上改

已经有喜欢的 `.cube` 时，「改输出值」通常比从零写更容易：保留输入的网格和点数，
只对每行后三个输出值做一次颜色函数映射，再存成新文件。

```python
from pathlib import Path

def map_cube(src, dst, fn):
    """读一个 3D .cube，对每个输出 RGB 应用 fn(r,g,b)，写到新文件。"""
    out = []
    for line in Path(src).read_text(encoding="utf-8-sig").splitlines():
        s = line.strip()
        if not s or s.startswith("#") or not (s[0].isdigit() or s[0] in "+-."):
            out.append(line)                       # TITLE / LUT_3D_SIZE / DOMAIN_* 原样保留
            continue
        r, g, b = (float(x) for x in s.split()[:3])
        R, G, B = fn(r, g, b)
        out.append(f"{R:.6f} {G:.6f} {B:.6f}")
    Path(dst).write_text("\n".join(out) + "\n", encoding="utf-8")

def warmer(r, g, b):
    return (min(1.0, r * 1.03 + 0.008),
            min(1.0, g + 0.002),
            max(0.0, b * 0.95))

map_cube(r"D:\luts\base.cube", r"lut_cubes\base-warm.cube", warmer)
```

要点：

- **不要动 `LUT_3D_SIZE` 和行顺序**——只改每行的输出三元组；
- 处理的是「该 cube 的输出 RGB」，所以函数里的 r/g/b 是输出值（通常 0–1）；
- 处理后仍要满足每行三个 0–1 范围的数字；
- 转换时用 `--name` 起新的包名，或改 `looks.json` 改菜单显示名（见 §5）。

---

## 5. 路线 D：从照片/样片做自己的风格

- **最稳的做法还是「调色软件里调出效果 → 导出 `.cube`」**（§2）：先在 Rec.709
  成片上把肤色、明暗、对比调满意，再导出 33 点 cube。
- 想要「把 A 照片的色调套到 B 上」这类**图像间映射**：需要专门的 LUT 拟合工具
  （如 3D LUT Creator / Lattice 等），且配对照片要在同一光线、同一曝光下拍；
  一两张网图直接拟合通常不可靠。
- 本仓库**没有**「从一对照片训练 LUT」的工具；转换器只负责「已有 `.cube` →
  相机包」。自己用 numpy/优化做拟合属于进阶玩法，注意不要把单张照片的颜色当成
  通用色彩变换。
- 做胶片模拟可以先从「基础 cube + 曲线/通道变换」开始（路线 C），并在相机上
  与「关闭」对照，别只看电脑预览。

---

## 6. 变成「转换后的 LUT」：交给一键脚本

1. 准备一个文件夹，把要放进**同一个包**的 `.cube` 都放进去（子文件夹可以；
   一个 `.cube` = 一个 look；一次最多 64 个；`.` 开头的隐藏文件会被忽略）。
2. 双击仓库根 `一键转换LUT.cmd`，或：

   ```powershell
   python -u tools\convert_cube_luts.py "D:\luts\my_cubes" --name MyLooks
   # 输出默认在 build\lut-converted\
   ```

3. 成功后把 `build\lut-converted\MyLooks-sdcard.zip` 解压到 **SD 卡根目录**
   （或把 `build\lut-converted\LUT\MyLooks.bin` 复制到 `SD\LUT\`）。
4. 相机：`MENU → 第7大类 → 第3页 LUT → 刷新 SD 卡 LUT 包` → 选包 →
   「自定义 LUT 风格」选 look。

怎么控制名字：

- **包名**（菜单里显示的包）：`--name MyLooks`（≤31 UTF-8 字节）。默认
  `A7R3-lut-pack-<数量>`。
- **单个 look 的显示名**：默认是 `.cube` 的文件名；要改成好看的英文/中文名，在
  输入目录或其上级放 `looks.json`：

  ```json
  {"looks": [{"id": "my-warm", "nameEn": "My Warm"}]}
  ```

  `id` 是文件名的 slug（小写、非字母数字换 `-`），可以看生成的
  `*.manifest.json` 里每条 `id` 对照。
- 只想改相机上效果、不想重新导出：改 `.cube` 文件名或 `looks.json` 后重新转换即可；
  不要直接改 `.bin`。

转换器还会做：

- 与相机内核一致的格式校验（名称、mask、矩阵/系数范围、gamma 单调、grid 位、CRC），
  不合规不会写正式产物；
- manifest 记录每个 look 的 `id`、`name`、`cube`（源文件名）与拟合误差
  `de00 / oklab / skin`（越低越贴近目标 cube；**不是相机实测**）；
- 默认自动并行（最多 8 路）；失败不会覆盖上一次成功的产物。

---

## 7. 自己直接做「转换后的 `.bin`」可行吗？

技术上可以（格式见 [LUT-CONVERSION.md](LUT-CONVERSION.md) §6.2），但**不建议**：

- 相机 `.bin` 不是简单的 RGB 查找表，而是 96 点 gamma + 矩阵 + 8 系数 + 405 个
  7-bit 网格字；手填这些参数等于自己重做拟合器；
- 还有条目的 mask/单调性/范围/保留位与两级 CRC32 校验，错一个字节整包被相机拒绝；
- 写 `.cube` → 让脚本拟合/转码/校验，才是这个仓库提供的路。

**现成转换好的 LUT** 在 `lut\`：`a7r3_looks_kodak.bin`、`fuji`、`leica`、`sony`、
`ricoh`、`panasonic-s5m2-classic` 六个包共 60 个 look，本来就是 `.bin`，直接复制到
`SD\LUT\` 即可（详见 [LUT-PACKS.md](LUT-PACKS.md)）。它们可与自制包一起放，但
相机合并 `LUT\` 和 `ZVC\` 下所有包后**合计最多 64 个 look**；转换器只管你这次的
一个包，装卡前请确认总数。

---

## 8. 常见坑（照着排查）

| 现象 | 大概率原因 / 解决 |
|---|---|
| 颜色完全不对、红蓝互换 | 写行时循环顺序错了。必须 `for b → for g → for r`（红最快、蓝最慢），每行是输出 `R G B`。 |
| 报 `Missing LUT_3D_SIZE` / `Unsupported 1D` | 导出的是 1D LUT 或缺尺寸行；重新导出为 3D `.cube`。 |
| 报 `Invalid .cube ... entries=` | 行数 ≠ `N³`（别手工增删行/漏掉数字）。 |
| 颜色偏、肤色怪 | 确认输出值在 0–1、`DOMAIN_MIN/MAX` 是 0/1、素材是 Rec.709；先拿 identity cube 验证流程；`--iters` 可试 5；最终以相机实测为准。 |
| S-Log / HLG 素材转出来不对 | 转换器只做 `--source std`，**不支持** S-Log/HLG 输入；在调色软件里先转成 Rec.709 再做风格或导出。 |
| 相机里没有新包 | `.bin` 是否在 `SD\LUT\`；是否刷新了 SD 卡 LUT 包；总 look 是否超过 64（所有包合并计数）。 |
| 菜单名不对 | 包名是 `--name`；look 名来自 `.cube` 文件名或 `looks.json` 的 `nameEn`。 |
| 改完 `.cube` 但相机没变 | 改了源文件要**重新转换**并覆盖 SD 上旧包；只换显示名也要重新生成 `.bin`（显示名在包里）。 |
| 想保留母版 | 保存好 `.cube`（或者 `looks.json`）；`.bin` 无法反向还原成 `.cube`。 |

---

## 9. 许可提醒

- 自己原创的 `.cube` 随意用；用别人的 cube（尤其下载的归档）做二次修改再分发前，
  先看它的许可（本仓库用过的 64 个归档素材带 MITNC-1.0 等限制，建议只本地自用）。
- 转换器/上游的许可见 [LUT-CONVERSION.md](LUT-CONVERSION.md) §13。

---

### 一页流程回顾

```text
① 选一条路做 .cube：
   调色软件导出（Resolve / Photoshop / 3D LUT Creator …）
   或 §3 的 Python 模板（33³，b→g→r）
   或 §4 在已有 cube 上改输出
② 放进 lut_cubes\（≤64 个/批）
③ 双击 一键转换LUT.cmd  → build\lut-converted\*.bin + *-sdcard.zip
④ ZIP 解压到 SD 根 → 相机第7大类第3页 → 刷新 SD 卡 LUT 包 → 选 look
```
