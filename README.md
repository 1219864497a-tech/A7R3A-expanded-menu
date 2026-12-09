# A7R3A 拓展菜单 V1.70（纯 RAM 注入 · 含 LUT · 实时浮窗 · 强度 200% · .zplook）

> **版本 V1.70** ｜ **纯 RAM 注入 · 低风险 · 未固化**
> 不写 Flash、不做任何持久化修改；**拔电池即完全恢复**。
> 适用机型：**ILCE-7RM3A（A7R3A）**，fw 1.00 / build `37161_01.2021032401`。
> 其它机型（A7R3 / A7M3…）偏移完全不同，程序会**拒绝注入**。
>
> 仓库地址：<https://github.com/1219864497a-tech/A7R3A-expanded-menu>
>
> **下载（推荐）**：<https://github.com/1219864497a-tech/A7R3A-expanded-menu/releases/latest>
> 解压后双击 `一键注入.cmd` 即可 —— 依赖已随包（`.toolchain/`），无需安装 Python。

把 [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu)（A7R3 v3.10）
移植到 A7R3A。菜单、触摸、手势、音效、**LUT** 等全部运行在相机 RAM（`/tmp_bt` tmpfs）里。

V1.1 新增：**FL4 内核模块**（`prebuilt/a7r3_fl4_r3a.ko`）——LUT 真正作用于画面
（内核侧见 [docs/FL4-R3A.md](docs/FL4-R3A.md)，使用与制作见 [docs/LUT-GUIDE.md](docs/LUT-GUIDE.md)）。

V1.2 新增：**2 个原生二级菜单**（快门音效设置 / LUT 参数调整）+ 触摸点选、
上下滑动整页翻 6 行、右下角触摸返回，均已实机验证。

V1.3 变更：**移除画幅遮罩两项**（只有菜单、没有可用钩子，属死项）；
「画幅遮罩 / B门 14-bit RAW」列入 **待开发（TOBE）**，等内核补丁方案。
第 1 页现为 4 项。

V1.31 变更：**支持同时导入多个 LUT 包**。相机端扫描 `LUT\` / `ZVC\` 下所有 `*.bin`
合并成一个目录（上限 64 个 look / 8 个包），第 2 页新增 **SD 卡 LUT 包** 选择器，
包名直接取文件名。内核目录上限 18 → 64，并新增强制重载指令（丢 digest 也能刷新）。
随包附 **6 个 LUT 包**（`lut/`，共 60 个 look，GPL-3.0，来源与状态见
[docs/LUT-PACKS.md](docs/LUT-PACKS.md)）。

V1.32 变更：**修复二级菜单下滑在列表末尾回绕**（末尾几条选不到）——
下滑前先读列表条数，到末尾停住不再跳回第一条；随包附实机日志 `docs/DEBUG-LOGS.md`。

V1.50 变更（2026-12-09，一次发版，三块内容）：
**实时 LUT 浮窗**（上游 v3.1 `a7r3_lut_view`）：取景页长按 Fn/MENU/C1~C4 弹出
168×416（约 1/4 屏）侧边浮窗，一屏 7 行调「风格 + 强度/对比度/饱和度/高光/阴影/褪色」；
OK 确认、MENU 取消并还原快照、半按 S1 可退出且对焦透传、可左右停靠；**默认唤出键 = 长按 Fn**；
「LUT 参数与浮窗」二级菜单改 2 页（浮窗设置 4 项 / 参数 6 项）。
**LUT 内核增强**（ABI v2，`.ko` 15,992 → 18,808 B）：PP(S-Log/HLG) 自动旁路；
强度 10%–200%（20 档，旧内核自动降级为 10 档）；`.zplook`（ZPLOOK01）相对矩阵；
两种容器可混放，旧 `.bin` 完全不变。
**画幅站点定位**：4:3 主站点与 B门 14-bit 补丁区在 R3A `av-cam.bin` 上已用原始字节
序列精确定位（见 [docs/ASPECT-R3A.md](docs/ASPECT-R3A.md)），但按 fail-closed 原则
**本轮不进菜单**，下一轮先做只读探针。
**UI 60fps 加速改为默认开**（第 1 页可关，`quit` 可卸载）。
详见 [docs/LUT-VIEW.md](docs/LUT-VIEW.md)、[docs/ZPLOOK.md](docs/ZPLOOK.md)、`VERSION.txt`。

V1.70 变更（2026-12-09，一键注入稳定化）：
**一键注入按上游逻辑重做**：`一键注入.cmd` 自提权（全程一次 UAC），
`test.ps1 -OneClick` 在同一个提权进程里绑/还 libusb-win32，注入器把 `on_wait_senser`
接进等待循环 —— 相机换驱动后自己翻成 Service Mode（`0x0336`）的瞬间就补绑，
不再出现 `No devices found`；枚举不到设备时还会先补绑再重试 6×1.5 s。
**驱动/型号修正**：临时 INF 名补上型号（`Sony ILCE-7RM3A MSC / Service Mode (Temp libusb)`），
旧占位名会被识别并按正确名字重绑一次；**型号门禁保持严格**（必须 `ILCE-7RM3A`）。
**live 模块探针**不再触发 MSC→Service 切换，前两步从 10~30 s 降到 < 1 s。
**原生 4:3 实验下线**：实机确认「能选到 4:3 尺寸、但可拍张数变 0」，根因在 R3A 尺寸/容量链
（`GetStillSize` 表里没有 4:3 行），不在菜单层；相关代码/开关/文档已移除，内核模块回到
B门 14-bit 状态（`.ko` 18,808 B）。

**上游 `.zplook` 风格包（`ZPLOOK01` 规范作者 [nolan2628/ZVE10-Plugin](https://github.com/nolan2628/ZVE10-Plugin)）**：
[`zvp_default.zplook`](https://raw.githubusercontent.com/nolan2628/ZVE10-Plugin/main/assets/lut/zvp_default.zplook)（145,852 B）·
[`zvp_fuji12.zplook`](https://raw.githubusercontent.com/nolan2628/ZVE10-Plugin/main/assets/lut/zvp_fuji12.zplook)（31,276 B）·
[`zvp_arri10.zplook`](https://raw.githubusercontent.com/nolan2628/ZVE10-Plugin/main/assets/lut/zvp_arri10.zplook)（26,068 B）
—— 放到 SD 卡 `LUT/` 或 `ZVC/` 目录，即可在「SD 卡 LUT 包」里选择（与 `.bin` 包可混放；
格式说明见 [docs/ZPLOOK.md](docs/ZPLOOK.md)）。
V1.40 变更（2026-12-08，已实机验证）：
**UI 60fps 加速**（上游 v3.1 `a7r3_perf_fix`，第 1 页开关，默认关、可卸载）；
**LUT 高光 / 阴影** + 对比度/饱和度/高光/阴影统一 **-6..+6 十三档**；
**单色 look 保护**（饱和度自动归零）；
**EV 拨盘去重**（上游 #5，修一次点击走两行）；
「恢复全部默认设置」改为**二次确认弹窗**（防误触）。
详见 [docs/PERF-60FPS.md](docs/PERF-60FPS.md) 与 `VERSION.txt`。
手机注入器目标版本 **A7R3A INJECTOR v1.7.0**（原 A7R3Probe / CinePivot；内置 `addon_lut.so` 与 `a7r3_fl4_r3a.ko`
须与桌面 V1.70 一致；只支持 A7R3A，SO / KO 固定内置。payload 见 a7r3-toolkit 仓库 `android/A7R3Probe/prebuilt/r3a/`，APK 已按此构建为 v1.7.0）。

---

## 一、使用方法（第一次用，照做即可）

### 准备

| 项 | 要求 |
|---|---|
| 相机 | ILCE-7RM3A，电量 50% 以上或假电池供电 |
| 电脑 | Windows 10/11（64 位），PowerShell 5.1 或更高 |
| USB 线 | **数据线**（能传照片的那种），直连电脑，**不要用 Hub** |
| 内存卡 | 放自定义 LUT / 快门音效时需要 |
| **Python** | **3.8+（64 位）必需**。依赖库已随包在 `.toolchain\`，但**解释器要自己装**；没装时一键脚本会直接报错并告诉你装哪一个 |

> **环境要求、以及没有 PowerShell/Python 的情况，见下面第五节「注入环境要求」。**
>
> 这个包**不需要任何相机固件文件或固件提取库**：注入器在 `sysroot\` 为空时直接使用固件 1.00
> 上实测验证过的偏移常量。只有你想自己重编 `.so` 时才需要从自己的 dump 里提取 glibc，
> 见 [sysroot/README.md](sysroot/README.md)。
> 你也可以把这份 README 交给 **DSH（DeepSeek Harness）** 之类的 AI 代理，让它照着文档
> 帮你检查环境、装依赖、执行注入（第五节末尾有说明）。

### 步骤

**1. 相机设置 USB 模式**

MENU → 设置（黄箱子）→ **USB连接** → **大容量存储**

> 这一步必须做。相机若是「电脑遥控 / MTP / 自动」，脚本会提示并拒绝继续。

**2. 连接电脑**

插上 USB 线。Windows 会看到相机（可能弹出"打开设备以查看文件"，关掉即可）。

**2.5 首次使用：绑定一次 USB 驱动**

本工具走 libusb，需要先把相机的两个接口从 Windows 驱动切到 libusb-win32：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\test.ps1 -Arm
```

会弹一次 UAC，同意即可（**只做一次**；换 USB 口或重装系统后可能要重做）。
之后每次只要双击 `一键注入.cmd`。

**3. 双击 `一键注入.cmd`**

窗口是绿色的，正常情况下会依次显示：

```
=== A7R3A 拓展菜单 V1.1（含 LUT） ===
[OK] 型号校验通过：ILCE-7RM3A
[OK] USB 模式正确

[*] kmod   : ...\prebuilt\a7r3_fl4_r3a.ko
a7r3_fl4: site coord  @63d8fbde patched -> ...
...
a7r3_fl4: installed 5/5 hooks, write hook via probe_kernel_write (orig_write=...)
[OK] FL4 内核模块已加载（5 个钩子全部安装）

[*] module : ...\build\addon_lut.so
[+] dlopen(/tmp_bt/addon_ram_N.so) -> handle=...
...
[OK] 注入成功：相机上按 MENU，第 7 个大类就是拓展菜单。
```

> 顺序是**先内核模块、再菜单模块**；内核模块只是改 RAM，`sel=0` 时全部直通，相机行为不变。

**4. 使用**

相机上按 **MENU**，最右侧出现 **第 7 个大类**：

| 页 | 项目 |
|---|---|
| 第 1 页 | EV 拨盘屏蔽 · 水平仪+直方图双显 · 回放对焦框 · 触摸开关 · UI 60fps · **B门 14-bit RAW** |
| 第 2 页 | **快门音效设置（二级菜单）** · **LUT 参数调整（二级菜单）** · LUT 风格 · 刷新 SD 卡 LUT 包 · 恢复全部默认 |

两个二级菜单是固件原生的 `PAS_MenuListCategorizedItem`，点进去再选：

| 二级菜单 | 项目 |
|---|---|
| 快门音效设置 | 音效模式（关/机械/电子/均启用） · 选择音效 · 音量 · 试听 · 刷新SD卡音效列表 |
| LUT 参数与浮窗 | **第 1 页**：打开实时浮窗 · 浮窗唤出键（关/Fn/MENU/C1~C4） · 浮窗停靠（左/右） · 半按快门退出<br>**第 2 页**：强度（10%–200%） · 对比度 · 饱和度 · 高光 · 阴影 · 褪色 |

- **菜单触摸**：注入后默认可用，直接点屏幕即可；
- **二级菜单**：第 2 页前两项点进去是原生二级列表，直接点行即可选中；
- **滑动翻页**：二级列表超过 6 项时（如 LUT 风格有 19 项），上/下滑动一次翻 6 行；
  滑动只移动高亮、不确认，松手后再点一下生效；
- **返回**：点弹窗外，或点**右下角**（约 480×430 起的角落）＝ 关闭弹窗 / 退回上一级；
  在主列表里点同一个角落 = 退出拓展菜单；
- **双指缩放 / 滑动翻页**：回放里双指缩放图片，左右滑动翻页；菜单里左右滑动切页；
- **快门音效**：第 2 页进「快门音效设置」→ 把模式设为「机械/电子/均启用」→ 选音源；
- **LUT**：见下面第三节。

**5. 结束使用**

双击 **`卸载.cmd`**（蓝色窗口），或直接**关机/拔电池**。
`卸载.cmd` 只卸载菜单模块；FL4 内核模块没有卸载函数（`sel=0` 时完全直通），
拔电池冷启动后彻底消失。

---

## 二、常见问题

| 现象 | 原因 / 处理 |
|---|---|
| 窗口红色，提示 `型号校验失败` | 不是 A7R3A。本工具只支持 ILCE-7RM3A |
| 窗口红色，提示 `相机不在「大容量存储」模式` | 回步骤 1 改 USB 模式 |
| 提示 `没有检测到相机` | 换数据线 / 换 USB 口 / 关掉"此电脑"里打开的相机盘符 |
| 提示 `ALREADY_LOADED` / `File exists` | 这一开机周期已经注入过。**拔电池 10 秒**后重来（软关机不清 RAM） |
| 见到 `[!] FL4 内核模块未加载` | 菜单照常可用，只是 LUT 页无效；原因看 dmesg 里的 `a7r3_fl4:` 行 |
| LUT 页是灰的 | 内核模块没装（同上），或注入顺序反了：冷启动后重跑 `一键注入.cmd` |
| LUT 列表只有「关闭」 | 卡根目录 `LUT\`（或 `ZVC\`）里没有有效的 `.bin`；把 `lut\` 里的包复制进去，再点「刷新 SD 卡 LUT 包」 |
| 刷新后列表没变 | 确认 `.bin` 放对了目录、内容完整（可离线校验 `ZVLOOK01` 结构）；重新点刷新，必要时冷启动重注入 |
| 提示 `缺少运行环境：Python 3.8+` | 没装 Python。`winget install Python.Python.3.11`，或去 python.org 装（勾选 Add python.exe to PATH），装完重新双击一键注入 |
| 相机卡住、按键无反应 | 拔电池 10 秒。**不会损坏相机**（本方案不写 Flash） |
| 双击 一键注入.cmd 一闪而过 / 提示找不到文件 | 不要在压缩包里直接双击运行，先**完整解压**到本地目录 |
| 提示"Windows 已保护你的电脑" / 装驱动被拦截 | 右键下载的 zip → 属性 → 勾选**解除锁定**后再解压（或解压后对文件夹执行 Unblock-File） |
| 换一个保存路径还能用吗 | 能。脚本全部相对自身目录（%~dp0 / $PSScriptRoot），只要解压完整、目录**可写**、路径不太长（>260 字符会失败）即可 |
| 音效列表是空的 | 卡根目录建 `SHUTTER_SFX\`，放 `.wav`（PCM 8/16/24-bit，单/双声道，4k–96kHz） |

---

## 三、LUT（第 3 页）

**怎么用**：MENU → 第 7 大类 → 第 3 页 → **SD 卡 LUT 包** 选包（`全部` 或单个包）→
**自定义 LUT 风格** 选一个 look → 回取景即生效；选「关闭」恢复原生色彩。
同页还有强度 / 对比度 / 饱和度 / 褪色。

**素材从哪来**：

| 来源 | 说明 |
|---|---|
| **随包 6 个包（`lut/`，推荐）** | Kodak / Fuji / Leica / Sony / Ricoh / Panasonic S5M2，共 60 个 look，可**同时**复制到卡的 `LUT\`（V1.31 起自动合并）；来源与正确性状态见 [docs/LUT-PACKS.md](docs/LUT-PACKS.md) |
| **SD 卡（任意自制包）** | 卡根目录 `LUT\`（兼容旧名 `ZVC\`），放 `.bin` 捆绑包（`ZVLOOK01`）；第 3 页点「刷新 SD 卡 LUT 包」即扫描加载 |
| 自己制作 | 本包**不带**制作工具；设计可参考 [nolan 的仓库](https://github.com/nolan2628/ZVE10-Plugin)（GPL-3.0），打包按 `ZVLOOK01` 规范 |

> **注意：nolan 的 `.zplook`（`ZPLOOK01`，每条 2604 B，最多 64 个）与本包的 `ZVLOOK01`
> （每条 2156 B，最多 64 个）不是同一种容器，不能直接放进 `LUT\`**；
> 字段对应关系与转换步骤见 [docs/LUT-GUIDE.md](docs/LUT-GUIDE.md) §5。

SD 卡位置与文件格式（20 字节头 + 每条 2156 字节 + CRC32）、刷新流程与排查，
全部写在 **[docs/LUT-GUIDE.md](docs/LUT-GUIDE.md)**。

> **LUT 素材不在 `.so` 里，全部从 SD 卡读取。** 放好 `.bin` 后，在第 3 页点
> 「刷新 SD 卡 LUT 包」即可列出并选择；`.cube` / `.zplook` → `ZVLOOK01` 的**自制工具**
> 仍待后续推进，目前请直接使用现成的 `.bin`（例如 `lut/` 里的包）。

---

## 四、手机注入（外出便携，可选）

主要图的是**轻便**：出门不想带电脑时，一台安卓手机 + 一根 OTG 线就能完成
与桌面完全一样的纯内存注入（复用同一套 deploy 逻辑，不是降级方案）。基于
[YN-error/a7r3-toolkit](https://github.com/YN-error/a7r3-toolkit)（GPL-3.0）改出 A7R3A 机型档：

| 方式 | 说明 |
|---|---|
| **单 APK**（推荐） | `A7R3A INJECTOR`（原 A7R3Probe），内置 Python 运行时，不装 Termux；只支持 A7R3A |
| Termux 脚本 | `inject --with-lut --model A7R3A` |

- 下载：<https://github.com/1219864497a-tech/a7r3-toolkit/releases/latest>
- A7R3A 的 USB：大容量存储 `0x0D99`、服务模式 `0x0336`；libdl 偏移 `0xBB1/0xDED`
- LUT 会合并成单一 bundle 走 `/tmp_bt/a7r3_looks.bin`，并尝试复制到卡里带 `DCIM` 的卷的 `LUT/`

> **V1.70 说明**：桌面与手机两端都对齐到 V1.70 的 `addon_lut.so`（626,076 B）与 `a7r3_fl4_r3a.ko`（18,808 B）。若手机 APK 仍是旧内置（V1.40 的 `.so`），与 V1.70 的 `.ko` 混用**不会出错**——ABI 握手会记 `SDK_LUT_ABI_MISMATCH=2` 并自动降到 10 档强度，但浮窗 / PP 旁路 / .zplook 需要 V1.70 的 `.so` 才有。

> **A7R3A 必须手选机型**：机身 USB 型号串不区分 R3A，自动识别会装错内核模块（`-22`）。
> 细节见 [docs/MOBILE-INJECT.md](docs/MOBILE-INJECT.md)。

## 五、注入环境要求

| 依赖 | 要求 | 缺了会怎样 |
|---|---|---|
| 系统 | Windows 10 / 11，**64 位** | 不支持 |
| PowerShell | 5.1（系统自带）或 7+ | `一键注入.cmd` 跑不起来 |
| **Python** | **3.8+ 64 位**（解释器要自己装） | 脚本会报 `缺少运行环境：Python 3.8+` 并给出安装命令，退出码 5 |
| Python 依赖 | 已随包在 `.toolchain\`（pyusb / pycryptodome / cryptography / cffi / keystone / libusb），**不需要 pip** | — |
| USB 驱动 | 首次使用要跑一次 `test.ps1 -Arm`：把相机的 MSC / service 接口绑到 libusb-win32（会要一次管理员确认） | 提示 `没有检测到相机` |
| 相机设置 | USB连接 = **大容量存储** | 提示 `相机不在「大容量存储」模式` |
| 数据线 | 直连电脑，**不要经过 Hub** | 连接不稳定 / 检测不到 |

**装 Python（任选其一）**

```powershell
winget install Python.Python.3.11
# 或 https://www.python.org/downloads/windows/  （安装时勾选 “Add python.exe to PATH”）
```

装完重新双击 `一键注入.cmd`：脚本依次尝试 `.runtime\python`（放便携版可识别）、
`A7R3A_PYTHON` 环境变量、`py` 启动器、`PATH` 里的 `python`/`python3`。

**用 DSH 代劳（不想敲命令的话）**

把这份 `README.md` 整个交给 **DSH（DeepSeek Harness）** 或其它 AI 编码代理，说一句：

> 按这份 README 帮我检查环境、装好 Python，然后完成一键注入。

代理会读本节 → 检查 PowerShell / Python → 缺什么装什么 → 再执行 `一键注入.cmd`
（或 `python host\r3a_inject.py --kmod ... --so ...`）。

---

## 六、功能状态

| 功能 | 状态 |
|---|---|
| 第 7 大类「拓展菜单」 | ✅ |
| 菜单触摸（默认开） | ✅ |
| 二级菜单（快门音效设置 / LUT 参数调整） | ✅ 实机验证通过（2026-12-06） |
| 二级列表滑动翻页（一次 6 行） | ✅ 实机验证通过（2026-12-06） |
| 右下角触摸返回 | ✅ 实机验证通过（2026-12-06） |
| 双指缩放 / 滑动 | ✅ |
| 水平仪 + 直方图双显 | ✅ |
| EV 拨盘屏蔽 | ✅ |
| 回放对焦框 | ✅ |
| 快门音效（内置 + 卡上自定义） | ✅ |
| **LUT（自定风格 / 强度 / 对比 / 饱和 / 高光 / 阴影 / 褪色）** | ✅ 预览 + **直出 JPEG** 均已实机验证（2026-12-06 / V1.40 补高光、阴影） |
| LUT 档位细调（-6..+6 十三档） | ✅ 实机验证通过（2026-12-08） |
| **实时 LUT 浮窗（1/4 屏侧边，长按唤出）** | ✅ V1.50 新增，见 [docs/LUT-VIEW.md](docs/LUT-VIEW.md) |
| **LUT 强度 10%–200%（20 档）** | ✅ V1.50（内核 ABI v2；旧内核自动降级 10 档） |
| **`.zplook`（ZPLOOK01）相对矩阵包** | ✅ V1.50，见 [docs/ZPLOOK.md](docs/ZPLOOK.md) |
| **PP（S-Log/HLG）自动旁路** | ✅ V1.50，STAT `pp=1` 即旁路 |
| 单色 look 保护（饱和度自动归零） | ✅ 实机验证通过（2026-12-08） |
| **UI 60fps 加速** | ✅ 实机验证通过（V1.50 起**默认开**，可在第 1 页关掉；`quit` 可卸载） |
| EV 拨盘去重（点一次只走一行） | ✅ 实机验证通过（2026-12-08） |
| 恢复全部默认（二次确认） | ✅ 实机验证通过（2026-12-08） |
| LUT 自定义包（SD 卡） | ✅ **可用**：`LUT\` 放 `.bin`，第 2 页「刷新 SD 卡 LUT 包」即加载 |
| LUT 自制工具（.cube / .zplook → ZVLOOK01） | ⏳ 待推进，见 [docs/LUT-GUIDE.md](docs/LUT-GUIDE.md) §5 |
| 画幅遮罩 | ⏳ **已移出菜单**，列入待开发（TOBE），等内核补丁 |
| **B门 14-bit RAW** | ✅ V1.50：纯内存解锁，内核先校验 96 字节站点，不匹配直接拒绝 |

---

## 待开发（TOBE）

以下功能**需要内核侧补丁**才能实现，暂时不放进菜单（等方案确定后再加回）：

| 功能 | 状态 | 说明 |
|---|---|---|
| 实时取景画幅遮罩（4:3 / 1:1 / 2.35:1 + 显示样式） | 待开发 · 等内核补丁 | 单纯在用户态调 `GEN_Lines::setLineNum/drawLine` 会让机身卡死（R3A 实测），需要内核侧配合的合成方式 |

| 原生 4:3 画幅（含 4:3 JPEG 尺寸） | 待开发 · 等内核补丁 | 内核 canvas + CautionConfig 用户态节点两段，与 14-bit 同一批 |
| LUT 强度 10%-200% | ✅ V1.50 已完成 | 内核 ABI v2：`strength10` 扩到 5 bit（1..20） |
| `.zplook`（ZPLOOK01）包 | ✅ V1.50 已完成 | 转码进合并目录 + 内核 `rel × stock`，详见 [docs/ZPLOOK.md](docs/ZPLOOK.md) |

> 这三项在 V1.3 里**已从第 7 大类移除**，不再显示死项。
> 想跟踪进展看 `docs/MASK-ANALYSIS.md`（遮罩的已证事实与卡点）。

## 七、目录结构

```
A7R3A-拓展菜单-V1.00/
├─ 一键注入.cmd            ← 双击注入（绿色，失败变红）：先内核模块，再菜单模块
├─ 卸载.cmd                ← 双击卸载菜单模块
├─ 抓取四管线STAT.cmd      ← 四管线取证：选 look → 半按+实拍 → 逐管线判定
├─ lut/                    ← 随包 LUT 素材（6 个 ZVLOOK01 包，共 60 个 look，GPL-3.0）
├─ README.md               ← 本文件
├─ VERSION.txt             ← 版本与适用机型
├─ LICENSE.md              ← MIT + 上游许可 + 第三方声明
├─ test.ps1 / test.cmd     ← 注入流程（-OneClick / -So / -Kmod / -Gates / -Quit ...）
├─ build/                  ← 构建产物（.\build.ps1 生成，不入库）；一键注入缺省用它
│   ├─ addon_lut.so        ← 一键注入使用的模块（3 页，第 3 页 LUT；素材读 SD 卡）
│   ├─ addon_release.so    ← V1.00 发布版（2 页，无 LUT）
│   ├─ addon_all.so / addon_core.so / addon_s1..s5.so
├─ prebuilt/
│   ├─ a7r3_fl4_r3a.ko     ← FL4 内核模块（LUT，15,992 B，64 look，实机验证版）
│   ├─ a7r3_fl4_r3a_probe.ko ← 只读探针（核对 5 个站点，不写内存）
│   └─ a7r3_fl4.ko / a7r3_lut_probe.ko / lut_*.ko  ← 上游与旧探针
├─ dist/                   ← 成品 + SHA256SUMS.txt（校验用）
├─ docs/                   ← 全部技术文档
│   ├─ LUT-GUIDE.md             LUT 使用 / SD 卡格式 / 自制参考
│   ├─ LUT-VIEW.md              实时 LUT 浮窗：用法、按键、差异与排查（V1.50）
│   ├─ ZPLOOK.md                .zplook 包：格式、兼容性、相对矩阵（V1.50）
│   ├─ ASPECT-R3A.md            4:3 / B门 14-bit 站点定位报告（C0）
│   ├─ FL4-R3A.md               FL4 内核模块：站点表、证据、排查
│   ├─ LUT-VERIFICATION.md      四条管线实机认证记录（三次 STAT 快照 + 逐管线判定）
│   ├─ LUT-PACKS.md             随包 LUT 包的来源、许可、正确性状态与多包机制
│   ├─ DEBUG-LOGS.md             2026-12-07 实机日志摘录（多包合并 / 60 look / 滚动修复）
│   ├─ MOBILE-INJECT.md          手机注入（单 APK / Termux）：机型参数、LUT 落点、来源
│   ├─ ISSUE-1-LUT-GAMMA-SITE.md  issue #1：社区给的 b.w 照片 gamma 站点核对与回复
│   ├─ LUT-PROGRESS.md          LUT 早期进度（历史，结论已被 FL4-R3A.md 取代）
│   ├─ MASK-ANALYSIS.md         画幅遮罩：结论与卡点
│   ├─ ACCEPTANCE.md            实机验收单
│   ├─ DEVICE-SESSION-RESULTS.md 实机测试记录
│   ├─ FEATURE-MATRIX.md        功能拆散验收矩阵
│   ├─ PORT-NOTES.md            移植技术说明（重定基方法）
│   └─ DEVICE-TEST-PLAN.md      早期测试计划
├─ host/                   ← 注入工具（pyusb + pmca + 自研 injector）+ 四管线取证（fl4_stat.py / fl4ctl）
├─ tools/                  ← 重定基表、补丁、校验脚本
├─ local/                  ← 自有入口与桩
│   ├─ core/               ← 本项目改写的 core（fb panel 合成 / stride 绘制 / 按键拦截）
│   └─ modules/            ← 本项目改写的模块源码（LUT 多包加载 / 包选择菜单 / 浮窗），构建时覆盖 build/src
├─ vendor/upstream-src/    ← 上游源码（未改动）
├─ kmod/                   ← 自编内核模块源码（只读探针/扫描器）
│   └─ fl4/                ← A7R3A FL4 模块源码（fl4.c / stubs / abi + build.cmd）
├─ sysroot/                ← 空（不再分发固件派生库，见 sysroot/README.md）
├─ work/                   ← 辅助脚本（音效生成等）
└─ .toolchain/             ← 随包 Python 依赖（免安装运行）
```

---

## 八、安全边界

- **只写 `/tmp_bt`（RAM）**，从不触碰相机 Flash；
- 内核模块只改**已载入内存**的 av-cam 代码（5 个站点），逐个站点字节校验，
  写不进去会自动回滚；`sel=0` 时完全直通；
- 单实例保护：一次开机只能注入一次，重复注入会被拒绝；
- 型号校验：非 ILCE-7RM3A 直接拒绝；
- 任何异常 → 拔电池 10 秒，相机完全恢复。

---

## 九、许可

本工程：**MIT**，全文见 [LICENSE.md](LICENSE.md)。

**随包 LUT 素材（`lut/`）是例外**：6 个 `.bin` 原样来自 YN-error/a7r3-toolkit（其上上游为
dino2048/ZV-E10-Custom-LUT），两者均为 **GPL-3.0**，因此这 6 个文件按 GPL-3.0 分发，
本仓库不对它们附加任何额外限制。详见 [lut/NOTICE.md](lut/NOTICE.md)。

**用途**：本项目面向**个人自用**发布 —— 不提供任何担保，不鼓励商业用途或批量分发。
这句话是立场与免责声明，不是许可条件；实际授权仍以 MIT（代码）+ GPL-3.0（LUT 素材）为准。
固件只改内存、不写 Flash，也不分发任何固件。

| 组件 | 许可 / 来源 |
|---|---|
| 菜单模块 `build/addon_*.so` | 本项目 MIT；其中 V1.50 从上游 v3.1 移植的文件（`local/core/*`、`a7r3_lut_view.*`、字模生成器）按上游 **GPL-3.0** 授权，详见 [LICENSE.md](LICENSE.md) |
| FL4 内核模块 `prebuilt/a7r3_fl4_r3a.ko` | MIT，由上游 `src/kmod/a7r3_fl4.*` 移植到 A7R3A |
| `lut/*.bin`（6 个 LUT 包，60 look） | **GPL-3.0**，原样来自 YN-error/a7r3-toolkit ← dino2048/ZV-E10-Custom-LUT；见 [lut/NOTICE.md](lut/NOTICE.md) |
| `.toolchain/` 随包 Python 依赖 | 各自许可（pyusb / pycryptodome / cffi / cryptography / keystone-engine / libusb-package），见各包 `*.dist-info/licenses/` |
| nolan 的两个仓库 | **仅作参考阅读**，本工程未包含其任何代码或素材 |

Sony / ILCE / BIONZ 为 Sony 集团商标；本工程为独立非官方作品，与 Sony 无关。
