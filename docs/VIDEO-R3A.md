# 视频增强（批次 D）· R3A 站点与结构体证据

> 目的：把上游 v3.10 `a7r3_video_mod` 的移植依据写死，供下一个会话直接施工。
> 结论先说：**这一项不是"纯用户态"**，它有一半在内核模块（RTOS av-cam 内存补丁）里。
> 2026-12-13 已把 5 个站点与编码器参数块偏移全部在 R3A 固件上核实——**可以移植**，
> 但需要重编并重新注入 `a7r3_fl4_r3a.ko`。

---

## 1. 架构：为什么必须动内核

上游的设计分两层：

| 层 | 文件 | 作用 |
|---|---|---|
| 用户态 | `src/modules/a7r3_video_mod.c`（653 行） | 往原生「记录设置」列表里插入 19 个高码率档位；把「启用 / 超采 / GOP / 档位 / 编码」写进内核配置 |
| **内核** | `src/kmod/a7r3_fl4.c` + `a7r3_fl4_stub.c` | 在 av-cam 里挂 5 个 12 字节补丁，改写编码器的 param block（码率/GOP/level）与 DM 读出行（超采） |

用户态通过 `ioctl(A7R3_LUT_FD_VIDEO, ...)` 把 `A7r3VideoConfig` 交给内核；内核在编码器
入口处读取该配置并改参数。**没有内核这一半，菜单可以画出来但没有任何实际效果。**

## 2. 站点表（R3A 实测，逐字节命中）

映射关系：`VA = 0x635C6000 + av-cam.bin 文件偏移`（该基址来自本仓 `kmod/fl4/fl4.c`，
已用 5 个既有 LUT 站点交叉验证）。

| hook | R3 VA | **R3A VA** | 文件偏移 | 12 字节原指令 |
|---|---|---|---|---|
| enc 入口 | `0x639E1A4C` | **`0x639F04B8`** | `0x042A4B8` | `2d e9 f0 41 05 46 90 f8 04 38 88 b0` |
| cfg 入口 | `0x639E2608` | **`0x639F1074`** | `0x042B074` | `2d e9 f0 43 04 46 00 f5 dc 60 89 b0` |
| DM PAL | `0x639284AC` | **`0x63936F1C`** | `0x0370F1C` | `f8 b5 0d 46 31 4c 16 46 06 9f 7c 44` |
| DM NTSC | `0x63928580` | **`0x63936FF0`** | `0x0370FF0` | `f8 b5 16 46 47 4c 0d 46 06 9f 7c 44` |
| DM 24p | `0x63D2B88A` | **`0x63D3D718`** | `0x0777718` | `38 b5 14 46 04 9d 18 bb 04 2b 27 d1` |

五段原指令在 R3A `av-cam.bin` 里各命中 **1 次**（`bytes.find` 首个命中即唯一）。
恢复地址 = 站点 + 12，置 Thumb 位（例：enc → `0x639F04C4 | 1`）。

## 3. 结构体偏移（反汇编确认，这是上一轮没做的关键一步）

上游 trampoline 会读写两处结构体。在 R3A 的 enc 入口（`0x639F04B8` 起 2 KiB）反汇编里
逐个对上：

| 字段 | 上游用法 | R3A 反汇编证据 |
|---|---|---|
| `enc_obj + 0x6F8` | `stype`（==4 才改 4K） | `639f05ba: ldr.w r3, [r5, #1784] @ 0x6f8` ✔ |
| `start_param + 0x98` | GOP N（`strh`） | `639f07ea: strh.w r3, [r4, #152] @ 0x98` ✔ |
| `start_param + 0x9A` | GOP M（`strh`） | `639f07ea` 相邻 `@ 0x9a` ✔ |
| `start_param + 0xA0` | level（`strb`） | `639f084c: strb.w r3, [r4, #160] @ 0xa0` ✔ |
| `start_param + 0xAC/0xB0/0xB4` | tar/nal/cpb 三档 v1 | `639f08be/08dc/08fa` 的 `ldr.w` + `str.w` 三连 ✔ |

`enc_obj + 0x6EC/0x6EE`（宽高）上游只用于**日志**，R3A 该函数不访问这两个偏移；
移植时保留读取（同对象内，安全）但不要用它做判断。

> 结论：R3A 的编码器对象/参数块布局与上游假设一致，补丁可以照搬语义。

## 4. 边界：HEVC 不做

上游另有第 6 个 hook（cfg 入口，H.264 → HEVC 改写）与 `a7r3_hevc_mux.c`（MP4 mux 修补）配对：

- `a7r3_hevc_mux.c` 需要 libmpr 的 7 个 `xavcIfo_*` 地址；
- 这些符号在 R3A 的 `libmpr.so` **`.dynsym` 里一个都没有导出**（只能用字节模式重找）；
- 所以本轮**不做 HEVC**：用户态把 `A7R3_VID_FLAG_HEVC` 恒置 0，内核侧不装 cfg 站点，
  编码保持 H.264。菜单里「编码」一行隐藏或置灰。

## 5. 施工清单（两段式）

### D1 · 内核（改 `.ko`，需要重新注入）

1. `kmod/fl4/fl4_abi.h`：新增 `A7R3_LUT_FD_VIDEO 0x7E62`（本仓 `0x7E57..0x7E60`、`0x7E63`
   已用，`0x7E62` 空闲）、`A7r3VideoConfig`（16 B，`_Static_assert`）、`A7R3_VID_*` 常量。
   **不改** `A7R3_FL4_ABI_VERSION`：新增命令是纯增量，旧 `.so` 不受影响；
   用户态用 `query` 是否报错来判断内核支不支持。
2. `kmod/fl4/fl4.c`：4 个站点（enc + 3 DM）的 orig/patch 12 字节、
   `video_probe_live()`（4 段原字节全部匹配才允许开工）、`do_video_toggle()`
   （`stop_machine` + `flush_line` + icache 失效，照 bulb14 的写法）、ioctl 分支。
3. **不装 cfg 站点**（HEVC 不做），`A7R3_VID_FLAG_HEVC` 恒 0。
4. 硬门：`e_flags = 0x05000200`、`.bss` 体积记录、`arm-none-eabi-size` 对比、`.ko` 重编两次 SHA 一致。

### D2 · 用户态

1. `local/modules/a7r3_video_mod.c/.h`：上游整文件，把 CautionConfig 三个常量换成
   `a7r3a_offsets.h`（实测与 R3 **逐位相同**：`_ZTV39CmnViewSettingNodeMovieRecordingSetting`
   `0x9078D8`、`…PropertiesMovieRecordingSettingRoot` `0xA1AB28`、`CmnViewSettingNode::getSubNode`
   `0x673997`），删掉 HEVC 分支与 `a7r3_hevc_mux` 依赖。
2. 9 个图标资源 id 加运行时自检（`resmgr::getImageSize` 返回 0 的档位不注入）。
3. tab7 第 3 页「视频增强设置」二级菜单 5 行 + proc `0x7f29..`；串块 `0x7f010260..`。
4. **必须先做** `STR_SYN_END` 窗口修复（原 V1.79 提交：钩子只认 `<= 0x7f0101ff`，
   0x260 的串会再次渲染成空白行），否则重演 V1.78 的空菜单。
5. `entry` 安装/移除、弱桩、`build.ps1` 加源文件。

## 6. 风险与验收

- **风险等级最高**：站点补丁一旦装上，即使功能"关闭"也在编码路径上（trampoline 只做
  原序言 + 跳回），所以站点字节与恢复地址错一位就可能录不了像或卡死。
  缓解：4 段原字节全匹配才装；功能关闭时 trampoline 直接跳回原逻辑，不碰 param block。
- 验收：注入后先录 5 秒 4K，确认正常；再启用 200M 档位录 10 秒，比对文件体积；
  关闭后录 5 秒确认回到原厂；`SDK_VID_HITS/APPLIED` 计数与 `dmesg` 的 `a7r3_fl4:` 日志。
