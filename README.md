# A7R3A 拓展菜单 V1.80

> 适用机型：**ILCE-7RM3A（A7R3A）**，fw 1.00 / build `37161_01.2021032401`
> 其它机型（A7R3 / A7M3…）偏移完全不同，程序会**拒绝注入**。
>
> **纯 RAM 注入 · 不写 Flash · 不碰固件文件**；拔电池即完全恢复。

把 [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu)（A7R3 v3.10）
移植到 A7R3A，并在其上加入 LUT 内核管线、实时浮窗、B门 14-bit RAW、**STAPLE 追踪 AF** 等扩展。

仓库：<https://github.com/1219864497a-tech/A7R3A-expanded-menu>

---

## 一、包含的功能

菜单在相机 **MENU → 第 7 个大类**，共三页。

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
| | **插件版本** | 只读显示：标题=版本号（当前 `V1.80`）；高亮时状态行显示 `内核 ABI · 菜单触摸开/关` |
| **第 3 页** | LUT 参数与浮窗 | 二级菜单 2 页：实时浮窗设置 + 强度/对比/饱和/高光/阴影/褪色 |
| | SD 卡 LUT 包 | 选 `全部` 或单个包（`.bin` / `.zplook` 可混放） |
| | LUT 风格 | 选一个 look 即生效；「关闭」恢复原生色彩 |
| | 刷新 SD 卡 LUT 包 | 重新扫描卡上的 `LUT\` / `ZVC\` |

**另有**：实时 LUT 浮窗（长按 Fn 唤出，1/4 屏侧边）、触摸双指缩放 / 滑动、二级菜单滑动翻页、
右下角触摸返回。

功能细节见 [docs/FEATURE-MATRIX.md](docs/FEATURE-MATRIX.md)、LUT 见 [docs/LUT-GUIDE.md](docs/LUT-GUIDE.md)。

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

**卸载**：`卸载.cmd`（= `test.ps1 -Quit`）。卸载会把 `addon_live / addon_quit / addon_off`
一起清掉，所以卸载完可以**直接再注入，不必拔电池**；只有真正断电才会清 RAM。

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

本工程 **MIT**（全文见 [LICENSE.md](LICENSE.md)），其中：

- 从上游 v3.1 移植的文件（`local/core/*`、`a7r3_lut_view.*`、字模生成器、`kmod/fl4` 上游部分）
  按上游 **GPL-3.0** 授权；**STAPLE 内核补丁**取自上游 `feat/native-tab7-a1`，同为 GPL-3.0。
- 随包 LUT 素材（`lut/`，6 个包 / 60 个 look）原样来自 YN-error/a7r3-toolkit ← dino2048/ZV-E10-Custom-LUT，
  按 **GPL-3.0** 分发，见 [lut/NOTICE.md](lut/NOTICE.md)。
- 随包 `host/win_driver/zadig-2.8.exe`：**Zadig / libwdi**，作者 Pete Batard（akeo.ie），**GPL-3.0**，
  官方来源 <https://github.com/pbatard/libwdi/releases/tag/v1.5.0>，
  SHA256 `20E4CD7B6768718848F603FE928F36E207DC5CA96FC9DB7085D841410D0ABAE4`。
- `host/win_driver/wdi-simple.exe`：**libwdi**，同上许可。

> 固件只改运行内存，不写 Flash，也不分发任何固件。面向个人自用，不提供担保。
