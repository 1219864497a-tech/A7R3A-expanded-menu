# LUT 转换脚本说明书（`.cube` → A7R3A / A7R3 相机 LUT 包）

本文说明仓库里的**一键 LUT 转换器**：怎么用、产物是什么、内部怎么转、出错怎么办，
以及维护时要和哪些代码保持一致。

| 项目 | 位置 |
|---|---|
| 转换脚本（本项目包装层） | `tools/convert_cube_luts.py` |
| Windows 双击入口 | `一键转换LUT.cmd` |
| 第三方拟合器（GPL-3.0，子进程调用） | `tools/vendor/lniaen_lut/cube_to_zplook.py` |
| 上游说明 / 哈希 | `tools/vendor/lniaen_lut/README.md` |
| 相机端读取与校验逻辑（以此为准） | `local/modules/a7r3_lut.c` |
| 机内使用、随包预设 | [LUT-GUIDE.md](LUT-GUIDE.md)、[LUT-PACKS.md](LUT-PACKS.md) |
| 自己做 `.cube`（软件导出 / Python 模板 / 改已有 cube） | [LUT-AUTHORING.md](LUT-AUTHORING.md) |
| 跟着做一遍的实操教程（自带示例素材） | [LUT-CONVERT-TUTORIAL.md](LUT-CONVERT-TUTORIAL.md) |

> 一句话：把 3D `.cube` 经上游 OKLab 拟合，再由本脚本转成相机认识的
> `ZVLOOK01` `.bin`；默认输出可直接解压到 SD 卡根目录的 ZIP。

---

## 1. 快速开始

1. 把要转换的 `.cube` 文件放进仓库的 `lut_cubes\`（子文件夹也可以）。
2. 双击仓库根目录的 **`一键转换LUT.cmd`**。
3. 等到窗口出现 `[OK] 转换完成并已通过相机格式校验`。
4. 把 `build\lut-converted\` 里的
   `A7R3-lut-pack-<数量>-sdcard.zip` 解压到 **SD 卡根目录**。
   也可以只把 `build\lut-converted\LUT\<名字>.bin` 复制到 `SD\LUT\`。
5. 插卡开机，进入 `MENU → 第7大类 → 第3页 LUT → 刷新 SD 卡 LUT 包`，
   选新出现的包，再在「自定义 LUT 风格」里选一个 look。

不需要手动设置路径。不带参数运行时，脚本依次查找：

1. 仓库的 `lut_cubes\`（只要有任意 `.cube` 就用它）
2. `Downloads\lut-archive-64-luts\cubes`
3. `Downloads\lut-archive-64-luts`

也可以把任意 `.cube` 文件/文件夹拖到 `一键转换LUT.cmd` 上，或在命令行传入：

```powershell
python -u tools\convert_cube_luts.py "D:\某处\my_luts"
python -u tools\convert_cube_luts.py "D:\某处\my_luts" --name MyLooks
python -u tools\convert_cube_luts.py "D:\某处\one.cube" --out D:\out --iters 1
python -u tools\convert_cube_luts.py --help
```

> 一次只拖 **一个** 文件或文件夹；多个素材请放进同一个文件夹。
> 拖入多个路径会被 argparse 当成多余参数而报错（退出码 2）。

### 运行环境

- Windows 10/11 的 `一键转换LUT.cmd` 需要 `cmd.exe`；脚本本身是普通 Python 程序，
  也可以直接在 macOS / Linux 上调用（`.cmd` 只负责 Windows 双击体验）。
- **Python 3.8 或更新**（本机验证环境为 Python 3.14.3）。
- **numpy**（本机验证版本 2.4.6）。缺 numpy 时运行：

  ```powershell
  python -m pip install numpy
  ```

  `py -3` 与 `python` 可能指向不同解释器；`.cmd` 会先验证版本再选用，装 numpy 时
  请确认装到了同一个 Python 里。`一键转换LUT.cmd` 会避开 Microsoft Store 的
  `python` 占位快捷方式，改用 `py -3`（如果可用）。

---

## 2. 输入要求

| 项目 | 说明 |
|---|---|
| 扩展名 | `.cube`（大小写不敏感）。 |
| 扫描范围 | 递归子文件夹。**以 `.` 开头的隐藏文件会被忽略**（与上游扫描规则一致）。 |
| 数量 | 一次 1–64 个；超过 64 个在调用拟合器之前就拒绝（退出码 3）。 |
| 内容 | 标准 3D `.cube`：有 `LUT_3D_SIZE N`，`N ≥ 2`，并且恰有 `N³` 行 RGB 三元组。常见 `33×33×33`（本仓库实测的 64 个归档素材都是 33³）。 |
| 不支持 | 1D LUT（`LUT_1D_SIZE`）、缺少 `LUT_3D_SIZE`、行数不符、非数字内容。 |
| 取值范围 | 拟合器按 **0–1** 输入域工作；`DOMAIN_MIN` / `DOMAIN_MAX` 行不会被读取换算，超出 0–1 的输入会被裁剪。非 0–1 域的 `.cube` 请先标准化。 |
| 列顺序 | 按标准 `.cube` 的 R→G→B 文本格式解析（`#` 之后视为注释，`TITLE` 等字母开头的行忽略）。 |
| 输入色彩空间 | 包装脚本固定 `--source std`，即把所有 `.cube` 当作 **sRGB / Rec.709** 处理。子目录名 `slog3/`、文件名里的 S-Log 关键字**不会**触发自动识别；S-Log/HLG 素材请勿直接用本一键脚本转换。 |
| `looks.json` | 可选。放在输入文件夹（或它的上一级）里，用 `id` → `nameEn`（或 `name`）覆盖菜单显示名；只改名字，不改数学结果。格式见 §4。 |
| 文件许可 | 由素材作者决定。带有限制（例如本归档的 MITNC-1.0）的素材，转换结果建议仅本地自用，不要提交仓库或公开再分发。 |

**排序**：脚本和上游都按「相对输入目录的路径（`/` 分隔）转小写」排序。菜单里
look 的顺序、重复文件名的 `-2` 后缀、manifest 的 `looks` 顺序都以此为准。

**同名文件**：不同子目录里可以有同名 `.cube`；上游会自动给 ID 加后缀
（`same`、`same-2`、`same-3`…），显示名保持文件名。详见 §4。

---

## 3. 命令行参数

```
python -u tools\convert_cube_luts.py [input] [选项]
```

| 参数 | 默认 | 说明 |
|---|---|---|
| `input` | 自动查找 | `.cube` 文件，或包含 `.cube` 的文件夹（递归）。省略时按 §1 的顺序找。 |
| `--out DIR` | `build\lut-converted` | 输出目录（相对路径相对**当前工作目录**；双击 `.cmd` 时工作目录已切到仓库根）。 |
| `--name NAME` | `A7R3-lut-pack-<数量>` | 输出包名（同时是 `.bin` 文件名、manifest 的 `name`）。末尾的 `.bin` 会自动去掉。 |
| `--iters N` | `3` | 上游 OKLab 交替拟合轮数，必须 ≥ 1。越大越慢；`1` 更快但精度略低（上游说明）。 |
| `--jobs N` | `0` = 自动 | 并行转换的进程数。`0` → `min(8, 逻辑 CPU 数, cube 数)`；`1` → 旧版单进程批量；`N>1` → 每个 cube 一个独立进程（会被限制到 cube 数以内）。 |
| `--source std` | `std` | cube 输入空间。**只有 `std` 一个可选值**；其他值被 argparse 拒绝（退出码 2）。 |
| `--abs-matrix` | 关 | 使用绝对矩阵。默认是相机推荐的相对矩阵（`flags` bit1 = 2，manifest `matrix_relative: true`）。 |
| `-h` / `--help` | — | 打印帮助（含默认输出目录的绝对路径）。 |

`--name` 规则（与相机菜单/Windows 文件名限制对应）：

- 不能包含 `/ \ : * ? " < > |` 或控制字符；
- 不能以空格结尾、不能以 `.` 结尾，不能是 `CON`、`PRN`、`AUX`、`NUL`、`COM1`–`COM9`、`LPT1`–`LPT9`；
- **UTF-8 编码后最多 31 字节**（相机菜单包名上限；中文约 10 个字、英文 31 个字符）；
- 不合法会在转换前报错（退出码 2），不会先跑完几分钟再失败。

示例：

```powershell
# 64 个归档素材、默认输出、默认自动并行
python -u tools\convert_cube_luts.py

# 指定输出名与目录
python -u tools\convert_cube_luts.py "D:\luts\fuji pack" --name FujiLooks --out "D:\lut-out"

# 只跑一个 cube，调整拟合轮数
python -u tools\convert_cube_luts.py "D:\luts\portra.cube" --iters 5 --name Portra

# 关闭并行（排查问题 / 内存紧张时）
python -u tools\convert_cube_luts.py "D:\luts\fuji pack" --jobs 1
```

---

## 4. 命名规则

每个 look 有 **ID** 和 **显示名** 两种名字：

| 名字 | 上限 | 来源 |
|---|---|---|
| ID（32 字节字段） | 31 字节，NUL 结尾 | `.cube` 的文件名（去扩展名）小写 → 非 `a-z0-9` 连续段换成 `-` → 去首尾 `-` → 截到 27 字符。没有可用字符时用 `cube-<两位序号>`。撞名时把基名截到 26 字符再加 `-<n>`（n 从 2 起）。 |
| 显示名（64 字节字段） | 63 字节，NUL 结尾 | 文件名（去扩展名），保留原大小写与中文；`looks.json` 可覆盖。超长按 UTF-8 字符边界截断。 |

例：`!!.cube` → ID `cube-01`、显示名 `!!`；`sub1/same.cube` 与
`sub2/SAME.cube` → ID `same` / `same-2`，显示名 `same` / `SAME`。

### `looks.json`

放在输入文件夹（目录输入时为 `input` 或它的父目录；单文件输入时为文件所在目录或父目录），UTF-8（可带 BOM）：

```json
{
  "looks": [
    { "id": "airy-cream", "nameEn": "Cream Highlight" },
    { "id": "same-2", "nameEn": "Second Same" }
  ]
}
```

- 只使用 `id`、`nameEn`（没有 `nameEn` 时用 `name`）。其他字段忽略。
- 找不到 `looks.json`、JSON 解析失败或某条 `id` 不匹配：静默跳过，保留默认显示名。
- 脚本只改 ZPLOOK 的显示名（会把该条与整包 CRC 重算），**不改**拟合数据。

### 并行时的 ID 一致性

`--jobs > 1` 时每个 cube 单独起一个上游进程，上游内部的撞名表是空的；
所以包装层用 `_vendor_look_identity()` **复刻**上游 `make_look_id_and_name()`
的全局编号规则（按上面的排序依次分配），并通过 `--id` / `--name` 显式传入。
`--jobs 1` 则交给上游自己命名。两条路径的产出已用单元测试和 64 个真实素材
验证为逐字节一致。**升级 vendor 时必须重跑该测试**（见 §12）。

---

## 5. 输出文件

默认输出目录 `build\lut-converted\`：

```text
build\lut-converted\
├─ LUT\
│  └─ A7R3-lut-pack-64.bin          ← 相机读取的 ZVLOOK01；复制到 SD\LUT\
├─ A7R3-lut-pack-64-sdcard.zip      ← 解压到 SD 根目录（只含本包 + 说明）
├─ README-SD.txt                    ← 与 ZIP 内相同的使用说明
├─ A7R3-lut-pack-64.manifest.json   ← 机器可读清单（名称/哈希/误差指标）
├─ A7R3-lut-pack-64.zplook          ← 中间格式 ZPLOOK01（已打显示名补丁）；不要放 SD
└─ convert.log                      ← 最近一次运行的完整日志
```

- **ZIP 内容**固定为 `LUT/<name>.bin` 与 `README-SD.txt` 两项，不含 `.zplook`、
  不含 manifest、不含其它旧包。
- 只有 `LUT\<name>.bin` 需要给相机。`.zplook` 留着方便调试或重新后处理，但
  **相机也会把 `LUT\` / `ZVC\` 里的 `.zplook`、`.zpl` 当 LUT 包合并计数**，
  所以不要把中间文件拷进卡里。
- 输出目录的 `LUT\` 里如果还有别的包名（之前用不同 `--name` 转过），脚本会
  打印 `[!] 注意：... 还有其它 LUT 包`，但**不会删除**；ZIP 始终只有本次的包。
  相机合并所有包最多 64 个 look，请自行移走旧包。
- `.lut-staging-<pid>-<时间>` 是运行期间的隐藏暂存目录，成功或失败都会清理；
  只有进程被强杀时才可能残留，确认没有转换在跑后可手动删除。
- `convert.log` 每次运行都会重写：单进程模式是上游原始日志；并行模式是按
  输入顺序排列的若干段，每段首行 `===== [NN/总数] 相对路径 =====`。
  控制台则按实际完成先后打印完成计数、相对路径、dE00 与耗时，例如
  `[ 1/ 4] airy-cream.cube  dE00=0.25  (1.0s)`。

### 写盘顺序与失败保护

所有产物先在输出目录内的 `.lut-staging-*` 里生成：原始 ZPLOOK → 改显示名 →
转码并校验 → manifest → README → ZIP。**全部成功后才用同卷 `os.replace()` 逐个
替换正式文件。** 因此：

- 某个 cube 转换失败、校验失败或写盘前异常：上一次成功的 `.bin`/ZIP/manifest
  等**保持原样**，只有 `convert.log` 更新成本次失败日志；
- 退出码非 0 时不要拿旧包当新包用；看 `convert.log` 定位；
- 最后的替换阶段是几个文件的逐个原子替换，不是文件系统级事务（极端断电可能
  留下新旧混合，重跑一次即可恢复）。
- 同名 `--name` 才会覆盖旧产物；换名字会得到新文件并保留旧包（脚本只警告）。

### `manifest.json` 字段

| 字段 | 说明 |
|---|---|
| `generator` | 固定 `tools/convert_cube_luts.py` |
| `generator_version` | 当前为 `2`（v1 没有该字段与 `cube` 字段） |
| `source_dir` | 解析后的绝对输入路径（目录或单个 `.cube` 文件） |
| `converter` | 上游转换器来源说明 |
| `source` | 固定 `"std"` |
| `iters` | 本次拟合轮数 |
| `matrix_relative` | 是否相对矩阵（默认 `true`；`--abs-matrix` 时 `false`） |
| `name` / `count` / `bytes` | 包名 / 实际 look 数 / `.bin` 字节数 |
| `sha256` | `.bin` 的 SHA-256（小写十六进制） |
| `looks[]` | 按菜单顺序排列：`id`、`name`、`cube`（相对输入目录的源文件路径）、以及可选误差指标 |
| `looks[].de00` / `oklab` / `skin` | 上游拟合器自报的平均 ΔE00 / 平均 OKLab 色差 / 肤色样本平均 ΔE00；**只表示对 cube 目标的拟合误差，不是相机实测色差**。个别日志无法解析时字段会缺省。 |

> 除新增字段外，manifest 与 v1 的产物信息保持一致；同一输入、`--iters`、矩阵模式
> 下，`--jobs` 取任何值生成的 `.bin`、`.zplook`、manifest 都逐字节相同。

---

## 6. 它怎么转（维护者向）

### 6.1 流程总览

```text
.cube ──上游 cube_to_zplook.py（子进程，OKLab 拟合）──► ZPLOOK01
      ──本脚本改显示名 / 重算 CRC────────────────────► ZPLOOK01（中间件）
      ──本脚本逐条 zpl_entry_to_zvl 转码────────────► ZVLOOK01 .bin
      ──逐条校验（与 camera 内核 parse_and_validate_bundle 对齐）
      ──manifest / README / ZIP → 原子替换正式文件
```

1. **发现输入**：`_discover_cubes()` 与上游 `collect_cubes_in_dir()` 同规则
   （忽略 `.` 开头的文件、扩展名大小写不敏感、相对路径小写排序）。
2. **OKLab 拟合（vendor）**：上游把 `.cube` 对它的采样点求值，交替拟合出
   96 点 gamma 曲线、3×3 矩阵（相对或绝对）、8 个系数、5×9×9 的 3D 修正网格，
   并打印每条的误差指标。它使用 `a7r3_hw_cal.json`（A7R3 v3.10 硬件标定）。
   `--jobs > 1` 时每个 cube 单独跑一次 vendor（`--cube/--id/--name/--out`），
   再按排序拼回一个 ZPLOOK01；`--jobs 1` 是 vendor 自己的 `--dir` 批量。
3. **显示名补丁**：按 `looks.json` 改 ZPLOOK 条目名称，重算条目 CRC 与整包
   CRC32（`_patch_display_names`）。
4. **转码**：`_transcode_entry()` 逐条镜像
   `local/modules/a7r3_lut.c::zpl_entry_to_zvl()`：
   - id(32) + name(64) 原样复制；`mask`、`grid_enabled = (mask & 8) ? 1 : 0`、
     相对矩阵标志写入 byte 110；
   - 矩阵 9×int16、系数 8×int16、网格 405×uint32 原样搬移；
   - gamma 96 个 uint32 从 16 位值右移量化到 10 位：
     `min(1023, (y16 + 32) >> 6)`，并做单调不减钳制（`max(prev, …)`）；
   - 写条目 CRC32（前 2152 字节）和整包 CRC32。
5. **打包**：生成 manifest、`README-SD.txt`、ZIP；通过后才替换正式文件。

### 6.2 容器格式速查

所有整数为小端；CRC32 为 IEEE（`zlib.crc32`）。

**ZPLOOK01（vendor 中间格式；SD 也能认，但本脚本只把它留作中间件）**

| 位置 | 大小 | 内容 |
|---|---|---|
| 0 | 8 | `ZPLOOK01` |
| 8 | 4 × 4 | version=1，count，stride=2604，保留 0 |
| 24 | count × 2604 | 条目（每条最后 4 字节是 CRC32） |
| 末尾 | 4 | 整包 CRC32（覆盖前面全部） |

条目内：id 32 @0、显示名 64 @32、保留 16、`mask` u32 @112、`flags` u32 @116、
矩阵 9×i16 @120、保留 18、系数 8×i16 @156、保留 20、网格 405×u32 @192、
保留 384、gamma 96×u32 @2196、保留 20、条目 CRC32 @2600。

**ZVLOOK01（相机 `.bin`；`_validate_zvl` 检查的格式）**

| 位置 | 大小 | 内容 |
|---|---|---|
| 0 | 8 | `ZVLOOK01` |
| 8 | 4 × 3 | version=1，count，stride=2156 |
| 20 | count × 2156 | 条目（每条最后 4 字节是 CRC32） |
| 末尾 | 4 | 整包 CRC32 |

条目内：id 32 @0、显示名 64 @32、`mask` u32 @96、`grid_enabled` u32 @100、
byte110=相对矩阵标志（0 或 2）、byte111=0、矩阵 9×i16 @112、系数 8×i16 @132、
gamma 96×u32 @148、网格 405×u32 @532、byte130/131 保留 0、条目 CRC32 @2152。

### 6.3 校验规则（与相机内核对齐）

转换完成后、写正式文件之前，`_validate_zvl()` 逐条检查；规则对应
`local/modules/a7r3_lut.c::parse_and_validate_bundle()` 与转码函数：

- 魔数、version=1、stride=2156、`1 ≤ count ≤ 64`、总长度
  `20 + count×2156 + 4`、整包 CRC32；每条 CRC32 正确。
- 名称：非空、合法 UTF-8、无控制字符（含 0x7F），NUL 之后全为 0；
  ID 字段 32 字节、显示名字段 64 字节。
- `mask ≠ 0`；`grid_enabled ∈ {0,1}`；byte110 ≤ 2；byte111、byte130、byte131 = 0。
- 矩阵 9 个 int16 ∈ [-4096, 4096]；系数 8 个 int16：前 4 个 ∈ [-256, 255]，
  后 4 个 ∈ [0, 255]。
- gamma 96 个 uint32 ≤ 1023 且单调不减；网格 405 个 uint32 只允许
  `0x007F7F7F` 的位；`grid_enabled == 0` 时网格必须全 0。
- 另外在 ZPLOOK 阶段先检查：版本/stride/count、长度、整包与逐条 CRC、
  UTF-8 名称、`mask ∈ 1..15`、`flags` 只能是 0 或 2；并确认条目数等于发现的
  cube 数（防止上游静默少产出）。

相机内核是最终裁判；这里的校验是为了「不合法的包不落盘」。

---

## 7. 性能与并行（本次优化重点）

### 7.1 实测数据（本机：Windows，32 逻辑处理器，Python 3.14.3，numpy 2.4.6）

| 模式 | 4 个真实 `.cube` | 64 个归档 `.cube` |
|---|---|---|
| 优化前 vendor 批量（默认 BLAS 线程） | 10.2 s | 未单独计时（按 4 个推算约 2.5 s/个） |
| 优化后单进程 `--jobs 1`（BLAS 单线程） | 6.3 s | **118.6 s** |
| 优化后默认自动 `--jobs 0` | **3.2 s**（4 路） | **21.7 s**（8 路） |

- 64 个的产物 `.bin` SHA-256 为
  `c3c4fe9c3cb42b1cf90e62f683e17b3fc04860838e7b55c9b1933ac2fa61ab42`，
  与优化前生成并已人工确认可用的包 **完全一致**；`--jobs 1` 与默认自动也一致。
- 耗时是墙钟时间，包含 Python 启动与后处理；机器负载、CPU 配额、磁盘缓存
  不同，数字会有差异。这里只给量级，不构成性能保证。

### 7.2 为什么快了

1. **BLAS 线程默认设为 1**：拟合是 tiny numpy 运算，OpenBLAS 默认的多线程
   调度比计算还贵。脚本给子进程设置（仅在外部未设置时）：
   `OPENBLAS_NUM_THREADS=1`、`OMP_NUM_THREADS=1`、`MKL_NUM_THREADS=1`。
   仅这一项就让 4 个 cube 的批量从 10.2 s 降到 6.0 s。
2. **按 cube 并行**：每个 cube 的拟合互相独立。默认 `--jobs 0` 自动取
   `min(8, CPU 数, cube 数)`，每个 cube 一个独立子进程，再按输入顺序合并。
   8 路下 64 个从 118.6 s 降到 21.7 s（约 5.5×）。
   每个 worker 的峰值工作集在实测中约 70–80 MB（Python + numpy）；
   8 路合计约 0.6 GB，普通电脑可承受。内存很紧时用 `--jobs 1` 或 `--jobs 2`。
3. **输出完全确定**：并行不改变任何字节（见 §4、§7.1 和单元测试）。

> 外部若已设置 `OPENBLAS_NUM_THREADS` 等环境变量，脚本会尊重它、不覆盖；
> 此时并行度请自己留意，避免线程数 × 进程数过度订阅。

### 7.3 什么时候用 `--jobs 1`

- 排查颜色/日志问题：单进程时 `convert.log` 就是上游原始日志，进度逐条实时。
- 机器内存很小、或 CPU 已经被别的任务占满。
- 想最大程度贴近旧版行为。注意 `--jobs 1` 仍然使用 BLAS 单线程默认值
  （省时间且结果相同）；若想恢复旧线程行为，可自己设置
  `OPENBLAS_NUM_THREADS`（例如 24）。

---

## 8. 退出码

| 码 | 含义 | 典型场景 |
|---|---|---|
| 0 | 成功，已通过校验并写出产物 | — |
| 2 | 参数 / 环境 / 输入路径错误 | 找不到 `.cube`、目录为空、`--iters 0`、`--jobs -1`、包名非法、缺少 vendor 文件或 numpy；argparse 自身报错也是 2 |
| 3 | 输入 cube 超过 64 个 | 需要删减或分批 |
| 4 | 上游转换失败 / 没有产出 | `.cube` 内容坏、某个 worker 退出非 0、输出条目数不符；看 `convert.log`（并行时每段首行是文件名） |
| 5 | 转码/相机格式校验失败 | 上游输出 CRC/名称/mask 等不合规（一般意味着 vendor 版本或文件损坏） |
| 6 | 输出目录 / 写盘失败 | 无权限、磁盘满、`--out` 指向不可写位置 |

`一键转换LUT.cmd` 会把 Python 的退出码原样返回；非 0 时窗口标题区标红并显示
`Stopped or failed. Exit code N`，随后 `pause` 让你看到报错。

---

## 9. 常见问题排查

| 现象 | 处理 |
|---|---|
| 双击没反应/一闪而过 | 从终端运行 `一键转换LUT.cmd` 或 `python -u tools\convert_cube_luts.py --help` 看报错；确认装的是真正的 Python 3.8+，不是 Microsoft Store 的占位 `python`。 |
| `[X] 缺少 numpy` | 在同一个 Python 里 `python -m pip install numpy`（或 `py -3 -m pip install numpy`）。 |
| `[X] 没找到 .cube 文件夹` | 把 `.cube` 放进 `lut_cubes\`，或把文件夹路径作为参数传入；确认不是隐藏文件（`.` 开头会被忽略）。 |
| `发现 65 个 .cube ... 最多显示 64 个 look` | 删减到 64 以内，或分成两个文件夹分次转换（但不能同时装进卡里超过总数）。 |
| 某个 cube 失败 | 打开 `convert.log`；并行日志每段首行 `===== [NN/N] 相对路径 =====`，失败项会在终端尾部列出。修正或移走坏 cube 再跑，旧的成功产物不会被破坏。 |
| 相机里没有新包 | 确认文件在 `SD\LUT\<name>.bin`（不是 `.zplook`），安全弹出重插卡，重新进 `MENU → 第7大类 → 第3页 → 刷新 SD 卡 LUT 包`。相机合并 `LUT\` 与 `ZVC\` 全部包，**合计最多 64 个 look**；先移走其它包再刷新。 |
| 相机里 look 顺序/名字不对 | 顺序按相对路径小写排序；名字来自文件名或 `looks.json` 的 `nameEn`；检查 `manifest.json` 的 `looks` 是否和预期一致。 |
| 出现 `[!] 注意：... 还有其它 LUT 包` | 输出目录的 `LUT\` 里另有旧包。ZIP 只含本次包；请移走旧包或换干净的 `--out`。 |
| 颜色和电脑预览有偏差 | 先看 §10。这是模型近似，不是逐像素保证；可试 `--iters 5`，并确认 cube 是 3D、0–1 域、`std` 空间。 |
| 转换报 `Permission denied` 指向 `.lut-staging-*` | 确认 `--out` 可写、没有被杀毒/同步软件占用；这是运行期暂存目录，脚本会自动删。极少数安全软件会拦截新目录，换一个普通输出目录试试。 |
| 残留 `.lut-staging-*` | 进程被强杀才会发生；确认没有转换在跑后直接删除该目录即可，不影响正式产物。 |

---

## 10. 已知限制与准确性

- **这是模型近似，不是索尼官方 LUT。** 上游标定来自 **A7R3 v3.10**；A7R3A 的
  96 点 stock gamma 与它一致，但**没有做过 A7R3A 端到端颜色标定/色差测量**。
  机内效果应与原 `.cube` 接近，不保证与电脑预览逐像素相同；请上机与「关闭」
  对比确认。manifest 里的 `de00/oklab/skin` 是拟合器对目标的误差，不是相机实测。
- 只接受 `--source std`，不自动识别 S-Log/HLG；`.cube` 必须按 0–1 域、标准 3D
  格式提供，1D LUT 不支持。
- 单包最多 64 个 look；相机合并 `LUT\` 与 `ZVC\` 下所有 `.bin/.zplook/.zpl`
  **合计**最多 64 个，菜单最多 8 个包（见 `lut/README.md`、内核常量）。
  本脚本只保证本次单包 ≤64，**不会检查 SD 卡上已有多少**。
- 脚本不做除显示名之外的任何 creative 调整；`--abs-matrix` 仅供实验/对照。
- 输出目录内其它旧包只警告、不删除。
- 转换只读 `.cube` 并写本机输出目录，不与相机/USB 通信，不写相机 Flash。
- ZIP 里只有本包的 `.bin` 与说明；不打包 manifest（需要看指标请读输出目录里的
  `*.manifest.json`）。

---

## 11. 本次脚本优化摘要（v1 → v2）

相对首次提交的 `tools/convert_cube_luts.py`（v1，397 行）：

| 优化 | 效果 |
|---|---|
| `--jobs` 并行（默认自动，上限 8）+ BLAS 单线程子进程环境 | 64 个真实 cube：118.6 s（单进程）→ **21.7 s**（8 路），**产物逐字节不变**；单进程自身也从约 10.2 s 降到 6.0 s（4 个 cube 样本） |
| 修复小数量时 manifest 指标丢失 | vendor 进度行对个位数数量打印 `[ 1/ 5]`（斜杠后有空格）；旧正则不匹配，`<10` 个 cube 时 `de00/oklab/skin` 全部缺失。现正则容忍两侧空格；单文件 `--cube` 模式与并行 worker 只打印摘要行，也一并解析 |
| 输入发现与上游对齐 | 忽略 `.` 开头隐藏文件、扩展名大小写不敏感、相对路径小写排序；避免「数了 N 个但上游只转 N-1 个」的错位 |
| 数量与格式校验加严 | 转码后/转码前都核对条目数 == 输入数；`--iters ≥ 1`、`--jobs ≥ 0`；`--name` 拒绝控制字符、首尾空格/结尾点、Windows 保留名、超 31 字节（均在任何转换前检查，退出码 2） |
| 暂存 + 原子替换 | 所有产物在 `.lut-staging-*` 生成并校验通过后才替换正式文件；失败运行不再可能留下半成品或覆盖上次的好包；失败时 `convert.log` 仍会更新；暂存目录必定清理 |
| 更清晰的并行日志/失败信息 | 并行日志按输入顺序分段并带文件名头；终端实时打印完成进度 + dE00；失败时输出前 3 个失败 cube 的日志尾部（其余指向日志） |
| manifest 增补 | `generator_version: 2`、每条 `cube`（相对源路径）；`count`/`bytes`/`sha256` 均来自实际校验后的产物 |
| 杂项 | CRC 用 `memoryview` 避免整包复制；日志用列表 join 替代 `+=`；`一键转换LUT.cmd` 先验证 Python ≥3.8（避开 Store 占位）、用 `pushd` 支持 UNC 路径、CRLF 行尾 |

没有改变的约定：默认输出目录与文件名、ZIP 内两项、默认 `--iters 3`、
`--source std`、相对矩阵默认、`looks.json` 行为（仍静默忽略坏文件）、退出码
0/2/3/4/5 的含义（新增 6 用于写盘失败）、64 个归档素材的 `.bin` SHA-256。

---

## 12. 测试与维护

### 12.1 跑测试

```powershell
# 只跑转换器测试（7 个，含真实 vendor 端到端、并行/串行逐字节对比、
# 同名 -2 编号、中文文件名、looks.json 名称、单文件输入、--abs-matrix、
# 失败保留旧产物、非法参数）
python -B -m unittest tests.test_convert_cube_luts -v

# 全量
python -B -m unittest discover -s tests -p "test_*.py" -q
```

测试会在 `build\agent-lut-convert\test-tmp\` 下创建临时素材并自动清理。

### 12.2 必须保持同步的地方

| 包装层 | 必须与谁一致 |
|---|---|
| `_transcode_entry()` | `local/modules/a7r3_lut.c::zpl_entry_to_zvl()`（字段偏移、gamma 量化 `(y16+32)>>6` 与钳制、CRC 覆盖范围） |
| `_validate_zvl()` | `local/modules/a7r3_lut.c::parse_and_validate_bundle()`（范围/单调/保留位/长度/CRC） |
| `ZPL_*` / `ZVL_*` 常量 | 上游 `cube_to_zplook.py` 的 `ZPL_HEADER/ZPL_ENTRY`；内核 `BUNDLE_HEADER/BUNDLE_ENTRY` |
| `_vendor_look_identity()` | 上游 `make_look_id_and_name()`（slug 清洗、27/26 字符截断、`-2` 起后缀） |
| `_parse_metrics()` / `_parse_single_metrics()` | 上游两张日志行格式（见下） |
| `_discover_cubes()` | 上游 `collect_cubes_in_dir()`（隐藏文件、扩展名、排序） |

上游日志行格式（2026-12-23 版）：

```text
  [ 1/64] airy-cream.cube                  [std  ] -> dE00=0.25 OKLab=0.14 skin=0.15   # 批量进度行
  - airy-cream | Cream Highlight | flags=0x002 | dE00=0.25 (p95=0.90, skin=0.15, gray=0.19) | OKLab=0.14 sat=1   # 摘要行（单 cube 只有这种）
```

### 12.3 升级 vendor 时的回归清单

1. 换入新 `cube_to_zplook.py` / `a7r3_hw_cal.json`，更新
   `tools/vendor/lniaen_lut/README.md` 里的来源与 SHA-256；保留 GPL-3.0 LICENSE。
2. 跑 `tests.test_convert_cube_luts`：并行/串行必须仍逐字节一致（会同时检验
   ID 规则、日志正则、单条 ZPL 的合并）。
3. 用同一份真实归档跑 `--jobs 1` 与默认自动各一次，对比 `.bin` SHA-256 与
   已知良好值（当前 64 个归档：`c3c4fe9c…61ab42`，138008 字节）。
   只有 hash 一致才能认「只换拟合器不改格式」。
4. 若上游改了 ZPLOOK 布局/字段范围，还要对照 `local/modules/a7r3_lut.c` 更新
   `_transcode_entry` / `_validate_zvl`，并在相机上实测选包、选 look、开关对照。

当前 vendor 固定信息（来自 `tools/vendor/lniaen_lut/README.md`）：

- `cube_to_zplook.py` SHA-256
  `efa53365867f947e5cc1f960c7205de0ce489879181cba09b39af5d6ac807658`
- `a7r3_hw_cal.json` SHA-256
  `029f257519b2430ec30ac501d2b61bc52ac2bf1ec9b6de146204c77ccc10253d`
- 来源：<https://github.com/lniaen/a7r3-ram-extension-menu>

---

## 13. 许可

- `tools/convert_cube_luts.py`、`一键转换LUT.cmd` 与本说明属于本项目自有代码/文档
  （以仓库根 `LICENSE.md` 为准；脚本文件头注明包装层为项目代码）。
- `tools/vendor/lniaen_lut/` 下的转换器与标定文件来自
  [lniaen/a7r3-ram-extension-menu](https://github.com/lniaen/a7r3-ram-extension-menu)，
  **GPL-3.0**，原样保留其 `LICENSE`。包装脚本只通过独立子进程调用它，
  不复制其代码进 `.so`。详见 `tools/vendor/lniaen_lut/README.md`。
- `.cube` 素材的许可由素材作者决定；转换产物是否可再分发取决于素材许可。
  带有限制的素材（如本归档的 MITNC-1.0）请只做本地私人使用，不要提交仓库。

---

## 14. 旧的手工流程（已不需要）

最初生成 64 个预设用过 `build\lut-convert-ref\cube_to_zplook.py`、
`build\lut-archive-64\` 等临时文件；现在统一使用本页的一键脚本，可重复运行。
旧的 `build\lut-converted\` 产物与新脚本同输入同参数下完全一致，可以直接用新
脚本重新生成。
