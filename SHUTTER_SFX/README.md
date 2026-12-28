# 自定义快门音源（34 个 WAV）

来源：`D:\default\自制的自定义快门声与对焦声`，共 34 个 `.wav`，合计 3,522,792 字节。
其中 25 个原本就是 KM/DJ 等 ASCII 名，另 **9 个中文名文件在 2026-12-28 上机后改为
拼音 ASCII 文件名**（WAV 内容一字节未改）：

| 原中文名 | 现文件名（SD 上实际） | 菜单显示别名 |
|---|---|---|
| 冰冰冰.wav | `BingBingBing.wav` | 冰冰冰.wav |
| 曼波.wav | `ManBo.wav` | 曼波.wav |
| 曼波wow.wav | `ManBoWow.wav` | 曼波wow.wav |
| 曼波傻笑.wav | `ManBoShaXiao.wav` | 曼波傻笑.wav |
| 牢大mamba out.wav | `LaoDaMambaOut.wav` | 牢大mamba out.wav |
| 牢大man.wav | `LaoDaMan.wav` | 牢大man.wav |
| 牢大what can i say.wav | `LaoDaWhatCanISay.wav` | 牢大what can i say.wav |
| 阿米诺斯.wav | `AMiNuoSi.wav` | 阿米诺斯.wav |
| 飞起来.wav | `FeiQiLai.wav` | 飞起来.wav |

## 为什么改文件名

2026-12-28 首次实机验证发现：**PrFILE2 返回给插件的 SD 长文件名把非 ASCII 字符变成了
`#`**（菜单里 9 个中文名显示成 `###`），而且用这个带 `#` 的路径去 fopen 当然打不开，
所以这些音效无法播放。这不是显示字体的问题（原始中文名最长也只 24 字节，旧 28 字节
名称缓冲本来就放得下；96 字节只是额外余量）。

处理办法：文件名改为拼音 ASCII（PrFILE2 可以原样返回，路径有效），插件 `a7r3_shutter_sfx.c`
里再加一张别名表，把 `BingBingBing.wav` 等 9 个文件在菜单显示为原来的中文名。
**新构建（SHA-256 `691A6450…8B3A93`）才带这张别名表**；在用新构建重注之前，先在内核
已加载的旧构建上点「刷新 SD 卡音效」可立即使用（此时菜单显示拼音名）。

## 放到相机

把本目录复制到 **SD 卡根目录**，得到：

```
<SD 根>\SHUTTER_SFX\DJ-1.wav
<SD 根>\SHUTTER_SFX\KM-1.wav
<SD 根>\SHUTTER_SFX\BingBingBing.wav
...
```

菜单路径：第 2 页 → 快门音效设置 → 选择快门音效。如果刚改过文件，先在快门音效设置里点
「刷新 SD 卡音效」，再重新打开选择列表。

## 格式检查（2026-12-28）

- 全部为 PCM WAV：16-bit、双声道，44.1 kHz（部分 48 kHz），时长 0.20–1.42 秒
- 最大文件 249,934 B，小于模块的 `WAV_RAW_CAP=262,144`
- 模块已把 SD 音源上限从 **16 调到 63**（+内置 1 个 = 64 个），并保留 96 字节名称缓冲；
  选择列表按实际数量显示（`a7r3_shutter_sfx_count()`），不再是固定 17 行里夹空行。
- `曼波傻笑` 1.42 秒，现有 ADF 编码缓冲可能只播约 1.32 秒（已知限制）。

注意：当前 `shutter_sfx` 的播放触发点是**快门开始**（parse hook 的 shot-start 计数）。
这 34 个文件都能作为快门音源；还没有单独的“半按对焦声”触发链路（目录名里的对焦声
不会被当前模块单独调用）。
