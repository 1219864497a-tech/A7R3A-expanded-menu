# 2026-12-20 A7R3A 实机测试记录

设备：ILCE-7RM3A，USB 0D99（正常）→ Service Mode 0336（WinUSB）。  
没有写 Flash/Backup；所有操作仅在 `/tmp_bt` 或 Service Mode 只读文件读取。  
**所有结果仅限本次连接状态，不能替代长期/多机验收。**

## 只读固件提取

Service Mode 路径实际为 `/usr/lib/...` 和 `/usr/share/app/viewStlrec.uxc`（不是 `/lib/...`）。
通过 Service Terminal 分块 base64 只读拉取到 `build/fw_r3a/`，并与相机 `/bin/busybox md5sum`
逐项比较一致：

| 文件 | 大小 | MD5 |
|---|---:|---|
| `viewUnified2.so` | 10,752,440 | `1fa57a6d951dc022fb91839e1fa24449` |
| `libmpr.so` | 12,454,172 | `9bfb7ffb750ca8a056015c95e0480b4d` |
| `libBizFw.so` | 317,848 | `bb6ba5193568fd1779e1cc34cc0a1521` |
| `libObj.so` | 19,484,036 | `f9b0e2f6ad4e8a88e626b49b8bce4a16` |
| `libInfraFsys.so` | 411,504 | `b7f9725a5100fc5146a07f4160256e0f` |
| `libbackup.so` | 9,336 | `00b195929ee642b85de62e1600ca7d02` |
| `CautionConfig.so` | 10,114,420 | `1f621f9cc3e27b2aa0ec189803dd3185` |
| `viewStlrec.uxc` | 30,560 | `aa479957484e6681ffb8dc9f8ff9c215` |

- `viewStlrec.uxc` 的 slot 0x29/0x2a SHA-256 与现有 `gen_dual_hud_payload` 期望值一致；
  由它生成的 2380 B payload 与内嵌 `local/dual_hud_payload.b64` 字节完全相同。
- `libInfraFsys.so` 已确认导出：`fsys_GetDriveInfoFromPath 0x16af0`、
  `fsys_GetDeviceMutexId 0x16a10`、`fsysDep_UnlockDevice 0x24f08`、
  `Fsys_GetMountDrives 0x17d70`、`pf2_fopen 0x2cb84`、`pf2_fread 0x2cc30`、
  `pf2_fclose 0x2c9f8`、`pf2_fwrite 0x2cd74`、`pf2_fsync 0x2cd54`、`pf2_mkdir 0x2cf70`。
  这些正是新增 SD 配置模块使用的入口（源码中使用 Thumb 位 +1 的地址）。

## 主机上传问题与修复

- 本次 Service Mode 的 PMCA `PFUNC_FileControl WRITE`（`backend.writeFile`）对 16 B/26 KB/1.8 MB
  均超时；但 Service Terminal shell 写 `/tmp_bt` 正常。
- `host/deploy_ram.py:upload_tmpbt` 增加 **shell base64 回退**：仍写 `/tmp_bt`，用相机 busybox
  `base64 -d` 分块追加，每个 echo 行 640 个 base64 字符；此前 1024/2048/8192 字符行会在
  tty 行缓冲超时。最终仍用 `/bin/busybox md5sum` 核对 MD5；失败会拒绝继续。
- 这是主机传输层修复，不改变相机安全边界。

## 实际注入结果

1. **FL4 内核模块** `build/a7r3_fl4_r3a.ko`（26,320 B）上传并 insmod 成功：
   `a7r3_fl4: installed 5/5 hooks, write hook via probe_kernel_write`，host 看到
   `FL4_READY_5_OF_5`。
2. **完整 `.so` 默认无额外 gate**（1,828,204 B，`4F597CF4…8BE0A1646`）：dlopen 成功，
   `SDK_PREFLIGHT_BAD=0`，`SDK_INSTALL_MASK=0x7f`，`SDK_FULL_DEFAULT=1`，
   `SDK_INSTALL_COMPLETE`；LUT/LUTVIEW/STAPLE/WIFI5G/DUAL 等就绪日志，`SDK_DCAL_SKIPPED_OPT_IN`、
   `SDK_CFG_SKIPPED_OPT_IN`。当前状态日志无 `SDK_FAULT` / `SDK_INIT_ABORT`。
   （未做用户可见的菜单逐项验收。）
3. 通过软件 `reboot -f` 冷启动清 RAM 后，**仅 `A7R3A_GATES=dcal`** 再注入同一 `.so`：
   - `SDK_WANT_DCAL=1`；`SDK_DCAL_READY`、`SDK_DCAL_MODE=0x0`、`SDK_DCAL_ON=0x0`、
     `SDK_DCAL_PRESET=0x2`、`SDK_DCAL_INSTALLED=1`、`SDK_INSTALL_COMPLETE`。
   - 这是读 LCD 初始态的安装成功；**尚未在菜单里启用校色/切 EVF 验证实际生效**。
   - 本次未加载 `.ko`，所以 `SDK_LUT_READY=0`、`SDK_STAPLE_READY=0`（符合门控/依赖）。
4. **配置持久化模块** 已编入完整 `.so`，并已带 `addon_config` gate 冷启动注入：
   - 冷启动后仅 `A7R3A_GATES=config` 注入：`SDK_WANT_CONFIG=1`、`SDK_CFG_LOAD=0x0`
     （无旧文件）、`SDK_CFG_INSTALLED=1`、`SDK_INSTALL_COMPLETE`，无 FAULT/INIT_ABORT。
     说明真实 A7R3A 的 `libInfraFsys` 路径能够完成只读扫描/安装；**SD 写入与重启读取尚未触发**。
   - 只有菜单里改变一个已纳入配置表的设置，才会进入 1.5 s 去抖后的保存并看到 `SDK_CFG_SAVE=1`。
5. 冷启动后仅 `A7R3A_GATES=grid` 注入（同版 `.so`）：
   `SDK_WANT_GRID=1`、`SDK_NEW_GRID_BEFORE`、`SDK_MASK_INSTALLED=1`、
   `SDK_NEW_GRID_AFTER`、`SDK_GRID_ENABLED=1`、`SDK_INSTALL_COMPLETE`，无 FAULT。
   这验证了本轮纠正后的 8 个 grid 值及 `SET_SIZE` Thumb 位在真实 A7R3A 的**安装槽门控**通过；
   仍未在菜单里选择 4:3/1:1/2.35:1 检查实际绘制与样式。
6. 新构建 1,842,176 B（`4118CB01…99A58B37`）加入 EV hold-key 代码后，冷启动仅
   `A7R3A_GATES=evdial` 注入：`SDK_WANT_EVDIAL=1`、`SDK_EVDIAL_READY=1`、
   `SDK_EVDIAL_INSTALLED=1`、`SDK_INSTALL_COMPLETE`，无 FAULT/INIT_ABORT。
   说明 A7R3A 三个 EV 函数入口的首指令校验通过；尚未验证菜单/按键调曝光（且目前还没有
   该项菜单入口，需先用 config 的 `ev.hold_key` 或下一轮菜单接线）。
7. 最新 1,846,376 B 构建（`64996347…42ECB18B`，在第 3 页加入“长按按键调曝光补偿”）冷启动后仅
   `A7R3A_GATES=evdial` 注入：`SDK_PREFLIGHT_BAD=0`、`SDK_WANT_EVDIAL=1`、
   `SDK_EVDIAL_READY=1`、`SDK_EVDIAL_INSTALLED=1`、`SDK_INSTALL_COMPLETE`，无 FAULT/INIT_ABORT。
   菜单节点安装未崩溃；**尚未在菜单里选中该项或实际长按+转轮验证曝光变化**。
8. `frame_mask`、`pb_focus`、`shutter_sfx`、`pb_wave`、完整回放/LUT 等仍需后续逐项测试；
   其中 pb_focus/SFX/pb_wave 保持默认禁用。

## 当前设备状态

相机最后在 Service Mode 0336，`evdial` gate 的模块（1,846,376 B）处于已加载状态，未执行 quit。下次测试前
应先让模块 quit 或冷启动；不要在同一开机周期重注。USB 驱动绑定可能仍为本次测试的
WinUSB（`oem254.inf`）。相关日志在 `build/device_*.log`（本地，不提交）。
