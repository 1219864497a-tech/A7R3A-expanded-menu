# A7R3A V1.82 候选首次实机测试记录（2026-12-21 晚）

> 相机：ILCE-7RM3A fw1.00（先前已验证同一机身）；连接：USB 0D99 大容量 →
> 自动切 Service Mode 0336 → libusb-win32。用户已连接相机并授权开测。
> 测试期间未写 Flash/Backup；只加载 RAM 模块、创建 `/tmp_bt` gate、使用已有
> 日志与协议内命令。下文区分“用户目视确认”和“日志/STAT 证明”。

## 1. 冷启动、加载与默认回归

1. 首次进入 Service Mode 后 `/proc/modules` 仍有旧 `a7r3_fl4`，`/tmp_bt/addon.log`
   有旧 V1.81 日志，说明旧 ABI2 模块仍驻留。发出 `/bin/busybox reboot -f`（主机
   命令因连接断开超时，但相机日志尾为 `Restarting system`）；10 秒后 Windows 回到
   `0x054C:0x0D99`，再次进入 Service Mode 读到 `/proc/modules` 无 a7r3、`/tmp_bt` 空、
   uptime 重置 → 冷启动成功。
2. 先加载新 FL4（`build/a7r3_fl4_r3a.ko`，ABI3），dmesg：
   - `detail support=1 cs_support=1 armed=0`
   - 5 个站点全部 patched，`installed 5/5 hooks`，`FL4_READY_5_OF_5`
   - 成功后短暂的 `Unhandled prefetch abort: breakpoint debug exception (0x002) at 0x10d28034`
     一条（与 donor 记录同类，非 SDK_FAULT）。用户随后确认取景/菜单正常，未观察到影响。
3. 用 `A7R3A_GATES='grid,dcal,config,evdial'` 注入 `build/addon_lut.so`。host 在最后
   `busybox tail -n 200 /tmp_bt/addon.log` 15 秒超时（已知日志通道问题，不代表安装失败）；
   随后有界只读核对日志：`SDK_INSTALL_COMPLETE`、`SDK_TAB7_INSTALLED=1`、
   `SDK_LUT_ABI=0x3`、`SDK_LUT_READY=0x10000`、`SDK_WANT_LUTDETAIL=0x0`、
   `SDK_LUT_DETAIL_GATE=0x0`、`armed=0`；`/proc/modules` 有 `a7r3_fl4`；SDK_FAULT 计数 **0**。
4. 用户目视确认：取景/菜单正常、第 7 类 1–3 页还在、第 4 页灰显「LUT细节」入口出现、
   第 3 页自定义 LUT 列表与 LUT 工作正常。日志 `SDK_LUT_AUTOSCAN_TRY=1` →
   `SDK_LUT_AUTOSCAN_OK=0x3c`（60 looks）、`SDK_LUT_PACKNUM=6` → **P0-2 冷启动自动扫描实机通过**。
5. 相机当前日志的 `SDK_LUT_SEL` 有配置加载时多次重放，以及用户选择 LUT 的记录；以最终
   STAT `sel=6 / cat=60` 为准。

## 2. LUT Detail（P0-1）实机结果：通过

所有实验均在用户确认正常、无重启的情况下完成；`/tmp_bt/addon_lutdetail` 存在时才 ARM。

### 2.1 gate ON、默认组

- addon 日志：`SDK_LUT_DETAIL_GATE=0x1`、`SDK_LUT_DETAIL_ARM_RC=0xfff0`（一次 BUSY，
  后续自动重试成功）、`SDK_LUT_DETAIL_ARM=1`、`SDK_LUT_DETAIL=0x2210`。
- dmesg：`detail ARMED detail_support=1 cs_support=1 (PP/CS untouched by ARM)`。
- fl4ctl STAT（[日志](build/device_v182_detail_stat1.log)）：
  - `gen=16 sel=6 cat=60 en=11111 app=4584,0 byp=7007,1`
  - `armed=1 / ovr=1 / cs_active=1 / saved=1/1 / last_err=0`
  - `bits=00002210 level=-7 mode=1 vh=0 bw=2 limit=0 crisp=0 hi=0`
  - `raw state=01f90002000000 a=01f90002000000 b=01f90002000000`
  - `cs raw state=00 saved_state=00 active=1 saved=1 reassert_fail=0`
- 用户把 Level 调到 +7；STAT：`bits=0000221e level=7`、`raw state=01070002000000`
  （3 处一致）、CS 仍 `00`，`last_err=0 / reassert_fail=0`。
- **用户目视/JPEG A/B：-7 与 +7 各拍一张，同参数下“一张糊一点一张更清楚一点”**。
  用户确认可见差异。这是当前候选（不是 donor）的实机证据；P0-1 Level 视觉路径通过。

### 2.2 gate OFF / DISARM

移除 `/tmp_bt/addon_lutdetail` 后：
- 日志 `SDK_LUT_DETAIL_GATE=0x0`、`SDK_LUT_DETAIL_DISARM=1`；
- dmesg `detail DISARMED detail_support=1 cs_support=1`；
- STAT `armed=0 / ovr=0 / cs_active=0 / saved=0/0 / last_err=0`；
  `raw state=00000002070000`（回到原厂 stock），`cs raw state=00`。
- 用户确认回到取景后原画面锐度恢复。**安全回滚通过。**
- 注：STAT 的 `a=` COPY_A 在解除后是 `ffffe9ffffff08`/`000097ffffff0a` 等非零 co-tenant
  值，状态实际以 `state/copyB` 为准（donor 已记录 COPY_A 被 av-cam 原生 writer 覆盖的异常）。

### 2.3 Creative Style Sharpness +3 接管与 LUT 关闭恢复

1. gate OFF 时用户把原生 Creative Style Sharpness 设为 **+3**。
2. 重新创建 gate、再次选中 LUT；STAT `bits=0000221e level=7`，`cs raw state=00
   saved_state=03 saved_b=00 active=1 saved=1` → 基线捕获正确、现场 CS 清零。
3. 用户把 Level 调至 -7；STAT `bits=00002210 level=-7`、`raw state=01f90002000000`，
   CS 仍 `raw=00 / saved_state=03`。用户反馈画面看起来变了（该轮为 CS +3 基线）。
4. 把 LUT 设为「关闭」；STAT `sel=0`、`raw state=00000002070000`（stock）、
   `cs raw state=03`、`active=0 saved=0`、`last_err=0` → **原生 +3 恢复成功**。
   用户确认画面正常。
5. 期间一次观察到 `cs raw state=fd`，经核对是用户随后在原生菜单**手动把锐度改成 -3**；
   用户明确说明“-3，是我自己操作的”。排除干扰后重做上面流程得到 `03`，恢复通过。

### 2.4 LUT 浮窗（8 行 / 详情页 / MENU 语义）

- 当前配置快捷键：`LUTVIEW_KEY=0x3`（长按 C1），`EVDIAL_KEY=0x1`（Fn 为 EV 长按）；
  因此长按 Fn 不出 LUT 浮窗是已有配置，不是回归。用户改用长按 C1，确认浮窗打开且
  **主面板有第 8 行「LUT细节」**。
- 用户进入详情页并实际更改多项：日志记录 `SDK_LUT_DETAIL_LEVEL` 等由 `0x2210` 到
  `0x221e`、VH/BW/Limit/Crisp/Hi 等也变化；STAT 看到 `level=-5, hi=4` 时
  `bits=04002212 raw state=01fb0002000004`，`last_err=0 / reassert_fail=0`。说明
  7 行详情页可读、可调、SET 即时生效。
- 一次 MENU 从详情页回主面板：用户确认第 8 行显示 `+7`；STAT `bits=0400221e
  level=7 hi=4`，无 `SDK_LUTVIEW_CANCEL` → 修改保留（之前误判“没保存”，实际是回主面板后
  焦点在第 8 行，左右键再次改了 Level；用户复测确认 +7）。
- 第二次 MENU：日志 `SDK_LUTVIEW_CANCEL=1`；STAT 回到 `level=-5 / hi=4`
  （`bits=04002212`）→ **整体快照回滚通过**。`SDK_LUTVIEW_OK` 提交路径在此前也多次出现。
- 由此 P0-1 的原生菜单、LUT 浮窗第 8 行与 7 行详情页、MENU 保留与整体取消均验收通过。

## 3. Fn 上下滑（P1-3）实机结果：主路径通过，存在已接受边界

- 创建 `/tmp_bt/addon_fnswipe` 后，用户确认：底部上滑能唤出 Fn、下滑能关闭 Fn，
  原功能正常。日志多次出现成对 `SDK_GES_FN=0x1`（打开）→ `SDK_GES_FN=0x0`（关闭）；
  还有 `SDK_GES_FNSTEP` 从 0x38→0x60（96 次水平步进）且期间 `SDK_FNTOUCH_SUB=0x2`
  的 Fn 上层选项面板多为打开状态。无 SDK_FAULT。
- **用户报告的 ISO 边界**：开启垂直手势后，滑动 ISO 时出现过 Fn 菜单中途关闭。
  日志定位该次关闭为一次明显向下的手势 `dx=+35, dy=+312, 190ms` 命中
  `dy>0 && fn_open` 的关闭规则（`GES_FN=0`），不是水平 `FNSTEP` 路径。该规则来自 R3 的
  “Fn 打开时向下滑关闭”；会影响用户在 Fn 选项内做较大向下拖动的场景。
- 关闭 `/tmp_bt/addon_fnswipe` 后，用户以物理 Fn 打开 ISO 时未再出现关闭，但旧 A5
  水平滑在用户当时的 ISO 手势下也未能调值（日志无新增 FNSTEP）。该 ISO 细节未完全定论；
  **用户最终说“就这样吧，通过”**，接受当前行为，没有继续改阈值/重新上机。
- 当前 `/tmp_bt/addon_fnswipe` **已删除**（垂直手势此刻是关闭状态），逻辑和测试保留；
  使用者可显式建 gate 启用。风险/限制记录到候选文档，不当作已完美通过。

## 4. 尚未实机验证的 V1.82 项

- **P1-1 校色升级**：本次 dcal gate 开着，日志确认安装/ready，但默认 `DCAL_ON=0`；
  没有打开新版 4 页子菜单或浮窗，没有做颜色视觉/CCM 数值验证。仍需下一轮专项测试。
- **P1-2 SFX v2.2**：本次未安装（`SDK_SFX_SKIPPED_DEFAULT`），没有实机验证。
- **H2 ARW 验证器**：没有拍摄/分析真实 BULB ARW；阈值未校准。
- 旧画幅遮罩 gate 收尾/4:3、P2/P3 其他 R3 功能未在本轮；P0-1 全矩阵/PP=开/RAW/视频
  等 donor 残余边界仍未证。

## 5. 测试结束时相机状态（最后已知）

- Service Mode 0336，新 ABI3 FL4 + V1.82 addon 正在 RAM 中；`SDK_FAULT` 0。
- `/tmp_bt/addon_lutdetail` **仍存在**（LUT Detail gate ON，当前 LUT 仍激活时生效）；
  `/tmp_bt/addon_fnswipe` **已删除**；`/tmp_bt/addon_dcal`/grid/config/evdial 由安全 gate 安装。
- 原 LUT 与 CS +3 基线在多次开关后恢复；最后关闭 LUT 后重新选择并继续测试，最终状态以
  相机现场为准。普通关机/重新注入可能保留 RAM；完全清理仍拔电池约 10 秒。
- 未修改 Flash/Backup；没有卸载 FL4（不可 rmmod）。

## 6. 续测：dcal 升级（P1-1）实机结果

续测时相机仍为 Service Mode 0336，V1.82 addon/dcal gate 仍安装，FL4 ABI3 仍 loaded。
`SDK_FAULT` 计数 **0**。

- **4 页菜单结构**：用户确认第 7 类→第 3 页→屏幕校色现在显示 4 页：
  旧启用/预设/色温/色调；饱和度/对比度/伽马/恢复；色相/R增益/G增益/B增益；
  打开实时浮窗/快捷键/停靠/S1退出。与源码页表一致。
- **旧预设 Apple P3**：
  - 设置：`SDK_DCAL_SET_PRESET=2`、`SDK_DCAL_APPLY`、`SDK_DCAL_ON=1`、
    `SDK_DCAL_PRESET=2`、`SDK_DCAL_EQ_TARGET=1`；用户确认画面有可见改变。
  - 关闭：`SDK_DCAL_OFF`、`SDK_DCAL_ON=0`、`SDK_DCAL_EQ_STOCK=1`；用户确认恢复。
- **新增轴（日志 SET_PARAM=0xPNVV，低字节值+100）**：
  - 色相 param5：`0x50082`=+30 → `0x50064`=0；还出现 ±30 中间值。
  - 红增益 param6：`0x60082`=+30 → `0x60064`=0。
  - 绿增益 param7：`0x70082`=+30 → `0x70064`=0。
  - 每次变化都有 `SDK_DCAL_APPLY`/`SDK_DCAL_MODE=0`，用户确认可见变化且归零恢复。
    **蓝增益本次未单独改值**；它在同一 4 轴页表/同一 set_param 路径，结构可见但不单独宣称已测。
- **实时校色浮窗（简单验收）**：
  - 用户从菜单打开后确认浮窗能显示、两页切换、调整与退出“简单测试下来没问题”。
  - 日志：`SDK_DCAL_VIEW_OPEN=0x0`（preset custom 索引0）、
    `SDK_DCAL_VIEW_OK=0x0`、`SDK_DCAL_VIEW_YIELD=0x13000001`；SET_PARAM 出现
    色相由 +2 到 +7 的连续值。**没有捕获到 `SDK_DCAL_COMPARE` 日志**，所以
    “Fn 对比原厂”这一步不能算日志级确认（用户仅概括性说没问题）。
  - 没有记录到 `VIEW_CANCEL`（用户可能用 OK/yield 退出）；基础显示/调值通过了，
    完整取消/S1 快捷键/右侧停靠未逐个专测。
- 结论：**dcal 升级基础可用，实机部分通过**。未量化颜色准确度，也没有做色度计；
  11-bit 系数极端组合饱和的既有风险仍在。dcal 状态在退出/重注入后被卸载恢复。

## 7. 续测：SFX v2.2（P1-2）实机结果

先对上一配置执行 `host/r3a_inject.py --quit`（成功：`SDK_TEARDOWN_REMAINDER=0x0`、
`SDK_QUIT_LIVE=0x0`、`SDK_A7R3A_PORT_QUIT`），随后用**隔离 mask 0x77**重新注入
`A7R3A_GATES='i1,i2,i3,i5,i6,i7'`。实际日志：

- `SDK_INSTALL_MASK=0x77`、`SDK_FULL_DEFAULT=0x0`；未安装 PB_FOCUS、LUT、dcal 等
  可选模块；`SDK_SFX_PM_HOOK=0x1`、`SDK_SFX_INSTALL_OK`、`SDK_INSTALL_COMPLETE`。
- 初始 `SDK_SFX_ESHUT_RC=1`、`ESHUT_RAW=1`、`ESHUT=0`（静音拍摄关）；
  `SDK_SFX_EFCS_RC=1`、`EFCS_VAL=1`（仅诊断）。`SDK_SFX_SD_CNT=0`（用内置音源）。
- **试听**：`SDK_SFX_PLAY=0x3020000`（用户确认可听到）。
- **电子快门模式**：日志 `SDK_SFX_MODE=2`；用户开静音拍摄后 `ESHUT_RAW=0x2`、
  `ESHUT=1`；每次快门：
  - `SDK_SFX_TRIG_STATE=0x20102`（mode2, es1, raw2）
  - `SDK_SFX_TRIG=1` → `PLAY=0x3020000`；`TRIG=2` → `PLAY=0x3020000`
  - 用户确认每次能听到自定义音效。
- **机械快门模式过滤**：切 `SDK_SFX_MODE=1`，静音仍开（ESHUT=1）；用户确认按下快门后
  **没有自定义音效**（静默电子快门本身也无机械本体声）。日志没有 TRIG/PLAY，
  `SDK_FAULT=0`。**没有看到 MECH_SKIP 日志**：源码确认 skip 分支仅
  `g_skipped_mech_seq++`，没有 `wake_sfx_worker()`，worker 当时在 futex 睡眠，所以不会
  马上打印；这是诊断日志的已知缺口，不代表跳过分支没执行。该条以用户听觉结果为主，
  未取得 MECH_SKIP/计数读回。
- 没有测 SFX 的 SD WAV（卡上0个）、EFCS 机械开关组合、铃/全部触发组合或长期稳定性。
- **收尾**：测试后在 SFX 隔离配置上再次 `--quit`，返回
  `SDK_SFX_RESTORED=0x1`、`SDK_DUAL_RESTORED=0x1`、`SDK_OSAL_RESTORED=...`、
  `SDK_IOCTL_RESTORED=...`、`SDK_TEARDOWN_REMAINDER=0x0`、`SDK_QUIT_LIVE=0x0`、
  `SDK_A7R3A_PORT_QUIT`。控制标记已清理（保留 addon.log）；**addon 已卸载，FL4 ABI3
  仍在 RAM，需冷启动才能清掉 FL4**。
- 用户为 SFX 测试把相机原生“静音拍摄”设为 ON；addon 卸载不会改回，若不想保留请自行
  在原生菜单恢复；测试结束后相机界面已无 addon 菜单。
