# 从头重做：a7r3-ram-extension-menu → A7R3A（纯 RAM）

2026-12-04 ｜ ILCE-7RM3A fw1.00 / build `37161_01.2021032401` ｜ 不写 flash

---

## 0. 为什么不能继续在 P5 上打补丁

P5 在结构上有三个硬伤，修一个会引出下一个：

| # | 问题 | 后果 |
|---|---|---|
| 1 | **上游代码被手工改过并复制进来**（`src/upstream/` 是 33 KB 旧版 native_tab7） | 上游一更新就没法合并；15 处旧地址散落在各文件里，靠人眼查 |
| 2 | **偏移靠"整体加 delta"推** | libObj 有两档（+0x80 / +0xF8）、viewUnified2 有三档，必然错 |
| 3 | **错偏移没有兜底** | 一个 GOT 槽绑错符号 = 进程崩 = 看门狗复位 = RAM 清空 = 模块丢失 |

所以这版**不继承 P5 的任何源码**，只继承它验证过的**偏移值**，并逐条用符号证明。

---

## 1. 新结构

```
a7r3a_port/
  vendor/upstream-src/     上游 HEAD 原封不动（39 文件，永不手改）
  build/src/               构建时生成：vendor + A7R3A 偏移（每次重生成）
  include/
    a7r3a_offsets.h        78 条，全部带证据（符号名 / 重定位 / 虚表）
    hook_guard.h           运行时护栏（当前仅随包提供，见 §5）
  local/
    a7r3a_entry.c          入口（本移植自己的，不是上游 demo）
    a7r3a_stubs.c          可选模块的弱符号桩
  tools/
    resolve_table.py       解析 78 条挂钩点 → offsets_r3a.json
    merge_port.py          换底座：vendor → build/src
    apply_rebase.py --audit 列出任何还停在 A7R3 的地址
    so_doctor.py           DT_RELCOUNT → DT_DEBUG
    undef_check.py         强未定义符号检查
  sysroot/                 从 n7 dump 提取的 glibc 2.11.2
  build.ps1                一条命令：重定基 → 编译 → 修 ELF → 校验
```

**关键点：`vendor/` 只读。** 偏移不是"改代码"，是构建时的一次确定性重写。
上游以后有新提交，`git pull` 换掉 `vendor/`，重跑 `build.ps1` 即可。

---

## 2. 这版修掉的四个问题

### 2.1 入口自己写，装什么由门文件决定
上游 `entries/demo_native_tab7.c` 一次装全部模块。本移植的入口：
- 先跑 **preflight**（对运行中的固件逐条校验 32 个挂钩点，只写日志不写内存）；
- 再装**已验证的 6 项**；
- `gesture / frame_mask / lut` 三项**只在 `/tmp_bt/addon_new` 存在时**才装。

好处：换底座后先验证"原功能没坏"，新功能可单独开关，出问题能二分。

### 2.2 ioctl GOT 用了正确值
`0x0121CAD0` 在 R3A 的 `.got` 里是**没有重定位的空位**，正确是 `0x0121CBEC`。
P5 一直装着这个钩子（`demo_cert_entry.c:1013`），等于把钩子写进了没人调用的槽。

### 2.3 GetDispType 钩子直接删掉
`0x008CCB1C` 的 JUMP_SLOT 绑定的是 `_ZN18WrapperSettingUtilD2Ev`——别人的析构函数。
钩上去后任何一次析构都会跳进我们的 `int(void)`，再跳到 `0x003CDCB5`（函数中间）。
P5 用 `-DA7R3A_PB_NO_DISPTYPE` 把它关掉；本移植**不定义、也不装**，因为上游这个钩子
只是观测（把返回值存进 `g_pb_group_type`），`vspb_open_hook` 已经从对象 `+0x118` 拿到同样的信息。

### 2.4 可选模块缺符号 → 弱桩
`-Core` 构建不编 gesture/frame_mask/lut，入口仍引用它们 → 28 个强未定义 →
`dlopen(RTLD_NOW)` 返回 NULL 且没有错误信息（P5 当年也踩过，靠 `stubs_tab7.c` 解决）。
本移植用 `local/a7r3a_stubs.c`：弱定义，编进来时强符号自动覆盖。

---

## 3. 构建产物（已跑通）

```
[1/4] rebase   VERIFIED 85 · CARRIED 94 · TODO 14
[2/4] compile  zig cc -target arm-linux-gnueabi -mcpu=cortex_a9 -mfloat-abi=soft
[3/4] DT_RELCOUNT -> DT_DEBUG     (lld 会生成，glibc 2.11.2 的 dlopen 会段错误)
[4/4] undef check                 强未定义 0
```

| 产物 | 大小 | 说明 |
|---|---|---|
| `build/addon_core.so` | 409,772 B | 只含已验证的 6 项（第 1 步验收用） |
| `build/addon_all.so` | 483,608 B | 6 项 + gesture + frame_mask + lut（需 `addon_new` 门文件） |

ELF 体检（两个产物一致）：

```
e_type=3 (ET_DYN)   e_machine=40 (ARM)   e_flags=0x05000200
DT_NEEDED=0         DT_RELCOUNT=0        TEXTREL=False
强未定义 0          弱引用 1 (pthread_create，im.elf 提供)
```

> `导出符号 0 个` 是**预期**：模块靠 `.init_array` 的 constructor 启动，不需要 dlsym 名字。
> P5 的成品同样是 0 导出。

---

## 4. 与 P5 的差异

| 项 | P5 | 本移植 |
|---|---|---|
| 上游版本 | 旧快照（缺 gesture/frame_mask/lut/fl4） | HEAD（含全部新模块） |
| 偏移来源 | 人工 + 整体 delta | 符号/重定位逐条解析，78 条带证据 |
| 上游代码 | 复制后手改 | 原封不动，构建时重写 |
| 装错偏移 | 直接崩 | preflight 先报，`hook_guard` 可拦 |
| 新功能开关 | 无（重编） | `/tmp_bt/addon_new` 门文件 |
| 构建校验 | 手动 | `build.ps1` 内置 RELCOUNT + undef 两道 |

---

## 5. 还差的 14 条（都是功能级，不是启动级）

| 组 | 条数 | 现状 |
|---|---|---|
| `VU2_GRID_*`（构图网格） | 8 | `PAS_Grid` 只导出 `cast`，其余是内部函数 + 虚表，需按虚表槽反查 |
| `LIBOBJ_SYSSND_*`（声音虚表） | 6 | R3A 的 `0x011E0BC0` 是另一个 2 槽小虚表，与 R3 三目标对不上，需以 `SendSysSndPin` 调用点为锚重定位 |
| `fl4` 内核 VA | 5（不计入上面的 14） | 不在用户态 ELF，需 `lut_probe.ko` 只读扫描 |

它们对应的功能：构图网格、自定义快门音的 UC 钩子、LUT 写入。
前两项失败只是"该功能不生效"；`fl4` 那段按 §6 的顺序，不到写入阶段不碰。

`hook_guard.h` 目前只在包里，还没接进上游各模块的 install 路径（那是下一步；
接法：把 `*slot = handler` 换成 `a7_hook_got(&h, base, off, rx_off, rx_size, handler)`）。

---

## 6. 验收顺序（不要跳）

1. **`addon_core.so`**：注入后看日志 `SDK_PF_BAD=0`；
   判据：第 7 大类能开、拍摄/回放不崩、`addon_quit` 能干净卸载。
2. **`addon_all.so` + 建 `addon_new`**：只开 gesture + frame_mask；
   判据：双指/滑动只在菜单层生效；网格单独门文件 `addon_grid`，默认不开（见 DEVICE-TEST-PLAN.md）。
3. **LUT 只读**：`a7r3_lut_rescan_sd_sync()` 枚举 SD 卡上的 `.cube`；
   判据：数量/名字正确，**不写任何东西**。
4. **LUT 写入**：先 `lut_probe.ko` 只读确认 5 个内核 VA，再谈写。

---

## 7. 常用命令

```powershell
cd port\a7r3a_port
.\build.ps1              # 全量
.\build.ps1 -Core        # 只含已验证 6 项
.\build.ps1 -RebaseOnly  # 只重建 build/src（不发编译）

# 审计：还有没有停在 A7R3 的地址
python tools\apply_rebase.py --audit --src build\src
```


