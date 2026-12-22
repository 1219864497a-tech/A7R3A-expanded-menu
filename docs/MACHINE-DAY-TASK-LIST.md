# 连机日任务清单（A7R3A fw1.00）

> 目标：先**只读取固件证据**，离线补地址/构建；只有用户明确同意后才做运行期注入。
> 不写 Flash、不写 Backup、不 rmmod FL4、不拿旧 `dist/`/`prebuilt/` 产物上机。
> 每个检查点留命令输出/哈希/日志；失败立即停，不重复试错切换驱动。

## 0. 连机前（纯离线，可先跑）

- [ ] 在仓库根目录确认工作区状态和当前产物：
  ```powershell
  pwd
  git status --short
  Get-FileHash build\addon_lut.so -Algorithm SHA256
  # 应为 68094946B526931BDA6609296AB4D3CBE6D9DB7BE55EE09B6CF7EB596914E2C0
  ```
- [ ] 跑离线回归：
  ```powershell
  $env:PYTHONIOENCODING='utf-8'
  python -B -m unittest discover -s tests -p 'test_*.py' -q
  # 期望 107 tests OK（以当前代码实际结果为准）
  ```
- [ ] 记下当前 107 项测试结果、`build/` 产物哈希和 `git status`，**不提交、不覆盖旧产物**。
- [ ] 确认 `sysroot/libc/dl/pthread` 和 `sysroot/libcompiler_rt_pic.a` 存在；缺任何一项先不要做完整构建。
- [ ] 相机电量 >50% 或假电池；准备读卡器/备份卡；记录相机序列/固件。
- [ ] **不要**把 `dist/`、`prebuilt/` 旧二进制当新版；不运行来源不明的第三方脚本。

## 1. 只读基线（先做）

- [ ] 冷启动：拔电池约 10 秒后重装；如需 Service Mode，启动后确认 USB 节点和驱动。
- [ ] 只用只读命令列出关键文件，不写 `/tmp_bt` 钩子：
  ```powershell
  # 示例：用现有 r3a_inject.py 的只读命令通道；任何上传/注入前先确认命令本身只读。
  python host\r3a_inject.py --cmd "ls -l /lib/viewUnified2.so /lib/libmpr.so /lib/libBizFw.so /lib/libObj.so /lib/libInfraFsys.so /usr/share/app/viewStlrec.uxc"
  python host\r3a_inject.py --cmd "sha256sum /lib/viewUnified2.so /lib/libmpr.so /lib/libBizFw.so /lib/libObj.so /lib/libInfraFsys.so /usr/share/app/viewStlrec.uxc"
  ```
  如果 `--cmd` 在当前 host 会隐含注入或需要 Service Terminal，先停下确认，不要盲目执行。
- [ ] 将下列 A7R3A 文件**只读**取出并记录大小/SHA-256（建议存到工作区外或已忽略的 `firmware/r3a/` 本地目录，不提交到仓库）：
  - `/lib/viewUnified2.so`
  - `/lib/libObj.so`
  - `/lib/libmpr.so`
  - `/lib/libBizFw.so`
  - `/lib/libInfraFsys.so`
  - `/usr/share/app/viewStlrec.uxc`
  - 如可只读取得：`/usr/lib/libbackup.so`、`av-cam` 文件/对应当前运行镜像（记录来源）
- [ ] 核对以上是 **A7R3A fw1.00** 的文件，不用 A7R3 v3.10 文件冒充；保存版本、大小、SHA-256。
- [ ] 只读列出 `/lib` 和 `/usr/lib` 的完整清单，确认没有同名但版本不同的库。
- [ ] 记录当前 `addon.log`（如有）及是否处于干净冷启动；不把旧 log 当新结果。

## 2. 离线分析（回到电脑后）

- [ ] 对 `libInfraFsys.so` 找 `PF2_FWRITE` / `PF2_FSYNC` / `PF2_MKDIR`、TNTFS 对应入口和参数；确认 A7R3A 的 SD 写路径，再谈配置持久化。
- [ ] 对 `viewUnified2.so` 找 EV hold 的 `Set/GetExposureBias`、step、事件入口；确认 ABI/槽位/首指令。
- [ ] 对 `viewUnified2.so`+`libObj.so` 找 LCD60 4 个入口、Backup id、VPH 页指纹。
- [ ] 对 `viewUnified2.so`+`libmpr.so`+`libObj.so` 找包围对焦的 11 个函数、MPR 写照片结构。
- [ ] 对 `viewUnified2.so`+`libObj.so` 找长曝 13 个事件/结构及 FL4 收帘站点。
- [ ] 对 `av-cam`/内核镜像复核 4:3、视频编码器/Imola/NR/HEVC 相关站点；没有文件就记为“未解锁”，不猜值。
- [ ] 对 `viewStlrec.uxc` 计算 A7R3A slot 指纹，补 `host/gen_dual_hud_payload.py` 的 A7R3A 支持（当前内嵌 fallback 已可用，但生成器仍可改进）。
- [ ] 每新增地址都写：来源文件/符号/行号/首指令校验/对应 R3 候选；更新 `tools/recovered_p5/offsets.h` 或 `offsets_r3a.json` 并加回归测试。
- [ ] 离线构建：完整 `.so`、Core、`.ko`（改动内核时）全部通过 `undef_check`、`validate_arm32_shared_elf`、kernel marker 校验、unittest、PS parser。

## 3. 分阶段运行期验证（每个都要用户明确同意；不要一次全开）

- [ ] **Stage A 基线**：冷启动 → 默认无额外 gate 的完整版（先不启 dcal/不可靠模块），确认 `SDK_PREFLIGHT_BAD=0`、`SDK_INSTALL_COMPLETE`、无 `SDK_FAULT`。
- [ ] **Stage B 画幅遮罩**：冷启动 → `-Gates grid`（只开 `addon_grid`），记录 `SDK_MASK_INSTALLED/RATIO/STYLE/HITS`；确认 4:3/1:1/2.35:1 和三种样式。只做一项一冷启动。
- [ ] **Stage C 屏幕校色**：冷启动 → `-Gates dcal`（仅校色门），先看 `SDK_DCAL_READY/INSTALLED`；验证关闭/全零 passthrough、Apple P3、LCD↔EVF、关闭回 stock；记录 `SDK_DCAL_*`；不得默认开启。
- [ ] **Stage D 已知风险模块（保持默认禁用）**：`i4` pb_focus / `i5` shutter_sfx / `addon_pbwave` 只有在重新确认 ABI 后才逐项冷启动；出现崩溃立即停，不叠加重试。
- [ ] **Stage E 新功能**：配置持久化 → EV 长按 → LCD60 → 包围 → 长曝 → 4:3 → 相册/实时示波器 → 视频。每个功能单独 gate、单独冷启动、单独日志，失败不改默认。
- [ ] 每个阶段结束：正常 quit 或冷启动，确认 `addon_live` 清、FL4 冷启动清、没有交叉污染。

## 4. 过关标准（每项）

- [ ] 日志有明确 ready/install 标记，无 `SDK_FAULT`/`SDK_INIT_ABORT`/未预期 mismatch。
- [ ] 用户可见结果与日志一致（不能只看 ready）。
- [ ] 关闭/quit 后恢复原厂行为；重启后无残留（除用户明确保存的 SD 配置）。
- [ ] 输出写回 `docs/DEVICE-SESSION-RESULTS.md` / 新测试记录，并更新哈希/默认门策略。
- [ ] 未验证的项目继续标“未验证”，不得因离线编译通过而写成已实机通过。

## 5. 当前明确不要做

- [ ] 不把 R3 的 `libObj/viewUnified2` 地址直接套进 A7R3A。
- [ ] 不写 `Backup_sync_*` / Flash / NVRAM；不跑 `sony-a7r3a-shutter-sound` 的刷写教程。
- [ ] 不 rmmod `a7r3_fl4.ko`；不重复绑定/切换驱动来“试一下”。
- [ ] 不把旧 `.so/.ko`、fork 整包或旧 `dist/` 当新版注入。
- [ ] 不在同一冷启动重复注入/叠加旧钩子。
