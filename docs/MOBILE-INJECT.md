# 手机注入（A7R3A，外出便携方案）

相机在外、手边只有手机时最方便：安卓手机 + OTG 线就能完成同样的纯内存注入，现场补注入也不用回桌面上。两条路都基于
[YN-error/a7r3-toolkit](https://github.com/YN-error/a7r3-toolkit)，本项目只补 A7R3A 的
机型档与随包资产。

| 方式 | 形态 | 适用 |
|---|---|---|
| **单 APK**（推荐） | `A7R3A INJECTOR`（原 A7R3Probe），内置 CPython 运行时 | 普通用户 |
| Termux 脚本 | `mobile/termux/*.py`，`inject --with-lut --model A7R3A` | 想改脚本/看日志 |

- 单 APK 下载：<https://github.com/1219864497a-tech/a7r3-toolkit/releases>
- 源码分支：`feat/a7r3a`（上游 PR：<https://github.com/YN-error/a7r3-toolkit/pull/1>）
- **v1.6.0 起改名 A7R3A INJECTOR、包名 `com.a7r3a.injector`**：独立应用，不再覆盖旧版/上游；
  只支持 A7R3A；SO / KO **只用内置资源**（随 APK 的 `prebuilt/r3a/`），GitHub 同步与本地覆盖入口已删除
- 当前 **v1.80**：随包 `addon_lut.so` / `a7r3_fl4_r3a.ko` / 探针与桌面 **V1.80** 逐字节一致
  （6 包 LUT 不变，60 looks），校验见 fork 根目录 `SHA256SUMS`

---

## 一、机型参数（实测）

| 项 | ILCE-7RM3 | **ILCE-7RM3A** |
|---|---|---|
| 大容量存储 PID | `0x0BFF` | **`0x0D99`** |
| 服务模式 PID | `0x0336` | `0x0336` |
| libdl `dlopen` / `dlerror` | `0xBC9` / `0xE05` | **`0xBB1` / `0xDED`** |
| libc `svc` | `0x24F78` | `0x24F78` |
| 随包菜单 SO | `demo_native_tab7_ram.so` | **`addon_lut.so`（本项目 V1.80 构建）** |
| 随包内核模块 | `a7r3_fl4.ko` | **`a7r3_fl4_r3a.ko`** |
| RAM 里 LUT 上限 | 18 | **64**（随包 6 包 60 look） |

> **机型固定 A7R3A**（v1.5.2 起注入页只有 A7R3A 一档）：机身的 USB 型号串不区分 R3A，
> 自动识别会落到 A7R3 档，于是装上 A7R3 的内核模块，`insmod` 直接
> `patch or rollback failed: -22`。App 里写死 A7R3A；`m2_deploy.py` 拒绝其它 `--model`。

## 二、APK 用法

1. 安装 `A7R3A-INJECTOR-v1.80.apk`（debug 签名；新包名，可与旧版并存）；
2. 相机 `MENU → 设置 → USB连接 → 大容量存储`，OTG 接到手机；
3. 注入页机型固定 **A7R3A**，按需勾选「启用 LUT」；
4. 点「一键注入」，**两次授权弹窗都点允许**（MSC 一次、切换后的 `0336` 一次）；
5. 看到 `DEPLOY_RC 0` 后拔线，相机按 MENU → 第 7 大类。

## 三、LUT 在手机上怎么落地

手机在服务模式下拿不到块设备，写不了卡的 FAT，所以分两步：

1. **必成**：6 个包逐个上传到 `/tmp_bt/`，再写一份 `/tmp_bt/a7r3_packs.txt` 索引；
   相机侧菜单模块按索引逐包加载（**包名保留**，菜单里能按包分类），本次开机立即生效；
2. **拷卡：做不到**（实测结论）。相机 shell 的 `/proc/mounts` 里**没有 SD 挂载点**，
   只有 `nflasha*`（内部 flash 分区，`/etc /setting /cert /lens /write /log` 这些 vfat）
   和 `/tmp_bt`；卡只有相机自己的文件 API（prfile）看得见。所以 `cp` 没有目标可写，
   App 会打印 `[!] 没找到带 DCIM 的卡挂载点，跳过拷卡`。

**要让 LUT 重启后还在，只能用电脑把 `lut\*.bin` 拷到卡里 `LUT\`。** 手机端负责的是
"本次开机 6 包 60 条全可用"（RAM 多包，不依赖卡）。

## 四、已知限制

- 切换服务模式后**必须再授权一次**（Android 机制）；超时会失败，APP 已自动重试 3 次；
- 勾选 LUT 会 `insmod` 内核模块，**进程内无法卸载**，恢复原厂要拔电池；
- 手机方案依赖机型允许 `detachKernelDriver`（部分 ROM 会 `BUSY`，只能换机或 root）；
- 与桌面一样**每次开机都要重新注入**，不写 Flash。

## 五、来源与许可

| 上游 | 用途 | 许可 |
|---|---|---|
| [YN-error/a7r3-toolkit](https://github.com/YN-error/a7r3-toolkit) | 单 APK 框架（CPython 运行时、UsbBridge、Termux 脚本、pmca 驱动） | **GPL-3.0** |
| 本项目 `A7R3A-expanded-menu` | A7R3A 的菜单 `.so`、FL4 内核模块、站点探针 | **GPL-3.0-only** |
| [dino2048/ZV-E10-Custom-LUT](https://github.com/dino2048/ZV-E10-Custom-LUT) | LUT 素材（经 YN-error `prebuilt/lut/` 移植到 R3 系列） | **GPL-3.0** |
| [Kevin2651486613/a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu) | 菜单与注入链的原始实现 | 见其仓库 |

- 手机端 fork 整体按上游 **GPL-3.0** 分发；桌面工程同样按 **GPL-3.0-only** 分发；
- `prebuilt/r3a/lut/*.bin` 为 GPL-3.0 素材，原样分发、不加额外限制；
- 相机侧加载顺序：**SD 卡 → RAM 多包 → RAM 单包**。卡里那份是权威集合，RAM 只是本次开机的临时副本；
  所以卡里放什么，菜单就显示什么，刷新不会把 RAM 的包算进来。
- 非官方修改，不提供担保，**仅面向个人自用**。
## 六、桌面发新版后，手机端怎么跟进

在手机仓库（fork）里两条命令：

`powershell
python android/A7R3Probe/sync_r3a.py                      # 同步 dist/prebuilt/lut 到 prebuilt/r3a
python android/A7R3Probe/release_a7r3a.py --version 1.5.3 --publish   # 提版本 + 构建 + 发 release
`

sync_r3a.py 会把桌面 `dist/addon_lut.so`（以及 `prebuilt/` 的 `.ko`、探针、
`lut/*.bin`）复制到 fork 的 `prebuilt/r3a/` —— 也就是 APK 里的 SO/KO。
`--dry` 可以先看差异；
elease_a7r3a.py 会自动把 versionCode +1、
改 APK 里显示的版本号、构建 out/A7R3A-INJECTOR.apk、建 release 并上传。
详细说明见 fork 的 android/A7R3Probe/README.md。
