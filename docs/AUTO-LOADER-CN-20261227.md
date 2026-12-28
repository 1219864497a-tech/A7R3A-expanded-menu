# 2026-12-27：国行菜单无「认证标识」的自动触发 loader

## 背景

相机机型的 CameraInfo 为 **ILCE-7RM3A**，但原厂简体中文菜单的「菜单项目列表」里没有 `认证标识`
（Sony 帮助标注为仅部分型号/海外规格产品提供）。原默认 loader（228,652 B，SHA-256 `31b2145a…`）
在 ARMED 后只安装 `viewUnified2 / CertificationLogo` 的 EXEC 钩子并等待该菜单项被确认；
国行没有这个入口，因此冷启动后不会进入 SD/FL4/dlopen 加载。

## 自动触发版改了什么

- 基线：最终动态盘符扫描 loader 源码 commit `cefbad7867d65fb4457e6be168bc45113367c3a0`（`cefbad7`，原 DSO 223,436 B）。
- 只改 glue `persist/port/a7r3a_port_preload.c`：`a7r3p_device_attempt()` 不再调用
  `a7r3p_a7r3a_wait_exec_trigger()`；改为调用 `a7r3p_auto_wait_init()`，反复尝试同一个严格 one-shot
  `a7r3p_a7r3a_try_init_once()`，直到成功或超时。
- 构建参数：worker 初始等待 5,000 ms；每 1,000 ms 重试一次；总窗口 300,000 ms（5 分钟）；
  成功后先等 1,500 ms 再走原来的 `ensure_tmp_bt -> make_port -> boot`。
- 安全边界保持：`dev->lock_poisoned` 在任何重试前后都检查，发现后立即停止；
  动态盘符扫描仍只接受 `/dev/mmc*` 且 FAT `fs_type=0x03` 的 SD；非 mmc 候选只查询名称/fs 并解锁跳过，
  不读取或写入 nflash。STATE/FL4/dlopen 仍只在初始化成功后执行一次。
- 自动版不包含 loader 侧的 TextSprite 标签钩子（该钩子只用于把有认证入口的机型改名为「一键固化」）；
  随包插件仍带原生 resource-id 改名代码。
- **v2（实测修正）**：首次真冷启动时，A7R3A 的蓝牙服务把 `/tmp_bt` 预先挂载为 `tmpfs size=1024k`；
  自动版虽然完成了初始化、FL4 加载和尝试暂存，但 2,132,592 B 的插件在 1 MB tmpfs 里只写入了 1,032,192 B，
  暂存校验失败并留下 `STATE.BIN=TRYING`，因此插件没有加载。
  修正：`a7r3a_port.c` 的 `a7r3p_a7r3a_ensure_tmp_bt()` 读取 `/proc/mounts` 中的 `size=`；
  当已有 `/tmp_bt` tmpfs 小于 4 MiB 时，用原始 `mount(2)` 以 `MS_REMOUNT` 保留原挂载标志并扩容到 `size=16M`，
  复查 fstype 与 size 后才继续；原本 ≥4 MiB 的挂载不缩小。

## 产物

| 项 | 值 |
|---|---|
| 文件 | `prebuilt/oneclick-a7r3a-20261226/a7r3_auto_preload_cn.so` |
| 大小 | 225,952 B |
| SHA-256 | `dd718a0eefb5e8feec99c1ee43ac68d7982fb24192fc09e1231988b4f9d50b14` |
| MD5 | `1a2a70722635c77edf064b3deaf2a7b1` |

ELF 审计结果（`AUTO_LOADER_AUDIT_OK`）：

- ET_DYN / EM_ARM，32 位小端；`.init_array` 指向 `a7r3p_preload_ctor`。
- 无 `DT_NEEDED`；`DT_RELCOUNT` 已按上游同款管线改写为 `DT_DEBUG`；无 `DT_RELACOUNT`。
- `.dynsym` 只有弱未定义 `pthread_create`（`STB_WEAK` / `STT_FUNC`）。
- 反汇编 `a7r3p_device_attempt`：调用 `a7r3p_a7r3a_try_init_once`、`a7r3p_a7r3a_post_exec_delay`，
  不调用 `a7r3p_a7r3a_wait_exec_trigger`。
- 构建使用 Zig 0.17.1（官方 PyPI wheel 0.17.1），链接期 stub 只用于让弱 `pthread_create` 保持 `STT_FUNC`，
  未被引用，未进入 `DT_NEEDED`；系统未安装该 stub。
- 在服务终端实测：`mount -o remount,size=16M /tmp_bt` 返回 `RC_0`，`/proc/mounts` 从
  `size=1024k` 变为 `size=16384k`，文件保留。

## 实机验证与回滚

- 默认流程会把 `/etc/A7R3PRE.SO` 替换为自动版 v2（MD5 `1a2a70722635c77edf064b3deaf2a7b1`），`/etc/ld.so.preload` 保持指向它。
- 升级旧 loader 前，流程会把原版保存到 `/etc/A7R3PRE.PREV`；本机保留的是 EXEC/标签版（MD5 `7038141014f5e53e17db63472002158a`）。
- 分享包里**不包含**任何人的相机备份、`STATE.BIN`、执行日志或运行缓存；首次运行脚本时会自行生成这些本机数据。
- 回滚到 `.PREV`：重新连接电脑后运行一键固化的 `--restore-prev`（会先做全量只读备份）；
  恢复原厂启动用 `--uninstall`（同样先备份）。
- 开发过程中，第一版自动加载器在真冷启动里已验证 `ssboot=idle`、`im.elf` 映射、FL4 加载成功，
  但暴露出 1 MB `/tmp_bt` 截断插件并留下 `STATE.BIN=TRYING`；因此加入了上述 tmpfs 扩容修正。
- **v2 已在 A7R3A 国行机上通过拔电池冷启动实测成功**：第 7 类「拓展菜单」出现，SD 状态为
  `OK slot=A seq=1`，manifest digest 仍为 `cd990eaa1c12cc33`。**国行没有「认证标识」/「认证界面」是正常情况**；
  自动版不依赖该入口，没有它也能加载。
- 更多本机操作日志和备份属于私有数据，不随分享包分发。

## 构建依据（可选复现，不属于使用本包所必需）

- 上游源码基线：commit `cefbad7867d65fb4457e6be168bc45113367c3a0`（`cefbad7`）。
- 改动：`persist/port/a7r3a_port_preload.c`（自动触发轮询）与 `persist/port/a7r3a_port.c`（`/tmp_bt` 小于 4 MiB 时扩容到 16M）。
- 工具链：Zig 0.17.1；链接时临时 stub 让弱 `pthread_create` 成为 `STT_FUNC`，产物未产生 `DT_NEEDED`；
  `DT_RELCOUNT` 按同款构建管线改为 `DT_DEBUG`。
