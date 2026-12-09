# dist — A7R3A 拓展菜单 V1.50

| 文件 | 用途 |
|---|---|
| `addon_lut.so` | 菜单模块（2 页 + LUT 浮窗二级菜单，含 LUT、实时浮窗、UI 60fps 开关）。一键注入使用这一份 |
| `addon_release.so` | 保守发布版（无 LUT / 无浮窗），历史备份 |
| `a7r3_fl4_r3a.ko` | FL4 内核模块（LUT 内核侧，实机验证版） |
| `a7r3_fl4_r3a_probe.ko` | 只读探针：核对 5 个挂钩点，不写任何内存 |

V1.50 相对 V1.40：**`.so` 与 `.ko` 必须成对更新**（内核 ABI v1 -> v2）：
- 新增**实时 LUT 浮窗**（1/4 屏侧边，长按 Fn/MENU/C1~C4 唤出）；
- LUT 强度扩到 **10%–200%**（20 档）、新增 **PP(S-Log/HLG) 自动旁路**、
  支持 **`.zplook`（ZPLOOK01）相对矩阵包**；
- `.ko` 17,152 B（探针 15,168 B），`.so` 618,980 B；
- 旧 `.so` + 新 `.ko` 或反之都会用 ABI 握手降到 10 档并记 `SDK_LUT_ABI_MISMATCH`。
详见 `docs/LUT-VIEW.md`、`docs/ZPLOOK.md`。

V1.40 相对 V1.32：`addon_lut.so` 更新（`.ko` 未变）—— 移植上游 v3.1 的
**UI 60fps 加速**、LUT 新增**高光 / 阴影**与 13 档细调、**单色 look 保护**、
上游 #5 的 **EV 拨盘去重**，并把「恢复全部默认设置」改为**二次确认弹窗**。
详见上级目录 `VERSION.txt` 的 V1.40 段与 `docs/PERF-60FPS.md`。

V1.3 相对 V1.2：移除「画幅遮罩 / 遮罩样式」两个死项；画幅遮罩、B门 14-bit、
原生 4:3 画幅移入「待开发（TOBE）」，等内核补丁。

V1.31 相对 V1.3：`addon_lut.so` 与 `a7r3_fl4_r3a.ko` 均更新 —— 支持一次导入多个
LUT 包（上限 64 look / 8 包），第 2 页新增「SD 卡 LUT 包」选择器；内核目录上限
18 -> 64，并新增强制重载指令。随包 LUT 素材在上级目录 `lut/`。

完整使用说明见上级目录 `README.md`；内核侧细节见 `docs/FL4-R3A.md`；
二级菜单与触摸见 `docs/SUBMENU-UI.md`。

SHA-256 见 `SHA256SUMS.txt`。
