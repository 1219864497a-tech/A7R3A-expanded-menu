把要转换的 .cube 文件放到这个文件夹（子文件夹也可以）。
然后双击仓库根目录的 一键转换LUT.cmd。

需要：Python 3.8+ 和 numpy（python -m pip install numpy）。

输出在 build\lut-converted\：
  LUT\A7R3-lut-pack-<数量>.bin         ← 相机文件；把 .bin 复制到 SD 卡根目录的 LUT\
  A7R3-lut-pack-<数量>-sdcard.zip      ← 或直接解压这个 ZIP 到 SD 卡根目录
  A7R3-lut-pack-<数量>.manifest.json   ← 名称、SHA-256 与拟合误差指标
  convert.log                           ← 最近一次运行的完整日志

默认每包最多 64 个 look。相机合并所有 LUT 包后也最多显示 64 个 look。
默认自动并行转换（最多 8 路）；某次转换失败不会覆盖上一次成功的产物。
只在 LUT\ 里放 .bin；.zplook / .zpl 是中间/备用格式，不要放进 SD 卡。

完整说明书（参数、输出格式、退出码、故障排查）：docs\LUT-CONVERSION.md
