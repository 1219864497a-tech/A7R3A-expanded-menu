# elser3a 复用审计：R3 / R3A 功能缺口、可直接复刻项与 P3 结论

日期：2026-12-19

范围：只读审计 `D:\opencode\elser3a` 五个仓库，并与当前
`D:\opencode\A7R3A-expanded-menu` 的源码、生成树、构建脚本和历史证据对照。
本轮没有改源码/产物，没有连接相机或 USB。

证据口径：

- **[R3]**：`a7r3-ram-extension-menu`，只支持 ILCE-7RM3 v3.10，不能把其中的地址当成 A7R3A 地址。
- **[R3A记录]**：`A7R3A-customized` 等仓库的 A7R3A fw1.00 实机记录/原始日志。它们是其他作者在另一份构建上的证据，**不是当前加固版已经复测**。
- **[静态对照]**：本次源码比较结果。

> **实施更新（2026-12-19）**：本报告的建议已开始落地。第 7 节第一批（LUT 扫描修复、
> dual HUD A7R3A WID/payload、三组偏移纠错、opt-in 屏幕校色）已并入当前树并离线重建为
> V1.81，详见 [PORT-V1.81.md](PORT-V1.81.md)。下文保留为审计当时快照；其中“尚未实施”
> 的建议状态以 PORT-V1.81 为准，新 `.so` 仍未上机。

## 0. 一页结论

1. **`elser3a` 里没有 P3 源码**：五个仓库的文件、分支、标签、reflog、stash、不可达对象都没有 P3；公开渠道也没有找到可用的 P3。只找到 **P5 / P5 派生树**。如果你问的其实是 P5：`A7R3A-customized/expanded-menu`、`A7R3A-menu-lut-v2.0/src` 里有 P5 派生源码，但没有完整、可原样替换当前工程的原始 P5 树；也不应该整树替换。
2. **最值得复刻的不只是 R3 v3.2 的新功能，而是 `A7R3A-customized` 的 A7R3A 专用修订**。该仓库比当前树多出实做过的屏幕校色、双显 A7R3A 修正、LUT 设备锁修复、SFX/遮罩修正值等；这些都是同机型同固件的第一手 A7R3A 材料。
3. **本轮发现当前 `tools/recovered_p5/offsets.h` 至少三组值有问题**：`pb_focus` 的 FeaCore vptr、`shutter_sfx` 的 6 个 ObjSystemSound vtable 值、`frame_mask` 的 8 个值及 Thumb 位。旧 `dist/addon_lut.so` 里出现某个立即数，只能证明旧二进制这样写，**不能证明它是 A7R3A 真实 ABI**。A7R3A-customized 的新源码、槽等值校验和实机日志给出了另一组更可信的值（见第 3 节）。之前把 53 个恢复常量都当作“已由旧二进制证明为真”是说过头了。
4. **当前真正没有源码的功能**主要有：屏幕校色完整后端、SD 卡配置持久化、EV 长按按键+波轮、机背 LCD 60fps、包围对焦、扩展长曝、原生 4:3、实时取景示波器、视频增强套件、多模式回放示波器/合焦评分。相反，`pb_focus`、`shutter_sfx`、`pb_wave`、`frame_mask` **不是缺源码**，而是源码存在但默认禁用、A7R3A ABI/生命周期未过关；不能把它们误算成“去 elser3a 复制文件就能用”。
5. **不要把 fork 的整棵源码、`.so` 或 `.ko` 覆盖过来**。当前树有 fork 没有的行生命周期回滚、FL4 全站点门控/I-cache 广播、FB no-unmap、dual 槽满保护、SFX pthread 失败回滚等；fork 还把历史有问题的模块默认启用，并仍读写有毒的 `GetDispType` GOT。正确方式是**只摘取常量、局部修复和完整的新模块**，保留当前加固框架与显式门。

## 1. P3 / P5：有没有，能不能用

### P3

- 在 `D:\opencode\elser3a` 五个仓库及当前工程内，对文件名、目录名、文本、全部 git 分支/tag/reflog/stash/不可达对象做了检索：**不存在 P3 移植源码或压缩包**。
- 搜到的 P3 都是同名干扰：菜单第 3 页变量 `g_p3_nodes` / `g_p3_lut_*`、“苹果 P3 / Apple P3”校色预设、设备测试的“P3 构图网格”批次、`.toolchain` 中的哈希片段。都不是移植版本。
- 作者 `1219864497a-tech` 当前公开仓库页只见 `a7r3-toolkit`、`A7R3A-expanded-menu` 等；`A7R3A-Expanded-Menu-P5` 原 URL 已 404，假定的 `A7R3A-Expanded-Menu-P3` 也不可访问；没有找到公开下载。无法据此断言它从未存在过，但目前**没有可用的 P3 可以拿**。
- 当前工程没有证据表明 P3 能带来 P5/当前树没有的缺失功能；即便以后找到，它比 P5 更早，也应只作历史参考，逐符号/偏移对照，不能直接塞进 `-P5` 输入。

### P5

- P5 是 `1219864497a-tech/A7R3A-Expanded-Menu-P5` 的旧 A7R3A 纯 RAM 移植源码树/成果包。当前工程的 `build.ps1` 只读取它的 `#define` 作 CARRIED 偏移，不链接 P5 代码；原 P5 已不在本地且 GitHub 404。
- `A7R3A-customized/expanded-menu`（基于 V1.80 commit `f026721`）和 `A7R3A-menu-lut-v2.0/src` 都含 P5 派生代码。这能证明“有可参考的 P5 衍生实现”，但不能替代完整 P5；前者是自己的 12/18 修订，后者是旧的两页菜单+独立色彩表工程。
- 当前仍用 `tools/recovered_p5/offsets.h` 作最小偏移字典。**它可以继续作为构建输入，但值要按第 3 节纠错，不能再宣称全部已证明。**

## 2. 五个仓库分别是什么

| 仓库 | 性质 | 对当前工程的价值 |
|---|---|---|
| `a7r3-ram-extension-menu` | 最新 R3 v3.10 上游（HEAD `1e1b18d`，v3.2 之后） | 许多新功能的**实现/算法参考**；功能最全。但只适用于 R3，地址/ABI/物理页不能直接复制到 A7R3A。 |
| `A7R3A-customized` | 基于 P5/V1.80 的 A7R3A 实机修订（12/18，V1.80 DisplayCal） | **最有价值的直接复用池**：完整屏幕校色、A7R3A 双显 WID/payload、LUT 锁修复、SFX/遮罩修正值、pb_focus 候选值。整体比当前加固树旧。 |
| `A7R3A-menu-lut-v2.0` | 旧 P5 菜单 + “机内 16 款色彩风格”色彩表引擎 | 只作旧方案参考；写 Backup 色彩属性，不能承诺掉电恢复，和当前 FL4 SD LUT 不是同一路。不建议回搬。 |
| `sony-a7r3a-shutter-sound` | 较新的 A7R3A 自定义快门声研究；主要走运行期 `.text` 钩子 + 持久化替换 | 可参考触发时机、异步原厂消息、f0 编码；其主路线写 Flash，**不能混入当前纯 RAM GOT/vtable 方案**。 |
| `A7R3A-shutter-research` | 更早的快门声研究，有 RAM 成功记录，也有真实变砖事故 | 只读历史教训/负面结论；脚本依赖已写 Flash 的前提，不应运行。 |

## 3. 当前恢复偏移中的高优先级纠错

这些是“拿过来就可能修好现有模块静默失败”的最直接材料；**但只吸收值/局部修复，不吸收 fork 的整文件加固回退**。

### 3.1 `pb_focus`：FeaCore vptr 少 8

- 当前 `tools/recovered_p5/offsets.h`：`MPR_FEACORE_VPTR_OFF = 0x009F93C8`。
- A7R3A-customized：`0x009F93D0`，其余 `PTR=0x008656B4`、`SENDCB_REAL=0x004FD1DD` 与当前一致。
- 证据：旧 MD3 运行探针记录 MPR base `0x70a5000`、实际 vptr `0x7a9e3d0`，差值即 `0x9F93D0`；`+0x1c=0x75a21dd` 减 base 为 `0x4FD1DD`。fork 安装前做 `*core_vptr_slot == mpr_base + VPTR_OFF` 检查，其日志出现 `SDK_PB_HOOKS=0x1` 且无 mismatch；当前做同一检查时用 C8 只会 fail-closed 在 `SDK_PB_VPTR_MISMATCH`。
- 注意：fork 的 `pb_focus` 仍保存/恢复 `VU2_GET_DISP_TYPE_GOT`（`0x8CCB1C`），绝不可一起复制；旧历史崩溃与毒钩子/其他 ABI 仍纠缠。修值 ≠ 可默认开启。

### 3.2 `shutter_sfx`：6 个 ObjSystemSound 值

| 项 | 当前恢复值（错） | A7R3A-customized 值 |
|---|---|---|
| STOP slot / real | `0x011E0BA0` / `0x0029283D` | **`0x011E0CB8` / `0x002928BD`** |
| RESUME slot / real | `0x011E0BC0` / `0x00292721` | **`0x011E0CD8` / `0x002927A1`** |
| SUSPEND slot / real | `0x011E0BC4` / `0x00292571` | **`0x011E0CDC` / `0x002925F1`** |

- fork 安装时逐一要求 `*slot == base + REAL`，再打 `SDK_SFX_PM_HOOK=0x1`；四份 gzip 日志和 VERIFICATION 记录均出现该标记/`SDK_SFX_INSTALL_OK`，用户确认内置测试音有声。
- 当前值可能让 PM 槽检查失败而静默不装钩子；先修正常量，**保留**当前加固的 DMM 尾参（`close/free` 多一个 `uint16_t`）、`pthread_create` 失败回滚、空/未启动守卫。
- fork 只验证了内置试听；SD WAV 仍未验证（日志 `SDK_SFX_SD_CNT=0`），worker 停机、ADF/PHY/DMM 对象语义、热切换仍属未证，默认必须继续跳过。

### 3.3 `frame_mask`：8 个值 + Thumb 位

| 项 | 当前恢复值（旧 R3 同值/错值） | A7R3A-customized 值 |
|---|---|---|
| `VU2_GRID_VT_DTOR1` / `DTOR0` / `UPDATE` | `0x0089BA30` / `0x0089BA34` / `0x0089BB70` | **`0x0089BB78` / `0x0089BB7C` / `0x0089BCB8`** |
| `VU2_GRID_DTOR1_REAL` / `DTOR0_REAL` | `0x0048C3D1` / `0x0048C41D` | **`0x0048C501` / `0x0048C54D`** |
| `VU2_GRID_UPDATE_REAL` | `0x0052DB39` | **`0x0052DC69`** |
| `VU2_GRID_UPDATE_IMPL` / `HAS_DIRTY` | `0x0052D8C1` / `0x0052DAE1` | **`0x0052D9F1` / `0x0052DC11`** |
| `VU2_PAS_GRID_SET_SIZE` | `0x005447DC`（偶地址） | **`0x005447DD`（带 Thumb 位）** |

- fork 日志有 `SDK_MASK_INSTALLED=1`、无 fault，并在 ratio=2/3 有 `SDK_MASK_DRAW` 记录；安装/调用的字节门比旧值更可信。
- 但“用户确认 4:3 正常”不能单独当作绘制验证：fork 几何固定 640×480 已是 4:3，`compute_mask_rects(4:3,640,480)` 直接返回 0 条矩形，所以 4:3 档可能什么都不画；1:1/2.35:1 和三种样式也未逐项确认。保留 `addon_grid` 显式门和调试观测，不要立刻设为默认。

### 3.4 为什么旧二进制恢复会错

反汇编旧 `.so` 能恢复“旧程序把哪个数写进槽”，不能验证该槽是不是对应的 A7R3A 函数/vtable；旧 P5 本身有手工改偏移、错槽和静默跳过。上述三组已被另一份 A7R3A 源码+运行日志反证，说明旧产物中的立即数不能升级成“真实 ABI 证明”。其余恢复值也应逐项加运行时槽等值/首指令校验，不能一次全部信任。

## 4. A7R3A-customized 已补出、当前真缺或未生效的能力

### 4.1 屏幕校色（唯一全新的大功能，中高价值）

- 当前只有 8 行 compat 桩：`a7r3_display_cal_is_view_open()` 恒返 0，`build.ps1` 也只编该桩；所谓“校色浮窗”在 fork 中也没有实现（`is_view_open` 也恒 0），当前能用的浮窗是 LUT 浮窗，不是校色。
- fork 有完整 318 行 `a7r3_display_cal.c/.h` + `a7r3_display_cal_data.h`：6 档预设（自定义/D65/苹果 P3/清晰冷白/户外高对比/低饱和）、5 参数（色温/色调/饱和度/对比度/伽马，−30..+30），45 ms worker，LCD/EVF 两套 stock/目标 LUT。
- 实做路径：`/dev/mem` 映射 `0xF3445000` 4 KiB，CCM A 在 `+0x300`，3×33 点 1D LUT 在 `+0x400 + ch*0x50`；`p+0x100` / `p+0x5C` 识别 LCD/EVF。只改显示通路，不是色度计校准，不写 Flash/Backup；fork 只验证过 LCD/EVF，不含 HDMI/RAW/视频。
- 证据：fork 日志有 `SDK_DCAL_READY/THREAD/APPLY_MODE/EQ_TARGET/ON/OFF`，无 `SDK_FAULT=`；文档记用户确认全零=关闭、Apple P3 有变化、LCD→EVF→LCD 重施、关闭回 stock。属于 **[R3A记录]**，不是当前构建复测。
- 移植要点：必须带 fork `sysroot/libcompiler_rt_pic.a`（约 1.28 MB，Apache-2.0 WITH LLVM-exception）并加入当前链接；当前只 `-mfloat-abi=soft`，没有该归档。旧 softfp 曾 SIGILL，不能退回 VFP。需新增门（建议默认关）、A7R3A 生命周期位/清理、线程创建失败回滚；禁用/不映射沿用 no-unmap 防 UAF 原则。
- fork 的 `build.ps1` 源列表里实际没有 `a7r3_display_cal.c`，与 fork 自己的 BUILD.md/交付 `.so` 不一致；**不能直接运行其脚本当可复现构建**，要把模块片段接入当前构建。

### 4.2 Dual HUD：A7R3A WID 和 payload

- 当前生成树 `build/src/modules/a7r3_dual_hud.c` 仍是 R3 `WID_HISTOGRAM=0xc96d8ddc`，没有内嵌 fallback；fork 用 A7R3A **`0xd9d2f364`**，并预置 2380 B raw payload 回退（runtime 文件 2392 B = 12 B 头+2380 B）。
- fork 日志有 `SDK_DUAL_PAYLOAD_OK=1/HOOKS=1/HUD=1/MODE=4/PARSE=2/GATE1=2/ROUTE=1`，无 mismatch/fault，用户确认水平仪+直方图同屏。实际验收走的是 runtime `dual_hud_payload.bin`，没有证明内嵌 fallback。
- 可取：WID 常量、runtime payload 加载/校验（以及可选 fallback 加载/生成）；**不要取** fork 把 route mismatch 改成 takeover、删掉 8 个 RecordPtr 槽满保护/恢复原 W0 的旧逻辑。
- payload 源自 A7R3A `viewStlrec.uxc` 变换，当前上游示例头明确不分发 Sony 布局数据；优先让 host 从用户自有 UXC 生成并上传，别直接把 fork 的 Sony 派生 fallback 头入库，除非接受再分发边界。

### 4.3 LUT：设备锁泄漏、延迟扫描与首开自动扫描

- 当前 `local/modules/a7r3_lut.c` 的 `acquire_drive()` 忽略 `g_fsys_get_drv()` 返回值，drv 不可读、`/dev/nflash`、mutex<0 等拒绝路径没有 unlock；fork 改成成功取到 drv 即拿锁、所有路径解锁，并读 `drv+0x920`/状态 `drv+0x135c & 0x140`。fork 记录修复前第二次 `B:\ZVC` 阻塞，修复后 6 包 60 looks、重复刷新正常。
- 当前 `NODE_LUT_PACK` 打开时只同步 count，不会扫描；当前仅 `NODE_LUT_SEL` 空列表自动 rescan。fork v2.1 在包列表为空时也先 `a7r3_lut_rescan_sd_sync()` 再同步两个 count，干净注入首次点包列表即可打开。
- 当前还要确认 install 立即扫描的旧路径是否与 fork 延迟扫描一致；若采用延迟，保留回滚/空列表处理。修复必须写进 `local/modules/a7r3_lut.c`，并修改 `tools/port_patches.py` 里会重写旧 `acquire_drive()` 的块，否则生成时会被覆盖。当前 ko 加固不能用 fork 的 ko 替代。

### 4.4 旧机内色彩风格引擎（可选，不推荐作为主方案）

- `A7R3A-menu-lut-v2.0` 的 `a7r3a_lut.c` 写的是 `Backup_write(3,id,table)` 的 `0x30004/0x30005` 1280 B 表，不是当前 FL4 的运行时 ISP 四管线，也不是 VPH `0xF344...`。当前 FL4 LUT 是每次预览/拍照覆盖管线，动态 SD 包、强度/对比/饱和/高光/阴影/褪色调参更完整。
- 外部引擎只有 16 个静态 delta 风格；作者交接自己承认只移植了 grid，缺 matrix/gamma 烘焙，部分风格偏弱；而且 README 承认没验证原厂关机是否把 Backup RAM 序列化，**不能承诺断电恢复**，也需切创意风格刷新缓存。
- 若要附加，只能做独立默认关闭的实验模块、与当前激活的 SD LUT 互斥，复用其引擎而非整份旧菜单（proc ID `0x7f0b/0x0c` 已被当前 frame_mask 占用，字符串 ID 也冲突）。对富士/理光风格，当前 SD LUT 已含对应包，不需要为它换掉 FL4。

## 5. R3 v3.2 有、当前 A7R3A 没有（只能参考实现，地址/ABI 要重解）

| 功能 | 当前状态 | 复用判断 |
|---|---|---|
| SD 卡配置持久化（自动/立即保存、DCAL 迁移） | 无 `a7r3_config.c`、无菜单行 | **最可移植的 R3 逻辑**：序列化/解析/白名单/debounce 纯 C；只保存当前已稳定且已就绪的设置，排除默认未装的模块；需给当前 SFX 补 SD 文件读写接口（fork 的 SFX 没有上游后来的 read/write helpers）。 |
| EV 长按按键+任意波轮调曝光 | 只有物理波轮屏蔽，无 hold 状态机/九档选键子菜单 | 状态机可移；必须重解 R3A `viewUnified2` 三个入口并验证 setter ABI/raw 事件，中风险。 |
| 机背 LCD 60fps | 无模块/菜单 | 逻辑小，但四个 R3 地址/Bkp id/VPH 页都要重证；不要当零风险配置项。 |
| 手势上滑/下滑唤出/关闭 Fn | 当前有触摸/双指/A5 后拨轮，无此垂直 Fn 手势 | 旧手势子集升级，可作为小增量，但要重测触摸冲突。 |
| 录制红框提示（8 px） | 无；现有旧 frame_mask 也不含它 | 可先用当前 fb overlay 做独立显示模块；须单变量验证，不能因“只是画矩形”忽略 FB 生命周期。 |
| 回放示波器五模式、独立 DISP、640×320 放大、H/L/P 统计、清晰度 `Sxx` | 当前只有关/绿/白三档 256×128 的简版，默认未装且依赖 pb_focus | 新版仅 R3；当前物理 PA/VPH 都未证先把简版做实，评分/新模式暂缓。 |
| 实时取景示波器（拍照 DDR0/视频 SRAM） | 无源码 | 绑定 R3 物理环/片上 SRAM/缓冲布局，非移植地址不能直接套；高风险，不急。 |
| 包围对焦 | 无；历史移植失败并 revert | 对焦电机/MPR 分组/拍摄链全绑 R3 ABI，暂不建议。 |
| 扩展长曝档位 45–480 s | 无；当前只有 BULB14 | 还需 FL4 对 S2/UIPC 的定时收帘，不只是用户态菜单；高。 |
| 原生 4:3 画幅 | 无；当前 R3A 研究仍缺 BaseCrop/still-format 表，历史试过会可拍张数变 0 | 不要复制 R3 表；R3A 未闭环，暂不做。 |
| 视频增强（高码率/超采/短 GOP/H.265/HEVC mux/NR/DCV/4:2:2） | 无；当前 `VIDEO-R3A.md` 只有站点调研，HEVC 缺 R3A libmpr 导出符号 | 用户态+FL4 多站点+封装/挂载，最高风险；上游自己也有 H.265 机内不能播放的未决项，暂不做。 |
| WiFi SDIO glom + 1024×680 高清图传 | 当前只有六档 NVRAM/信道子集 | 需 R3A `bcmdhd/mmcioWrapper` 重指纹和内核补丁；保留当前子集。 |
| LUT v3.2 高级：影调/PP 模式、相对 177 点 gamma、scoef/CC1、16 包 | 当前基础版：多包 `.bin/.zplook`、强度/对比/饱和/高光/阴影/褪色、浮窗已有，上限 8 包 | 算法可参考；涉及 FL4 LUT bank/ABI/caps 和 A7R3A 站点，先验证当前 LUT 基线再评估。 |

已具备、不用重复移植：第 7 类菜单/触摸/主体手势、EV 屏蔽、UI 60fps、LUT+LUT 浮窗基础版、BULB14、STAPLE、WiFi 六档；`pb_focus`/`shutter_sfx`/`pb_wave` 有源码但默认不装。

## 6. 不能整树/整包照搬的原因

- current 12/17 加固版（719,516 B `.so`、26,320 B `.ko`）含 fork 没有的：
  FL4 5 站点全门控、`stop_machine` 内广播 I-cache 失效、写入失败保留并回滚、syscall slot 全核 cache 同步；FB hook 一旦装过不 munmap；生命周期位图+逆序 teardown；dual RecordPtr 满槽保护和卸载恢复 W0；SFX 线程失败回滚及 DMM 尾参；pb_focus 可读可写检查等。
- fork 基于 f026721，其 `.so` 1,796,456 B、`.ko` 22,836 B 不是当前加固栈；fork 入口仍默认装 `pb_focus`/SFX/`frame_mask`，pb_focus 还读写外来 `VU2_GET_DISP_TYPE_GOT`。当前 host 也会用 hardened marker 拒绝 fork 二进制。不能绕过门禁上传它。
- 许可：fork、R3 上游、menu-lut 都是 GPL-3.0；当前是混合许可，含 GPL 代码的组合 `.so` 应按 GPL-3.0 分发。compiler-rt 是 Apache-2.0 WITH LLVM-exception；UXC 派生 payload、Sony 派生基线/第三方 dist 二进制需再分发审查。不要打包 Sony 固件/私有库/原厂音效。

## 7. 建议顺序（首批见 PORT-V1.81）

0. **先保持不上机**，离线修当前基线的具体缺陷，而不是先搬一大片 R3 功能：
   - LUT 设备锁泄漏/自动 rescan（当前默认 LUT 路径真实风险）；
   - dual HUD WID + runtime payload（当前默认安装但源码仍 R3 WID，可能完全没生效）；
   - 三组恢复常量纠错（pb_focus C8→D0；SFX 6；frame_mask 8+Thumb），先补离线校验/测试，不改变默认门；
   - 不把 pb_focus/SFX/pb_wave 从默认禁用中放出，不恢复有毒 GetDispType。
1. 若做新功能，优先 **屏幕校色**（有完整 A7R3A 源码+实机记录，但需 compiler_rt、显式新门、生命周期/失败回滚）。其次是 **SD 卡配置持久化子集**（低硬件风险）与 **EV 长按调曝光**（需先解析/只读验证 R3A 地址）。
2. 再考虑机背 LCD60、Fn 垂直手势等小功能。视频增强、原生 4:3、包围对焦、扩展长曝、实时取景示波器、完整 WiFi glom、旧 Backup LUT、快门声持久化路线，在本轮证据下均不建议作为下一步。
3. 每个实际移植批次都要：保留当前加固 → 新功能默认显式 gate → 离线测试/哈希 → 用户明确同意后在备用机冷启动、单变量验证。旧 fork 的“已验证”只在它的旧产物/旧栈上成立，不会自动转移给当前新 `.so/.ko`。

## 8. 关键证据索引

- 当前恢复值：[tools/recovered_p5/offsets.h](D:/opencode/A7R3A-expanded-menu/tools/recovered_p5/offsets.h)
- customized 正/负值：[a7r3_shutter_sfx.c](D:/opencode/elser3a/A7R3A-customized/expanded-menu/local/modules/a7r3_shutter_sfx.c)、[a7r3_frame_mask.c](D:/opencode/elser3a/A7R3A-customized/expanded-menu/local/modules/a7r3_frame_mask.c)、[a7r3_pb_focus.c](D:/opencode/elser3a/A7R3A-customized/expanded-menu/local/modules/a7r3_pb_focus.c)、[a7r3_dual_hud.c](D:/opencode/elser3a/A7R3A-customized/expanded-menu/local/modules/a7r3_dual_hud.c)
- 校色代码：[a7r3_display_cal.c](D:/opencode/elser3a/A7R3A-customized/expanded-menu/local/modules/a7r3_display_cal.c)、[a7r3_display_cal_data.h](D:/opencode/elser3a/A7R3A-customized/expanded-menu/local/modules/a7r3_display_cal_data.h)
- customized 验收文档：[docs/VERIFICATION.md](D:/opencode/elser3a/A7R3A-customized/docs/VERIFICATION.md)、[FULL-PORT-DCAL-FIX.md](D:/opencode/elser3a/A7R3A-customized/docs/reports/FULL-PORT-DCAL-FIX.md)、[DUAL-HUD-FIX.md](D:/opencode/elser3a/A7R3A-customized/docs/reports/DUAL-HUD-FIX.md)
- 旧 pb_focus 探针记录：[PB-FOCUS-PORT.md](D:/opencode/elser3a/A7R3A-customized/legacy-md3/docs/PB-FOCUS-PORT.md)
- R3 v3.2 功能/风险：[README.md](D:/opencode/elser3a/a7r3-ram-extension-menu/README.md)、[docs/TODO.md](D:/opencode/elser3a/a7r3-ram-extension-menu/docs/TODO.md)
- 其它实现：[A7R3A-menu-lut-v2.0/HANDOFF.md](D:/opencode/elser3a/A7R3A-menu-lut-v2.0/HANDOFF.md)、[sony-a7r3a-shutter-sound/README.md](D:/opencode/elser3a/sony-a7r3a-shutter-sound/README.md)
