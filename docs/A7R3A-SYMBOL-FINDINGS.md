# A7R3A fw1.00 实机库符号核对（2026-12-20）

从相机 Service Mode **只读**取出的 `/usr/lib/viewUnified2.so`（10,752,440 B，
md5 `1fa57a6d951dc022fb91839e1fa24449`）提供给后续移植的符号级证据。
调用地址是导出符号地址 | 1（Thumb）。

## EV 长按调曝光：函数入口已找到

`nm -D` 导出（`CmnViewModelWrpCameraExposureBias` 名称与 R3 相同）：

| 语义 | A7R3A 导出地址 | Thumb 调用地址 | 上游 R3 调用地址 |
|---|---:|---:|---:|
| `setExposureBias(int, int, bool)` | `0x002c0314` | **`0x002c0315`** | `0x002c01f5` |
| `getExposureBias()` | `0x002c03d0` | **`0x002c03d1`** | `0x002c02b1` |
| `getExposureBiasStep()` | `0x002c04a8` | **`0x002c04a9`** | `0x002c0389` |

- 三个函数在 A7R3A 比 R3 都偏移 `+0x120`；反汇编确认首指令分别是
  `stmdb sp!,{...}`、`push {r4,r7,lr}`、`push {r4,r7,lr}`，不是 R3 地址。
- 参数类型可以从 A7R3A 导出名 `...setExposureBiasEiib` 确定（int,int,bool）。
- **仍需解决**：把上游 `a7r3_ev_dial.c` 接入当前 A7R3A 的输入层；当前
  `local/core/a7r3_input.c` 只有 EV shield，没有上游的 `ev_hold` 原始事件回调 /
  `a7r3_input_match_shortcut` 接口。必须先把 R3 上游 input 的 raw-event hold API 迁到
  当前加固输入层（包括 touch/按键回调 compat），并提供显式门，不能只改三个地址就上线。

复核结论（2026-12-20）：当前 `a7r3_input.h` **其实已有**
`a7r3_input_match_shortcut()`（只读 inline）；真正缺的是：

```c
typedef int (*a7r3_key_raw_cb)(unsigned code, unsigned w1, unsigned w2);
void a7r3_input_set_ev_hold_cb(a7r3_key_raw_cb cb);
```

以及 `nm_osal_rcv_hook()` 在 shortcut 之后、普通按键分发之前调用 raw callback
（仅在非合成透传 `!is_pass` 时；回调返回 1 就释放 msg 并吞掉事件），`remove` 时清空。
上游 `a7r3_ev_dial.c` 的其他依赖当前已有：`a7r3_input_get/set_ev_dial_shield()`、
`a7r3_input_send_key_click_passthrough()`、`a7r3_menu_touch_menu_open()`、
`a7r3_lut_view_is_open()`、`a7r3_display_cal_is_view_open()`。

不能整文件替换 input：上游 input 还带 long_exp/pbwave touch intercept/synthetic tag
等当前未实现的依赖；应只加上述 raw-callback 管道并保留当前加固的合成按键透传规则。

## LCD60 候选

`nm -D viewUnified2.so`：
`_ZN29CmnViewModelWrpCameraEeStatus43setCameraDispResolutionEEFrameRateNoAdapterEi`
在文件位置 `0x00295e04`（调用 `0x00295e05`）；R3 上游 `a7r3_rear_lcd60.c` 的对应旧值是
`0x00295ce5`，同样相差 `0x120`。这是候选映射，**仍需核对 Backup 读取 GOT / id、调用
路径与 VPH 页**，不可只凭名字直接接线。

进一步只读核对（仍不构成已移植）：

- A7R3A `libObj.so` 导出 `BackupManager::Bkup_Read(int, void*)` 在 `0x00406350`
  （Thumb `0x00406351`；R3 旧值 `0x004062d1`）。
- A7R3A `viewUnified2.so` 的 `.rel.dyn` 中，该符号的 `R_ARM_JUMP_SLOT` 在
  **`0x008cbb4c`**（R3 上游 `VU2_BKUP_READ_GOT_OFF` 是 `0x008cb9fc`，相差 `0x150`）。
- 若以后移植 LCD60，应先用只读的内存槽核对 `*(u32*)(vu2_base+0x8cbb4c) ==
  obj_base+0x406351`，再考虑 opt-in hook。
- **未解决的阻塞**：`BK4_REAR_LCD_HIGH_FPS` 的备份 ID `0x01071489` 目前只有 R3 值，
  在 A7R3A 库/文档中没有证据证明相同；不能直接拿 R3 的 ID 改机。因此 `a7r3_rear_lcd60.c`
  仍未编入本构建，也未注入。

## SD 配置所需 libInfraFsys 符号

见 [DEVICE-SESSION-2026-12-20.md](DEVICE-SESSION-2026-12-20.md)：`pf2_fwrite` 0x2cd74、
`pf2_fsync` 0x2cd54、`pf2_mkdir` 0x2cf70 等，已用于新 `a7r3_config.c`。

## 状态

上述是符号级发现，不等于 EV/LCD60 已移植。`a7r3_ev_dial.c`、`a7r3_rear_lcd60.c` 仍不在
当前构建内；下一步需迁 input 层 hold 接口并在真机上单 gate 验收。
