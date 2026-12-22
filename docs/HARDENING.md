# 2026-12-17 加固记录（仅源码与离线验证）

> **最新状态（2026-12-19，V1.81）：** 已并入 A7R3A-customized 的
> LUT 锁/扫描修复、dual HUD A7R3A WID/payload、三组偏移纠错和 opt-in 屏幕校色。
> `build/addon_lut.so` 为 1,858,156 B，
> SHA-256 `814D50826813FA0EE4B1A9F7C08AAF77CFD11210770B20363EB60B66EA4A63A5`；
> FL4 `.ko`/探针仍是下列 12/17 构建，未改动。**这些新产物全部未上机验收。**
> 屏幕校色默认不装，仅完整构建 + `/tmp_bt/addon_dcal`；详见
> [PORT-V1.81.md](PORT-V1.81.md)。下方 12/17 的旧哈希/说明是当时记录，
> 最新偏移纠错覆盖了其中把旧 `.so` 恢复值当作已验证 ABI 的部分。
>
> 旧的 `build/addon_lut.so`（719,516 B，SHA-256 `119902C8…CE1C27`）包含真实
> `dual_hud`/`pb_focus`/`shutter_sfx`/`frame_mask` 模块，但**默认不安装**有实机
> 死机记录的 `pb_focus`/`shutter_sfx`/`pb_wave`；需显式 `iN` gate 才启用。
> `build/a7r3_fl4_r3a.ko`（`3F80489F…95479B4`）与
> `build/a7r3_fl4_r3a_probe.ko`（`E792EC05…380696`）是复核修复后的 ARM 构建。
> 探针须通过 `--probe-kmod` 使用。`dist/`、`prebuilt/` 仍是加固前旧构建，
> 新主机脚本会拒绝。所有离线通过都不等于实机安全证明；先跑只读探针与逐模块验收。

## 0. 第二次复核补丁（P5 恢复后）

- FL4：五个 av-cam 站点**先全部通过字节门控，再写第一个 site**；少一个只报错，
  不再先写 1–4 个再回滚。`clean_patch_dcache()` 与 `bulb14_write_words()` 在
  `stop_machine` 回调内给出广播 `ICIALLUIS`，避免释放其他 CPU 后仍执行旧 I-cache；
  `sys_call_table[__NR_write]` 写后对全核做 `DCCIMVAC + dsb`。
- FL4：BULB14 失败回滚目标改为失败前的真实完整状态，并同步 `bulb14_state`。
  HOT 上传中 `0x261` 在未全部 LOAD 时不再被静默当 ABORT 成功；有效 adjust 参数
  但未就绪返回 `-22`（正常用户态失败 ABORT 仍传 0）。
- 用户态：`pb_focus` 不再把 A7R3A 上属于 `WrapperSettingUtil` 的
  `VU2_GET_DISP_TYPE_GOT` 当自己的槽：不检查、不读、不保存、不“恢复”它。
- 用户态：`dual_hud` 的 8 个 `RecordPtr` 备份槽满时不再无备份覆盖；卸载时先恢复
  所有仍被改写的记录，再恢复真实析构 GOT。
- 用户态：FB ioctl 钩子一旦启用过，退出/回滚时**不 munmap** 显示内存（保留到冷启动），
  因为恢复 GOT 后仍可能有原生线程停留在旧钩子里；50 ms sleep 不是排空证明。
  从未装过 ioctl 钩子的失败路径仍正常 unmap/fd 清理。清理链始终调用 `fb_close()`，
  也补齐了仅开 `i4` 等隐式 `fb_open()` 的泄漏。
- 入口：无任何 `iN` gate 的默认配置跳过 `pb_focus`、`shutter_sfx`、`pb_wave`
  （记录在本仓库 `DEVICE-SESSION-RESULTS.md` 的已知崩溃路径），完整代码仍在 `.so`
  中；只由显式 gate 重新启用。触摸在可选模块之前启用；卸载顺序改为
  `TOUCH → GESTURE`、`DUAL → PB_FOCUS`，与函数调用依赖一致。
- 构建：`A7R3A_FULL_BUILD` 只赋予无 `-Core/-Release/-Minimal` 的完整构建；
  精简变体不会把未编入模块的弱桩 `-1` 当致命失败。已编译验证 Core/Release 变体。

## 1. 卸载/重注生命周期

- 入口用位图记录每一个**实际尝试安装**的模块；可选模块的卸载不再依赖已废弃的
  `addon_new` 门。清单与固定卸载顺序在 `local/a7r3a_lifecycle.h`，C 回归测试保证
  每个模块位恰好出现一次且没有遗漏。
- 先移除依赖方，再撤销基础设施；显式退出与“安装中途失败”共用同一套
  `retire_modules()`。安装失败会尝试撤销已安装的部分并删除 `addon_live`。
- 预检失败、dry-run 不再写 `addon_live`；预检失败会在安装任何钩子前返回。
- 正常退出时由相机侧逐项撤销，删除 `addon_live` / `addon_quit` 后写
  `/tmp_bt/addon_quit_done`。主机最多等 6 秒，只有看到确认才清理 `/tmp_bt/addon_*`
  门文件（保留 `addon.log`）；超时返回非零并保留 `addon_live`，严禁同开机重注。
  该确认证明 worker 已完成 remover 调用；它不是对每条固件 hook 的独立硬件回读，
  少数 remover 内部仍有短暂异步等待，仍应按 `Quit` 提示把异常视为需要冷启动。
- 可选功能与 UI 60fps 只在完整默认掩码 `0x7f`（未设置任何 `iN` 门）下安装。
  显式 `-Gates i1,i2` 只安装这两个核心模块，不会再偷偷带上手势/LUT/WiFi/STAPLE。
- `--quit` 只清用户态 `.so` 及其状态。FL4 `.ko` **没有 exit、不能 rmmod**，这是
  为避免卸载后悬空跳转而保留的设计；换 `.ko` 仍必须冷启动。

## 2. 机型/固件与安装成功判定改为 fail-closed

- 删除原来对不存在的 `SonySenserCamera.getModel` 的 `getattr` 检查（该分支实际
  从未执行）。现在只认相机扩展协议 `SonyExtCmdCamera(dev).getCameraInfo()` 返回
  的 `modelName`（通过 MSC 设备的 `SonyExtCmdCamera` 包装查询），并用带词边界的
  正则精确匹配 `ILCE-7RM3A`；`ILCE-7RM3` 不再通过。
- 正常注入必须先处于大容量存储模式，以便在切 Service Mode 前读 CameraInfo。
  已处于 Senser 节点时读不到 CameraInfo，默认拒绝；只有开发者显式 `--force`
  （test.ps1 的 `-Force`）才能绕过，并且不会再拿 PnP/驱动生成的名称当证明。
- 一次 `test.ps1` 中，先跑的 `--kmod` 进程在 MSC 阶段完成 CameraInfo 校验；
  切换为 Senser 后，它把本次会话的证明通过 `--model-verified` 传给 `--so`。
  这个参数只应来自同一脚本流程，不是用户可长期信任的身份凭据。
- Windows PnP 名称只作候选提示：明显是 ILCE-7RM3 的错误名称会被提前拒绝，
  但 PnP 名称本身不再被当作通过依据。
- `.so` 的 `preflight()` 现在返回坏行数；任何 `SDK_PF_BAD != 0` 会在安装首钩子
  前 `SDK_PREFLIGHT_ABORT`。每个安装函数返回非零都会回滚并停止。
- FL4 内核模块现在要求 **5/5** 个站点全部匹配；不满足会回滚并返回失败。若一次
  部分写入后的回滚本身也无法回读验证，模块会故意**保留已加载**（返回 0、但绝不打印
  `installed 5/5 hooks`），避免内核释放仍被跳转引用的代码；该状态要求冷启动。
  test.ps1 / `r3a_inject --kmod` 都必须看到内核打印 `installed 5/5 hooks` 才继续
  注入 `.so`，否则中止本轮，不会凭 `RC_0` 声称成功。
- 菜单 `.so` / 内核 `.ko` 内嵌了加固标记。`deploy_ram.validate_arm32_shared_elf()`
  与 `r3a_inject --kmod` 会拒绝缺少标记的旧二进制，避免改好主机却误用旧构建。
- 只读探针有**独立入口与独立标记**，不能用 `--kmod` 冒充真实模块：
  `python host\r3a_inject.py --probe-kmod <新构建的 a7r3_fl4_r3a_probe.ko>`
  （或 `python host\kmod_load.py --probe <探针.ko>`）。它只接受探针的
  `A7R3A_FL4_PROBE_READ_ONLY_HARDENED` 标记和 `probe done 5/5 matched, nothing written`
  结果；探针按设计以 `-22` 结束并由内核卸载，所以非零 insmod 返回码在此模式下是预期值，
  成功后只打印 `FL4_PROBE_5_OF_5_READ_ONLY`，绝不打印真实模块的 `FL4_READY_5_OF_5`。

### 仍存的限制

主机侧尚未直接读取并断言固件 build `37161_01.2021032401` 的唯一指纹；现有协议
`getCameraInfo()` 只提供 modelName / plist / modelCode / serial，未确认 plist
包含 build 字段。当前防线是“精确机型 + 预检中止 + 各 hook 自己的运行时字节门 +
FL4 原子 5/5 + 安装失败回滚”。在获得明确固件指纹并写入代码前，仍应把新构建视为
需要备用机验收的实验件，不应宣称已能证明固件版本完全匹配。

## 3. Windows 驱动与内核钩子

- 驱动管理器在第一次改动前保存 `build/driver_backup.json` 作为所有权基线；之后
  只删除“当前存在但基线中不存在”的 Sony libusb/libusb-win32/libwdi INF。
  基线缺失时拒绝自动删除。不能再像旧实现那样一次清掉机器上所有 Sony VID_054C
  的 libusb 包（可能误伤其它 Sony 设备/其它工具安装的驱动）。
- 失败/异常/中断回滚：`test.ps1` 在 auto-bind 之前就置 touched，并用
  `try/finally` 统一调用 `Restore-DriverIfBound`；未确认还原成功会保留所有权记录。
- `zadig-2.8.exe` 现在真正核对 SHA-256（旧函数只看文件大小）；执行
  `wdi-simple.exe` 和安装随包 libusb-win32 1.2.7.3 前也会逐个核对 INF/CAT/SYS/DLL
  的 SHA-256。当前仓库这几个哈希已实际核对一致。
- FL4 `write` 控制入口统一要求 `CAP_SYS_ADMIN`（旧代码只在 LOAD/CATALOG 检查）。
  主补丁路径必须拿到 `probe_kernel_write`，不再允许失败后回退到裸写只读页。
- BULB14 写 6 个半字时检查写入结果，失败或回读不符会尝试恢复旧 96 字节，并在
  stop_machine 返回后（无论成功失败）统一失效各核指令缓存；D-cache clean 覆盖
  96 字节的每一个 cache line。STAPLE 的写入通道去掉裸写回退，部分写入/回读不符
  都会尝试回滚，并在返回后刷新各核指令缓存。
- 新增自愈只针对本模块自己写入/回滚失败后留下的“已知字节混合态”（BULB14 的
  `bulb14_dirty`、STAPLE 的 `staple_dirty`，而且 STAPLE 按站点偏移逐字节判断）；
  未知固件字节仍保持拒绝，不能把它当通用绕过。另修复 HOT 目录协议的控制字重叠：
  BEGIN+count 与 SEL+0、SEL+32 与 COMMIT、SEL+33 与 ABORT 的歧义（此前 1–63 个
  look 的 SEL+0 返回 `-16`，32+ 的 COMMIT/ABORT 被误判），ABI 数值不变；该修复
  尚无实机验证。HOT 参数高位校验改为 `arg >> 29`（strength10 占 5 位，160%–200%
  会合法置 bit28），此前会误拒高强度的热重载。

## 4. 日志判定、离线验证与构建

- `tools/addon_log.py` 不再把任意非空文件判成 PASS。它要求存活标记、预检
  `SDK_PREFLIGHT_BAD=0` / `SDK_PF_BAD=0`；任何 `SDK_INIT_ABORT*`、
  `SDK_PREFLIGHT_ABORT`、`SDK_ALREADY_LOADED`、`SDK_FAULT=`、触摸探针失败都会失败；
  完整掩码还必须有 `SDK_TAB7_INSTALLED=1`。入口在所有模块安装完成后才写终态
  `SDK_INSTALL_COMPLETE`，裁判要求它；dry-run、部分 `iN` 门、已 clean quit 或未
  完成安装只返回 WARN（非零）而不是准入 PASS。test.ps1 在注入后轮询到终态/失败
  标记或超时（默认 60 秒，可用 `A7R3A_VERDICT_TIMEOUT_SEC` 设为 5–300 秒），
  不再用单次早期快照判失败；超时会明确提示“可能仍在初始化”，不会谎称成功。
- `test.ps1` 不再把 WARN/FAIL 当“建议”，只有日志校验退出 0 才打印绿色成功。
  PowerShell 5.1 `Tee-Object` 曾写出 UTF-16 日志而裁判按 UTF-8 读；现在写日志改为
  显式 UTF-8 无 BOM，裁判也兼容旧 UTF-16/BOM 日志。脚本的错误返回码会正确传播，
  `finally` 统一收口驱动还原；`kmod` 步骤同时检查进程退出码与相机侧独立打印的
  `FL4_READY_5_OF_5`，失败提示中的文本不再可能被误认成成功确认。若驱动还原失败，
  `finally` 覆盖原本的 exit 0，避免成功退出码掩盖残留驱动。
- 新增 `tests/test_offline.py`（身份解析、日志判定、驱动所有权、二进制哈希、
  加固标记、Python 语法）、`tests/test_lifecycle.c`（卸载清单完整性）、
  `tests/test_kernel_source_guards.py`（内核 fail-closed 合约的源码静态守护）。
  新增 `.github/workflows/offline.yml` 与 `tools/check_release_hashes.py`；它们不连接相机。
- `build.ps1` 不再引用开发者个人路径的 Zig 候选，Python 可用 `A7R3A_PYTHON` 指定；
  `kmod/fl4/build.cmd` 可用 `ARM_GCC` / `ARM_LD` 覆盖。**外部 P5 源码树和从自有
  相机提取的 sysroot glibc 仍然是 `.so` 重建的外部前置**：前者提供 CARRIED 偏移，
  后者提供链接所需符号。本仓库仍不能独立离线重建正式 `.so`；详见
  [sysroot/README.md](../sysroot/README.md) 和构建脚本的错误提示。
- 文档/许可：README、LICENSE.md 已改为“混合许可”描述，不再笼统称全部 MIT；
  `test.ps1` 版本横幅更新为 V1.80。历史文档中的旧实验结论（例如
  FEATURE-MATRIX 中“音效已知崩”）未必代表当前状态，应以最新源码和实机日志为准。

## 上机前的安全顺序（建议）

1. 只做离线验证：先运行 tests 和哈希脚本，确认通过。
2. 准备独立、可接受风险的备用 A7R3A（精确型号与受支持 fw1.00），不要用主力机。
3. 用受控环境准备 P5 源码和 sysroot，重建 `.so` 与 `.ko`；核对新产物哈希。
4. 先只加载新探针/只读检查：运行 `python host\r3a_inject.py --probe-kmod <新探针.ko>`，
   必须看到 `FL4_PROBE_5_OF_5_READ_ONLY` 和 dmesg `probe done 5/5 matched, nothing written`；
   任一 MISMATCH 或缺少探针标记即停止。探针通过后，再加载新真实 `.ko`，确认 dmesg 明确
   5/5 且无 `gate FAILED`（CLI 应输出 `FL4_READY_5_OF_5`）；
   再注入新 `.so`，必须在状态日志里看到 `SDK_PREFLIGHT_BAD=0`、
   `SDK_FULL_DEFAULT=1`、`SDK_TAB7_INSTALLED=1` 后才继续。
5. 按 `docs/ACCEPTANCE*.md` 做状态切换回归（人/动物、休眠唤醒、开/关、切换模式）。
6. 验证 `test.ps1 -Quit` 出现 `addon_quit_done` 且日志 `SDK_QUIT_LIVE=0` 后才允许
   同开机重注；否则冷启动，不要强行删标记。

离线通过不等于实机安全；加固代码本身也需要人工复核后再进入真机步骤。
