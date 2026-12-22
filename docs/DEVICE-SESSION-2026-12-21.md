# 2026-12-21 收尾实测记录（LUT 验收、EV 清理版）

## 最终干净构建

- `build/addon_lut.so`：**1,852,184 B**，SHA-256
  `3877C9BD7DF8523D82D129F4866871BAAA3C39B13EDF7438A260017323E79D1B`
- 删除了 EV 调试期加入的 `SDK_INPUT_*` / `SDK_EVDIAL_RAW*` / `STATE` / `DOWN` / `UP`
  诊断日志；功能代码（A7R3A EV 地址、raw callback、快捷键互斥、配置冲突归一化）保留。
- Python 测试：115 项通过，强未定义 0。

## 驱动经验（本次踩坑）

- `win_usb_driver.py restore` 会移除临时驱动绑定，之后 `auto-bind` 可能因签名证书失败；
- Zadig 必须把目标驱动选成 **libusb-win32 (v1.2.7.3)**，不能留成 **WinUSB**；
- 换好驱动后 `win_usb_driver.py auto-bind` 返回 0。

## LUT 验收通过

必须在 `.so` 加载之前先加载 `a7r3_fl4_r3a.ko`。如果 `.so` 初始化时 FL4 还没加载，
`SDK_LUT_READY` 会保持 0，之后补载 FL4 也不会自动重试 LUT 初始化。

本次在用户把 6 个 `lut\*.bin` 拷到 SD 卡 `/LUT/` 后，按以下顺序：

1. 先 FL4（返回 FL4_READY_5_OF_5）
2. 再加载干净版 `.so`，安全 gate：`grid,dcal,config,evdial`
3. 用户在拓展菜单第 3 页执行“刷新SD卡LUT包”，再选包

日志结果：

```text
SDK_LUT_READY=0x10000
SDK_LUT_PACK=0xc0c
SDK_LUT_PACK=0xf1b
SDK_LUT_PACK=0xc27
SDK_LUT_PACK=0x52c
SDK_LUT_PACK=0x632
SDK_LUT_PACK=0xa3c
SDK_LUT_PACKNUM=0x6
SDK_LUT_PACKSEL=0x3
SDK_FAULT=0
```

用户确认 LUT 可以。结论：**FL4 先载 + SD LUT 扫描/6 包枚举/选择切包已实机通过**。
本次没有打开任何 mask 绘制门。

## 维持未完成/禁止操作

- 画幅遮罩真实绘制仍未修复，`griddraw*` / `gd0..3` 曾导致机械卡死/重启，禁止启用。
- LCD60 backup ID 尚未确认。
- EV 长按在 P 档 + ISO AUTO 已实机确认有效。
- SD 配置保存/重启读回此前已通过。
- 屏幕校色启用/应用/切屏/恢复路径已有日志证据（主观观感未另行量化）。

## LCD60 runtime probe / force (later same day)

- Full build with `local/modules/a7r3_lcd60_probe.c` installed with only
  `/tmp_bt/addon_lcd60probe` (read-only) + FL4 + safe gates: `SDK_LCD60P_READY=1`,
  GOT value `0x061d0351` (obj_base+0x406351), no FAULT.
- User set rear LCD live view with DisplayQuality=High and toggled display mode:
  16 capped hits (limit 16): every one `SDK_LCD60P_ID=0x01071489`,
  `SDK_LCD60P_RC=0x0`, `SDK_LCD60P_BYTE=0x2`.
- After switching DisplayQuality to Standard and cold-redeploying with a wider
  log window (64), there were **0 hits** to this ID at boot. This is consistent
  with the NoAdapter/High-quality-only path.
- Added separate explicit `/tmp_bt/addon_lcd60force` gate: on matching id and
  rc==0, writes out_buf=1 (R3-style) and logs FORCED. Deployed experiment build
  1,859,208 B SHA-256 `91164480E4B981BF0025294C20A5016F7B3AF1092076584051D448FF47DD86D9`
  with both lcd60probe,lcd60force. User toggled DisplayQuality twice; 6 hits:
  each BYTE=0x2 → FORCED=0x201; no FAULT. **No VPH/set_fn call was involved.**
- User reported both Standard and High feel similarly smooth, so **the actual
  60fps visual effect is NOT established**. The runtime path and override
  execution are proven, but do not call LCD60 done. Keep it off by default;
  next boot should omit `lcd60probe,lcd60force` (or battery-pull to clear).

## Frame-mask drawing fix validated (later same day)

Applied candidate fix in `local/modules/a7r3_frame_mask.c` (full local override):
removed gd0, removed area-setter call, always re-apply after every grid update,
no `fm_applied` cap / early applied return, `uint32_t` line coordinate args, and
finally restored the original `g_set_disp_state(pas_grid,1)` visibility write.

Staged test on real camera with the candidate build (no faults at any step):

| Stage | Gates | Result |
|---|---|---|
| 1 | griddraw | HITS/APPS 0x2b; no freeze (area-setter removal fixed griddraw-only freeze) |
| 2 | +griddraw2 | HITS/APPS 0x50, DRAW=0x202801e0 |
| 3 | +gd1 | HITS/APPS 0x58 |
| 4 | +gd2 | HITS/APPS 0x77 |
| 5 | +gd3 | HITS/APPS 0x11b, no freeze but **not visible** (disp managed away) |
| 6 | candidate rebuild with `g_set_disp_state(...,1)` restored | **user saw the mask**; HITS/APPS 0x29, DRAW=0x202801e0 (1:1, semi), DISP log shows original disp=0, line count=4; SDK_FAULT=0 |

Final tested artifact: **1,858,156 B**, SHA-256
`814D50826813FA0EE4B1A9F7C08AAF77CFD11210770B20363EB60B66EA4A63A5`.
Only 1:1 + semi-transparent was visually confirmed on screen at this checkpoint;
other ratios/styles still need a quick visual pass. No gd0 gate was present.
