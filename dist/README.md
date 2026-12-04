# dist —— 成品模块（可以直接注入）

本目录存放**已经编译好、经过实机验证**的模块，以及它们的校验值。
如果你只想用、不想自己编译，`一键注入.cmd` 用的就是 `build/addon_release.so`（与这里同源同哈希）。

## 文件

| 文件 | 大小 | SHA-256（前 16） | 用途 |
|---|---|---|---|
| `addon_release.so` | 434,412 B | `0e78d28bb31bd3e3` | **发布版**：第 7 类菜单 / 触摸 / 双指滑动 / 双显 / EV 屏蔽 / 回放对焦框 / 快门音效 |
| `build/addon_all.so` | 489,644 B | `334c15b3e25c0f3f` | 全模块（含 gesture / lut / frame_mask 等实验代码，需门文件控制） |
| `build/addon_core.so` | 421,604 B | `3b257cbb8e5b40df` | 核心 + 快门音效 |
| `build/addon_min.so` | 29,864 B | `d45fe9d0151f43e0` | 最小探针（只跑 preflight） |
| `build/addon_s1..s5.so` | 29–32 KB | 见 `SHA256SUMS.txt` | 分级探针（STEP=1..5），调试用 |
| `build/probe.so` | 25,296 B | `5296dd4ba84246fb` | 单模块编译探针 |

完整哈希见 [SHA256SUMS.txt](SHA256SUMS.txt)。

## 校验方法

```powershell
Get-FileHash .\addon_release.so -Algorithm SHA256
# 应等于 SHA256SUMS.txt 中 addon_release.so 那一行
```

或一次性核对全部：

```powershell
# 在 dist 的上级目录执行
Get-Content dist\SHA256SUMS.txt | ForEach-Object {
    $hash, $name = $_ -split '\s+', 2
    $name = ($name -split '\s+')[0]
    $p = if (Test-Path "dist\$name") { "dist\$name" } else { "build\$name" }
    $real = (Get-FileHash $p -Algorithm SHA256).Hash.ToLower()
    "{0}  {1}" -f ($(if ($real -eq $hash) { "OK  " } else { "BAD " })), $name
}
```

## 版本

当前所有模块对应 **V1.00**（源码提交 `7d6d11d` 或更新）。
重新构建：

```powershell
.\build.ps1 -Release     # 发布版 → build\addon_release.so
.\build.ps1             # 全模块 → build\addon_all.so
.\build.ps1 -Core        # 核心版 → build\addon_core.so
```
