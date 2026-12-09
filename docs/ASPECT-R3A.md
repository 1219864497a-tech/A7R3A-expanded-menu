# R3A 画幅 4:3 / B门 14-bit 站点定位报告（C0 静态阶段）

- 输入镜像：`C:\dsh workspace\a7r3-fw\extract\n3\av-cam.bin`（18381424 字节）
- 假设基址：`0x635C6000`（与 FL4 站点一致，见下）
- 方法：用上游 A7R3 v3.10 的原始字节序列做精确 + 容错搜索，**不执行、不写任何东西**

## 0. 基址校验

- 已知 coord 站点 `0x63D8FBDE` 处镜像字节：`47f595fd28462146bde87040`
- 该地址由 `BASE + 文件偏移` 得到；FL4 五个站点实机已通过，可沿用同一换算

## 1. 原生 4:3（SA_PARAM_ASPECT_RATIO）

- 上游原始签名 `12 b1 02 2a 28 d1 10 e0` → 精确命中：1 处
  - 文件偏移 `0x16B1A` / VA `0x635DCB1A`
- 容错命中（≤3 字节差异）：1 处
  - `0x635DCB1A`（偏移 `0x16B1A`，差异 0 字节）

## 2. BackupRead 包装（20 字节）

- 精确命中：1 处；容错（≤4 字节）：8 处
  - `0x635E4704`（偏移 `0x1E704`，差异 0 字节）
  - `0x635E4070`（偏移 `0x1E070`，差异 1 字节）
  - `0x635E4678`（偏移 `0x1E678`，差异 1 字节）
  - `0x635E4694`（偏移 `0x1E694`，差异 1 字节）
  - `0x635E46B0`（偏移 `0x1E6B0`，差异 1 字节）
  - `0x635E46CC`（偏移 `0x1E6CC`，差异 1 字节）
  - `0x635E46E8`（偏移 `0x1E6E8`，差异 1 字节）
  - `0x635E4758`（偏移 `0x1E758`，差异 1 字节）

## 3. B门 14-bit（96 字节补丁区）

- 容错命中（≤8 字节差异）：1 处
  - `0x6391A56E`（偏移 `0x35456E`，差异 0 字节）

## 4. BaseCrop 4:3 尺寸表（3 组 id + dims）

- id `0x000502DC` @ `0x646F6884`（偏移 `0x1130884`），后面两个 u16 = (0, 0)
- id `0x000502D2` @ `0x646F688C`（偏移 `0x113088C`），后面两个 u16 = (0, 0)
- id `0x000502D7` @ `0x646F6894`（偏移 `0x1130894`），后面两个 u16 = (0, 0)

## 5. 判定

- 4:3 主站点**精确命中**：可进入只读探针阶段（C1）。

## 6. 结论与下一步

- 本次只完成 C0（静态定位）。按计划，C1 需要先做只读探针 `.ko`，全 MATCH 才允许进入写入版。
- 在本轮发布（V1.50）里，4:3 与 B门 14-bit **不进入菜单**：站点未形成闭环前写上机等于赌，和项目一贯的 fail-closed 原则冲突。

## 7. REA 复核（2026-12-09，rizin 证据）

### 7.1 4:3 主站点是 Thumb 指令

`0x635DCB1A`（VA，`BASE+0x16B1A`）反汇编（Thumb-2）：

```
0x635dcb1a  cbz  r2, 0x635dcb22
0x635dcb1c  cmp  r2, 2
0x635dcb1e  bne  0x635dcb72        <- 上游把 28 d1 改成 28 d8 = bhi
0x635dcb20  b    0x635dcb44
0x635dcb22  ldrh r2, [r3, 0x22]
0x635dcb24  ldrh r3, [r3, 0x20]
...
0x635dcb36  vdiv.f32 s12, s14, s15     ; w / h -> 比例
```

`cmp r2,#2` + `bne→bhi` 只放开 `r2<=2` 的比例分支，与上游注释一致：
**主站点证据成立**（字节 + 反汇编双重）。

### 7.2 CautionConfig 与 A7R3 同源（节点/属性符号全部同址）

在 R3A 的 `CautionConfig.so` 里查到的符号地址与上游 A7R3 v3.10 表**逐条相同**：

| 符号 | R3A 地址 | 上游常量 |
|---|---|---|
| `cmnViewSettingNodeRootStlImageAspectRatio` | `0xa5cac0` | `CC_ASPECT_ROOT_OFF` = `0xa5cac0` |
| `cmnViewSettingPropertiesStlImageAspectRatioRoot` | `0xa101f0` | `CC_ASPECT_ROOT_PROPS_OFF` = `0xa101f0` |
| `cmnViewSettingPropertiesStlImageAspectRatioThree_Two` | `0x9d09c8` | `CC_ASPECT_3_2_PROPS_OFF` = `0x9d09c8` |
| `cmnViewSettingNodeRootStillImageSize` | `0xa5b414` | `CC_SIZE_ROOT_OFF` = `0xa5b414` |
| `cmnViewSettingPropertiesStillImageSizeRoot` | `0x9d4cf0` | `CC_SIZE_ROOT_PROPS_OFF` = `0x9d4cf0` |
| `cmnViewSettingPropertiesStillImageSizeL_38M` | `0xa483f0` | `CC_SIZE_L_38M_PROPS_OFF` = `0xa483f0` |
| `cmnViewSettingPropertiesStillImageSizeM_16M` | `0xa0ff78` | 同上 |
| `cmnViewSettingPropertiesStillImageSizeS_4_0M` | `0xa4d280` | 同上 |

→ **用户态节点树解锁部分可以按上游偏移直接移植**。

### 7.3 但两块 av-cam 数据表在 R3A 上不同（这是 4:3 的卡点）

1. **BaseCrop 表**：上游写 3×`{id, dims}`（24 字节）到 `0x646db320`。
   R3A 对应 id 在 `0x646F6884/68C/694`，但结构是 `{id, 0}`（尺寸为 0）：
   ```
   0x646f6880: 0000 0000  dc02 0500  0000 0000  d202 0500
   ```
   往这里写尺寸是**可能**的做法（同传感器，尺寸值可沿用），但需要先确认该表确实被
   尺寸分配路径读取。
2. **still-format 表**：上游写 `u16 w, u16 h` @`0x645f8048` 与 `u32 aspect` @`0x645f8058`。
   R3A 上未定位；搜索 7952×5304（`10 1f b8 14`）只命中一处
   `0x63E6FC1C`（附近是一串尺寸对），**还不能确认就是同一结构**。

### 7.4 结论

- 4:3 的**用户态部分（CautionConfig 节点树）证据齐全，可移植**；
- **内核数据补丁（BaseCrop / still-format）在 R3A 上还未闭环**。
  按项目 fail-closed 原则，本轮不把 4:3 写进菜单、不做任何数据写入。
- 下一步（需要一次实机或一份 A7R3 av-cam 样本）：
  1. 用 A7R3 v3.10 的 `av-cam.bin` 对比 `0x645f8048`/`0x646db320` 附近的原始字节；
  2. 或在实机上 `fl4ctl asp-probe` 读回 `0x63E6FC1C` 附近，确认是否同一结构；
  3. 两者任一确认后，再按 FL4 的「逐站验证 → 写入 → 读回」流程加进菜单。
