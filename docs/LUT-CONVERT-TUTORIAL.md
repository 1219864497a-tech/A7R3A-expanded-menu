# LUT 转换教程：跟着做一遍 `.cube` → 相机 `.bin`

这是一篇**动手教程**。我们用一个仓库里自带的小示例 `.cube`，走完：

```text
示例 .cube ──► 一键转换 ──► TutorialWarm.bin + ZIP ──► SD 卡 LUT\ ──► 相机里选 “Tutorial Warm”
```

做完这一遍，换成你自己的 `.cube` 就是重复第 3–5 步。
（原理和完整参数见 [LUT-CONVERSION.md](LUT-CONVERSION.md)；
想自己设计 `.cube` 见 [LUT-AUTHORING.md](LUT-AUTHORING.md)。）

> 教程里用到的演示素材在 `examples\lut-tutorial\`，**不是索尼官方 LUT**：
>
> - `tutorial-warm.cube`：17×17×17 的示例暖调（`make_demo_cube.py` 生成）
> - `looks.json`：把它的菜单显示名设为 `Tutorial Warm`
> - `README.txt`：素材说明

---

## 0. 开始之前：准备清单

| 需要 | 说明 |
|---|---|
| Windows 电脑 | 教程里的 `.cmd` 和 PowerShell 命令按 Windows 写 |
| 本仓库 | 下面以 `D:\opencode\A7R3A-expanded-menu` 为例；换成你的实际路径 |
| Python 3.8+ 与 numpy | 若 `python -c "import numpy"` 报错，先 `python -m pip install numpy` |
| 一张 SD 卡 | 相机里用的那张；读卡器接到电脑上 |
| 已装好扩展菜单的相机 | LUT 页在 `MENU → 第7大类 → 第3页` |

先打开 **PowerShell**，进入仓库根目录（或在资源管理器里进入仓库文件夹，地址栏输入
`powershell` 回车）：

```powershell
Set-Location 'D:\opencode\A7R3A-expanded-menu'
python --version
python -c "import numpy; print('numpy', numpy.__version__)"
```

正常会看到类似：

```text
Python 3.14.3
numpy 2.4.6
```

- `python --version` 低于 3.8 或找不到 `python`：安装新版 Python；
- `No module named numpy`：运行 `python -m pip install numpy`。

> 也可以双击 `一键转换LUT.cmd` 来跑，它内部就是调用同一个 Python 脚本；
> 本教程先用命令行，是因为能看到每一步的输出，方便确认。

---

## 1. 认识输入和输出

| 文件 | 是什么 | 教程里的名字 |
|---|---|---|
| `.cube` | 你做的源 LUT（纯文本） | `examples\lut-tutorial\tutorial-warm.cube` |
| `.bin` | 相机认识的 `ZVLOOK01` 包（转换后） | `build\lut-tutorial-out\LUT\TutorialWarm.bin` |
| `-sdcard.zip` | 打包好的 SD 卡压缩包，解压到卡根 | `build\lut-tutorial-out\TutorialWarm-sdcard.zip` |

转换器会读 `.cube`，拟合后生成 `.bin`；相机**不读** `.cube`。

---

## 2. 看一眼要转换的示例 `.cube`

```powershell
Get-Content .\examples\lut-tutorial\tutorial-warm.cube -TotalCount 6
```

会看到（前几行是文件头，后面是数据）：

```text
TITLE "Tutorial Warm"
LUT_3D_SIZE 17
DOMAIN_MIN 0 0 0
DOMAIN_MAX 1 1 1
0.012000 0.004000 0.000000
0.077625 0.004000 0.000000
```

`.cube` 就是这样的纯文本：`LUT_3D_SIZE 17` 表示 17×17×17 网格，后面有
`17³ = 4913` 行、每行三个输出 RGB（红变化最快）。示例文件由
`examples\lut-tutorial\make_demo_cube.py` 的 `look()` 公式生成；改公式后重新运行它
即可重造。**你实际做 look 建议 33×33×33**，示例为了仓库体积用了 17。

要换成自己的素材时：把 3D `.cube` 放进一个文件夹（例如 `lut_cubes\`）。
一次最多 64 个 `.cube`，每个 `.cube` 变成一个 look。

---

## 3. 运行转换

在仓库根目录执行（**用示例文件夹的显式路径**，避免被默认搜索的其他素材干扰）：

```powershell
python -u tools\convert_cube_luts.py examples\lut-tutorial --out build\lut-tutorial-out --name TutorialWarm --jobs 1
```

> `--name TutorialWarm` 是**包名**（也是 `SD\LUT\TutorialWarm.bin` 的文件名）。
> `--jobs 1` 表示单进程；不写时默认自动并行（最多 8 路），产物完全一样。
> 这里用 1 是为了日志更简单。

等待 1 秒左右，终端会出现类似：

```text
[*] 找到 1 个 .cube： D:\opencode\A7R3A-expanded-menu\examples\lut-tutorial
[*] 开始转换（单进程批量）...
[*] 扫描到 1 个 .cube 文件，开始 4 级 OKLab 联合拟合 (hw-cal)...
  [ 1/ 1] tutorial-warm.cube               [std  ] -> dE00=0.13 OKLab=0.08 skin=0.13

[OK] 转换完成并已通过相机格式校验
    look 数：1
    用时   ：0.3 秒（转换阶段 0.3 秒）
    SD 文件：D:\opencode\A7R3A-expanded-menu\build\lut-tutorial-out\LUT\TutorialWarm.bin
    解压包 ：D:\opencode\A7R3A-expanded-menu\build\lut-tutorial-out\TutorialWarm-sdcard.zip
    SHA-256：48072bb9053197713b64fa16cd58d03427b35e8772b124a9eec8aad06ed3dc75
    下一步：把 ZIP 解压到 SD 卡根目录；若卡里已有其它 LUT 包，先移走以免超过 64 个。
```

（中间上游库的几行 `Wrote ...` 日志省略了；看到 `[OK]` 和 `SD 文件` 就是成功。）

- `dE00=0.13 OKLab=0.08 skin=0.13`：上游对示例 `.cube` 的**拟合误差**，
  越低越贴近目标 cube；它不是相机实测色差，也不是“画质分数”。
- 耗时会因机器不同而变化，0.3 秒是本文机器的单条示例；不必要求完全一样。
- 看到 `[OK]` 才继续；`[X]` 开头是失败，按第 7 节排查。

### 3.1 检查产物

```powershell
Get-ChildItem .\build\lut-tutorial-out -Recurse -File | Select-Object FullName,Length
```

目录结构应类似：

```text
build\lut-tutorial-out\
├─ LUT\TutorialWarm.bin              ← 相机要的文件（ZVLOOK01）
├─ TutorialWarm-sdcard.zip           ← 解压到 SD 根的压缩包
├─ TutorialWarm.manifest.json        ← 清单：look 名字、SHA-256、误差指标
├─ TutorialWarm.zplook               ← 中间格式：不要放进 SD 卡
├─ README-SD.txt                     ← ZIP 里附带的说明
└─ convert.log                       ← 本次转换的日志
```

核对文件哈希（应与终端输出的 `SHA-256` 一致；PowerShell 显示为大写）：

```powershell
(Get-FileHash .\build\lut-tutorial-out\LUT\TutorialWarm.bin -Algorithm SHA256).Hash
# 示例文件应为：
# 48072BB9053197713B64FA16CD58D03427B35E8772B124A9EEC8AAD06ED3DC75
```

看一眼清单（确认 look 的显示名已变为 `Tutorial Warm`）：

```powershell
Get-Content .\build\lut-tutorial-out\TutorialWarm.manifest.json -Encoding UTF8
```

关键字段应类似：

```json
{
  "name": "TutorialWarm",
  "count": 1,
  "bytes": 2180,
  "sha256": "48072bb9053197713b64fa16cd58d03427b35e8772b124a9eec8aad06ed3dc75",
  "looks": [
    {
      "id": "tutorial-warm",
      "name": "Tutorial Warm",
      "cube": "tutorial-warm.cube",
      "de00": 0.13, "oklab": 0.08, "skin": 0.13
    }
  ]
}
```

- `id`：文件名的 slug（`tutorial-warm`）；
- `name`：显示名，来自 `looks.json` 的 `nameEn`（否则就是文件名）；
- `cube`：这个 look 是由哪个源 `.cube` 转来的。

也可以直接用 PowerShell 看 ZIP 里有什么（不需要真解压）：

```powershell
Add-Type -AssemblyName System.IO.Compression.FileSystem
$z = [IO.Compression.ZipFile]::OpenRead((Resolve-Path .\build\lut-tutorial-out\TutorialWarm-sdcard.zip))
$z.Entries.FullName
$z.Dispose()
# LUT/TutorialWarm.bin
# README-SD.txt
```

---

## 4. 放到 SD 卡上

1. 把 SD 卡用读卡器插到电脑，记下盘符（下面假设是 **`E:`**，请换成你的实际盘符）。
2. 把 `build\lut-tutorial-out\TutorialWarm-sdcard.zip` **解压到 SD 卡根目录**：
   在资源管理器里右键 ZIP → 全部解压缩 → 目标选 `E:\`。解压后应得到：

   ```text
   E:\LUT\TutorialWarm.bin
   E:\README-SD.txt
   ```

   也可以不用 ZIP：手动建 `E:\LUT\`，把
   `build\lut-tutorial-out\LUT\TutorialWarm.bin` 复制进去。
3. 在 PowerShell 里核对（把 `E:` 换成你的卡）：

   ```powershell
   Test-Path E:\LUT\TutorialWarm.bin
   (Get-FileHash E:\LUT\TutorialWarm.bin -Algorithm SHA256).Hash
   ```

   第一行应为 `True`；第二行 hash 应与上面一致。

**注意：**

- 只放 `.bin` 到 `LUT\`。**不要**把 `.zplook` 或 `.manifest.json` 拷进 `LUT\`
  —— `.zplook` 也会被相机当成另一个包合并计数。
- 如果 `E:\LUT\` 里已有别的 LUT 包：相机合并 `LUT\` 和 `ZVC\` 下的所有包，
  **合计最多 64 个 look**。第一次练习建议先把旧包临时移走，只留 `TutorialWarm.bin`，
  避免超限或看错列表。
- 放完后在系统托盘“安全删除硬件”弹出 SD 卡，再插回相机。

---

## 5. 在相机上选出来

1. 把 SD 卡插回相机，开机（扩展菜单已按你的方式加载好）。
2. 按 `MENU` → 进 **第7大类** → **第3页 LUT**。
3. 点 **「刷新 SD 卡 LUT 包」**（刚拷进去的新文件需要刷新才会出现）。
4. 在 **「SD 卡 LUT 包」** 里选 `TutorialWarm`（或选「全部」）。
5. 在 **「自定义 LUT 风格」** 里选 **`Tutorial Warm`** ——
   这就是 `looks.json` 里 `nameEn` 指定的显示名，不是 `tutorial-warm`。
6. 回取景画面看效果；把同一项切回 **「关闭」** 就是原生色彩，方便前后对比。

实拍一张对比也可以。请记住：这是**离线模型近似**，不是索尼官方 LUT；
示例只是“略暖”的公式演示，不保证相机上与电脑预览逐像素相同。
（LUT 强度/对比/饱和等参数在第 3 页同一菜单里，先保持默认即可。）

---

## 6. 换成你自己的 `.cube`

### 6.1 用一键双击（推荐日常）

1. 把要转的 `.cube`（可以多个，≤64）放进仓库的 `lut_cubes\`（子文件夹也可以）。
   > 若 `lut_cubes\` 里没有 `.cube`，脚本会回退去找
   > `Downloads\lut-archive-64-luts\` 里的归档；所以请先把自己的文件放进去。
2. 双击仓库根目录的 **`一键转换LUT.cmd`**。
3. 等窗口出现 `[OK] 转换完成并已通过相机格式校验`。产物默认在
   `build\lut-converted\`；默认包名 `A7R3-lut-pack-<数量>`，想改名用命令行
   `--name MyLooks`。如果输出目录 `LUT\` 里有旧包，脚本会警告但不删除，注意
   相机合计 64 个 look 的限制。
4. 把 `-sdcard.zip` 解压到 SD 根（或把新的 `.bin` 覆盖到 `SD\LUT\`），
   回相机第 3 页点「刷新 SD 卡 LUT 包」。

> 不想自制时：`lut\` 里的 6 个 `.bin`（共 60 个 look）已经是转换好的成品，
> 直接复制到 `SD\LUT\` 即可，同样受「所有包合计最多 64 个 look」限制。

### 6.2 用命令行（可控制名字/参数）

```powershell
# 把自己的文件夹（里面是若干 .cube）转成一个包
python -u tools\convert_cube_luts.py "D:\my-luts" --name MyLooks

# 只转一个 .cube
python -u tools\convert_cube_luts.py "D:\my-luts\portra-like.cube" --name Portra

# 提高拟合轮数（更慢，可能更贴近目标 cube）；默认 3
python -u tools\convert_cube_luts.py "D:\my-luts" --name MyLooks --iters 5

# 想看完整参数
python -u tools\convert_cube_luts.py --help
```

- **包名**用 `--name`（≤31 UTF-8 字节）；**look 显示名**来自 `.cube` 的文件名，
  或用输入文件夹/其上级的 `looks.json` 的 `nameEn` 覆盖（格式见
  [LUT-AUTHORING.md](LUT-AUTHORING.md) §6）。
- **改了 `.cube` 或 `looks.json` 后要重新转换**，新的 `.bin` 才会包含新名字/效果。
- 同名包重新转换时，脚本会在全部校验成功后原子替换旧产物；失败不会破坏旧包。
- 每批最多 64 个 `.cube`；相机菜单最多 8 个包、合并所有包总共最多 64 个 look。
- 还没想好做什么 look？看 [LUT-AUTHORING.md](LUT-AUTHORING.md)：
  用 Resolve/Photoshop 导出，或用 30 行 Python 写一个 33³ 的 `.cube`。

---

## 7. 出错了怎么办（按顺序看）

| 终端/现象 | 原因与处理 |
|---|---|
| `python : 无法将“python”项识别为…` | 未装 Python 或没进 PATH。装 Python 3.8+；`.cmd` 会尝试 `py -3`。 |
| `[X] 缺少 numpy` | 在**同一个** Python 里运行 `python -m pip install numpy`。 |
| `[X] 没找到 .cube 文件夹` / `没有找到 .cube` | 路径不对，或文件不是 `.cube`；隐藏文件（`.` 开头）会被忽略。 |
| `[X] 发现 65 个 .cube ...` | 超过 64；删减或分批（但相机总 look 仍 ≤64）。 |
| 某个 cube 失败，终端有 `转换失败：…` | 打开 `build\lut-tutorial-out\convert.log`（或你的输出目录的 `convert.log`）看失败文件；修好/移走后重跑。旧成功产物不会坏。 |
| 红蓝互换 / 颜色离谱 | 你写的 `.cube` 行顺序错了：必须蓝最外层、红最内层；或素材是 S-Log/HLG 被当成 `std` 了。 |
| 相机第 3 页看不到 `TutorialWarm` | 文件是否在 `SD\LUT\TutorialWarm.bin`（不是 `.zplook`）；是否点了「刷新 SD 卡 LUT 包」；总 look 是否已满 64。 |
| 看到了包但里面没有 `Tutorial Warm` | 确认是选了 `TutorialWarm` 或「全部」；确认 `looks.json` 放在 `examples\lut-tutorial\`（或上级）且 `id` 是 `tutorial-warm`；重新转换后再覆盖 SD 文件。 |
| 调了 `looks.json` 但相机里没变化 | `looks.json` 只在**转换时**读；要重新转换，并把新 `.bin` 复制到 SD。 |
| 出现 `[!] 注意：… 还有其它 LUT 包` | 输出目录的 `LUT\` 里另有旧包。ZIP 只含本次包；到 SD 上请自行移走旧包或确认总数 ≤64。 |
| 想直接改 `.bin` | 不建议；`.bin` 有约定格式和两级 CRC32。请改 `.cube` 后重新转换。 |

完整的退出码与格式说明见 [LUT-CONVERSION.md](LUT-CONVERSION.md)；
自己做 `.cube` 的常见坑见 [LUT-AUTHORING.md](LUT-AUTHORING.md) §8。

---

## 8. 完整流程一页速查

```text
① 准备：
   仓库根打开 PowerShell；python --version ≥3.8；python -c "import numpy" 成功

② 输入：
   示例： examples\lut-tutorial\tutorial-warm.cube（自带）
   或自己： <我的文件夹>\*.cube（3D，LUT_3D_SIZE N，N³ 行，std/Rec.709）

③ 转换（示例命令）：
   python -u tools\convert_cube_luts.py examples\lut-tutorial --out build\lut-tutorial-out --name TutorialWarm --jobs 1
   → 等 [OK]
   → build\lut-tutorial-out\LUT\TutorialWarm.bin
     build\lut-tutorial-out\TutorialWarm-sdcard.zip

④ 上卡：
   解压 TutorialWarm-sdcard.zip 到 SD 卡根（E:\）
   → E:\LUT\TutorialWarm.bin
   （只放 .bin；.zplook 不放；总 look ≤64）

⑤ 相机：
   MENU → 第7大类 → 第3页 LUT → 刷新 SD 卡 LUT 包
   → SD 卡 LUT 包 选 TutorialWarm / 全部
   → 自定义 LUT 风格 选 “Tutorial Warm” → 与「关闭」对比
```

### 相关文件

- 转换器完整说明书：[LUT-CONVERSION.md](LUT-CONVERSION.md)
- 自己做 `.cube`：[LUT-AUTHORING.md](LUT-AUTHORING.md)
- 教程演示素材：`examples\lut-tutorial\`（`tutorial-warm.cube`、`looks.json`、`make_demo_cube.py`）
- 一键入口：[`一键转换LUT.cmd`](../一键转换LUT.cmd)（在仓库根目录）
- 随包现成的转换后 LUT：[`lut/README.md`](../lut/README.md)
