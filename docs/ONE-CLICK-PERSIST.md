# A7R3A 一键固化（小白流程）

> 双击仓库根目录的 **`一键固化.cmd`** 即可；它会自己申请管理员权限。
> 适用：A7R3A fw1.00，Windows 10/11，Python 3.8+，SD 卡已插入电脑读卡器，相机开机并用数据线连接电脑。
> 写入范围：只写相机 nflasha10 的 `/etc/A7R3PRE.SO`、`/etc/ld.so.preload`，以及 SD 卡
> `A7R3EXT\PERSIST`。不碰 nflashB0/B1、nflasha5、分区表、`/usr`、`/setting`。

## 操作（照抄即可）

1. 相机 **USB 连接方式 = 大容量存储**，开机，用数据线连电脑；SD 卡同时插在电脑读卡器里。
2. 完整解压压缩包后，双击根目录的 **`一键固化.cmd`**。
   - 一定要在解压后的目录里运行，不要在压缩软件里直接双击。
   - 缺 Python 时窗口会提示 `winget install Python.Python.3.11`；装好后再双击。
3. 看到风险提示，输入大写 **`AGREE`**。
4. 脚本会先写 SD 卡；如果是全新相机，会先自动备份 `/dev/nflasha10`（只读，约 **10–60 分钟**，保持 USB 连接、不要断电）。备份完成后按提示输入大写 **`YES`**，才会真正写 `/etc`。
   - 已经是当前版本的相机/SD，脚本会自动跳过对应写入；重复运行是安全的。
5. 看到 `一键固化成功` 后：
   1. 拔掉 USB 线，把 SD 卡插回相机。
   2. **拔相机电池，等 10 秒再装回**（彻底冷启动，不要用软重启）。
   3. 开机等约 30 秒；进入 `MENU → 设置 → 第 7 页`，点 **`认证标识`** 执行一次。
   4. 等约 20–40 秒，再按 `MENU`，出现第 7 类 **`拓展菜单`** 即成功。
6. 以后每次冷启动，开机后执行一次 `认证标识` 就会从 SD 加载扩展插件和 FL4。不点则只保留原厂功能。

## 会拒绝/停止的情况（不要绕过）

- `SD 处于 TRYING`、`STATE.BIN` 损坏、SD 上有旧版/不完整槽：不会自动覆盖，保护现场。
- 相机 `/etc` 已有未知文件，或只存在两个目标文件中的一个：不会覆盖，先查《A7R3A-PERSIST-OPERATIONS.md》。
- `/tmp_bt` 不能挂成 RAM tmpfs、备份失败、备份后哈希不符：不会写 `/etc`。
- `恢复驱动失败`：脚本退出码 70；在管理员 PowerShell 里运行
  `python -u host\win_usb_driver.py restore`，然后重新运行一键固化。

## 默认使用哪个插件？

- 默认：`build\addon_lut_zh.so`，2,038,912 B，SHA-256
  `01b758a1ab7ba44a0b354c4db5f8e6ce76b3662f2e7624d8c4ac42ff4cc3424a`
  —— 上一轮实机确认显示正常的“LUT 中文名”稳定版。
- FL4：`build\a7r3_fl4_r3a.ko`，34,620 B，SHA-256
  `b8dc9419048b5939cdc1adde2e287e31a3a8589571fdd61ba40f589a665d78d7`
- 持久化 loader：`build\persist-loader\pin-d6ed0491-drivescan-20261223\a7r3_persist_preload_worker_port_armed_smoke.so`，
  223,436 B，SHA-256
  `d6ed04913e9d0ef962e6e473e8a036aaa596eefb3da11aac86d3c3b1c9ff24d1`
  —— 已实机验证成功（不接 USB 时 EXEC 触发自动加载）的最终版。
- 高级用户要装别的插件：
  `python host\oneclick_persist_a7r3a.py --plugin build\addon_lut_zh_persist.so`
  （需自担该候选版本的风险；只接受 ELF32 ARM DSO）。

> 注意：当前工作树处于 `rollback-6b337ad` 分支，旧提交的跟踪文件已回退；上述三个最终
> 二进制仍保存在 `build\`（未跟踪）。直接把脚本发给别人时，请连同完整 `build\` 目录和
> `host\` / `persist\` / `tools\` 打包；仅从本分支 Git 克隆不含 `build` 二进制的环境会明确
> 提示缺少文件并停止。
>
> 排查：所有写入前都会回读校验并打印。日志为控制台输出；也可在 PowerShell 里运行
> `python -B host\oneclick_persist_a7r3a.py --dry-run --yes --sd E:\` 只检查、不写 SD 和相机。
> 只准备 SD（不接相机）：加 `--skip-camera`。只读/恢复旧状态请使用
> `docs\A7R3A-PERSIST-OPERATIONS.md`（当前回退分支的教程对应旧 loader，最终状态以本文为准）。
