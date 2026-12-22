# P5 缺失偏移的恢复记录

目标：在找不到原始 P5 源码树的情况下，重建当前完整功能 `addon_lut.so`。

> **2026-12-19 重要更正**：下文是 12/17 的恢复记录，不是最终真值。后续
> `A7R3A-customized` 的实机槽校验和运行日志反证了其中三组值（pb_focus 的
> FeaCore vptr、shutter_sfx 的 6 个 ObjSystemSound 值、frame_mask 的 8 个值及
> Thumb 位）。当前使用的修正值见 [PORT-V1.81.md](PORT-V1.81.md) 与
> `tools/recovered_p5/offsets.h`；下表已把已确认的行改为修正值。其余未逐项
> 复证的值仍只是“旧二进制里出现过”的候选，不是已验证 ABI。

## 结果

- 输入：`dist/addon_lut.so`（工作区原有的、完整功能的旧 A7R3A 构建；带符号表和 DWARF 行号信息）
- 工具：ARM GCC `arm-none-eabi-objdump -d -l` / `nm`；对逐条 ARM/Thumb 指令的立即数解码
- 恢复表：`tools/recovered_p5/offsets.h`，共 **53** 个 `CARRIED` 常量
  - 18 个与 R3 v3.10 基线不同
  - 34 个在旧二进制中与 R3 值相同（**只证明旧程序这样写，不等于 ABI 正确**）
  - 1 个 `VU2_GET_DISP_TYPE_REAL` 无法恢复，但构建补丁已不再引用它（见下）
- 12/17 的旧完整构建（已被 12/19 的 V1.81 取代）：`build/addon_lut.so`
  - 大小：719,516 字节（第二轮复核及 pb/sfx 进一步静态修复后的重建）
  - SHA-256：`119902C867CFFE39C29CF798409836F626BE245ACE690C4328F373C3B3CE1C27`
  - 含真实 `dual_hud` / `pb_focus` / `shutter_sfx` / `frame_mask` 模块，不再用禁用桩
  - 因 `DEVICE-SESSION-RESULTS.md` 记录了 `pb_focus`/`shutter_sfx` 的实机崩溃，
    默认无 gate 配置**不安装** `pb_focus`/`shutter_sfx`/依赖它们的 `pb_wave`；
    完整代码仍已编入，需显式 `iN` gate 才启用。其余模块默认行为不变。
  - 含四个新 `.so` 加固标记，`validate_arm32_shared_elf` 通过
  - `undef_check.py`：强未定义 0，弱引用 3
  - 最终参与编译的源文件中没有 `TODO(rebase)` 残留

复现构建（本机路径）：

```powershell
$env:ZIG_EXE = 'C:\Users\yu610\AppData\Local\uv\cache\archive-v0\QFdHK_Bs-OFBaVc9\Lib\site-packages\ziglang\zig.exe'
$env:ZIG_GLOBAL_CACHE_DIR = (Join-Path (Get-Location) 'build\zig-full-global')
$env:ZIG_LOCAL_CACHE_DIR  = (Join-Path (Get-Location) 'build\zig-full-local')
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 `
  -P5 (Join-Path (Get-Location) 'tools\recovered_p5') `
  -Out (Join-Path (Get-Location) 'build\addon_lut.so')
```

`tools/recovered_p5` 不是原始 P5 源码，只是一个最小偏移字典；`merge_port.py`
只从其中收集 `#define`，不会链接 P5 代码。

## 恢复方法

1. 对旧 `dist/addon_lut.so` 执行 `nm -n`，确认四个缺失模块的真实函数都存在。
2. 对 `dist/addon_lut.so` 做完整 `objdump -d -l`（同时保留 DWARF 源文件名/行号）。
3. 把 vendor 源码中每个缺失宏的使用位置映射到旧二进制的函数/基本块。
4. 解码该处的 `movw`/`movt` 整数对（如 `movw r1,#0xff4a; movt r1,#0x59` → `0x0059FF4A`）；
   地址为 `base + 常量`，因此直接把立即数作为新值。
5. 对由字段偏移构成的常量，用旧反汇编中实际访问的字段偏移确认：
   - `VU2_ENLARGE_OPEN_OFF = VU2_CUR_PB_BASE_OFF + 0x0a`
   - `VU2_MOVIE_PB_OFF = VU2_CUR_PB_BASE_OFF + 0x27`
   - `VU2_CONT_PB_GRP_OFF = VU2_GROUP_PB_STAT_OFF + 0x01`
6. `tools/merge_port.py` 的 `collect()` 读取这 53 个值；生成的 `build/src` 中每个定义带
   `/* CARRIED: was 0x... */` 注释。

## 主要变化（A7R3 v3.10 → A7R3A）

### `a7r3_dual_hud.c`（3/3 变化）

| 常量 | R3 旧值 | 恢复值 |
|---|---:|---:|
| LIBOBJ_PARSER_CALL_RET | 0x0059FECA | **0x0059FF4A** |
| VU2_LEVEL_ROUTE_REAL | 0x0017A0B1 | **0x0017A121** |
| VU2_GATE1_CALL_RET | 0x001AE78C | **0x001AE7FC** |

### `a7r3_pb_focus.c`

| 常量 | R3 旧值 | 恢复值 |
|---|---:|---:|
| MPR_FEACORE_PTR_OFF | 0x00874B4C | **0x008656B4** |
| MPR_FEACORE_VPTR_OFF | 0x00A0AF20 | **0x009F93D0**（12/19 纠错；旧恢复 C8 错） |
| MPR_FEACORE_SENDCB_REAL | 0x0050C675 | **0x004FD1DD** |
| VU2_VSPB_DTOR1_REAL | 0x001EAD39 | **0x001EADA9** |
| VU2_VSPB_DTOR2_REAL | 0x001EAD81 | **0x001EADF1** |
| VU2_VSPB_OPEN_REAL | 0x001F5A7B | **0x001F5AEB** |
| VU2_VSPB_CLOSE_REAL | 0x001F5B05 | **0x001F5B75** |
| VU2_VSPB_EXIT_REAL | 0x001F79BD | **0x001F7A2D** |
| VU2_CUR_PB_BASE_OFF | 0x00A6CD2C | **0x00A6CE7C** |
| VU2_ENLARGE_OPEN_OFF | 0x00A6CD36 | **0x00A6CE86** |
| VU2_MOVIE_PB_OFF | 0x00A6CD53 | **0x00A6CEA3** |
| VU2_GET_DISP_TYPE_GOT | 0x008CC9D4 | **0x008CCB1C** |
| VU2_GROUP_PB_STAT_OFF | 0x00A6E1E8 | **0x00A6E338** |
| VU2_CONT_PB_GRP_OFF | 0x00A6E1E9 | **0x00A6E339** |
| EXIF_BUF_SIZE | 0x20000 | 0x20000（旧二进制中直接以 `mov r3,#0x20000` 出现） |
| VU2_GET_DISP_TYPE_REAL | 0x003CDC45 | **未恢复；构建补丁把唯一使用处替换成 0，编译后不引用** |

### `a7r3_frame_mask.c`（12/19 纠错；旧恢复值不是真 ABI）

| 常量 | R3 旧值 | A7R3A-customized 修正值 |
|---|---:|---:|
| VU2_GRID_VT_DTOR1 | 0x0089BA30 | **0x0089BB78** |
| VU2_GRID_VT_DTOR0 | 0x0089BA34 | **0x0089BB7C** |
| VU2_GRID_VT_UPDATE | 0x0089BB70 | **0x0089BCB8** |
| VU2_GRID_DTOR1_REAL | 0x0048C3D1 | **0x0048C501** |
| VU2_GRID_DTOR0_REAL | 0x0048C41D | **0x0048C54D** |
| VU2_GRID_UPDATE_REAL | 0x0052DB39 | **0x0052DC69** |
| VU2_GRID_UPDATE_IMPL | 0x0052D8C1 | **0x0052D9F1** |
| VU2_GRID_HAS_DIRTY | 0x0052DAE1 | **0x0052DC11** |

### `a7r3_shutter_sfx.c`（仅 1 个变化，其余 25 个与 R3 相同）

| 常量 | R3 旧值 | 恢复值 |
|---|---:|---:|
| LIBOBJ_RECCNT_PARSE_REAL | 0x008640FD | **0x008641F5** |
| LIBOBJ_SYSSND_STOP_SLOT | 0x011E0BA0 | **0x011E0CB8**（12/19 纠错） |
| LIBOBJ_SYSSND_STOP_REAL | 0x0029283D | **0x002928BD**（12/19 纠错） |
| LIBOBJ_SYSSND_RESUME_SLOT | 0x011E0BC0 | **0x011E0CD8**（12/19 纠错） |
| LIBOBJ_SYSSND_RESUME_REAL | 0x00292721 | **0x002927A1**（12/19 纠错） |
| LIBOBJ_SYSSND_SUSPEND_SLOT | 0x011E0BC4 | **0x011E0CDC**（12/19 纠错） |
| LIBOBJ_SYSSND_SUSPEND_REAL | 0x00292571 | **0x002925F1**（12/19 纠错） |
| BKID_SILENT_SHUTTER | 0x01070B2C | 0x01070B2C |
| BIZ_ADFCH_SYS_SETTABLE | 0x0003B29D | 0x0003B29D |
| ADF_DEST_ID | 0x0058003F | 0x0058003F |
| BIZ_DMMCH_DTOR | 0x00035B55 | 0x00035B55 |
| BIZ_DMMCH_ALLOC_NEW | 0x00035C19 | 0x00035C19 |
| BIZ_PHYCMEM_CTOR | 0x0003179D | 0x0003179D |
| BIZ_PHYCMEM_GETLOG | 0x000315F5 | 0x000315F5 |
| BIZ_PHYCMEM_DTOR | 0x00031715 | 0x00031715 |
| FSYS_GET_DRV_FROM_PATH | 0x00016AF1 | 0x00016AF1 |
| FSYS_GET_DEV_MUTEX_ID | 0x00016A11 | 0x00016A11 |
| FSYS_UNLOCK_DEVICE | 0x00024F09 | 0x00024F09 |
| FSYS_SET_CONTEXT | 0x0002501D | 0x0002501D |
| FSYS_GET_MOUNT_DRIVES | 0x00017D71 | 0x00017D71 |
| FSYS_PRFILE_FSFIRST | 0x0002033D | 0x0002033D |
| FSYS_PRFILE_FSNEXT | 0x00020531 | 0x00020531 |
| FSYS_PF2_FOPEN | 0x0002CB85 | 0x0002CB85 |
| FSYS_PF2_FREAD | 0x0002CC31 | 0x0002CC31 |
| FSYS_PF2_FCLOSE | 0x0002C9F9 | 0x0002C9F9 |
| APP_UNIT_TYPE | 0x00070817 | 0x00070817 |

## 残余风险

- 这些数值来自旧 `.so` 的机器码，不是来自原始 P5 源码或官方头文件；构建通过、常量
  与旧产物对应，但**没有在本轮重新做实机功能验收**。
- 唯一未恢复的 `VU2_GET_DISP_TYPE_REAL` 在 `port_patches.py` 后已经写死为 `NULL`，
  只作为未使用的宏保留；如果将来移除 `A7R3A_PB_NO_DISPTYPE` 或去掉该补丁，它必须
  重新确认（原 R3 目标在 A7R3A 上本来就是 mid-function，不能直接使用）。
- 旧二进制中仍未被本轮合并编译的文件（`legacy/*`）有其它 TODO；它们不在
  `build.ps1` 的 full/Release/Core 源文件列表中，不进入最终 `.so`。

## 配套构建修复

`tools/merge_port.py` 的 `merge_report.json` 只是诊断输出。本机 `tools/` 目录
允许读但拒绝 Python 新建文件，原逻辑会在成功重排源码树后报 `PermissionError`。
现在改为写报告失败时只输出 warning、仍返回 0；已成功写出 `build/src` 和最终 `.so`。
