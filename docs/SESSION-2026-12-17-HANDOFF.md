# 2026-12-17 交接、踩坑与可复用方法

这是本轮会话结束后给下一次接手者看的“记忆”。目标和结论都在这里；细节分别指向
`docs/P5_RECOVERY.md`、`docs/HARDENING.md` 和 `docs/DEVICE-SESSION-RESULTS.md`。

## 0. 一页速读

- 项目：Sony ILCE-7RM3A（A7R3A）纯 RAM 扩展菜单。**不写 Flash**。
- 用户原始目标只是调优/修 bug、保持原作者可用流程；中途扩大到完整 fail-closed 加固，
  发现旧二进制全被门禁拒绝、又缺 P5/sysroot，造成一次明显的范围失控。
  最后已经通过“从相机取 sysroot + 从旧完整 `.so` 反推 P5 偏移”重建了**新的完整
  `build/addon_lut.so`**，不必再向作者要 P5 源码。
- **截至本记录没有在新版上做过实机注入**。所有“通过”都是离线验证，不代表相机安全。
- 本轮新增的重要安全决定：默认无 gate 配置跳过 `pb_focus`、`shutter_sfx` 及依赖
  `pb_focus` 的 `pb_wave`（仓库自身的实机记录有崩溃）。代码仍在 `.so` 中，需显式
  gate 才启用。详细原因见 §3。

## 1. 当前产物与状态

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `build/addon_lut.so` | 719,516 B | `119902C867CFFE39C29CF798409836F626BE245ACE690C4328F373C3B3CE1C27` |
| `build/a7r3_fl4_r3a.ko` | 26,320 B | `3F80489F69E44F5B7EBC71620C2A780068A6AB08E7CE60A99C6633EB295479B4` |
| `build/a7r3_fl4_r3a_probe.ko` | 22,828 B | `E792EC05E6DF0076DAF3E8396E3D878ECFD8902B06367A800ECC0735EF380696` |

- `.so`：包含真实的 `dual_hud`、`pb_focus`、`shutter_sfx`、`frame_mask`；强未定义 0，
  含四个 `.so` 加固标记，`deploy_ram.validate_arm32_shared_elf` PASS。
- 两个 `.ko`：`require_hardened_kernel_module` / `require_hardened_probe_module` PASS。
  旧 `dist/`、`prebuilt/` 未动，仍会被新主机拒绝。旧 `build/addon_lut_reduced.so`
  是中间实验品（禁用模块的桩），已经被完整产物取代。
- `-Release` / `-Core` 也已编译验证，新全量宏 `A7R3A_FULL_BUILD` 只给完整构建；
  防止弱桩 `-1` 被入口当成致命失败。
- 当前工作树有大量未提交修改与新文件；**没有 git commit**。
- 离线回归：84 个 Python 测试通过；C `tests/test_lifecycle.c` 通过；
  `build.ps1` / `test.ps1` PowerShell 解析 0 错误。

### 固定环境事实（本机）

- 相机：`ILCE-7RM3A`，CameraInfo serial `05087640`，modelCode `0032853125`，
  fw1.00 / build `37161_01.2021032401`。
- 正常 MSC 节点 `054C:0D99` 之前是用户用 Zadig 绑的 WinUSB（`oem250.inf`）。
  进入 Service Mode 后节点 `054C:0336`；最初 libusb-win32 1.4 打不开，
  后来用 Zadig UI 绑 WinUSB 成功（最后看到 `USBDevice` / `oem254.inf`），
  `usb.core.find` 可打开为 `SonySenserDevice`。
- 失败尝试在 Windows 留下 `oem251`–`oem253` 等临时 libusb-win32 包；
  `build/driver_backup.json` 的基线只含 `oem250.inf`。清理这些包前不要在 Service
  Mode 上乱删驱动。**相机最后是 Service Mode/可能已自动休眠；重新使用先拔电池
  10 秒再开机**。若需要再次进入 Service Mode，`0D99` 的 WinUSB 可发认证切换，
  但切到 `0336` 后要确保它绑定 WinUSB；`wdi-simple` 的 `-t 0` 在这台机器上实测
  仍装成 libusb-win32，不可信。
- `sysroot/` 已从相机 `/lib` 只读提取（三份都被 `.gitignore` 忽略）：
  - `libc-2.11.2.so` 984,292 B，SHA-256 `2B294F4C256AEBB2746CACDDEFC39C33C448A0D7F18C2813DAA54109C445B910`
  - `libdl-2.11.2.so` 13,976 B，`703D7586A8561E1D33CB12ED43C840DE40AAC39001095443D4DEFA9044A5866A`
  - `libpthread-2.11.2.so` 67,996 B，`1B7D3584AE296DAFA91C5C61C782299B4B0998452D1D4452A5C58DC5168DE87D`
- 本机 Zig：`C:\Users\yu610\AppData\Local\uv\cache\archive-v0\QFdHK_Bs-OFBaVc9\Lib\site-packages\ziglang\zig.exe`（0.17.1）。
  ARM GCC/LD：`C:\Users\yu610\.sifli\tools\arm-none-eabi-gcc\14.2.1\bin\arm-none-eabi-{gcc,ld}.exe`。
  路径可能随机器变化，找不到时搜索 uv cache / `.sifli`。

### 建议的构建命令

PowerShell 5.1 需 `-ExecutionPolicy Bypass`；Zig 缓存放工作区内，否则默认缓存目录可能 AccessDenied。
`build.ps1` 的默认 P5 查找已包含 `tools/recovered_p5`，无需再传 `-P5`。

```powershell
$env:ZIG_EXE = 'C:\Users\yu610\AppData\Local\uv\cache\archive-v0\QFdHK_Bs-OFBaVc9\Lib\site-packages\ziglang\zig.exe'
$env:ZIG_GLOBAL_CACHE_DIR = (Join-Path (Get-Location) 'build\zig-full-global')
$env:ZIG_LOCAL_CACHE_DIR  = (Join-Path (Get-Location) 'build\zig-full-local')
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\build.ps1 -Out (Join-Path (Get-Location) 'build\addon_lut.so')
```

内核模块（写 `kmod/fl4/build` 可能被本机 ACL 拒绝，需提升文件权限）：

```powershell
$env:ARM_GCC = 'C:\Users\yu610\.sifli\tools\arm-none-eabi-gcc\14.2.1\bin\arm-none-eabi-gcc.exe'
$env:ARM_LD  = 'C:\Users\yu610\.sifli\tools\arm-none-eabi-gcc\14.2.1\bin\arm-none-eabi-ld.exe'
cmd.exe /c kmod\fl4\build.cmd
```

## 2. 这一轮真正解决了什么

### 主机/流程

- `host/usb_runtime.py`：pyusb 默认找不到随包 libusb DLL 时自动安装 bundled 后端；
  修复“有设备但 `usb.core.find` 返回 0”。
- Windows 驱动还原则只删除本工具基线之外新增的 Sony libusb INF；写备份/还原失败时
  退出码和保留标记不再骗人。
- `merge_port.py` 的诊断报告写入改为非致命；本机 `tools/` ACL 只让读、不让 Python
  新建 `merge_report.json`，否则成功 rebase 后构建会假失败。
- `build.ps1` 自动发现恢复的最小 P5 偏移表；`.ps1` 必须 UTF-8 **BOM** + CRLF。

### P5 / sysroot

- `tools/recovered_p5/offsets.h` 是最小 `#define` 字典，不是 P5 源码。
- 从旧 `dist/addon_lut.so` 的符号/DWARF 与 `arm-none-eabi-objdump -d -l` 逐条解码：
  53 个常量，18 个与 R3 不同，34 个确认不变，1 个（`VU2_GET_DISP_TYPE_REAL`）
  在 port patch 后已不使用，保留 R3 值。
- 细节与证据在 `docs/P5_RECOVERY.md`。特别注意：`VU2_GET_DISP_TYPE_GOT`
  (`0x008CCB1C`) 在 A7R3A 属于 `WrapperSettingUtil`，不是我们的槽；即使它作为宏
  仍在字典里，`port_patches.py` 已把 pb_focus 的指针置 NULL，**不要恢复它的
  writable check/save/restore**。`VU2_GET_DISP_TYPE_REAL` 同理未使用。

### 第二轮审查修掉的高风险项

1. **默认不启用已知崩的模块**：无 gate 默认跳过 `pb_focus`、`shutter_sfx`、
   `pb_wave`（`SDK_PB_SKIPPED_DEFAULT` / `SDK_SFX_SKIPPED_DEFAULT`）。旧实机记录见
   `docs/DEVICE-SESSION-RESULTS.md` §四；该文档与 `FEATURE-MATRIX.md` 对 `i4`
   的描述有冲突，**不要因为某句“已修好”就默认启用**。完整代码仍编入 `.so`。
2. **FL4 5 站点**：先 5/5 字节门控，然后才允许写第一个 site；不匹配一个就完全不写。
3. **I-cache 释放窗口**：在 `stop_machine` 回调里（释放其他 CPU 前）清 D-cache 后
   立即广播 `ICIALLUIS`（`clean_patch_dcache` / `bulb14_write_words`）；外部
   `on_each_cpu(invalidate_instructions)` 保留。STAPLE 原本已有 ICIALLUIS。
4. **sys_call_table 可见性**：写/回滚 write 槽后 `on_each_cpu(clean_dcache_line_is)`
   做全核 `DCCIMVAC + dsb`；不是只 clean 本核。
5. **BULB14**：失败回滚到失败前真实完整状态（`prev`）并同步 `bulb14_state`。
6. **HOT `0x261`**：未全部 LOAD 且有合法 adjust 参数时返回 `-22`，不再当 ABORT
   成功清空；正常用户态失败的 ABORT 传 0，仍可中止。
7. **FB UAF**：ioctl 钩子一旦启用过，关闭/回滚时不再 `munmap`（映射保留到冷启动），
   因为恢复 GOT 不证明没有线程仍在旧钩子里；`a7r3_fb_close` 有
   `g_ioctl_installed_once` 守卫与 `SDK_FB_CLOSE_KEEPMAP=1`。清理链恒调用
   `fb_close`，覆盖仅开 `i4` 等隐式 `fb_open()` 泄漏。
8. **Dual HUD**：8 个 RecordPtr 槽满时不覆盖；卸载先逐条恢复原 `W0`，再恢复真实
   析构 GOT。实现由 `tools/port_patches.py` 作为后续补丁生成，vendor 保持 pristine。
9. **pb_focus 外来 GOT**：完全去掉 writable 检查、保存和恢复；宏仍可留存但不引用。
10. **生命周期顺序**：`TOUCH → GESTURE`、`DUAL → PB_FOCUS`、`PB_WAVE → PB_FOCUS`；
    触摸安装在可选模块之前启用。
11. **构建变体**：仅不带 `-Core/-Release/-Minimal` 的完整构建定义
    `A7R3A_FULL_BUILD`；精简变体 `full_features=0`，不会再因弱桩 -1 被中止。

## 3. 踩过的坑（下次直接避开）

### 目标与沟通

- **不要把“调优、改 bug”擅自升级成“重做兼容性策略”。** 第一轮加了严格标记门，
  导致作者旧 `.so`/`.ko` 全部不能用；用户并不想这样。先保持现有可用流程，安全
  加固要有限度并先说明代价。
- 用户说“原作者的本来就可以用”时，不应反复要求用户补私有源码；先穷尽本地资源
  （uv 缓存里的 Zig、旧 `.dist` 的 DWARF、可只读提取相机 sysroot），再提出真正
  缺什么。实际证明 P5 源码不需要拿到，只要常量表就能重建。
- 文档可能自相矛盾：`DEVICE-SESSION-RESULTS` 说 VSPB / sfx 仍崩，`FEATURE-MATRIX`
  却说 i4 已修好。**按最坏证据办事，用显式 opt-in，不把未再验证的功能放默认。**

### 相机/USB

- 在 Windows 上 `Get-PnpDevice`（非管理员）可能误报“无设备”；`pnputil
  /enum-devices /connected` 更可靠，pyusb 枚举是最终打开验证。
- WinUSB 与 libusb-win32 是不同驱动；本项目 `wdi-simple.exe` 的 `-t 0`
  在所用构建里实测仍装出 libusb-win32（`Class = libusb-win32 devices`）。
  不要用它来装 WinUSB；需要 Zadig 选择 WinUSB（或自己处理签名 INF）。
- Zadig 的 "List All Devices" 勾选状态会在新进程里变；看不到设备先确认该选项，
  不是安装失败。设备列表需要切换菜单（`WM_COMMAND 40004`）或重启 Zadig 刷新。
- Service Mode 相机会在一段时间无操作后自动休眠/退出；**要在一分钟内完成一步，
  或写等待脚本/后台作业**。快速连续 UAC 脚本会输给别人先完成。
- `Start-Process -Verb RunAs -Wait` 会等该进程的所有 descendants，包括之后保持
  打开的 Zadig；工具调用会看似挂住。启动长驻提权 watcher 时要挂在**受管后台
  job** 里，否则命令返回时子进程也会被终止（日志只剩 `WAITING`）。
- 不要用“看到 pnputil 输出含成功字样”当结束：系统是中文时 `pnputil` 输出是
  “类名/状态”，英文 regex 会假负面；最终判据是 `usb.core.find`/打开设备。
- Windows 会用旧缓存的行；改驱动/模式后确认 PID 真的变了，不要重放不确定输入。

### 取证、提取、反推

- `libdl-2.11.2.so` 只有 13,976 B；用“>=64KB 且 ELF”作校验会把正常库误杀。
  合理下限应约 4KB，并检查 ELF magic、MD5/大小一致。
- 读出来的库要放 `sysroot/` 才可链接；普通权限写 `sysroot` 可能被 ACL 拒，
  提升权限即可。服务模式读取要 `require_model=False`（已经由前一步 CameraInfo 校验）。
- 反推 P5 常量时不要只看字节 pattern：`movw`/`movt` 成对解码；用函数、参数顺序、
  相对字段和表项交叉验证。`frame_mask` 的 8 个值旧二进制就是 R3 原值，数据段
  不支持它们在该机生效；仍应保持 `addon_grid` opt-in，不要因“能编译”当已验证。
- `VU2_GET_DISP_TYPE_REAL` 是 mid-function 毒地址，源码 patch 已把它写死 0；
  修复 PB 时不要“帮它恢复”。
- 旧 `.so` 里可能同时有旧源码和旧硬件验证，它不能证明新编译的 hook ABI 可用。

### 构建/环境

- `build.ps1`/`test.ps1` 修改后必须保留 **UTF-8 BOM + CRLF**；`apply_patch` 会
  剥 BOM，需用 Python 重写后再跑 PowerShell Parser。
- 默认 Zig cache 会在用户目录找临时文件并报 AccessDenied；设置
  `ZIG_GLOBAL_CACHE_DIR`、`ZIG_LOCAL_CACHE_DIR` 到 workspace。
- 直接执行 `.ps1` 会被 ExecutionPolicy 拒绝；用 `powershell.exe -ExecutionPolicy
  Bypass -File`。在 PowerShell 里 `$args` 是自动变量，脚本参数最好换名。
- `tools/merge_report.json` 只是诊断。Python 在本机 `tools/` 新建文件被 ACL
  拒绝会导致成功 rebase 后 exit1；改为 warning 后保留 exit0。
- 修改 `kmod/fl4` 源码后构建写 `kmod/fl4/build` 需要提升权限；只构建，不要因
  PermissionDenied 去改源的写权限策略。
- 构建源里允许剩下的 `TODO(rebase)` 只有未编译的 `legacy/a7r3_entry_cert.c`；
  最终编译列表出现任何 TODO 都应 stop。
- 重新构建后哈希一定变；文档里旧哈希要一起更新。

## 4. 还欠什么 / 别越界

- **本版从未上机**。推荐顺序：断电重启相机 → 仅只读探针 →
  确认 dmesg 的 `FL4_PROBE_5_OF_5_READ_ONLY` → 真实 `.ko` 的 `installed 5/5 hooks`
  → 基础 `.so`（只默认安全模块） → 逐项 opt-in。
- `pb_focus`（尤其 VSPB 槽）与 `shutter_sfx` 仍是已知实机崩溃路径，默认不装。
  要再测，必须单独 gate、备用机/可恢复场景，出现异常立即停。不要同时全开。
- 未修完的残余：
  1. 进程级 SIGSEGV/SIGBUS/SIGILL 处理器里调用 `pthread_exit` 不是 async-signal-safe；
     它只在已发生严重错误后执行，本轮没有轻率改变故障策略。
  2. `shutter_sfx` worker 启动/停止握手仍有竞态（安装返回与线程 `running=1` 之间、
     400ms 等待超时后仍清 installed）。默认不启用，显式 opt-in 仍属实验。
  3. `frame_mask` 的 8 个偏移实际仍是 R3 值/未能证明在 R3A 有效；保持 `addon_grid`
     opt-in，别用新哈希声称已修好。
  4. `site_restore` 在 probe_kernel_write 总失败时仍只能留下 DIRTY 并靠“保持模块
     加载 + 绝不打印 installed 5/5”；没有魔法能保证混合指令安全，实机遇此立即冷启动。
- 不要 `rmmod a7r3_fl4`（无 exit）；FL4 只能冷启动清。`addon_live` 是注入前写的，
  同开机只可一次；异常 qutting 后应停手，不要连续重试。
- 本轮没有向相机写入任何固件/hook；只做了 Service Mode 只读提取与驱动绑定。
  任何实机注入都要用户明确同意并先完成上述检查。

## 5. 下次开工的最短路径（能力清单）

```text
1) git status / git diff --stat；先读 AGENTS.md、本文件、HARDENING.md、P5_RECOVERY.md。
2) 相机基线：pnputil /enum-devices /connected；pyusb backend 是否非空 → 查 host/usb_runtime.py。
3) 读 only：CameraInfo ± 服务模式；确保服务模式节点用 WinUSB；注意自动休眠与 UAC。
4) 更改：
   - C 内核源码 → ARM GCC build.cmd → 校验 .ko marker → 更新 build/。
   - 用户态 → build.ps1（默认找 tools/recovered_p5）→ undef_check → validate_arm32_shared_elf。
   - vendor 源改动一律放 tools/port_patches.py，不要改 vendor/；避免重复打补丁。
5) 测试：python -B -m unittest discover -s tests -p 'test_*.py'; C lifecycle test；
   PowerShell Parser；git diff --check。
6) 上机前：先 probe 再真实 .ko；不要默认开 pb_focus/shutter_sfx；任何异常记录最后 SDK_*。
```

已有更早的硬件经验在 `docs/LESSONS.md`（尤其“delta 只用于验证，不用于定位”“解不出
就标未定位”）；本轮新增的跨会话经验就是本文件。
