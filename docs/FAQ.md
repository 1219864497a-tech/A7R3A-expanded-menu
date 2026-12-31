# 常见问题与运行环境

> 从 README 移出，保留完整排查表。适用 V1.71。

## 一、运行环境要求

| 依赖 | 要求 | 缺了会怎样 |
|---|---|---|
| 系统 | Windows 10 / 11，**64 位** | 不支持 |
| PowerShell | 5.1（系统自带）或 7+ | `一键注入.cmd` 跑不起来 |
| **Python** | **3.8+ 64 位**（解释器要自己装） | 报 `缺少运行环境：Python 3.8+`，退出码 5 |
| Python 依赖 | 已随包在 `.toolchain\`（pyusb / pycryptodome / cryptography / cffi / keystone / libusb） | — |
| **USB 驱动** | **向导式手动**：一键注入先固定干净基线并自动打开随包 Zadig 2.8，手动绑 `libusb-win32` 1.2.7.3；校验通过后注入，结束还原原生驱动（无需重启） | 按提示在 Zadig 里选 054C:0D99 → libusb-win32 (v1.2.7.3) → Replace Driver，关闭 Zadig 后脚本自动继续 |
| 相机设置 | USB连接 = **大容量存储** | 提示「相机不在『大容量存储』模式」 |
| 数据线 | 直连电脑，**不要经过 Hub** | 连接不稳定 / 检测不到 |

装 Python（任选其一）：

```powershell
winget install Python.Python.3.11
# 或 https://www.python.org/downloads/windows/ （安装时勾选 "Add python.exe to PATH"）
```

脚本会依次尝试 `.runtime\python`、`A7R3A_PYTHON` 环境变量、`py` 启动器、PATH 里的 `python`/`python3`。

## 二、常见问题

| 现象 | 原因 / 处理 |
|---|---|
| 窗口红色，`型号校验失败` | 不是 A7R3A。本工具只支持 ILCE-7RM3A |
| 窗口红色，`相机不在「大容量存储」模式` | 相机 MENU → 设置 → USB连接 改成「大容量存储」 |
| 提示 `无法固定驱动基线` | 相机不在原生 USBSTOR 或残留了 Sony libusb 驱动包；先跑 `.\test.ps1 -Restore` 恢复原生驱动，确认相机在大容量存储模式后再运行一键注入 |
| 提示 `未检测到可用的 libusb-win32 绑定` | 在自动打开的 Zadig 中选 Sony 相机（054C:0D99）→ `libusb-win32 (v1.2.7.3)` → Replace Driver，绑定后关闭 Zadig；仍失败可跑 `.\test.ps1 -Arm` 重新手动绑定 |
| Zadig 里**看不到相机** | 相机不在大容量存储模式 / 没插好 / 被"此电脑"占着；先拔插一次 |
| Zadig 绑定后仍"检测不到" | 重跑一次 Zadig 选 **Replace Driver**；确认驱动栏是 `libusb-win32` 而不是 WinUSB |
| 提示 `没有检测到相机` | 换数据线 / 换 USB 口 / 关掉"此电脑"里打开的相机盘符 |
| 提示 `ALREADY_LOADED` / `File exists` | 本次开机已经注入过。先跑 `test.ps1 -Quit`（会顺手删掉 `addon_live`），再重跑一次；仍然拦才**拔电池 10 秒**（只有真正断电才清 RAM） |
| `ModuleNotFoundError: No module named 'usb'` | 用的是便携/嵌入式 Python：它的 `pythonXY._pth` 会忽略 `PYTHONPATH`。`test.ps1` 现在会自动补好（同目录留 `.bak`）；也可手动把 `.toolchain`、`host`、`host\vendor` 三行写进 `_pth` |
| 菜单出来了、方向键能选，但**点屏幕没反应** | 先看相机日志里有没有 `SDK_MT_EN`（每秒一条）：没有 = 后台线程没在跑；有但没有 `SDK_MTOUCH_TAP` = 钩子被旧副本顶掉了（多半二次注入过）。先卸载并冷启动，再重新注入；仍复现请带上日志反馈 |
| 想换一份 `.so` / 回退到能用的版本 | `test.ps1 -OneClick -Build v11-lut`（已知可用的 V1.1 LUT 版，随包）；`-Build release` 用来对照"是不是 LUT 那层的问题" |
| `[!] FL4 内核模块未加载` | 菜单照常可用，只是 LUT 页无效；原因看 dmesg 里的 `a7r3_fl4:` 行 |
| LUT 页是灰的 | 内核模块没装，或注入顺序反了：冷启动后重跑 `一键注入.cmd` |
| LUT 列表只有「关闭」 | 卡根目录 `LUT\`（或 `ZVC\`）里没有有效 `.bin`；把 `lut\` 里的包复制进去再点刷新 |
| 刷新后列表没变 | 确认 `.bin` 放对目录、内容完整；必要时冷启动重注入 |
| **STAPLE 增强**是灰的 | 内核模块未加载，或站点与运行镜像不匹配（`dmesg | grep a7r3_fl4` 看 `staple=`） |
| STAPLE 开了但"没感觉" | 开关本身无弹窗；看菜单项是否显示「开」，或 `STAT` 里 `staple=1 hits=…` 是否增长 |
| 相机卡住、按键无反应 | 拔电池 10 秒。**不会损坏相机**（不写 Flash） |
| 双击 一键注入.cmd 一闪而过 | 不要在压缩包里直接运行，先**完整解压**到本地目录 |
| "Windows 已保护你的电脑" / 装驱动被拦 | 右键下载的 zip → 属性 → 勾选**解除锁定**后再解压 |
| 想读卡（相机不再显示为磁盘） | 运行 `test.ps1 -Restore`，相机变回磁盘；下次注入前需再跑一次 Zadig |
| 音效列表是空的 | 卡根目录建 `SHUTTER_SFX\`，放 `.wav`（PCM 8/16/24-bit，单/双声道，4k–96kHz）；仓库 `SHUTTER_SFX\` 已带 34 个自定义音源，整目录复制到 SD 根目录即可；模块上限 63 个 SD 音源 |

## 三、排查命令

```powershell
# 看驱动状态
python host\win_usb_driver.py status

# 只检查相机是否已绑定（不装驱动）
python host\win_usb_driver.py check-camera

# 看相机端日志
python host\r3a_inject.py --status

# 看内核模块统计（含 STAPLE 的 staple= 与 hits=）
python host\fl4_stat.py --diag

# 恢复 Windows 原生驱动（读卡用）
powershell -NoProfile -ExecutionPolicy Bypass -File .\test.ps1 -Restore
```
