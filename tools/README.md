# r3a_rebase — A7R3 v3.10 → A7R3A fw1.00 纯 RAM 重定基工具链

给 `a7r3-ram-extension-menu`（HEAD）及其派生移植提供**可复现、可复核**的 A7R3A 偏移表。
不写 flash，全部是内存里的 GOT 槽 / 虚表槽改写。

## 它和"签名匹配"的区别

| 手段 | 证据 | 分辨率 |
|---|---|---|
| 16 字节签名匹配（3D6P 表） | 字节片段 | 会出 `multi*` / `NOTFOUND` |
| **本工具：符号 + 重定位** | 相机 ELF 的 `.dynsym` / `.rel.plt` | 精确，无歧义 |

三条解析路径：

1. **GOT / PLT 槽** ← 该槽的重定位记录里的符号名（`ioctl`、`osal_rcv_msg_tmo`……）
2. **函数地址** ← `.dynsym` 的 `st_value`（保留 Thumb 位，`0x...xF9` 这种奇地址必须原样使用）
3. **虚表槽** ← 槽地址处是 `R_ARM_RELATIVE`、目标落在 RX、且前后是连续代码指针

## 文件

| 文件 | 作用 |
|---|---|
| `rebase.py` | ELF 查询器：`sym / got / reloc / slot / xref / str / vt / vdump / slotof` |
| `resolve_table.py` | 78 条挂钩点的解析 + 判定，产出 JSON 与矩阵 |
| `offsets_r3a.json` | 机器可读结果（含 r3 / port / resolved / verdict / evidence） |
| `verify_matrix.md` | 人读的核对矩阵 |
| `gen_header.py` → `../include/a7r3a_offsets.h` | 生成 C 头文件（唯一落点；构建用 `-I include`） |
| `apply_rebase.py` | 把结论打到某一版源码树；`--check` 只报告，`--audit` 列出未重定基的 define |
| `merge_port.py` | **换底座**：HEAD 源码 × A7R3A 偏移 × 旧移植的已验证值 |
| `../include/hook_guard.h` | 运行时护栏：坏偏移 → 跳过并记日志，而不是崩（构建时随 `-I include` 引入） |

## 前置

`../r3a/lib/` 下要有从 n15 dump 出来的库：`libObj.so`、`viewUnified2.so`、
`viewUnified7.so`、`libmpr.so`、`libBizFw.so`、`libInfraFsys.so`、`libInfraMediaCommon.so`。
提取脚本见工作区 `work/ext2tool.py`。

## 用法

```powershell
# 1) 重新解析（改表或换固件后跑）
python resolve_table.py
python gen_header.py

# 2) 换底座：把 HEAD 升到 A7R3A（产物含 TODO 标记）
python merge_port.py --base ..\_x_u1\a7r3-ram-extension-menu-main\src `
                     --port ..\_x_p1\A7R3A-Expanded-Menu-P5-main\src `
                     --out  ..\upstream_r3a\src

# 3) 日常审计：还有没有停在 A7R3 的地址
python apply_rebase.py --audit --src ..\upstream_r3a\src
```

## 判定符号

| verdict | 含义 | 动作 |
|---|---|---|
| `PASS` | 与符号解析逐位相同 | 不改 |
| `STRUCT_OK` | 虚表槽 / 常量结构成立 | 不改 |
| `FIX` | 值错，已给出正确值 | 必须替换 |
| `REJECT` | 该槽绑定的是**别的符号**，钩上去就是 ABI 错配 | 置 0 禁用 |

## 当前结论（ILCE-7RM3A fw1.00 / build 37161_01.2021032401）

46 PASS · 23 STRUCT_OK · 8 FIX · 1 REJECT（详见 `verify_matrix.md`）。
HEAD 底座合并结果：84 VERIFIED · 94 CARRIED · 15 TODO（带 `TODO(rebase)` 注释）。
路线与剩余工作见 `../MIGRATION-HEAD.md`。

## V1.40 补充

- **库目录可覆盖**：`resolve_table.py` 的 `LIB_DIR` 现在读环境变量
  `A7R3A_LIB_DIR`（默认仍是 `<repo>/r3a/lib`）。本机固件库在
  `C:\dsh workspace\port\r3a\lib`，重跑前先：
  `$env:A7R3A_LIB_DIR = 'C:\dsh workspace\port\r3a\lib'`
- **偏移名放行表**：`merge_port.py` 的通用"非偏移"提示词会误伤
  `LIBOBJ_SET_KEY_REPEAT` / `VU2_GOT_SET_KEY_REPEAT`（含 `KEY_`），
  已用 `OFFSET_NAME_ALLOW` 显式放行；
- **审计跳过**：`apply_rebase.py --audit` 的跳过词加了 `SANITY`
  （`PF_ANIM_SANITY` 是帧数上界，不是地址）。