# 实机调试日志摘录（2026-12-07）

> 完整日志在相机 `/tmp_bt/addon.log`（tmpfs，每次开机重写），体积随使用增长。
> 这里只保存**与结论相关的原始行**，格式与相机输出逐字节一致，便于以后对照。
>
> 相机：ILCE-7RM3A ｜ fw 1.00 / build `37161_01.2021032401`
> 模块：`a7r3_fl4_r3a.ko` 15,992 B ｜ `addon_lut.so` 506,132 B（V1.31 补丁）

日志里同一行的多个字段常用位打包，读法在各节注明。

---

## 1. LUT 多包合并（V1.31）

`SDK_LUT_PACK = (单包 look 数 << 8) | (累计 look 数)`

```
SDK_LUT_TRY=0x42004c
SDK_LUT_MUT=0x420003
SDK_LUT_PACK=0xf0f      ← kodak 15 个，累计 15
SDK_LUT_PACK=0xc1b      ← fuji 12 个，累计 27
SDK_LUT_PACK=0xc27      ← leica 12 个，累计 39
SDK_LUT_PACK=0x52c      ← panasonic 5 个，累计 44
SDK_LUT_PACK=0x632      ← ricoh 6 个，累计 50
SDK_LUT_PACK=0xa3c      ← sony 10 个，累计 60
SDK_LUT_TRY=0x42005a
SDK_LUT_MUT=0x420003
SDK_LUT_RC_BEGIN=0x3c0000   ← 上传 60 个，返回码 0
SDK_LUT_LOADED=0x3ce24b9a   ← 高字节 0x3c = 60，低 24 位是目录 digest
SDK_LUT_PACKNUM=0x6         ← 6 个包
SDK_LUT_READY=0x1003c       ← kmod 就绪 + 60 个 look
```

失败路径的字段（这次没出现，留作以后排查）：

| 日志 | 含义 |
|---|---|
| `SDK_LUT_RC_BEGIN=0x3cfff0` | 60 个，返回 `-16`（内核已有目录） |
| `SDK_LUT_RC_DIG=0x0` | 读不到已激活的 digest |
| `SDK_LUT_RC_HOT=…` | 热重载被拒的返回码 |
| `SDK_LUT_RC_RST=0x0` | 强制 `CATALOG RESET` 成功 |
| `SDK_LUT_RC_COLD=0x3c0000` | 重置后冷加载成功 |
| `SDK_LUT_RC_LOAD=0xNNNNCCCC` | 第 NNNN 个 LOAD 包失败，返回码 CCCC |

## 2. 内核侧 STAT（60 look）

由 `fl4ctl stat`（= 一次 `write(0x7E59,0,0)`）触发：

```
gen=3 sel=0 mask=f str=10 cat=60 en=11111 app=0,0 byp=1832,0
calls=0,0,1832,1833,0 (coord,photoA,preview,grid,photoB) gen=0,0,3,3,0
pseg=2,2,4,3,4,4,3,3,4
cseg=2,2,4,3,4,4,3,3,4
```

- `cat=60`：内核目录里是 60 个 look（合并结果落地成功）；
- `en=11111`：5 个挂钩点都在；
- `mask=f`：矩阵/系数/gamma/网格四路使能。

> 四管线"真的在写"的证据（选 look + 半按 + 实拍）见
> [LUT-VERIFICATION.md](LUT-VERIFICATION.md) §4 / §8。

## 3. 二级菜单滚动修复（V1.31 补丁）

### 3.1 字段读法

`SDK_MTOUCH_PCNT = (列表条数 << 16) | 当前高亮绝对下标`
`SDK_MTOUCH_SCROLL = (方向 1=下 << 8) | 实际移动行数`

### 3.2 修复后的原始行（61 条列表，包选"全部"）

```
SDK_MTOUCH_SCROLL=0x106
SDK_MTOUCH_PCNT=0x3d0036      ← 61 条，当前第 54 条
SDK_MTOUCH_SCROLL=0x106
SDK_MTOUCH_PCNT=0x3d003c      ← 61 条，当前第 60 条（最后一条）
SDK_MTOUCH_SCROLL=0x100       ← 再下滑：移动 0 行 = 停在末尾，不再回绕
SDK_MTOUCH_PCNT=0x3d003c
```

### 3.3 单包列表（13 条：关闭 + kodak 12）

```
SDK_MTOUCH_SCROLL=0x106
SDK_MTOUCH_PCNT=0xd0006       ← 13 条，当前第 6 条
SDK_MTOUCH_SCROLL=0x106
SDK_MTOUCH_PCNT=0xd000c       ← 13 条，当前第 12 条（最后一条）
SDK_MTOUCH_SCROLL=0x100
SDK_MTOUCH_PCNT=0xd000c
```

### 3.4 修复前的问题

旧实现每下滑一次盲发 6 次 DOWN，不看列表长度；固件列表在最后一条再按 DOWN 会
**回绕到第一条**，于是末尾不足 6 条时高亮被抢回顶部，最后几条难以选中。
修复后先读 `popup_get_cnt`，到 `cnt-1` 停止；读不到条数时检测到位置变小（回绕）
会立刻补一下反方向把高亮送回原位，日志表现同样是 `…SCROLL=0x100`。

## 4. 自己抓一次

```powershell
cd "C:\Users\12198\Desktop\A7R3A-拓展菜单"
$env:PYTHONPATH="$PWD\.toolchain;$PWD\host;$PWD\host\vendor"

# 相机侧 addon.log（tmpfs）
python host\r3a_inject.py --cmd "/bin/busybox grep -a 'SDK_' /tmp_bt/addon.log | /bin/busybox tail -40"

# 内核侧 STAT（需要先把 fl4ctl 上传到 /tmp_bt）
python host\fl4_stat.py --diag
```
