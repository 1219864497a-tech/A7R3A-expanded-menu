# A7R3A 拓展菜单 V1.82（首轮＋续测实机）

> 适用机型：**ILCE-7RM3A（A7R3A）**，fw 1.00 / build `37161_01.2021032401`
> 其它机型（A7R3 / A7M3…）偏移完全不同，程序会**拒绝注入**。
>
> **纯 RAM 注入 · 不写 Flash · 不碰固件文件**；拔电池即完全恢复。
>
> **当前统一构建（2026-12-29，触摸/遮罩修复 + 菜单精简；实机验证见 [docs/DEVICE-VERIFIED.md](docs/DEVICE-VERIFIED.md)）**：  
> `prebuilt/oneclick-a7r3a-20261226/addon_lut.so`，2,298,164 B，SHA-256  
> `FF9B864D08CFFC099B4A3FB2B761EC7F95DEBA3C0DD896BC5906B29700315FC1`；配套  
> `a7r3_fl4_r3a.ko`（34,652 B，ABI 3，`A54701B4…1DE83978`，需冷启动）与国行自动 loader  
> `a7r3_auto_preload_cn.so`（225,952 B，`DD718A0E…D50B14`）。  
> 本版修复触摸滑动被当作点击的问题（10px 位移阈值），并让画幅遮罩只需 `addon_grid` 一个门  
> 即可实际绘制；删除重复的「直驱对焦包围」第 6 页、4:3 空操作遮罩项、旧独立 opt-in 门  
> `addon_evdial`/`addon_config`/`addon_focus`、未验证的 LCD60 探针、焦点记忆 A/B、  
> 包围曝光·胶片包围、恢复拍摄辅助默认参数和第 5 页重复的 EV 屏蔽。  
> 定时 B 门 HDR 与 B 门 14-bit RAW 合并为第 4 页「B门选项」；EV 长按调曝光移到第 1 页  
> EV 屏蔽下方；版本信息移到第 5 页；五页标题统一为「拓展菜单」。菜单固定 5 页：  
> 第 1 页 = EV 拨盘屏蔽 / EV 长按调曝光 / 双显 / 相册显示增强 / 菜单触摸 / UI 60fps；  
> 第 2 页 = 快门音效 / STAPLE / 5GHz WiFi / 恢复全部默认 / 画幅遮罩；  
> 第 3 页 = LUT 参数与浮窗 / SD 卡 LUT 包 / LUT 风格 / 刷新 SD LUT / 屏幕校色 / LUT 细节；  
> 第 4 页 = 经典对焦包围 / B门选项 / 延时摄影间隔定时 / 拍摄进度小窗 / 停止当前拍摄任务；  
> 第 5 页 = 参数自动保存 / 立即保存 / 插件版本。  
> LUT 细节仍需 `/tmp_bt/addon_lutdetail`，屏幕校色需 `/tmp_bt/addon_dcal`，Fn 上下滑需  
> `/tmp_bt/addon_fnswipe`；画幅遮罩只需 `/tmp_bt/addon_grid`。  
> 另对照远端 issue #4 修复了 LUT 单盘符二次 `get_drv`/安装顺序问题（最终构建实机日志已确认）。  
> 历史构建记录见 [docs/CHANGELOG.md](docs/CHANGELOG.md)；旧 `dist/` 与旧回退二进制仍保留原样。

把 [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu)（A7R3 v3.10）
移植到 A7R3A，并在其上加入 LUT 内核管线、实时浮窗、B门 14-bit RAW、**STAPLE 追踪 AF** 等扩展。

仓库：<https://github.com/1219864497a-tech/A7R3A-expanded-menu>

---

## 一、包含的功能

菜单在相机 **MENU → 第 7 个大类**，固定 **5 页**，五页标题统一为「拓展菜单」。
第 1 页 = EV 拨盘屏蔽 / EV 长按调曝光 / 水平仪+直方图 / 相册显示增强 / 菜单触摸 / UI 60fps；
第 2 页 = 快门音效 / STAPLE / 5GHz WiFi / 恢复全部默认 / 画幅遮罩；
第 3 页 = LUT 参数与浮窗 / SD 卡 LUT 包 / LUT 风格 / 刷新 SD LUT / 屏幕校色 / LUT 细节；
第 4 页 = 经典对焦包围 / B门选项 / 延时摄影间隔定时 / 拍摄进度小窗 / 停止当前拍摄任务；
第 5 页 = 参数自动保存 / 立即保存 / 插件版本。B门选项二级菜单同时包含「B门 14-bit RAW」
与「定时 B 门 HDR」。旧的直驱对焦包围第 6 页、焦点记忆 A/B、包围曝光·胶片包围、
恢复拍摄辅助默认参数、第 5 页重复 EV 屏蔽、4:3 空操作遮罩项和旧独立 opt-in 门均已删除。

| 页 | 项目 | 说明 |
|---|---|---|
| **第 1 页** | EV 拨盘屏蔽 | 关掉机身 EV 补偿拨盘，避免误触 |
| | **EV 长按调曝光** | 长按 Fn / MENU / C1–C4 / AEL / 录像键 + 转拨轮调 EV；短按透传；不依赖也不改动物理 EV 拨盘屏蔽，两项可独立开关 |
| | 水平仪 + 直方图双显 | 取景同时显示 |
| | **显示增强** | 二级菜单：**相册显示焦点位置**（关/小/大）、**相册示波器**（关/亮度波形/RGB 分量/波形＋矢量/伪色）、**机背屏 60fps 取景**（关/开）和 **实时取景示波器**（关/亮度波形/RGB 分量/矢量/伪色，默认关） |
| | 菜单触摸 | 直接用手指点菜单（默认开）；取景页 Fn 栏的 2×6 格也能直接点选；滑动超过 10px 不再当作点击 |
| | UI 60fps 加速 | 缩短过场动画与按键延迟（默认开，可关） |
| | **A5 上半屏滑动 = 后拨轮** | Fn 上层选项面板打开后，在**上半屏左右滑**就相当于转后拨轮（V1.75；曝光/闪光补偿方向保持直觉） |
| **第 2 页** | 快门音效设置 | 二级菜单：模式 / 音源 / 音量 / 试听 / 刷新 |
| | **STAPLE 增强** | 主体跟踪从 Bayes Tracker 换成 STAPLE，人脸与动物都生效 |
| | **5GHz WiFi** | 六档：关闭 / 自动 / 信道 36 / 44 / 149 / 161；纯内存切换，改完重开传输生效 |
| | 恢复全部默认 | 二次确认弹窗 |
| | **画幅遮罩（opt-in）** | 只需 `/tmp_bt/addon_grid` 且模块安装成功，否则灰显；二级菜单可选 1:1 / 2.35:1 与半透明 / 纯黑 / 仅框线（640×480 屏幕本身是 4:3，故不再提供无效果的 4:3 项） |
| **第 3 页** | LUT 参数与浮窗 | 二级菜单 2 页：实时浮窗设置 + 强度/对比/饱和/高光/阴影/褪色 |
| | SD 卡 LUT 包 | 选 `全部` 或单个包（`.bin` / `.zplook` 可混放） |
| | LUT 风格 | 选一个 look 即生效；「关闭」恢复原生色彩 |
| | 刷新 SD 卡 LUT 包 | 重新扫描卡上的 `LUT\` / `ZVC\` |
| | **屏幕校色（opt-in）** | 仅完整构建且 `/tmp_bt/addon_dcal` 门存在时可用；二级菜单 4 页：启用/6 旧预设/原 5 轴（色温/色调/饱和度/对比度/伽马）+ 新 4 轴（色相/R/G/B 增益），均 −30..+30；另有 1/4 屏实时校色浮窗、长按快捷键、Fn 对比原厂/左右位置/S1 退出。只调机背 LCD/EVF，纯内存 VPH，不写 Flash/Backup；默认灰显 |
| | **LUT 细节（opt-in）** | 需 `/tmp_bt/addon_lutdetail`、FL4 ABI3 且当前已选中 LUT；独立二级菜单两页：Level / Mode / V/H 平衡 / B/W 平衡；Limit / Crispening / Highlights。LUT 浮窗也增加第 8 行和 7 行详情页。每次实际切换 LUT 重置为 `−7 / Auto / 0 / Type1 / 0 / 0 / 0`（v2.4.4；bits `0x200`），同 LUT 重选保留手调 |
| **第 4 页** | **经典对焦包围** | 旧 R3 v3.1 版：3–99 张、每张移焦 1–10 档、方向、拍完回起点、连拍组显示；只拍不叠图 |
| | **B门选项** | 二级菜单：**B门 14-bit RAW**（纯内存解锁；开长曝降噪时自动回落 12-bit）+ **定时 B 门 HDR**（单张 / HDR 3 张 / 星轨循环；BULB 秒数可选，需 M 档 + BULB） |
| | 延时摄影间隔定时 | 10–500 张、单张曝光（当前快门或 BULB 1–60 秒）、间隔 1–30 秒、可选全程锁 MF；自动结束，开菜单/停止项安全结束 |
| | 拍摄进度小窗 | 左下角显示当前张数/总张数（开菜单自动隐藏） |
| | 停止当前拍摄任务 | 停止 SA2 任务；若经典对焦包围在运行也一并停止 |
| **第 5 页** | 参数自动保存 / 立即保存 | 写 `A7R3EXT\CONFIG.CFG`（防抖 1.5 秒；只写 SD，不写 Flash/Backup） |
| | **插件版本** | 只读显示：标题=版本号（当前 `V1.82`）；高亮时状态行显示 `内核 ABI · 菜单触摸开/关` |

**另有**：实时 LUT 浮窗（长按 Fn 唤出，1/4 屏侧边）、触摸双指缩放 / 滑动、二级菜单滑动翻页、
右下角触摸返回区 120×50（x520–639 / y430–479）；Fn 上下滑唤出/关闭需 `/tmp_bt/addon_fnswipe`（默认关闭）。

> **5GHz WiFi 版本说明**：当前仅实现 Kevin 上游旧版 `7d3cc23` 的六档信道切换；上游 `origin/main`
> 的 `74f2837` 还增加了 SDIO TXGLOM/RXCHAIN、1024×680@30fps HD 图传和 TCP 调优，本仓库尚未移植
> （需要 A7R3A 专属的 `libInfraStreamingServer` 偏移与 kmod 二进制补丁）。

功能与常见问题见 [docs/FAQ.md](docs/FAQ.md)，LUT 见 [docs/LUT-GUIDE.md](docs/LUT-GUIDE.md)。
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

### 2. USB 驱动：**一键注入先引导 Zadig 手动绑定，结束后自动还原**（无需重启）

一键注入现在的顺序是：**固定干净驱动基线 → 自动打开随包 Zadig 2.8，手动绑
`libusb-win32` 1.2.7.3 → 只读校验绑定可用 → 注入 → 结束自动还原成 Windows 原生
`USBSTOR` 驱动**。全部在那一次 UAC 提权里完成；成功或失败都会还原，相机回到原生
`USBSTOR`，可以直接读卡，**不需要为驱动提示重启 Windows**。

- 本机 `pnputil /add-driver` 自动安装会因驱动签名根证书未受信任失败（`0x800B0109`），
  因此不再走自动绑定，改为每次由随包 Zadig 2.8 手动绑定；结束时按“注入前固定的干净
  基线之后新增的驱动包”自动卸载并恢复原生驱动。
- 驱动包随包在 `host\win_driver\drv\libusb-win32-1.2.7.3\`；随包 `zadig-2.8.exe`
  位于 `host\win_driver\`。
- 每次一键注入会先固定基线，然后**自动弹出 Zadig 2.8**；按下面步骤操作后关闭 Zadig，
  脚本会自动继续：

  1. 菜单 **Options → 勾选 List All Devices**
  2. 下拉框选 **Sony 相机**（右侧显示 `USB 054C 0D99`，`ILCE-7RM3A`）
  3. 驱动栏选 **`libusb-win32 (v1.2.7.3)`** → **Replace Driver**
  4. 绑定完成后**关闭 Zadig**；脚本用只读 libusb 探测确认绑定可用后再继续注入

- 若绑定校验失败，注入中止并尝试还原驱动。新流程要求开始时相机处于原生 `USBSTOR`、
  且没有残留 Sony libusb 驱动包；如有残留，先跑 `test.ps1 -Restore` 再重试。
- 旧的 `keep-driver.txt` 不适用于新的手动 Zadig 一键流程（该流程每次都会还原原生驱动；
  若仓库根仍有该文件建议删除）。
- 手动兜底绑定（只打开 Zadig，不注入）：`test.ps1 -Arm`；手动还原：`test.ps1 -Restore`；
  只看驱动状态：`test.ps1 -Status`。

> 注入后相机还在 Service Mode，驱动已经还给 Windows；想读卡时把相机断电/拔插回
> 大容量存储即可（不用再跑 Zadig）。

### 2.5 一键固化（会写相机 `/etc`，高风险）

> **高风险警告**：一键固化会将加载器持久化写入相机 `nflasha10` 的 `/etc` 和 SD 卡，
> 属于修改相机启动链；刷写失败、断电、SD 卡异常或误操作都可能导致相机无法启动、功能异常
> 或失去保修。脚本会先做全量备份并要求多次确认，但**不提供任何保证**。只想临时使用请用
> 上面的“一键注入”（纯 RAM，拔电池即恢复）；不理解风险请不要执行固化。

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
当前构建：`addon_lut.so`（2,298,164 B，`FF9B864D…315FC1`）与 ABI3 v2.4.4 FL4
（34,652 B，`A54701B4…`）；旧 `addon_lut_zh_label.so` 和旧 EXEC 版 loader 仍保留作回退。

### 3. 一键注入

双击 **`一键注入.cmd`**（会自提权，全程一次 UAC）。正常输出：

> 默认从当前发布包 `prebuilt\oneclick-a7r3a-20261226\` 取 `addon_lut.so`（2,298,164 B，
> SHA-256 `FF9B864D…315FC1`）和 `a7r3_fl4_r3a.ko`（34,652 B，`A54701B4…1DE83978`）；
> 不再默认使用旧的 `dist\` 或需要本地构建的 `build\`。

```
[OK] 型号校验通过：ILCE-7RM3A
[OK] USB 模式正确
[*] 驱动步骤 1/3：固定当前干净驱动基线...
[*] 驱动步骤 2/3：打开随包 Zadig 2.8，请手动绑定 libusb-win32 1.2.7.3 ...
（在 Zadig 中绑定 054C:0D99 → libusb-win32 1.2.7.3 → Replace Driver，然后关闭 Zadig）
[*] 驱动步骤 3/3：校验手动绑定是否可用（只读）...
[OK] 手动绑定已就绪；继续注入，结束时自动还原 Windows 原生 USBSTOR 驱动。
a7r3_fl4: installed 5/5 hooks ...
[OK] FL4 内核模块已加载
[OK] 注入成功：相机上按 MENU，第 7 个大类就是拓展菜单
[*] 注入结束：把相机驱动还给 Windows（可立即读卡/看照片）...
[+] 相机已恢复为 Windows 原生 USBSTOR 驱动。
```

> 顺序是**先固定基线并由 Zadig 手动绑定驱动、再内核模块、最后菜单模块**；内核模块只改
> RAM，未启用时全部直通。驱动在注入结束（含失败）时自动还原，不需要重启 Windows，
> 也不需要再手动跑 Zadig 或 `-Restore`。

**换构建 / 回退**（默认直接使用当前发布包，不需要本地 `build\`）：

```powershell
.\test.ps1 -OneClick -Build lut       # 默认，prebuilt\oneclick-a7r3a-20261226\addon_lut.so
.\test.ps1 -OneClick -So build\addon_lut.so   # 开发构建：显式指定刚重建的 .so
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
最新实机验证状态见 [docs/DEVICE-VERIFIED.md](docs/DEVICE-VERIFIED.md)。

---

## 四、许可

本工程按 **GPL-3.0-only** 分发（完整文本见 [LICENSE](LICENSE)，组件与第三方许可见
[LICENSE.md](LICENSE.md)）。端口自有代码、文档与二进制均为 GPL-3.0-only；随包的第三方组件
（如 MIT/BSD/LGPL/OFL 代码或工具）保留各自原许可与版权声明。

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
> 从自有相机提取的 sysroot 库；详见 [sysroot/README.md](sysroot/README.md)。
