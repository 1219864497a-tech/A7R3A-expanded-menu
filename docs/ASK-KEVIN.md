# 致 Kevin：A7R3A 移植中 14-bit / 画幅遮罩的内核侧问题

> 用途：发给上游作者 Kevin（GitHub issue / 私信均可）。
> 背景：本仓库把 `a7r3-ram-extension-menu` 移植到 ILCE-7RM3A（fw 1.00，
> build `37161_01.2021032401`），第 7 大类、触摸、二级菜单、LUT 已实机跑通。

---

## 0. 我们这边的情况（一句话版）

A7R3A 上，第 7 大类/触摸/二级菜单/LUT（含 FL4 内核模块 5 个站点）都已实机验证通过；
现在卡在两个功能：**B门 14-bit RAW** 和 **实时取景画幅遮罩**。听说这两个在 A7R3 上也
需要内核补丁才能实现，想请教具体做法。

## 1. 画幅遮罩

上游 README 写的是「通过原生 `ACT_IconGridLine` GPU 合成叠加」，看起来是纯用户态。
但我们在 R3A 上按 `a7r3_frame_mask.c` 的路径实现时：只 hook `update` 不崩，
一旦调用 `GEN_Lines::setLineNum()` / `drawLine()`，机身就冻死（不是崩，是卡住）。

我们从 R3A 的 `viewUnified2.so` 里读到：

- `Pas_Grid` 内嵌**两个** `GEN_Lines`：`+0x1d4` 与 `+0x3c4`，间距 `0x1f0`
  （`0x5448ae` / `0x5448be` 两处 `pushOwnListItem`）；
- `GEN_Lines` 布局：行数 `+0x1ec`、精灵容器 `+0x15c`（与上游假设一致）；
- `ACT_IconGridLine::update` 在 `0x52d9f0`，内部取 `act+0x1bc` 当 `Pas_Grid`，
  调 `Pas_Grid+0x588`（`0x544cc0`）设栅格状态，再 `setDispState`。

**想请教：**

1. A7R3 上画幅遮罩是否**完全不碰内核**？如果是，`GEN_Lines` 的绘制为什么必须
   在某个特定阶段调用？正确时机是 update / draw / after-layout 中的哪一个？
2. `+0x1d4` 和 `+0x3c4` 这两个 `GEN_Lines` 分别是什么用途（一个画格线、一个画遮罩？），
   我们该改哪一个？
3. 改行数时是否需要先 `setSize()` 或先恢复原始行数？有没有"精灵池被改坏"的规避写法？

## 2. B 门 14-bit RAW

`src/kmod/a7r3_fl4.c` 里 `A7R3_LUT_FD_BULB14` 走的是内核侧；`a7r3_bulb14.c`
只是薄封装。想请教：

1. `FD_BULB14` 在 A7R3 的 `av-cam.bin` 里具体改**哪几个站点**（地址/指令/作用）？
   是传感器读出时序、还是 RAW 打包/位深？
2. R3A 的 `av-cam.bin` 与 A7R3 不同，这些站点怎么**定位**？有没有特征串/邻域指令
   或只读探针（类似 `a7r3_lut_probe.ko`）可以参考？
3. 「开启长曝降噪时自动回落 12-bit」是硬件行为还是需要软件再写一步？

## 3. 原生 4:3 画幅（顺带问）

`a7r3_aspect43.c` 看起来是「内核 + CautionConfig 用户态」两段。想确认最小站点集：
内核侧是不是也走 `FD_ASPECT43`，用户态必须改 `CautionConfig` 的哪几个节点？

## 4. kmod ABI v2

我们已把 v1 ABI（`0x7E57..0x7E5E`）移植到 R3A：5 个 hook 站点全部校验通过，
LUT 预览与直出 JPEG 都生效。如果要上 v2（`FD_BANK` / `FD_BULB14` / `FD_ASPECT43`，
`0x7E5F..0x7E61`）：

1. 双 Bank Ping-Pong 的时序要求是什么（切 Bank 与帧同步的关系）？
2. 新增的 `A7R3_LUT_FLAG_MATRIX_MUL` 是否要求 v2 站点全部就位才能用？

## 5. 其他

- 我们整理的 R3A 偏移/站点表（78 条带证据）可以回馈上游，如果他有兴趣；
- 如果方便，指个方向就行（哪个文件、哪段代码、哪类站点），我们自己啃 dump。

---

### 附：可直接贴的短版

> Kevin 你好，我把 a7r3-ram-extension-menu 移植到了 A7R3A（fw1.00），
> 第 7 大类/触摸/二级菜单/LUT（FL4 5 站点）都已实机跑通。
> 现在卡在 **B门 14-bit** 和 **实时取景画幅遮罩**：听说这两个在 A7R3 上也需要内核补丁。
> 想请教三点：
> 1）遮罩是否纯用户态？我们 hook `ACT_IconGridLine` 的 update 没问题，但一调
>    `GEN_Lines::setLineNum/drawLine` 机身就冻住（R3A 上 Pas_Grid 内嵌两个 GEN_Lines：
>    +0x1d4 / +0x3c4）。正确调用时机和该改哪一个？
> 2）`FD_BULB14` 在 av-cam.bin 里具体改哪几个站点（地址/指令/作用）？R3A 上怎么定位
>    这类站点，有没有只读探针可参考？
> 3）kmod 升到 v2（BANK/BULB14/ASPECT43）有什么时序或前置条件？
> 有方向就行，剩下的我们自己啃 dump。谢谢！
