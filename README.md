# A7R3A 拓展菜单 V1.82（首轮＋续测实机）

> 适用机型：**ILCE-7RM3A（A7R3A）**，fw 1.00 / build `37161_01.2021032401`
> 其它机型（A7R3 / A7M3…）偏移完全不同，程序会**拒绝注入**。
>
> **纯 RAM 注入 · 不写 Flash · 不碰固件文件**；拔电池即完全恢复。
>
> **最新构建（2026-12-28，V1.82 + v2.4.4 同步；未上机）**：参考仓库已拉到
> A7R3A-customized **v2.4.4**，移植 v2.4.3/v2.4.4 的差异：LUT 细节默认
> `-7 / 自动 / 0 / Type1 / 0 / 0 / 0`（bits `0x00000200`，state
> `00f90000000000`），切换 LUT 重置；`detail_reassert_fail` 16 次失败 latch
> 在成功恢复 / 显式 SET 后清零。`build/addon_lut.so`（1,987,028 B，SHA-256
> `56BE0CBD…F4721B5`）与 `build/a7r3_fl4_r3a.ko`（34,652 B，SHA-256
> `A54701B4…1DE83978`，需冷启动）已重建，尚未上机；详见
> [docs/PORT-V2.4.4-20261228.md](docs/PORT-V2.4.4-20261228.md)。
>
> **V1.82 基线（2026-12-21 晚，首轮＋续测实机）**：从 A7R3A-customized
> v2.4.2 移植 **LUT 细节完整栈**（PP Detail 七项 + Creative Style Sharpness
> 接管，FL4 ABI 3），并加入 LUT 冷启动自动扫描重试、SFX v2.2 状态加固、
> Fn 上下滑手势（opt-in）以及主机侧 PMCA/ARW 验证工具。该版已冷启后成对加载：
> **LUT Detail/CS Sharpness、自动扫描、第4页/浮窗 8+7 行、MENU 保留/取消、
> Fn 上下滑主路径已实机通过**。续测又通过 **dcal 9轴升级（旧预设/新轴/实时浮窗基础）**
> 与 **SFX v2.2（试听、电子快门触发、机械模式过滤）**。Fn swipe 在 ISO 较大向下
> 拖动的边界由用户接受；dcal 蓝增益单项、Fn对比日志级确认、SFX SD WAV 等未单独验收。
> 旧构建备份在 `build/pre-v244/`（addon 1,987,060 B `E793A3DA…`、FL4 34,620 B
> `B8DC9419…`）。LUT 细节需 `/tmp_bt/addon_lutdetail` 且必须与新 ABI3 FL4 成对使用，
> Fn 上下滑需 `/tmp_bt/addon_fnswipe`，两者默认关闭。细节和未验证边界见
> [docs/PORT-V1.82-CANDIDATE.md](docs/PORT-V1.82-CANDIDATE.md) 与
> [docs/DEVICE-SESSION-2026-12-21-V182.md](docs/DEVICE-SESSION-2026-12-21-V182.md)。
> 旧 `dist/`、`prebuilt/` 仍是旧构建，新主机脚本会拒绝它们。驱动切换会修改 Windows
> 驱动库（结束时会只还原本工具安装的包），因此“纯 RAM”仅指相机侧。
>
> **2026-12-28 菜单优化构建（SA2 五项 + 旧 R3 经典对焦包围；未上机）**：
> 已移植 langyazhifu/A7R3A-customized 的 `V1.80-SA2-v1.0`（EV·LUT 包围 /
> 延时摄影间隔定时 / 长按按键调 EV / SD 卡参数记忆 / 焦点记忆 A/B / 定时 B 门 HDR），
> 并把此前只在 `build/addon-label-work` 的 **旧 R3「包围对焦设置」** 升为默认
> 第 4 页第 1 行的「**经典对焦包围**」。菜单默认回到 **5 页**：第 3 页第 6 行 LUT 细节；
> 第 4 页 = 经典对焦包围 / 焦点记忆 A/B / 定时 B 门 HDR / 延时摄影 / 包围曝光·胶片包围 /
> 停止当前拍摄任务；第 5 页「操控与记忆」。原 SA2 的直驱版改名为「**直驱对焦包围**」，
> 默认隐藏，只有存在 `/tmp_bt/addon_sa_dof` 时才作为第 6 页出现（留给以后单独实测）。
> 两套现在互斥：一方运行中另一方灰显、无法启动；“停止当前拍摄任务”也会停经典版。
> 顺带并入 **快门音效默认均启用**、toast 编译开启；两个说明书文案均明确“只拍不叠图”。
> `build/addon_lut.so`（= `addon_sa2_opt.so`，**2,324,472 B**，SHA-256
> `38C2F2A5E1EE2CF13C8844DE1E4C7C96D6851861AFCC75F5A219A8AB85359C68`）+
> 同一 FL4（`A54701B4…`，34,652 B）已构建，**未上机**。详见
> [docs/SA2-PORT-20261228.md](docs/SA2-PORT-20261228.md)。
>
> **2026-12-28 最新构建：触摸优化 + 自定义快门音源（未上机）**：
> 分享包只有二进制、没有 touchfix-work 源码；按 README + 反汇编把以下改动重做进当前源码
> （不是逐字复制原候选源码）：右下角返回区缩到 **120×50**（x520–639 / y430–479）；
> 返回键改为 **60ms MENU 只发一次**并等界面变化（不再自动补发）；菜单打开期间原始触摸
> 不再重复交给原生 UI；顶部标签不合并点击；极短触摸的孤立抬起恢复 + 250ms 同位置去重；
> LUT 自动扫描只在进入第 7 类时触发。原候选归档在 `build/addon_touchfix_candidate31.so`。
> 当前 `build/addon_lut.so`（= `addon_sfx_alias.so`，**2,326,724 B**，SHA-256
> `691A6450F08B2F1AAC47C64EF6B388ABDDB5F87FEB2AF98DD5EF06E1198B3A93`）+ 同一 FL4
> 已构建，**未上机**。详见
> [docs/TOUCHFIX-MERGE-20261228.md](docs/TOUCHFIX-MERGE-20261228.md)。
>
> 同版还并入用户提供的 **34 个自定义快门/对焦 WAV**（`SHUTTER_SFX\`，全部为 16-bit 立体声
> PCM 44.1/48 kHz、0.20–1.42 秒，共 3,522,792 B）。快门音源 SD 上限从 16 提到 **63**
> （+内置 1 个 = 64），选项列表按实际文件数动态显示。**实机发现 PrFILE2 把非 ASCII SD
> 长文件名变成 `#`**：9 个中文名 WAV 已改用拼音 ASCII 文件名（WAV 内容不变），插件用
> UTF-8 别名表在菜单显示原中文名；ASCII 名 KM/DJ 不受影响。把 `SHUTTER_SFX\` 整个复制到
> SD 卡根目录即可；换过文件后点「刷新 SD 卡音效」。当前模块只在**快门开始**播放，没有单独的
> 半按对焦声触发链路。详见
> [SHUTTER_SFX/README.md](SHUTTER_SFX/README.md)。

把 [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu)（A7R3 v3.10）
移植到 A7R3A，并在其上加入 LUT 内核管线、实时浮窗、B门 14-bit RAW、**STAPLE 追踪 AF** 等扩展。

仓库：<https://github.com/1219864497a-tech/A7R3A-expanded-menu>

---

## 一、包含的功能

菜单在相机 **MENU → 第 7 个大类**，默认 **5 页**（第 3 页第 6 行 LUT 细节；第 4 页 =
经典对焦包围 / 焦点记忆 A/B / 定时 B 门 HDR / 延时摄影 / 包围曝光·胶片包围 / 停止当前
拍摄任务；第 5 页「操控与记忆」）。`/tmp_bt/addon_sa_dof` 存在时第 6 页出现“直驱对焦包围”。
下面这张表是 V1.82 的旧布局记录；当前布局以本文开头和
[docs/SA2-PORT-20261228.md](docs/SA2-PORT-20261228.md) 为准。

| 页 | 项目 | 说明 |
|---|---|---|
| **第 1 页** | EV 拨盘屏蔽 | 关掉机身 EV 补偿拨盘，避免误触 |
| | 水平仪 + 直方图双显 | 取景同时显示 |
| | **相册显示增强** | 二级菜单：**相册显示焦点位置**（关/小/大）+ **相册显示波形图**（关/绿色/白色，在相册信息页叠加 256×128 二维亮度波形） |
| | 菜单触摸 | 直接用手指点菜单（默认开）；取景页 Fn 栏的 2×6 格也能直接点选 |
| | **A5 上半屏滑动 = 后拨轮** | Fn 上层选项面板打开后，在**上半屏左右滑**就相当于转后拨轮（V1.75；曝光/闪光补偿方向保持直觉） |
| | UI 60fps 加速 | 缩短过场动画与按键延迟（默认开，可关） |
| | **B门 14-bit RAW** | 纯内存解锁；开长曝降噪时自动回落 12-bit |
| **第 2 页** | 快门音效设置 | 二级菜单：模式 / 音源 / 音量 / 试听 / 刷新 |
| | **STAPLE 增强** | 主体跟踪从 Bayes Tracker 换成 STAPLE，人脸与动物都生效 |
| | **5GHz WiFi** | 六档：关闭 / 自动 / 信道 36 / 44 / 149 / 161；纯内存切换，改完重开传输生效 |
| | 恢复全部默认 | 二次确认弹窗 |
| | **插件版本** | 只读显示：标题=版本号（当前 `V1.82`）；高亮时状态行显示 `内核 ABI · 菜单触摸开/关` |
| | **画幅遮罩（opt-in）** | 需 `/tmp_bt/addon_grid` 且模块安装成功，否则灰显；二级菜单可选 4:3 / 1:1 / 2.35:1 与半透明 / 纯黑 / 仅框线 |
| **第 3 页** | LUT 参数与浮窗 | 二级菜单 2 页：实时浮窗设置 + 强度/对比/饱和/高光/阴影/褪色 |
| | SD 卡 LUT 包 | 选 `全部` 或单个包（`.bin` / `.zplook` 可混放） |
| | LUT 风格 | 选一个 look 即生效；「关闭」恢复原生色彩 |
| | 刷新 SD 卡 LUT 包 | 重新扫描卡上的 `LUT\` / `ZVC\` |
| | **屏幕校色（opt-in）** | 仅完整构建且 `addon_dcal` 门存在时可用；二级菜单 4 页：启用/6 旧预设/原 5 轴（色温/色调/饱和度/对比度/伽马）+ 新 4 轴（色相/R/G/B 增益），均 −30..+30；另有 1/4 屏实时校色浮窗、长按快捷键、Fn 对比原厂/左右位置/S1 退出。只调机背 LCD/EVF，纯内存 VPH，不写 Flash/Backup；默认灰显 |
| | **EV 长按调曝光（opt-in）** | 仅完整构建且 `/tmp_bt/addon_evdial` 存在时可用；在第 3 页“长按按键调曝光补偿”选择关闭 / Fn / MENU / C1–C4 / AEL / 录像键；需同时开启 EV 波轮屏蔽 |
| | **SD 卡配置（opt-in）** | 仅完整构建且 `/tmp_bt/addon_config` 存在时可用；读取 `A7R3EXT\CONFIG.CFG` 并在设置变化 1.5 秒后写回，不写 Flash/Backup；仅支持 PRFILE/FAT 的 SD 卡 |
| **第 4 页** | **LUT 细节（opt-in）** | 需 `/tmp_bt/addon_lutdetail`、FL4 ABI3 且当前已选中 LUT；独立二级菜单两页：Level / Mode / V/H 平衡 / B/W 平衡；Limit / Crispening / Highlights。LUT 浮窗也增加第 8 行和 7 行详情页。每次实际切换 LUT 重置为 `−7 / Auto / 0 / Type1 / 0 / 0 / 0`（v2.4.4；bits `0x200`），同 LUT 重选保留手调 |

**另有**：实时 LUT 浮窗（长按 Fn 唤出，1/4 屏侧边）、触摸双指缩放 / 滑动、二级菜单滑动翻页、
右下角触摸返回；Fn 上下滑唤出/关闭需 `/tmp_bt/addon_fnswipe`（默认关闭）。

功能细节见 [docs/FEATURE-MATRIX.md](docs/FEATURE-MATRIX.md)、LUT 见 [docs/LUT-GUIDE.md](docs/LUT-GUIDE.md)。
把 `.cube` 一键转成相机 LUT 包：双击 `一键转换LUT.cmd`（默认自动并行、失败保护），
完整说明书见 [docs/LUT-CONVERSION.md](docs/LUT-CONVERSION.md)；自己做 `.cube`
（软件导出 / Python 模板 / 改已有 cube）见 [docs/LUT-AUTHORING.md](docs/LUT-AUTHORING.md)；
想直接上手，跟着带示例素材的 [docs/LUT-CONVERT-TUTORIAL.md](docs/LUT-CONVERT-TUTORIAL.md) 做一遍。

---

## 二、使用方法

### 1. 准备

| 项 | 要求 |
|---|---|
| 相机 | ILCE-7RM3A，电量 50% 以上或假电池供电 |
| 电脑 | Windows 10/11 64 位，PowerShell 5.1 或更高 |
| USB 线 | **数据线**（能传照片的那种），直连电脑，**不要用 Hub** |
| Python | **3.8+ 64 位**（依赖已随包在 `.toolchain\`，只是解释器要自己装；3.11 与 3.12 都实测可用） |
| 相机设置 | MENU → 设置 → **USB连接 → 大容量存储** |

### 2. USB 驱动：**一键注入自己管**（不用每次手动绑了）

一键注入现在的顺序是：**绑 `libusb-win32` 1.2.7.3（Zadig 2.8 同款）→ 注入 → 结束再还原成
Windows 原生驱动**。全部在那一次 UAC 提权里完成，不额外弹窗；成功或失败都会还原，
相机回到原生 `USBSTOR`，可以直接读卡。

- 驱动包随包在 `host\win_driver\drv\libusb-win32-1.2.7.3\`（INF / CAT / SYS / DLL 齐全，
  从 Zadig 2.8 装过的机器上导出）。一键注入用 `pnputil /add-driver` 装、结束 `pnputil
  /delete-driver` 删，不写注册表全局项；
- 装完会**用 libusb 真打开一次设备**做校验——libwdi 1.5.1 自带的 1.4.0 那种“装得上、
  跑不起来”会被直接拦下，不会带着坏驱动去注入；
- **第一次在这台机器上**（或系统重装后）如果自动安装失败（驱动签名证书还没登记），
  用随包 Zadig 2.8 手动绑一次即可，**之后永久全自动**：

  1. 双击（或右键 → 以管理员身份运行）**`host\win_driver\zadig-2.8.exe`**
  2. 菜单 **Options → 勾选 List All Devices**
  3. 下拉框选 **Sony 相机**（右侧显示 `USB 054C 0D99`）
  4. 驱动栏选 **`libusb-win32 (v1.2.7.3)`** → **Replace Driver**

- 想让驱动留着（下次注入更快）：在仓库根放一个空文件 `keep-driver.txt`；
  想读卡时删掉它，再跑一次 `test.ps1 -Restore`；
- 手动还原：`test.ps1 -Restore`；只看驱动状态：`test.ps1 -Status`。

> 注入后相机还在 Service Mode，驱动已经还给 Windows；想读卡时把相机断电/拔插回
> 大容量存储即可（不用再跑 Zadig）。

### 2.5 不想每次重新注入？一键固化（新手推荐）

双击根目录的 **`一键固化.cmd`**：自动准备 SD 卡、检查/备份并写入持久化入口，结束自动还原
Windows 驱动。**支持反复运行**：同版本不重写；旧版或残缺状态会先完整备份 `nflasha10`
（10–60 分钟），再用临时文件校验后原子替换，并保留 `/etc/A7R3PRE.PREV` 旧版回滚备份。
支持 `--restore-prev` 回滚 loader 和 `--uninstall` 卸载；操作步骤、状态表与安全边界见
[一键固化使用与安全指南](docs/ONE-CLICK-PERSIST.md)。

2026-12-28 已并入 **国行自动触发版 loader**（`prebuilt/oneclick-a7r3a-20261226/a7r3_auto_preload_cn.so`，
225,952 B，SHA-256 `dd718a0e…d50b14`）：不再依赖原厂「认证标识」入口。冷启动后约 5 秒
开始尝试，每秒重试，最长 300 秒；成功后等 1.5 秒再加载 FL4 和插件；若发现 `/tmp_bt`
被蓝牙服务挂成 1 MB tmpfs，会在原挂载上扩到 16 MB（≥4 MB 不缩小）。详见
[国行自动 loader 说明](docs/AUTO-LOADER-CN-20261227.md)。一键固化的默认插件/FL4 也同步为
当前构建：`addon_lut.so`（2,326,724 B，`691A6450…8B3A93`）与 ABI3 v2.4.4 FL4
（34,652 B，`A54701B4…`）；旧 `addon_lut_zh_label.so` 和旧 EXEC 版 loader 仍保留作回退。

### 3. 一键注入

双击 **`一键注入.cmd`**（会自提权，全程一次 UAC）。正常输出：

```
[OK] 型号校验通过：ILCE-7RM3A
[OK] USB 模式正确
[*] 相机驱动：需要时自动绑定 libusb-win32 1.2.7.3（Zadig 2.8 同款）...
[+] 0x054C:0x0D99 已绑定 libusb-win32 1.2.7.3（bus 1 / addr 7）
a7r3_fl4: installed 5/5 hooks ...
[OK] FL4 内核模块已加载
[OK] 注入成功：相机上按 MENU，第 7 个大类就是拓展菜单
[*] 注入结束：把相机驱动还给 Windows（可立即读卡/看照片）...
[+] 相机已恢复为 Windows 原生 USBSTOR 驱动。
```

> 顺序是**先驱动、再内核模块、最后菜单模块**；内核模块只改 RAM，未启用时全部直通。
> 驱动在注入结束（含失败）时自动还原，不需要再手动跑 Zadig 或 `-Restore`。

**换构建 / 回退**（不用覆盖 `build\` 里的文件）：

```powershell
.\test.ps1 -OneClick -Build lut       # 默认，build\addon_lut.so
.\test.ps1 -OneClick -Build v11-lut   # 已知可用的 V1.1 LUT 版（prebuilt\addon_lut_v1.1.so）
.\test.ps1 -OneClick -Build release   # 无 LUT，用来对照"触摸坏在哪一层"
```

**卸载**：`卸载.cmd`（= `test.ps1 -Quit`）。卸载会等待模块逐项撤销并写出
`addon_quit_done`，确认后才清理本次开机的 `addon_*` 门/标记（保留 `addon.log`）；
未收到确认时拒绝重注。FL4 内核模块及其全局 write 钩子按设计仍留到冷启动，不能 rmmod。
重新注入需要重新进行 CameraInfo 机型校验；若相机停在无法读取 CameraInfo 的 Service Mode，
必须先回到大容量存储，未独立确认机型/固件时不要用 `-Force`。

### 4. 使用

- **翻页**：菜单内左右滑动；一屏 6 行。
- **Fn 栏点选**：取景页按 Fn 弹出上半屏 2×6 栏，点某一格即选中并收起；点空格无动作。
  和菜单触摸共用「菜单触摸控制」开关（关掉后 Fn 触摸一起失效）。
- **二级菜单**：点进去是原生列表，点行即选中；超过 6 行时上下滑动翻页。
- **返回**：点弹窗外，或点**右下角**（约 480×430 起的角落）。
- **STAPLE 增强**：第 2 页切到「开」，说明文字变成"用 STAPLE 替换 Bayes Tracker…"即生效；
  取景时正常对焦即可，人脸/动物切换不需要重开菜单。开关无弹窗反馈，回看菜单项状态为准。
- **LUT**：第 3 页选包 → 选风格 → 回取景即生效。

### 5. 结束

- 关闭功能：菜单里对应项设为「关」；或运行 `uninstall`（`卸载.cmd`）卸菜单模块。
- 想彻底清空：**拔电池**（RAM 清空，驱动绑定保留）。

常见问题（检测不到相机 / 驱动无效 / LUT 列表空 / 已经注入过等）见 [docs/FAQ.md](docs/FAQ.md)。

> 出门不想带电脑：手机端（安卓 + OTG）也能完成同样的纯内存注入，
> 见 [docs/MOBILE-INJECT.md](docs/MOBILE-INJECT.md)。**手机端 v1.80 已同步本版 SO/KO**
> （[a7r3-toolkit](https://github.com/1219864497a-tech/a7r3-toolkit) `feat/a7r3a`）。

---

## 三、版本更新

| 版本 | 要点 |
|---|---|
| **V1.80** | **相册显示增强**（移植上游 v3.10 `pb_wave`）：第 1 页第 3 行改成二级菜单（相册焦点 + 波形图），在相册信息页叠加 256×128 二维亮度波形；新增 fb 持久叠加层 API；**0 个新库偏移** |
| **V1.77** | **5GHz WiFi 多信道**（移植上游 v3.10 `a7r3_wifi5g`）：第 2 页插入六档（关闭/自动/36/44/149/161），纯内存虚拟化 NVRAM 回读 + 改 libNetService 三处频段立即数；解析器新增 `bytes` 断言，libNetService 两个 `Backup_*` GOT 槽按 R3A 重解（与 R3 不同） |
| **V1.76** | **去掉「Fn 触摸」状态行**：第 2 页回到 4 行（音效子菜单 / STAPLE / 恢复默认 / 插件版本），版本行的状态行也只剩 `内核 ABI · 菜单触摸开/关` |
| **V1.75** | **A5 上半屏滑动 = 后拨轮**（移植上游 v3.10 `84d19d1` 的 `gesture.c` 增量）：Fn 上层面板打开后上半屏左右滑即转后拨轮，刻度型项方向自动取反，日志 `SDK_GES_FNSTEP`；`port_patches.py` 加 `STRICT`/`ONCE` 门，锚点漂移直接终止构建 |
| **V1.74** | **Fn 选择栏点击生效**：闸门由 `fn_belt_open()`（`+0x360==2/3` 其实是"上层面板已打开"）改为 `fn_view_valid()`（vptr+state，与上游一致）；第 2 页加「Fn 触摸：已装载/未装载」状态行 |
| **V1.73** | 菜单第 2 页新增**「插件版本」显示栏**（标题=版本号）；新增 `SDK_FNTOUCH_VIEW/STATE/SUB/VALID` 诊断日志 |
| **V1.72** | **取景页 Fn 菜单 2×6 触摸点选**（上半屏 12 格直接点选，受「菜单触摸控制」总开关约束）；16 条新偏移按本机 ELF 重解，解析器新增 `vptr`/`code` 断言 |
| **V1.71.2** | **强度 >100% 按 look 类型处理**：`.bin` 绝对 look 的矩阵锁在 100%（不再被 `2M−I` 推出偏色），`.zplook` 相对 look 才放大差值；色调曲线/网格走 3/8 软膝。只换 `.ko`，`.so` 未变 |
| **V1.71.1** | **LUT 强度 200% 端到端修复**：菜单标签越界读（10 条数组 / 20 条范围）、内核网格缓存每 bank 只有 10 档、用户态把强度索引夹到 100% 三处一起修；本地累计版，未推送 |
| V1.71 | **STAPLE 追踪 AF**（第 2 页开关）；菜单改三页；驱动改为随包 **Zadig 2.8** 手动绑一次，一键注入只检查、结束时不再自动还驱动 |
| V1.70 | 一键注入稳定化（单进程绑/还 + 等待时补绑）；原生 4:3 实验下线 |
| V1.50 | 实时 LUT 浮窗；LUT ABI v2（强度 10–200%、`.zplook`、PP 自动旁路）；UI 60fps 默认开 |
| V1.40 | UI 60fps 加速；LUT 高光/阴影 + 十三档；EV 拨盘去重；恢复默认二次确认 |
| V1.32 / V1.31 | 二级菜单滑动回绕修复 / 多 LUT 包合并 + 包选择器 |
| V1.3 / V1.2 / V1.1 / V1.00 | 画幅遮罩下线 / 原生二级菜单+触摸 / FL4 内核模块 / 首次移植 |

完整历史见 [docs/CHANGELOG.md](docs/CHANGELOG.md)；
本次改动与遗留项见 [docs/DEVLOG.md](docs/DEVLOG.md)。

---

## 四、许可

本工程是**混合许可**（组件清单见 [LICENSE.md](LICENSE.md)）：端口自有代码按 MIT，
但包含 GPL-3.0 衍生代码的菜单 `.so` 必须以 GPL-3.0 分发，LUT 素材、部分 host
工具与随包第三方程序也各有其许可，不能笼统称为“全部 MIT”。

- 从上游 v3.1 移植的文件（`local/core/*`、`a7r3_lut_view.*`、字模生成器、`kmod/fl4` 上游部分）
  按上游 **GPL-3.0** 授权；**STAPLE 内核补丁**取自上游 `feat/native-tab7-a1`，同为 GPL-3.0。
- 随包 LUT 素材（`lut/`，6 个包 / 60 个 look）原样来自 YN-error/a7r3-toolkit ← dino2048/ZV-E10-Custom-LUT，
  按 **GPL-3.0** 分发，见 [lut/NOTICE.md](lut/NOTICE.md)。
- 随包 `host/win_driver/zadig-2.8.exe`：**Zadig / libwdi**，作者 Pete Batard（akeo.ie），**GPL-3.0**，
  官方来源 <https://github.com/pbatard/libwdi/releases/tag/v1.5.0>，
  SHA256 `20E4CD7B6768718848F603FE928F36E207DC5CA96FC9DB7085D841410D0ABAE4`。
- `host/win_driver/wdi-simple.exe`：**libwdi**，同上许可。

> 固件只改运行内存，不写 Flash，也不分发任何固件。面向个人自用，不提供担保。
> 源码仓库目前也无法单独重建发布用 `.so`：仍需外部 P5 源码树（CARRIED 偏移）和
> 从自有相机提取的 sysroot 库；详见 [docs/HARDENING.md](docs/HARDENING.md)。
