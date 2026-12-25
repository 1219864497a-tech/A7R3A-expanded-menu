# LUT 名称：原版 / 纯中文 可选显示（2026-12-23 实现，2026-12-24 实机确认）

> 状态：**显示部分已实机确认**。2026-12-24 用户把 `01B758A1…` 写入 SD A 槽 seq3，经持久 EXEC loader
> 冷启动并切到「纯中文」后确认：原生菜单包名 / look 名正确，长按 Fn 的实时 LUT 浮窗里每个风格名称显示正常。
> 2026-12-24 晚追加**默认持久保存**：新构建 `build/addon_lut_zh_persist.so`（`CAC8F576…`，2,044,696 字节），
> 尚未写卡/实机验证；已实机确认的 `build/addon_lut_zh.so`（`01B758A1…`）保留。旧 `build/addon_lut.so` 没有覆盖。
> 上一轮「固定中文（品牌中文 + 型号保留英文）」方案已改为本页的**可选方案**：
> 默认原版英文，可在菜单里切到**纯中文**。

## 1. 为什么原来是英文

菜单里有两层名字，来源不同：

| 菜单里的位置 | 来源 | 为什么是英文 |
|---|---|---|
| 「SD 卡 LUT 包」选择器：`kodak`、`fuji`… | [a7r3_lut.c](../local/modules/a7r3_lut.c) 的 `pack_short_name()` 扫卡时**由文件名现算**：去掉 `a7r3_looks_` 前缀和 `.bin` 后缀 | 上游 6 个包文件就叫 `a7r3_looks_kodak.bin` 等；菜单只是切开文件名显示，没有翻译层 |
| 风格列表：`Kodak Portra 400`、`Classic Chrome`… | 每个 `ZVLOOK01` 条目内的显示名字段 `display name[64]`（偏移 32，UTF-8）；偏移 0 是 32 字节 ASCII id | 上游 `YN-error/a7r3-toolkit` → `dino2048/ZV-E10-Custom-LUT` 的二进制写死英文名；本项目原样分发 6 个 `.bin`，没改过 |

格式本身不限制中文：`validate_entry_text()` 本来就接受 2/3/4 字节 UTF-8，原生菜单的
「关闭」「全部」等也一直是中文。变的是**显示层**，而不是 LUT 数据。

## 2. 本次：两种名称语言，可选

### 入口

`MENU → 第 7 大类 → 第 3 页 → LUT 参数调整 → 第 1 页最后一行「LUT 名称语言」`

- **原版**（默认）：包名 / 风格名就是上游或文件名产生的英文原名，行为与旧版一致；
- **纯中文**：随包 6 个包名 + 60 个 look 名显示为全中文别名，原生菜单、SD 包选择器和实时 LUT 浮窗都跟随。

首版（`0DA2D6F3…25E75`）里原生菜单已中文，但实时浮窗还是英文：浮窗的 look 名原本用自绘
5×7 ASCII 字体，非 ASCII 字节会被逐字节画成 `?`。本修正版增加了浮窗用的 14px
Noto Sans SC Medium 字模表（只生成纯中文名称实际用到的 99 个字形，含数字与空格），
纯中文模式下 `render_lut_row()` 改走 `draw_text_zh_name()` 逐字绘制；原版模式仍走原 ASCII 字体。
未被字模覆盖的名字退回原 ASCII 渲染。浮窗最长名称 `徕卡 便携七型超高对比` 为 143px，
面板文字可用宽度 156px（168px 面板、左右各 6px 留白）；所有 60 项都在范围内。

### 持久化与默认值

- 默认 `g_name_lang = A7R3_LUT_NAME_LANG_ORIGINAL`（原版）。
- **默认路径（未启用 `addon_config` 时）自动持久保存**：full 构建在 `a7r3a_entry.c` 末尾调用
  `a7r3_lutname_install()`，在 SD 上只读写 `A7R3EXT\LUTNAME.CFG`（64 B 缓冲、内容
  `version=1\nlut.name_lang=0/1\nend=1\n`）。不开启整个 CONFIG.CFG 门控，也不会加载旧 CONFIG.CFG 的其它键。
  - 没有该文件/内容无效：保持默认原版，不主动写卡。
  - 在菜单切到另一个语言后：worker 的 `a7r3_config_tick()` → `a7r3_lutname_tick()` 检测到值变化，
    250 ms 轮询 + 1500 ms 防抖后只写 `LUTNAME.CFG`；成功后日志 `SDK_LUTNAME_SAVE=1`，加载成功日志
    `SDK_LUTNAME_LOAD=1`，就绪日志 `SDK_LUTNAME_INSTALLED=1`。
  - 下次冷启动在加载 addon 时由 `a7r3_lutname_install()` 读出并设定 `g_name_lang`，原生菜单与浮窗都跟随。
  - 未改内核/ABI；写入仍走已确认的 `pf2_fopen/fwrite/fsync/fclose` SD-only 路径，绝不触碰 nflash/Flash。
- 如果显式启用了 `addon_config` 门控：沿用完整 CONFIG.CFG 的 `lut.name_lang` 键（0=原版，1=纯中文）；
  这时不再安装 names-only 小文件。两种模式互斥，由 `a7r3a_entry.c` 的 `want_config` 分支决定。
- 浮窗与原菜单都读同一个 `g_name_lang`，本 boot 内切换立即一致。
- 「恢复全部默认」会调用 `a7r3_lut_reset()`，把名称语言恢复为**原版**。
- 没有改任何 `.bin`、颜色系数、gamma、3D 网格、CRC 或内核目录 / ABI，也不会触发重新扫卡。

## 3. 实现位置

- [a7r3_lut_zh_names.h](../local/modules/a7r3_lut_zh_names.h)：静态别名表
  - 6 个包名：按 `pack_short_name()` 的短名匹配（ASCII 不区分大小写，FAT 文件名大小写无影响）；
  - 60 个 look：按上游原始英文显示名匹配。
- [a7r3_lut.c](../local/modules/a7r3_lut.c)：
  - `g_name_lang` 默认原版；`a7r3_lut_get_name_lang()/a7r3_lut_set_name_lang()` 供菜单、配置使用；
  - `a7r3_lut_pack_name()` 和新的 `a7r3_lut_get_menu_name()` 只有在纯中文模式下才查别名表，未命中保留原名；
  - 原 `a7r3_lut_get_name()` 完全不动，仍是原版 / ASCII fallback 的英文原名来源。
- [a7r3_native_tab7.c](../local/modules/a7r3_native_tab7.c)：
  - 原生风格文本改调 `a7r3_lut_get_menu_name()`；
  - LUT 参数调整第 1 页追加一行「LUT 名称语言」：新 proc `0x7f49`（MAX 随之更新）、新合成字符串
    `0x7f0101d0..0x1d3`（位于 PBE 之后、dcal 之前的空闲段）；
  - 新增两个选项记录 `原版=0` / `纯中文=1`，补齐 get/set；第 1 页从 4 行变 5 行（第 2 页 6 行不变）。
- [a7r3_lut_view.c](../local/modules/a7r3_lut_view.c)：`render_lut_row()` 在纯中文模式取
  `a7r3_lut_get_menu_name(g_cur_lut)`，用新字形表 `draw_text_zh_name()` 画 look 名；
  读不到字形 / 原版模式仍用原 `a7r3_lut_get_name()` + ASCII 路径。
- [a7r3_lut_view_zh_names_font.h](../local/modules/a7r3_lut_view_zh_names_font.h)：自动生成的
  14px 中文字形表（Noto Sans SC Medium，SIL OFL-1.1；14px 高，最宽名字 143px）。
  生成器是 [gen_lut_view_zh_names_font.py](../tools/gen_lut_view_zh_names_font.py)，
  从 `a7r3_lut_zh_names.h` 的 60 个纯中文别名提取字符；改名字后需重跑
  `python tools/gen_lut_view_zh_names_font.py`（需要 Pillow）。
- [a7r3_config.c](../local/modules/a7r3_config.c)：`lut.name_lang` 范围 0..1，受 `r_lut` 就绪检查。
  同一文件增加 `a7r3_lutname_install/tick/remove()` 默认持久存储，复用 `bind_fsys()` 的 Fsys 指针；
  `read_file/write_file` 参数化相对路径，写新文件只走已确认的 SD-only `pf2_*`。
- [a7r3a_entry.c](../local/a7r3a_entry.c)：`want_config` 关闭但 `full_features` 时调用
  `a7r3_lutname_install()` 并置 `A7R3A_LIFE_CONFIG` 让其 tick/remove 走现有生命周期；
  `a7r3a_stubs.c` 新增三个 weak stub（Core/Release 兼容）。
- [a7r3a_stubs.c](../local/a7r3a_stubs.c)：给新增的三个 LUT 符号补了 weak stub（Core/Release 构建不含
  LUT 模块时仍可链接）。

## 4. 纯中文版命名规则

- **不出现任何拉丁字母 / 英文缩写**；阿拉伯数字仅在作为型号编号时保留（如 `400`、`800`、`2383`、`3200`）。
- 品牌名用常用中文：柯达、富士、徕卡、索尼、理光、松下。
- 胶片 / 风格专有名称按常见中文叫法或含义译成中文；例如：
  - Portra → 波特拉；Ektar → 艾克塔；Ektachrome E100 → 反转片100；Tri-X → 经典黑白；T-Max → 细腻 / 均衡黑白；P3200 → 高感黑白；Double-X → 电影黑白；CineStill 800T → 电影卷800灯光片；
  - Classic Chrome → 经典正片；Classic Neg. → 经典负片；Nostalgic Neg. → 怀旧负片；Astia → 柔和；Velvia → 鲜艳；Provia → 标准；Reala Ace → 真实色彩；Eterna → 影院；Bleach Bypass → 漂白效果；Acros → 黑白；
  - Leica M9/M8 → 九代/八代；M10-R → 十代高像素；D-Lux 7 → 便携七型；HC → 高对比；HC+ → 超高对比；
  - Lumix L.Classic Neo → 经典怀旧；Cinelike D2 / V2 → 影院动态 / 影院鲜明；
  - Ricoh GR 风格去型号前缀，保留「理光 正片 / 负片 / 标准 …」；
  - Sony ZV-1 II → 二代；ST / PT / NT / VV / VV2 / FL / IN / SH / FL2 / FL3 → 标准 / 人像 / 中性 / 鲜明 / 鲜明二 / 胶片 / 哑光 / 柔和高调 / 胶片二 / 胶片三。
- 这些译名是**显示别名**，不是官方商标译名；想调整某几个名字只改头文件对应的 `zh` 字符串再重编即可。
- 纯中文最长项是 `徕卡 便携七型超高对比`（31 UTF-8 字节 / 21 列），仍在 32 字节缓冲与原有 22 列宽度内。

### 包名

| 原版（文件名短名） | 纯中文 |
|---|---|
| `kodak` | 柯达 |
| `fuji` | 富士 |
| `leica` | 徕卡 |
| `sony` | 索尼 |
| `ricoh` | 理光 |
| `panasonic-s5m2-classic` | 松下五系二代经典 |

### Kodak（15）

```
Kodak Portra 160      → 柯达 波特拉160
Kodak Portra 400      → 柯达 波特拉400
Kodak Portra 800      → 柯达 波特拉800
Kodak Gold 200        → 柯达 金200
Kodak Ektar 100       → 柯达 艾克塔100
Kodak UltraMax 400    → 柯达 全能400
Kodak ColorPlus 200   → 柯达 彩加200
Kodak Ektachrome E100 → 柯达 反转片100
Kodak 2383            → 柯达 电影正片2383
Kodak Tri-X 400       → 柯达 经典黑白400
Kodak T-Max 100       → 柯达 细腻黑白100
Kodak T-Max 400       → 柯达 均衡黑白400
Kodak T-Max P3200     → 柯达 高感黑白3200
Kodak Double-X        → 柯达 电影黑白
CineStill 800T        → 电影卷800灯光片
```

### Fujifilm（12）

```
Classic Chrome       → 富士 经典正片
Classic Neg.         → 富士 经典负片
Nostalgic Neg.       → 富士 怀旧负片
Astia                → 富士 柔和
Velvia               → 富士 鲜艳
PRO Neg. Hi          → 富士 专业负片高反差
PRO Neg. Std         → 富士 专业负片标准
Provia               → 富士 标准
Reala Ace            → 富士 真实色彩
Eterna               → 富士 影院
Eterna Bleach Bypass → 富士 漂白效果
Acros                → 富士 黑白
```

### Leica（12）

```
Leica M9 Standard      → 徕卡 九代标准
Leica M9 Embedded      → 徕卡 九代内嵌
Leica M10-R Standard   → 徕卡 十代高像素标准
Leica M8 Standard      → 徕卡 八代标准
D-Lux 7 Standard       → 徕卡 便携七型标准
D-Lux 7 Natural        → 徕卡 便携七型自然
D-Lux 7 Portrait       → 徕卡 便携七型人像
D-Lux 7 Vivid          → 徕卡 便携七型鲜艳
D-Lux 7 Scenery        → 徕卡 便携七型风景
D-Lux 7 Monochrome     → 徕卡 便携七型黑白
D-Lux 7 Monochrome HC  → 徕卡 便携七型高对比
D-Lux 7 Monochrome HC+ → 徕卡 便携七型超高对比
```

### Panasonic Lumix（5）

```
Lumix Standard      → 松下 标准
Lumix L.Classic Neo → 松下 经典怀旧
Lumix Cinelike D2   → 松下 影院动态
Lumix Cinelike V2   → 松下 影院鲜明
Lumix Vivid         → 松下 鲜明
```

### Ricoh（6）

```
GR Positive Film → 理光 正片
GR Negative Film → 理光 负片
GR Standard      → 理光 标准
GR Vivid         → 理光 鲜艳
GR Monotone      → 理光 单色
GR Soft Monotone → 理光 柔和单色
```

### Sony ZV-1 II（10）

```
ZV-1 II ST → 索尼 二代标准
PT         → 索尼 二代人像
NT         → 索尼 二代中性
VV         → 索尼 二代鲜明
VV2        → 索尼 二代鲜明二
FL         → 索尼 二代胶片
IN         → 索尼 二代哑光
SH         → 索尼 二代柔和高调
FL2        → 索尼 二代胶片二
FL3        → 索尼 二代胶片三
```

## 5. 验证情况

- 新增/更新 [test_lut_zh_names.py](../tests/test_lut_zh_names.py)（11 项）：逐字节读取 6 个随包 `.bin`，
  核对 60 个原始英文 display name 恰好各有一条纯中文别名、6 个包名齐全；纯中文别名不含任何拉丁字母、
  仅有汉字/数字/空格、彼此不重复、≤31 UTF-8 字节、显示宽度 ≤22 列；并锁定默认原版、两种模式下
  getter 行为、原生菜单走 `get_menu_name()`、浮窗纯中文走字形表且保留 ASCII fallback；还逐字核对
  浮窗字形表覆盖全部纯中文名字字符、共用 14px 高、每个名称宽度 ≤156px。菜单行 / proc id /
  字符串 id / 配置键 / weak stub 的接线也有断言。
- 新增 [test_lut_name_pref.py](../tests/test_lut_name_pref.py)（9 项）：锁定小文件名/容量、相对路径参数化、
  install 只读小文件、写文件格式、250/1500 ms 防抖、只写 `LUTNAME.CFG`、entry 门控分支、weak stub，
  以及未引入 Backup/Flash/a7r3_open 路径。
- 全量 Python 测试：**699 项通过**。
- 全量构建通过（Zig 0.17.1，强未定义符号 0）：
  - **新持久保存版** `build/addon_lut_zh_persist.so`：**2,044,696 字节**，SHA-256
    `CAC8F576555EF422DCD3A0669186F1F0EDF704107A3746041647E7210E20FBC6`（尚未写卡/实机验证）。
  - 已实机确认的显示版 `build/addon_lut_zh.so`：**2,038,912 字节**，SHA-256 `01B758A1AB7BA44A0B354C4DB5F8E6CE76B3662F2E7624D8C4AC42FF4CC3424A`
  - 上一版 `0DA2D6F3…25E75`（1,996,952 字节）只有原生菜单中文、浮窗仍英文，已被本版替换；
    它已写入过 SD 的 B 槽（seq2），需要再更新一个更高 seq 的槽或覆盖旧 B。
  - Core 本轮也编译通过（`build/addon_core_zh_persist.so`，588,652 B），新 weak stub 可正常链接。
  - 基线 `build/addon_lut.so` 未覆盖，仍是 1,987,060 字节 / `E793A3DA…01CA4CE2`。
- 上一轮「固定中文」的中间构建已被本次替换，旧的混合名称字符串不在新 `.so` 中。
- 实机确认（2026-12-24，SD A 槽 seq3 + 最终持久 EXEC loader）：原生菜单的包名 / look 名纯中文正常；
  长按 Fn 的实时 LUT 浮窗里每个风格名称显示正常（用户原话「显示正常了」）。
- 实机更新前的 SD 桌面备份：`build/sd-persist-backup-20261224-192009`（含旧 A seq1、B seq2、STATE）。
  上一版 B seq2 `0DA2D6F3…` 保留；没有改 `.ko`、ABI、Flash。
- 待验证（新持久保存版）：先切「纯中文」等日志 `SDK_LUTNAME_SAVE=1`，再做一次真正冷启动，确认
  加载日志 `SDK_LUTNAME_LOAD=1` 且无需重选仍为纯中文；切回原版同样保存。尚未写卡/上机。
