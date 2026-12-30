# 上游同步支线（feat/upstream-sync）

> 状态：基础层接入中。`main` 保持不变，支线验证完成前不合并、不替换稳定发布件。

## 固定来源

| 来源 | 提交 | 用途 |
|---|---|---|
| V2 发布 tag `V2.10` | `48ea637f06a491c958b2825aab83631fdef39ee0` | 本次同步的 A7R3A 已验证基线 |
| Kevin `v3.3`（V2.10 所记录的上游） | `8edba593eebd1e2dd37880c0605f53574af8b410` | 功能来源与署名 |
| V2 `main` / v3.4 WIP | 不固定、不纳入 | WB、USB RAW、LIRO 等仍未完成 A7R3A 验收 |

对照源码只放在工作区的 `upstream-refs/v2-10`，不是构建依赖，也不会被注入。
许可仍是 GPL-3.0-only；V2 移植代码保留上游署名与来源。

## 支线规则

- 从本地 `main@6109234` 开出；每个阶段独立提交、构建和测试，失败不进入 `main`。
- 候选只放在 `build`/候选目录，不覆盖当前 `prebuilt`、`dist` 或固化 pin。
- 新移植模块才调用 V2 的运行期偏移解析器；旧模块继续使用已实机验证的静态偏移，
  不因引入基础层而更换现有实现。
- 运行期解析只按 A7R3A 自己的 ELF 符号名、GOT、PLT 查表；失败返回 0。内核
  地址和内核能力只采用 V2.10 已证实的 A7R3A 实现，不在运行期猜地址。
- 旧/新 `.so` 与 `.ko` 不交叉配对。引入新 FL4 后，候选测试一律冷启动并显式注入
  同阶段的成对产物，不通过固化加载器。

## 已接入：V2.10 偏移基础层

| 文件 | SHA-256 | 说明 |
|---|---|---|
| `local/core/a7r3_rt.c` | `6c9384e0…a96d7` | V2.10 原样解析器：导出函数、GOT 和 PLT，256 项缓存，未命中记录 `SDK_RT_MISS` 并返回 0 |
| `local/core/a7r3_rt.h` | `1accb16a…5ab8` | `a7r3_rt_func/got/plt` 接口 |
| `tools/rt_map.json` | `63e362b9…f372` | V2.10 已验证的运行期符号解析表 |
| `tools/carry_map.json` | `f55f0027…e30c` | V2.10 已由旧移植/研究证实的固定值 |
| `tools/offsets_r3a.json` | `c2da13e3…262b` | 采用 V2.10 表和勘误，替代支线旧表 |

`build.ps1` 将解析器编入非 Minimal 构建，并强制包含其头文件。当前现有模块尚未调用它，
因此这一步不改变菜单或钩子行为。`tools/check_runtime_offsets.py` 检查生成的源码里
每个字面量 `a7r3_rt_*` 调用是否都在已固定映射中，并接入构建；未验证的符号/库组合
直接失败。`tests/test_upstream_sync_foundation.py` 固定这些文件来自 V2.10 tag。

### 当前离线检查点

- `tests.test_upstream_sync_foundation`：4 项通过。
- `tests.test_port_integration`：38 项通过，1 项因没有生成的构建树按原测试设计跳过。
- `tools/check_release_hashes.py`：当前稳定发布件哈希通过；支线没有替换它们。
- 使用 Zig 0.17.1 完成本地完整构建，偏移闸门通过，强未定义符号 0。候选为
  `upstream-sync-foundation.so`，2,309,416 B，SHA-256
  `e2bc21cbc9df88e81040cd68be26dd9d1d09bdd3d887117eece25b845fa4e8e1`。
  这是主机离线候选，尚未注入相机，不能当作实机验收结果。

### 已完成的后续检查点

- **EV 长按独立于物理拨轮屏蔽**：去除长按路径对屏蔽状态的采集/应用门槛，选键也不再
  隐式打开屏蔽；保留短按透传、320ms 判据、LUT 快捷键互斥和独立开关。新增真实模块的
  主机回调/定时器测试与静态契约测试；支线完整构建通过，强未定义符号 0。
- **机背屏 60fps 取景**：导入 V2.10 的 A7R3A 重定位实现，使用 `rt_map` 中已证实的
  `Bkup_Read`、`setCameraDispResolutionEEFrameRateNoAdapter` 符号；显示增强菜单新增
  开关，配置键 `rear_lcd60` 持久化，默认关闭。分支在 V2 实现上补了未解析不装钩子、
  物理页映射失败检查与只在仍是自身钩子时恢复 GOT。已写入生命周期位 20，主机接口测试
  和构建通过；实机开关、机背取景及 EVF 保持正常见下。
- **实时/回放示波器**：采用 V2.10 的只读 `/dev/mem` 采集、五模式渲染和 present-hook
  叠加实现，并采用其多槽 framebuffer 后端（`overlay_set_scaled`、badge、last-ioctl）。
  通用浮窗没有接入 VDF pre-flip；保留本地“安装过 ioctl 钩子后 close 不解除映射”的
  保护。按本地旧核心的实际接口补了只读播放点/电影回调查询、UP 键和触摸拦截回调。
  尚未移植的圆盘菜单/双重曝光对应检测明确返回未打开，DISP 左栏暂时保守按存在处理。
- **显示增强菜单**改为四项：相册显示焦点、相册示波器五档、机背 60fps、实时取景示波器
  五档；仍为固定五页，不新增主页。`pb_wave`/`lv_wave` 写入统一配置，默认关闭。
  回放示波器按 V2.10 改为相册 DISP 的独立示波器页；旧的“绿色/白色亮度波形”两项不再
  单独保留，亮度显示统一为上游的亮度波形。
- **音频电平条避让**：导入 V2.10 的 ACT_AudioLevelMeter 槽位 80 钩子和
  `Widget::getLocalPos/setLocalPos` 运行期解析；只在实时示波器开启时移动，关闭时由 UI
  线程原位恢复。补了运行期函数缺失不挂钩子、只在仍是自身钩子时恢复。没有新菜单项。
- **纯整数 JPEG 编解码器（双重曝光前置件）**：原文导入 V2.10 的
  `a7r3_sw_jpeg.c/.h`（SHA-256 `3b4d1d65…b4afb3` / `8af23ab9…3da64`），
  使用 64×32 平面 YCbCr 4:2:2 样本完成编码→SOI/SOF0/EOI 检查→解码往返，
  主机误差检查通过。当前尚未被菜单或生产构建链接；下一阶段接入双重曝光时还必须
  补齐输入回调、SD 读写助手及拍摄状态机，不能把“编解码往返通过”当作相机合成成功。
- **SD 文件读写闭环（双重曝光前置件）**：从 V2.10 的 `a7r3_shutter_sfx.c`
  read/write 文件助手与 `a7r3_double_exp.c` 流式读写用法抽取为独立模块
  `local/modules/a7r3_sd_file.c/.h`，本地 `a7r3_shutter_sfx.c` 的 34 个 WAV、
  9 个中文别名和 63 槽扫描逻辑保持原样，未用 V2 整套替换。
  - 生产路径走 `libInfraFsys.so` 的 PrFILE2 与 `libInfraMediaCommon.so` 的
    TNTFS，支持整文件读/写（双卡已有文件优先、`A7R3EXT` 锚点卡优先、首个可写
    SD 回退）、流式 open/read/write/seek/close、建目录与 fsync。
  - 安全边界：只接受设备名以 `/dev/mmc` 开头的 SD 卡，拒绝内部 nflash；拒绝绝对
    路径、盘符、`..` 与非法字符；每次驱动打开都配对解锁。
  - 偏移来源为 A7R3A fw1.00 的 `/lib/libInfraFsys.so` 与
    `/lib/libInfraMediaCommon.so`（SHA-256 `0cc7cd1f…3e77c9` /
    `b0268758…79f1`），`tools/verify_sd_file_offsets.py` 对 dynsym/GOT 的 27 项
    常量逐项核对通过。
  - 离线验证：`tests/test_sd_file_host.c` 通过可注入假文件系统驱动真实模块代码，
    覆盖读卡选择、nflash 跳过、截断、双卡已有文件更新、锚点卡、只读卡回退、短写
    失败、建目录失败、路径拒绝、流式 seek/读写、PrFILE2/TNTFS 路径与打开模式、
    锁配对；`tests/test_sd_file_port.py` 8 项通过（主机 harness 184 项检查）。
  - 完整 ARM 候选 `upstream-sync-sdfile.so`：2,557,476 B，SHA-256
    `785c4da253ed8d656b38f66a076dcb68199bb5a73cc89bb9953cb76caf4e7f7c`，
    强未定义符号 0；`tests/test_lifecycle.c` 通过。该提交只提供并编译 SD 闭环，
    尚未接入双重曝光菜单/状态机，未在相机上写入验证；相机 SD 实测需等下一阶段
    暴露可选开关后进行。

### 双重曝光接入审计（未启用）

已用分支编译器试接 V2.10 的 `a7r3_double_exp.c`，首轮缺口是本地没有
`a7r3_shutter_sfx_read_sd_file/write_sd_file`，另有显示切换查询、双重曝光按键/触摸
回调、共享 84 MB DmmCh 单元与升级后的对焦包围 MPR 耦合。没有把这些能力伪装成空实现
后留下菜单：试接文件和构建项已撤回，分支仍只保留已通过主机往返测试的独立编解码器。
下一提交须先引入可验证的 SD 文件读写闭环，再接入触发/合成/索引与按组回放。

### 当前支线检查结果

- 完整候选 `upstream-sync-audiopos.so`：2,535,216 B，SHA-256
  `a753fa97c390fe35a8def5a3d97de25f43691ce5abf44f6e5de4ab2729fbbdde`，强未定义符号 0，
  固定 `rt_map` 的调用审计通过，`tests/test_lifecycle.c` 通过。
- 针对本轮改动的主机契约/回归 79 项通过。全量 Python 套件共 593 项，其中大量既有测试
  因本机 Zig 缓存路径权限、缺失 numpy、缺少被忽略的 persist/build 产物而失败；这些
  环境失败不作为本轮通过依据，也没有被用来声称实机成功。

### A7R3A 实机验收（2026-12-29，用户操作确认）

测试对象为 `upstream-sync-audiopos.so`（SHA-256
`a753fa97c390fe35a8def5a3d97de25f43691ce5abf44f6e5de4ab2729fbbdde`），
使用现有 A7R3A FL4（`A54701B4…`），每次均为纯 RAM 注入。

- 首次注入日志 `VERDICT: PASS`、`SDK_INSTALL_COMPLETE`，新模块均为 READY/INSTALLED，
  无 `SDK_FAULT`，结束后还原 Windows 原生 USBSTOR。
- 用户确认：第 7 类菜单和「显示增强」四项正常显示；EV 屏蔽关时长按 AEL 可调 EV，
  短按仍透传；机背 60fps 能开关与正常取景、无可见异常；回放示波器五档、独立页、
  单击切模式、双击放大/退出正常；实时示波器显示、切换、放大/退出、关闭清理及
  音频条避让正常。
- 第一次一键注入沿用默认 `-Gates lut`，因此遮罩/校色/LUT 细节按设计灰显；冷启动后改为
  `-Gates lut,grid,lutdetail,fnswipe,dcal` 重新注入。日志 `SDK_WANT_GRID/DCAL/LUTDETAIL=1`
  且对应模块安装，用户确认三项恢复可用、工作正常。这个灰显是测试门参数遗漏，不是代码回退。
- 画幅遮罩仍只有 1:1 / 2.35:1；4:3 在 4:3 屏幕上不产生遮罩效果，用户确认保持当前精简。
  原生 4:3 拍摄仍属于后续新 FL4 阶段。
- 未在本次重新逐项确认的旧功能仍按旧验收记录为历史结果，不写成“本轮全部通过”。

## 后续检查点（尚未完成）

1. 检查显示实机反馈中的小问题，并继续只读/显示相关的上游适配。
2. 机内双重曝光（编解码器已导入，触发/存储/合成状态机未接入）、新版对焦包围、圆盘菜单。
3. 合并新 FL4 能力（原生 4:3、扩展长曝、视频、新版 LUT）并回归本地独有能力。
4. 全部实机验收后再提升发布与合并 `main`。

本文件只记录支线新增验证范围；其余未列出的功能不默认算作本轮通过，整体仍未完成合并。
