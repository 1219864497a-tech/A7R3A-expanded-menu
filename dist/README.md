# dist — A7R3A 拓展菜单 V1.32

| 文件 | 用途 |
|---|---|
| `addon_lut.so` | 菜单模块（2 页 9 项，含 LUT 与两个二级菜单）。一键注入使用这一份 |
| `addon_release.so` | V1.00 发布版菜单模块（2 页，无 LUT），历史备份 |
| `a7r3_fl4_r3a.ko` | FL4 内核模块（LUT 内核侧，实机验证版） |
| `a7r3_fl4_r3a_probe.ko` | 只读探针：核对 5 个挂钩点，不写任何内存 |

V1.3 相对 V1.2：移除「画幅遮罩 / 遮罩样式」两个死项；画幅遮罩、B门 14-bit、
原生 4:3 画幅移入「待开发（TOBE）」，等内核补丁。

V1.31 相对 V1.3：`addon_lut.so` 与 `a7r3_fl4_r3a.ko` 均更新 —— 支持一次导入多个
LUT 包（上限 64 look / 8 包），第 2 页新增「SD 卡 LUT 包」选择器；内核目录上限
18 -> 64，并新增强制重载指令。随包 LUT 素材在上级目录 `lut/`。

完整使用说明见上级目录 `README.md`；内核侧细节见 `docs/FL4-R3A.md`；
二级菜单与触摸见 `docs/SUBMENU-UI.md`。

SHA-256 见 `SHA256SUMS.txt`。
