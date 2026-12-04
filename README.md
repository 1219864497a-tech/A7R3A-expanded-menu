# A7R3A 拓展菜单（纯 RAM 注入）

> **版本 V1.00** ｜ **纯 RAM 注入 · 低风险 · 未固化**
> 不写 Flash、不做任何持久化修改；拔电池即完全恢复。
> 适用机型：ILCE-7RM3A（fw 1.00 / build 37161_01.2021032401）
把 [a7r3-ram-extension-menu](https://github.com/Kevin2651486613/a7r3-ram-extension-menu)
（A7R3 v3.10）移植到 **ILCE-7RM3A（A7R3A）**。

**不写 Flash**：全部代码通过 SENSER 协议注入到 `/tmp_bt`（tmpfs），拔电池即彻底恢复。

---

## 快速开始

1. 相机：MENU → 设置 → **USB连接** → **大容量存储**
2. USB 线**直连**电脑（不要用 Hub）
3. 双击 **`一键注入.cmd`**
4. 相机上按 **MENU**，第 7 大类就是拓展菜单
5. 收工双击 **`卸载.cmd`**

> 注入前请确认相机不在回放/菜单里；若提示 `SDK_ALREADY_LOADED`，
> 说明这一开机周期已经注入过 —— **拔电池 10 秒**后重来（软关机不清 RAM）。

---

## 功能状态

| 功能 | 状态 | 说明 |
|---|---|---|
| 第 7 大类「拓展菜单」 | ✅ | 2 页，10 项 |
| 菜单触摸 | ✅ | 注入即启用，无需进菜单开开关 |
| 双指缩放 / 滑动翻页 | ✅ | 回放里双指缩放，菜单里滑动翻页 |
| 水平仪 + 直方图双显 | ✅ | DISP 切到相应档位 |
| EV 拨盘屏蔽 | ✅ | |
| 回放对焦框 | ✅ | 回放时红框标出对焦点 |
| 快门音效 | ✅ | 内置音源 + 卡上 `SHUTTER_SFX\*.wav` |
| LUT（列表/选择） | ⏸ | 列表可读，**应用需要内核补丁**，见 `LUT-KMOD-STATUS.md` |
| 画幅遮罩 | ⏸ | 需重写 Sony 线条对象生命周期，见 `MASK-ANALYSIS.md` |

---

## 自定义快门音效

卡根目录建 `SHUTTER_SFX\`，放 `.wav`（PCM，8/16/24-bit，单/双声道，4k–96kHz）。
文件名建议用 ASCII。仓库自带脚本可生成：`work/gen_shutter.py`（合成机械声）。

---

## 目录结构

```
build/addon_release.so   实际注入的模块（434 KB）
host/                    注入工具（pyusb + pmca + 自研 injector）
tools/                   重定基表、补丁、校验脚本
local/                   自有入口 / 桩
vendor/upstream-src/     上游源码（未改动）
kmod/                    自编内核模块源码（只读探针/扫描器）
prebuilt/                预编译 .ko
sysroot/                 A7R3A 的 libc 等（离线校验用）
.toolchain/              随包 Python 依赖（pyusb / pycryptodome）
docs → *.md              各类文档（见下）
```

## 文档

| 文件 | 内容 |
|---|---|
| `ACCEPTANCE.md` | 实机验收单（一步步打勾） |
| `DEVICE-SESSION-RESULTS.md` | 实机测试记录、修掉的 bug、验证过的偏移 |
| `FEATURE-MATRIX.md` | 功能拆散验收矩阵（每功能一个门） |
| `PORT-NOTES.md` | 移植技术说明（重定基方法、偏移来源） |
| `MASK-ANALYSIS.md` | 画幅遮罩：已证实结论 + 卡点 |
| `LUT-KMOD-STATUS.md` | LUT 内核侧：已定位地址 + 卡点（下次从这里接着做） |
| `DEVICE-TEST-PLAN.md` | 早期测试计划（历史记录） |

---

## 安全边界

- **只写 `/tmp_bt`（RAM）**，从不触碰 flash；
- 单实例保护：一次开机只能注入一次，重复注入会被模块拒绝；
- 相机异常 → 拔电池 10 秒，一切恢复；
- A7R3A 没有官方固件可重刷，所以本项目**刻意不做任何持久化修改**。

---

## 许可

本项目代码：MIT（见 `LICENSE`）。
上游 `a7r3-ram-extension-menu`：MIT。
`prebuilt/default-18.bin` 及其许可：见上游 `LICENSE-default-18-MIT.txt`。

