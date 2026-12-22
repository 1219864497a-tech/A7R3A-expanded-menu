# A7R3A 拓展菜单 V1.82 离线候选（2026-12-21 晚）

> **状态（2026-12-21 晚更新）：已在 A7R3A 上完成首轮实机测试。**
> 冷启后加载新 ABI3 FL4 + V1.82 addon：**LUT Detail/CS Sharpness、原生第4页、浮窗 8+7 行、
> MENU 保留/取消、自动扫描、Fn 上下滑主路径通过**；ISO 滑动边界由用户接受。详细证据/限制见
> [DEVICE-SESSION-2026-12-21-V182.md](DEVICE-SESSION-2026-12-21-V182.md)。
> **后续续测（同一晚）：P1-1 校色升级（4页菜单、旧预设、色相/R/G 增益、实时浮窗基础操作）
> 与 P1-2 SFX v2.2（试听、电子快门触发、机械模式过滤）也完成首轮实机，用户确认通过。
> ARW 真实样本仍未校准，蓝增益未单独改值，SFX SD WAV 未安装/未测。**
> `dist/`、`prebuilt/` 仍是旧产物。新的 `.so` 必须与 ABI3 FL4 成对使用；旧 ABI2 FL4 不能
> `rmmod`，换装前先冷启动。测试结束时相机 RAM 里已是新 FL4 + V1.82 addon。

## 1. 最终产物

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `build/addon_lut.so`（V1.82 完整候选） | **1,987,060 B** | `E793A3DA78A357A4427936BC6DF51AB68B1A690CD7AF8C88A1189F0B01CA4CE2` |
| `build/a7r3_fl4_r3a.ko`（ABI **3**） | **34,620 B** | `B8DC9419048B5939CDC1ADDE2E287E31A3A8589571FDD61BA40F589A665D78D7` |
| `build/a7r3_fl4_r3a_probe.ko` | **31,024 B** | `7DBEA300FA8026AE75AEB73F75B23BF33F915E909AA82A8070F7676FD21A5CFB` |
| `build/addon_core_lutdetail.so`（Core 验证输出） | **586,288 B** | `0561C5F2CC391938444D43A8936F17DD057E308D6870132F2839AC00D5FCC229` |
| `build/addon_release.so`（Release 验证输出） | **586,288 B** | `0561C5F2CC391938444D43A8936F17DD057E308D6870132F2839AC00D5FCC229` |

- `build/src` 在最终构建时由 `build.ps1` 重生，`kmod/fl4/fl4_abi.h` 是生成的
  `build/src/kmod/a7r3_fl4_abi.h` 的唯一来源。
- Core/Release 与完整版都编译通过，强未定义 0；弱未定义 3 个是既有 `pthread_create`、
  `pthread_exit`、`signal`。完整版 ELF 符号表确认 `a7r3_menu_touch_fn_open`、
  `a7r3_menu_touch_wb_open`、`a7r3_pb_focus_is_liveview`、`a7r3_lut_detail_sync`、
  `a7r3_lut_try_remove`、`a7r3_gesture_tick`、`a7r3_shutter_sfx_refresh_state` 为强定义。
- 测试：**303 Python tests OK**（2026-12-21 最终树；主代理实际运行），`git diff --check` rc 0。
  `python -B tools/verify_arw14.py --self-test` 通过 5 个合成用例。

## 2. 已落地的代码

### P0-1 LUT 细节完整栈（源自 A7R3A-customized v2.3→v2.4.2）

- FL4 ABI 2→3：新增 `FD_DETAIL 0x7E61`，SET=0 / QUERY=1 / RESET=2 / **ARM=3 / DISARM=4**；
  7 字段 4-bit 打包辅助、`A7r3Detail`（默认 `-7/Manual/0/Type3/0/0/0`，用户态 SET 默认
  `0x00002210`）。
- **安全门控：用户态 `/tmp_bt/addon_lutdetail` 默认关 + FL4 内核 arming 默认 disarmed**。
  未 arm 时 SET/QUERY/RESET 返回 -13，不读/写 PP/CS、不发布；ARM 仅在 PP Detail 与
  Creative Style 两组 A7R3A 地址签名都通过时成功，本身不写 PP/CS；DISARM 恢复并清 armed。
  安装/gate 关时先无条件发一次幂等 DISARM，清掉跨实例遗留；ARM/SET 失败有退避重试，
  gate 撤掉时浮窗主动回 DETAIL→MAIN。
- 写入路径：v2.3 PP Detail 状态 `0x64611836..3c` + copyA/copyB；v2.4.2 Creative Style
  Sharpness state `0x64611D5A` + snapshot B `0x6419F262`，coord/preview/photo 热钩子回读漂移
  并重写。所有 PP/CS 读写/恢复/热钩子用 FL4 owner 锁串行化（ldrex/strex 内联，hook 只
  trylock；control 有界抢锁，超时 -11 不改状态），避免 DISARM/SEL=0 返回后仍有在途写。
- 错误语义：普通 LUT/catalog 命令提交后返回 0，Detail 副作用失败只记 `STAT last_err` 并由
  热路径/DISARM 重试；仅 `FD_DETAIL SET/RESET` 返回 -5，DISARM 恢复失败保持 armed 并
  返回 -5/-11；恢复失败不再把无 baseline 的 override 当作已恢复。
- 用户态：`A7R3_LUT_ABI_CURRENT=3`，七项 getter/setter/reset；实际切换 LUT 才 reset，
  同 LUT 重选保留手调；refresh/reset/pack-clear/install 按 donor 语义处理。
- 原生菜单：**Tab7 第 4 页**新增独立「LUT细节」入口（前 3 页 6 行布局不变），子菜单两页
  4+3（Level/Mode/V/H/BW；Limit/Crispening/Hi Detail）；`PROC_ID 0x7f38..0x7f40`，
  字符串 `0x7f010280..0x7f0102c3` 不与 dcal/EV/LUT 重叠。
- LUT 浮窗：主面板 7→8 行，第 8 行「LUT细节」→ 7 行详情页；ENTER 提交/关闭，MENU 返回
  主面板保留，主面板 MENU 整组快照回滚。字体追加 donor 字形（再分发许可待确认，见 §4）。
- 自动扫描 P0-2：`tab7_mlt_update_hook` 在真实 layout 前最多 8 次重试；只有 `cnt>1` 才
  置 done 并同步 `NODE_LUT_SEL/PACK->count`，空结果不 latch；只是打开/滚动/切包但主 LUT
  不变不 reset Detail；刷新只声称 Detail reset，不声称原生 UI 关闭 LUT。

### P1-1 屏幕校色升级（`local/modules/a7r3_display_cal.c/.h` + `a7r3_display_cal_font.h`）

- **保留 A7R3A 已实机验证的 VPH 后端**：`0xF3445000`、`mode_of` 的 `+0x100/+0x5c`
  LCD/EVF 判别、CCM 0x300 六字、1D LUT 0x400 每通道 0x50 stride，以及旧 5 轴
  （TEMP/TINT/SAT/CONTRAST/GAMMA）公式与 6 个旧预设/值全部不动。未采用 R3 的
  VPH_DEV_PAGE 0x04399000、snapshot 文件或 R3 显示判别；没有新线程。
- **新增 4 轴，合计 9 轴**：HUE=5（±10°、Q2.9 色相矩阵）、RGAIN/GGAIN/BGAIN=6..8
  （1 + v×0.02，0.4..1.6 倍）；在旧五轴矩阵后合成 RGB 增益/色相基矩阵。九轴统一
  −30..+30（61 档）；新四轴默认 0，旧预设中新四轴均为 0。新轴只在输入全为 0 时保持
  单位阵，legacy Apple P3 的 CCM 六 word 经独立 oracle 核对与旧公式一致；LUT 不变。
- **1/4 屏实时校色浮窗**：168×416（y=32，左 x=0/右 x=472），两页：旧五轴、新四轴；
  UP/DOWN 选轴、LEFT/RIGHT 调值、ENTER 确认、MENU 取消并回滚参数/enabled/stock；
  Fn 临时对比原厂 stock；S1（默认开）退出并透传；其他非导航键 yield 关闭。长按 450ms
  可配置快捷键（默认 OFF；短按 20ms 透传）；输入回调只投递队列/volatile 请求，不直接
  写 VPH；状态机并入现有 dcal tick。与 LUT 浮窗层互斥；dcal shortcut 与 EV/LUT 菜单选键
  最后一次显式设置生效，配置加载优先级 EV > LUT > dcal。
- 菜单：dcal 子菜单 2→4 页（每页 4 行）；新 `PROC_ID 0x7f41..0x7f48`、
  `STR 0x7f0102c4..0x7f0102dc`，`PROC_ID_EXT_MAX=0x7f48`，无旧占用/冲突。
- 配置：旧 `dcal.preset/enabled/temp/tint/sat/contrast/gamma` 键/范围不动；新增
  `dcal.hue/rgain/ggain/bgain`（−30..30）、`dcal.shortcut` 0..6、`dcal.side` 0..1、
  `dcal.s1_exit` 0..1；新键缺失时取默认 0/shortcut OFF/left/S1 on；旧五轴不截断。
- 安全：`addon_dcal` gate 默认 OFF；浮窗由 disabled 打开时临时 enable 当前预设用于预览，
  MENU 取消恢复 enabled/stock，ENTER 保持 enable；remove 清回调/队列、hide、写回 stock，
  不 munmap VPH，重装复用映射；安装/卸载与 fb hook 幂等。
- 复审 P2 已修：快捷键 hold 期间外部菜单/LUT 打开、松键被早退会残留 hold 的问题；
  现在 tick/回调会清 hold+repeat，open_view 到期前重检 menu/LUT；11-bit 系数裁剪的极端
  色偏风险仅记录未改算法（见 §4）。

### P1-2 SFX v2.2 加固（`local/modules/a7r3_shutter_sfx.c`）

- 新增 `BKID_FRONT_E_SHUTTER 0x0107086e` 仅诊断；`SILENT_SHUTTER 0x01070b2c` 逐触发重读，
  只有 raw==2 才 ON，非 2/读失败/无 reader 清旧 ON；EFCS 不参与判定。
- hook 用单个 `volatile uint32_t g_trigger_state=(mode<<8)|es` 发布并在 seq++ 前 `dsb()`，
  worker 读到新 seq 后 `dsb()` 单次解包本地快照；避免两字段撕裂。
- entry 唯一 100ms 周期刷新（原 500ms）；hook 触发前与 set_mode 仍立即刷新；worker 不
  自轮询（futex timeout 恢复 0）。默认仍**不安装**（显式 gate 才装），EFCS/机械本体声
  语义：模式“电子快门启用”只控制自定义叠加音，不消除机械（含 EFCS）本体声。

### P1-3 Fn 上下滑手势（`local/modules/a7r3_gesture.c`）

- 移植 R3 `fire_vertical_swipe`：底部上滑唤出 Fn、下滑关闭；起手 y≥380、dy≥75、≤450ms、
  水平优先；只在合法 liveview（PB base mask==0/no hide/not enlarge/movie）且菜单/Fn/WB/
  LUT/DisplayCal 浮窗都关闭时上滑；保留原 A5 水平拨轮/点选/触摸返回逻辑。
- **新 opt-in gate `/tmp_bt/addon_fnswipe` 默认关**；关时路线与原基线相同，不产生新注入。
- 主代理补齐三个 helper：`a7r3_menu_touch_fn_open`（任意 Fn 视图，含 tile strip）、
  `a7r3_menu_touch_wb_open`、`a7r3_pb_focus_is_liveview`（pb_focus 默认不装时用
  `a7r3_mod_base("/viewUnified2.so")` fallback，仍做同一 PB mask/hide/enlarge/movie 判定）。
  gesture 保留 weak extern fail-closed；最终 ELF 已确认 helper 是强定义。

### 主机侧 H1/H2（不是相机功能）

- `host/vendor/pmca/usb/sony.py`：PMCA header bulk read 空响应（ZLP）最多重试 8 次
  （总读最多 1 次初始+8 重试），非空立即解析，其他异常不吞；7 个离线测试。
- `tools/verify_arw14.py` + `tests/test_verify_arw14.py`：源自 R3 分支的离线 ARW 14-bit
  验证器（GPL-3.0 attribution 保留）；WhiteLevel/mod-4 阈值是 R3 暂定值，**需用 A7R3A
  真实 BULB ARW 校准**，压缩/缺标签不误判 PASS；26 tests + self-test。
- 未纳入：flash-mods / persistent-entry 的 Flash 路线；A7R3A-menu-lut-v2.0；
  sony-a7r3a-shutter-sound；旧 macOS VM bridge 恢复（无本机栈）。

## 3. 已完成的验证

- **实机（首轮，2026-12-21 晚）**：`detail support=1 cs_support=1`、5/5 hooks、
  `armed=0` 默认与 `SDK_FAULT=0`；`/tmp_bt/addon_lutdetail` 后 ARM/SET 成功，
  `raw state=01f90002000000`（默认 -7/Manual），Level +7 时为 `01070002000000`；
  用户确认 -7/+7 两张 JPEG 清晰度有可见差异；CS +3 基线 `saved_state=03` 保存/清零、
  LUT 关闭后 `cs raw state=03` 恢复；移除 gate 后 `detail DISARMED`、PP state 回
  `00000002070000`、`armed=0/ovr=0/cs_active=0`。浮窗第 8 行/7 行详情页、修改后 MENU
  返回主面板保留、再 MENU `SDK_LUTVIEW_CANCEL` 回快照均被用户确认/STAT 核实。
  `SDK_LUT_AUTOSCAN_TRY=1→OK=0x3c`（60 looks）。Fn 上/下 `SDK_GES_FN=1/0`、水平
  `FNSTEP` 至 0x60 实机出现、无 FAULT；ISO 滑动会触发假性向下关闭的边界由用户接受
  （gate 现删除）。
- **实机续测**：dcal Apple P3 `ON/APPLY` → `OFF/EQ_STOCK` 用户确认；新轴日志见
  `SET_PARAM=0x50082/0x60082/0x70082` 与归零 `0x50064/0x60064/0x70064`，实时浮窗
  `VIEW_OPEN`/`VIEW_OK`/`YIELD` 用户确认基础操作正常；SFX 在隔离 mask `0x77`
  重注入后 `INSTALL_OK`，试听 `PLAY=0x3020000`，电子快门+静音开得到
  `TRIG_STATE=0x20102`×2、`TRIG=1/2`、`PLAY`×2；切机械模式后用户按快门无自定义声
  （日志无 TRIG/PLAY；跳过的 `MECH_SKIP` 行因 skip 分支未 wake worker 未刷出）。
  `SDK_FAULT=0`；SFX 最终 `RESTORED=1` 并已干净卸载。
- `python -B -m unittest discover -s tests -p 'test_*.py' -q` → **Ran 303 tests, OK**。
  覆盖新增 LUT detail kernel/userland、SFX、手势、PMCA ZLP、ARW 工具；旧 120 tests 继续通过。
- full / Core / Release 均重新构建成功；`git diff --check` rc 0。
- 独立审查：kernel reviewer 两轮（首轮 P0 owner 竞态已修并复核；第二轮 non-transactional -5
  已修并由 kernel agent 复测）；userland reviewer 两轮（P1 跨实例 DISARM 已修并复核）；
  `tests/test_gesture_vertical.py` 补了 helper 集成断言；dcal-upgrade 经独立只读复审无
  P0/P1，其 hold/menu 冲突 P2 又修复并复测（host harness 127 checks, 0 fail, 0 munmap）。
- 实机范围：LUT Detail/CS/浮窗/自动扫描/Fn swipe，dcal 旧预设+3 个新轴+浮窗基础，
  SFX 试听/电子+机械模式过滤，均首轮通过。**未做**：dcal 蓝增益单项、dcal Fn 对比的
  日志级确认（用户目视“简单测试没问题”但日志未出现 COMPARE）、真实 ARW 样本、全门组合
  压力与长期稳定性；仍按残余项对待。

## 4. 已知残余风险（实机前必须知道）

1. **必须先冷启动**：相机里的旧 FL4（ABI2，不能 rmmod）会挡住新 ABI3；拔电池约 10 秒。
   冷启后先 insmod 新 FL4，再加载新 .so；不要混用旧 `.so` 与新 `.ko`。
2. **LUT Detail 默认 gate 关**：gate 开时才 arm；ARM/SET 失败有退避（1s→30s / 200ms→2s），
   正常成功后才 `available`。永久写失败会保持 pending/armed，冷启可清 FL4；新实例 gate OFF
   会先发无条件幂等 DISARM，但若永不重注入/冷启，旧实例可能残留到下次冷启。
3. **owner 锁不是 IRQ-safe、无优先级继承**：依赖阻塞 acquire 只在 process-context control
   调用，hook 只 trylock；被抢占 owner 长停时 control 约 1e6 次 yield 后返回 -11（状态未改），
   需要用户侧重试/后续 tick；printk 仍在锁内，可能延长持锁。未实机压力验证。
4. **没有回读验证硬件写入**：当前“恢复成功”是写调用返回成功，不是读回比对；真实相机
   写失败/被原生覆盖需要实机 `STAT raw state/copyB/CS`、reasserts/reassert_fail 观察。
   COPY_A 是 co-tenant 覆盖区不作漂移回读；5 个动态 CS copy-out 未逐一覆盖。
5. **Detail 激活语义**：CS 活跃期间改 Creative Style Sharpness 会被覆盖、关闭回 pre-LUT
   基线；Auto 其余六项语义、PP=开/PP4/RAW/视频路径未证；PP=开时是否应接管需实机确认。
   COPY_B/PP active 旁路不受 Detail override 门控影响（donor 语义），可能仍有 PP 冲突。
6. **字体许可**：新增 `*_DET_*` 字形取自 macOS PingFang Medium，非同原 Source Han Sans
   的 OFL 来源；对外分发前应用 OFL 字体重生成或保留可核验许可依据。
7. **自动扫描**仍为 donor 的有界 8 次同步重试，无时间退避；极慢 SD/频繁 MLT 更新可能
   提前 GIVEUP，需要退出重进或显式刷新；不保证无卡时零阻塞。
8. **SFX** 仍有老 worker spin-wait/无 join、并发 Backup_read 可能与 entry tick/hook 重入
   的残余；默认不安装所以默认无成本；不宣称 SD WAV 或全部触发路径。
9. PMCA ZLP 只是主机侧鲁棒性改动，未证实本机路径会触发；ARW 验证器阈值未按 A7R3A
   实拍校准，不把合成自测当真实 14-bit 证据。
10. **校色升级仅离线验证**：9 轴范围 −30..+30，色相映射 ±10°、RGB 增益 0.4..1.6 倍是经验
    系数；高值组合会让 11-bit CCM 系数饱和裁剪（合法打包但仍可能出现较强调色/色偏），
    未在真机校准强度或软限制。`g_params` getter 无锁/输入回调时序、自动 enable 预览语义、
    浮窗在 LCD/EVF/原生菜单切换下的表现与 Fn 对比原厂均未实机上屏；host harness 是单线程
    假 VPH/FB，不能替代真实回调重入与显示观感验收。旧五轴/预设在本机旧构建的实机证据
    是最强依据。
11. 其他 R3-only 大功能仍按 [PORT-DEV-PLAN-2026-12-21.md](PORT-DEV-PLAN-2026-12-21.md)
    P2/P3 待做；画幅遮罩测试 gate 收尾/4:3 几何也未在本轮改动。

## 5. 下一步上机验收清单（用户另行批准后）

1. 拔电池冷启动，确认相机正常、旧 ABI2 FL4 不在 `/proc/modules`（USB 服务模式按主代理
   现有流程，不写 Flash/Backup）。
2. 加载**新 FL4**（先 insmod），再注入 `build/addon_lut.so`；检查 `SDK_INSTALL_COMPLETE`、
   `SDK_FAULT=0`、`SDK_LUT_ABI=3`、`detail support`/`cs_support`、`armed=0`（无 gate）。
3. **默认回归**：无 `addon_lutdetail`/`addon_fnswipe`；旧 LUT 选择/切换、LUT 浮窗、dcal、
   config、EV、mask、SFX 默认未安装等原有行为；PP/CS 日志无 DETAIL 写。
4. 仅创建 `/tmp_bt/addon_lutdetail`（或测试部署门）：确认 ARM 后默认七元组、PP state/
   copyB、CS=00；改 Level −7↔+7（同参数）目视预览/JPEG 锐度差异；CS +3 时不再压住；
   关闭 LUT/退出后恢复 pre-LUT PP/CS baseline；同 LUT 重选保留、切 LUT 归默认；频繁
   切换+改原生 PP/CS 压测 `reasserts/reassert_fail` 与帧率，查看 `STAT last_err=0`。
5. 创建 `/tmp_bt/addon_fnswipe`：取景页底部上滑出现 `SDK_GES_FN=1`，下滑 `=0`；A5 水平
   拨轮/点选/触摸/EV 不冲突；无 gate 时完全无新行为。
6. SFX 用显式 gate 安装后验证模式过滤与机械/电子边界；保持默认关闭。
7. 仅创建 `addon_dcal` gate 后验收校色升级：先逐一比对旧 6 预设与旧五轴观感/数值，再分别测
   Hue/RGB 增益及组合、两页浮窗/快捷键/Fn 对比/S1/取消回滚、LCD↔EVF 切换、与 LUT/EV/
   gesture 的冲突；极端参数测试 11-bit 饱和时只记录，不在未看屏前宣称效果。
