# dist — A7R3A 拓展菜单 V1.1

| 文件 | 用途 |
|---|---|
| `addon_lut.so` | 菜单模块（3 页，含 LUT 页）。一键注入使用这一份 |
| `addon_release.so` | V1.00 发布版菜单模块（2 页，无 LUT） |
| `a7r3_fl4_r3a.ko` | FL4 内核模块（LUT 内核侧，实机验证版） |
| `a7r3_fl4_r3a_probe.ko` | 只读探针：核对 5 个挂钩点，不写任何内存 |

完整使用说明见上级目录 `README.md`；内核侧细节见 `docs/FL4-R3A.md`。

SHA-256 见 `SHA256SUMS.txt`。
