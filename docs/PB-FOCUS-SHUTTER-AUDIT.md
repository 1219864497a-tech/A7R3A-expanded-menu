# pb_focus / shutter_sfx 第二轮专项审查

日期：2026-12-17 晚。全程源码、旧 `dist/addon_lut.so` 的 DWARF/反汇编与仓库实机记录；
没有固件库（`viewUnified2.so`、`libmpr.so`、`libBizFw.so`）字节，也没有本轮实机注入。

> **2026-12-19 更新**：本文关于“旧恢复值未证”的判断后来得到 `A7R3A-customized`
> 的实机槽校验/日志补充；V1.81 已纠正 FeaCore vptr 与 6 个 ObjSystemSound 值，
> 并保留本文的全部生命周期/ABI 风险。修正值见 [PORT-V1.81.md](PORT-V1.81.md)。
> 值修正不等于 pb_focus/shutter_sfx 已安全，默认仍禁用。

## 结论速览

| 功能 | 静态已修复 | 仍不能宣布安全的原因 |
|---|---|---|
| `pb_focus` | `GetDispType` 外来 GOT 彻底不碰；EXIF 指针先 `pm_readable`；安装前校验 FeaCore vtable[7]、PlayStillSingle GOT、core 对象可读可写；pb_wave 改独立 opt-in | 历史 VSPB/FEA 钩子 ABI 仍缺实际固件反汇编；旧崩溃记录的构建/是否已删 GetDispType 无法确认 |
| `shutter_sfx` | DMM close/free 按 mangled 名补齐缺的 `uint16_t` 尾巴；`pthread_create` 失败/未启动会回滚并报错 | worker 启停握手/卸载等待仍不完整；PHY/DMM alloc/dtor/ADF 等 ABI 仍无固件字节验证 |
| `pb_wave` | 默认关闭，且必须显式 `/tmp_bt/addon_pbwave` + pb_focus 已安装 | R3 物理地址（回放环 `0x3A800000`、VPH `0xF3441000`）在 A7R3A 未证实 |

**默认无 gate 配置不安装 `pb_focus`/`shutter_sfx`/`pb_wave`。** 没有新实机证据前不要改回去。

## pb_focus 复核要点

- `VU2_GET_DISP_TYPE_GOT = 0x008CCB1C` 在 A7R3A 是 `WrapperSettingUtil` 的析构 GOT；
  `port_patches.py` 现在把 `disp_type_slot` 初始化为 NULL，删掉其 writable 检查、
  `*disp_type_slot` 保存，以及对应恢复；`g_real_get_disp_type = NULL`。
  新 `.so` 的机器码中已不含该 GOT 立即数引用。`pb_get_disp_type_hook` 目前不安装，
  且新增 `if (!g_real_get_disp_type) return 0;` 保护。
- 历史 VSPB 七个 REAL 相对 R3 是整组 `+0x70`；旧 dist 有这些值并会在安装前做
  `*slot == base+REAL` fail-closed。旧记录中的“VSPB 必崩”不能静态归因于 wrong REAL。
  但旧 `DEVICE-SESSION-RESULTS` 的二分也没有明确是否已彻底去掉 GetDispType，
  与 `FEATURE-MATRIX` 冲突；**删掉毒 GOT 后 VSPB 是否还崩，需要一次干净实机测试。**
- 新增安装前检查：
  - `core_inst` 非空且 `a7r3_pm_readable(core_inst,4)`；
  - `core_vptr_slot` 可写后才写；
  - `orig_vt[2 + FEACORE_VT_SLOT_SENDCB] == mpr_base + MPR_FEACORE_SENDCB_REAL`，
    否则 `SDK_PB_SENDCB_MISMATCH` 并返回 `-3`；
  - `*play_slot == mpr_base + MPR_PLAY_SINGLE_REAL`，否则
    `SDK_PB_PLAY_MISMATCH` 并返回 `-5`（直接 fail-closed）。
  - 若实际机器上 GOT 尚未 lazy resolve（指向 libObj PLT），严格检查会拒绝安装；
    这是有意 fail-closed，不能绕过校验继续写。
- `feacore_send_cb_hook` 解析 `exif_va/exif_sz` 前新增 `a7r3_pm_readable(exif_va, exif_sz)`。
  旧 ABI 的 `w[8..10]` 含义若在 A7R3A 不同，之前会直接解引用随机指针；现在至少不会
  读崩，但写回 `w[8..10]` 的语义仍需实机/固件 ABI 证据。
- `pb_wave` 的组封面通知依赖已删除的 GetDispType 钩子，`g_pb_group_type` 实际恒为 0；
  `pb_wave_note_group_type` 不会被调用 → 组封面隐藏保护实际失效。这是功能退化，
  不是崩溃。另外 pb_wave 仍硬编码 R3 物理地址，未证实前不要启用。
- `pb_focus` 的 VSPB 7 个槽函数签名（open/close/exit/dtors/ev/act）、FeaCore callback
  结构布局、PlayStillSingle 的 `exif_buf` 参数位置/对象布局，仍需要
  `viewUnified2.so`/`libmpr.so` 的实际 prologue/调用点或实机日志验证；地址相等只证明
  槽里装了那个地址，不证明参数语义。

## shutter_sfx 复核要点

- **旧常量假设已被推翻**：旧 `dist/addon_lut.so` 已经包含 `SDK_SFX_S1..S4`；
  旧反汇编显示 PM 三槽有精确值比较，不匹配就跳过（fail-closed），不是盲写。
  `LIBOBJ_RECCNT_PARSE_REAL` 旧 dist 也是 `0x008641F5`（并非 R3 `0x008640FD`）。
  因此“SYSSND 还是旧 R3 值且没校验导致崩”不是当前证据支持的根因；历史崩溃需要当时
  `.so` 的 hash/反汇编才能定位。
- **确定的 ABI 缺参**：`libBizFw.so` mangled 符号
  - `DmmCh::close` = `_ZN17OBJAVBBCBASECLASS5DmmCh5closeEP19dmm_comp_close_unitt`
    → `(this, out_close, uint16, uint16)`；原 typedef 少最后 `uint16`。
  - `DmmCh::free` = `...4freeEP18dmm_comp_free_unittt`
    → `(this, out_free, uint16, uint16, uint16)`；原 typedef 少最后 `uint16`。
  已补 `dmm_close_fn(..., uint16_t opt)`、`dmm_free_fn(..., uint16_t opt1, uint16_t opt2)`，
  调用分别补 `0u`、`0u,0u`。两个尾参的语义未知，只取最保守零值；**还需拍摄 SD 音效
  加载/切换/卸载路径实机验证**。
- 安装器 `pthread_create` 原先为空或返回非零都忽略，并继续打印
  `SDK_SFX_INSTALL_OK`。已改为缺失/失败/线程 500ms 内未置 `running` 时调用
  `a7r3_shutter_sfx_uninstall()` 并返回 `-1`；新增日志 `SDK_SFX_NO_PTHREAD`、
  `SDK_SFX_PTHREAD_ERR=`、`SDK_SFX_THREAD_NOT_STARTED`。
- 仍未修完（保持默认 opt-in 的原因）：
  - worker 一进入先做快照，之后才把 `g_sfx_thread_running=1`，再校准/构造 ADF/扫卡；
    install 只等 `running`，不代表初始化完成；早来的触发/同步扫描仍可能丢。
  - uninstall 先恢复钩子，再最多等 200×2ms；running 仍为 0（线程尚未调度）就立即
    认为已停；超时也无条件清 installed/槽指针。旧 worker 可能在新注入后继续操作 ADF/DMM。
  - `pthread_create` 成功不等于 worker 可工作；目前没有 `pthread_join`/退出确认；
    `retire_modules()` 也不等 uninstall 的失败状态，收到 quit_done 后仍可重注入。
  - GOT 的 `objmsg_getid/getprm/backup_read` 只检查槽可读，不校验读出的目标是否
    非零/非 PLT0/可执行；`g_obj_base/g_biz_base/g_fsys_base` 只检查模块基址。
  - PHY ctor/getlog/dtor、DMM allocNew/dtor、ADF SysSetTable 的参数/返回与对象缓冲区
    大小（0x40/0x30/dmm_alc 布局）仍沿用 R3 声明；旧 `.so` 不能反向证明正确。
  - `g_dmm_open` 失败时已分配 handle 未释放（仅 dtor，资源泄漏）；`backup_read`
    返回值被忽略；部分返回码未记录。
- `pb_focus`/`shutter_sfx` 的显式 opt-in：先读一次只读 preflight/GOT 日志，再决定是否
  上机；**别用 `-Gates` 全量七个同时打开**。建议未来新增专用
  `/tmp_bt/addon_sfx_verify` 门和只读验收模式，而不是任何含 i5 的 mask 都进。
- 相关新增文件是 `tools/port_patches.py` 里的补丁（vendor 保持原样），不是直接修改
  vendor 源码；任何重新构建都会重现。
