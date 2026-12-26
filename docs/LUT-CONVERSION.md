# 一键把 `.cube` 转成 A7R3A LUT 包

## 最简单的用法

1. 把 `.cube` 文件放进仓库的 `lut_cubes\` 文件夹（子文件夹也可以）。
2. 双击仓库根目录的 **`一键转换LUT.cmd`**。
3. 等转换结束，把 `build\lut-converted\` 里的
   `A7R3-lut-pack-<数量>-sdcard.zip` 解压到 SD 卡根目录。
4. 插卡，`MENU → 第7大类 → 第3页 LUT → 刷新 SD 卡 LUT 包`，
   选新出现的包，再选一个 look。

不需要手动设置路径。脚本如果没有收到参数，会依次找：

1. 仓库的 `lut_cubes\`
2. `Downloads\lut-archive-64-luts\cubes`

所以这台机器上的 64 个归档可以直接双击。也可以把任意 `.cube` 文件夹拖到
`一键转换LUT.cmd` 上，或命令行传入：

```powershell
python -u tools\convert_cube_luts.py "D:\某处\lut-archive-64-luts"
python -u tools\convert_cube_luts.py "D:\某处\my_luts" --name MyLooks
```

需要 Python 3.8+ 和 numpy；缺 numpy 时运行：

```powershell
python -m pip install numpy
```

## 输出在哪里

```text
build\lut-converted\
├─ A7R3-lut-pack-64-sdcard.zip    ← 解压到 SD 根目录
├─ LUT\A7R3-lut-pack-64.bin       ← 相机直接读取的文件（可单独复制到 SD\LUT\）
├─ A7R3-lut-pack-64.manifest.json ← 名称/误差指标
├─ A7R3-lut-pack-64.zplook        ← 中间格式，不要同时放 SD
└─ convert.log
```

默认包名是 `A7R3-lut-pack-<数量>`；可用 `--name MyLooks` 改。

## 相机数量限制

- 单个包最多 64 个 look；相机合并 `LUT\` 与 `ZVC\` 下所有 LUT 包后也最多显示 64 个。
- 所以新包有 64 个 look 时，卡里**只留这一个 LUT 包**（旧的 `.bin` / `.zplook` / `.zpl`
  先备份并移走）。
- 如果超过 64 个 `.cube`，脚本会拒绝，先删减或分批转换。

## 它怎么转

- `.cube`（必须是标准 33×33×33 或该转换器支持的标准 3D cube）先经 vendored
  `tools/vendor/lniaen_lut/cube_to_zplook.py` 的 OKLab 拟合：
  `33³ → 96点gamma + 相对矩阵 + 8系数 + 5×9×9网格`。
- 再把 `ZPLOOK01` 按 `local/modules/a7r3_lut.c` 的实际规则转成 `ZVLOOK01` `.bin`：
  gamma16→10-bit、逐条 CRC、整包 CRC。
- 最后逐条检查相机约束：名称、mask、矩阵/系数范围、gamma 单调、grid 7-bit 掩码。
- 默认 3 轮拟合，约 3–6 秒/个。`--iters 1` 更快但效果略差。
- 如果输入文件夹或父文件夹里有 `looks.json`，脚本会用它的 `nameEn` 作为菜单显示名；
  没有也没关系，会保留文件名。

## 可信度、许可

- 这是**模型近似转换，不是索尼官方 LUT**。vendor 的标定来自 A7R3 v3.10；A7R3A 的
  96点 stock gamma 与它一致，但没有做过 A7R3A 端到端颜色标定。颜色应接近电脑预览，
  不保证逐像素完全一致。先选一个与「关闭」对比。
- 第三方转换器及标定文件在 `tools/vendor/lniaen_lut/`，来源
  <https://github.com/lniaen/a7r3-ram-extension-menu>，**GPL-3.0**（保留其 LICENSE）。
  项目的一键包装脚本 `tools/convert_cube_luts.py` 通过单独进程调用它。
- `.cube` 素材的许可由素材作者决定。本仓库转换出的文件不包含 `.cube` 原始数据；
  如果素材有额外限制（例如本归档的 MITNC-1.0 “NO CLAUDE”），请仅本地自用，
  不要把转换结果提交到仓库或公开再分发。

## 旧的手工流程（已不需要）

之前生成 64 个预设用的是 `build\lut-convert-ref\cube_to_zplook.py`、`build\lut-archive-64\`
等临时文件；现在统一使用本页的一键脚本，可重复运行。
