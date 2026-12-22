# sysroot（本仓库不随包分发）

> **2026-12-19 更新**：完整 V1.81 构建还需 `libcompiler_rt_pic.a`（屏幕校色的 double
> 软浮点辅助）。本机已从 `D:\opencode\elser3a\A7R3A-customized\expanded-menu\sysroot`
> 复制 1,283,594 B、SHA-256 `38B2322D…1C7388` 的归档；它是 LLVM compiler-rt，
> Apache-2.0 WITH LLVM-exception，不是 Sony 固件。缺少它时完整构建会报错；Core/Release
> 不需要它。详见 [docs/PORT-V1.81.md](../docs/PORT-V1.81.md)。

> **2026-12-17 加固提示**：当前 `dist/`、`prebuilt/` 还是加固前旧构建，新的主机
> 脚本会检查 fail-closed 标记并拒绝它们。那些旧产物不能再当作“可直接使用的预编译件”；
> 需用本目录所述 sysroot 与外部 P5 源码重建，并先在备用机验收。详见
> [docs/HARDENING.md](../docs/HARDENING.md)。

这个目录**不再包含任何固件派生文件**。

以前这里有四个从相机固件 dump 里提取的 glibc 副本：

```
ld-2.11.2.so
libc-2.11.2.so
libdl-2.11.2.so
libpthread-2.11.2.so
```

它们是**索尼固件的组成部分**，不适合随开源仓库分发，因此已从仓库移除（包括 git 历史）。

## 还需要它们吗？

| 场景 | 需要吗 | 说明 |
|---|---|---|
| 只是用「一键注入」注入菜单 / 内核模块 | **不需要** | 注入器在缺少这些文件时会使用固件 1.00 上已验证的偏移常量 |
| 重新编译完整 `addon_lut.so`（`build.ps1`） | 需要 | 链接阶段需要这三个 glibc `.so` 与 `libcompiler_rt_pic.a`；Core/Release 不需要 compiler-rt |
| 想交叉校验偏移（`r3a_inject.py --check` 的符号解析） | 可选 | 有文件时走符号表解析，没有时用常量 |

## 自己提取（仅限你自己的相机 dump）

不要把提取结果提交回本仓库。

```powershell
# 1) 用你自己的方式拿到相机分区的 ext2/ext4 镜像，然后：
python tools\ext2_extract.py <dump.img> /lib -o sysroot
```

放好之后：

- `python host\r3a_inject.py --check` 会优先用它们做符号解析（并打印与常量的对照）；
- `.\build.ps1` 可以正常链接。

## 已验证的常量（固件 1.00 / build 37161_01.2021032401）

| 名称 | 值 |
|---|---|
| `libdl` `dlopen` 偏移 | `0x00000BB1` |
| `libdl` `dlerror` 偏移 | `0x00000DED` |
| `libc` `svc #0` gadget 偏移 | `0x00024F78` |

A7R3A 的 libdl 相对 A7R3 整体 -0x18；如果换固件版本，这三个值必须重新核对。
