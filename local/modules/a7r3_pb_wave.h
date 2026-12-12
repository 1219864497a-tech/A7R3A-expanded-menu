#ifndef A7R3_PB_WAVE_H
#define A7R3_PB_WAVE_H

/* 回放二维波形图（实验性）：在相册「信息页」（DISP 循环里显示参数/日期那一页）上方空白处叠加 256x128 的
 * 二维波形（横轴=画面列，纵轴=亮度），翻页后自动刷新。开关与颜色由设置菜单控制（关/绿/白）。
 *
 * 数据源：回放平面 UYVY 1920x1080，Y 为奇数字节；VPH 块 +0x500/+0x520 给出当前显示的缓冲（双缓冲：
 * 0x3a800000 与 0x3ac00000，描述符 base 低 12 位随画幅变，数据从页对齐的缓冲起点开始）。只读映射 /dev/mem。
 * 纯 RAM：不写 Flash；只写 OSD 缓冲（与 toast / 对焦框同一路径）。
 * 依赖：a7r3_fb_open()+a7r3_fb_install_ioctl_hook()、a7r3_pb_focus_install()
 *       （用 a7r3_pb_focus_in_playback() 判断单张回放且无菜单/放大），并在布局钩子里调用 note_layout。 */

#define A7R3_PB_WAVE_OFF    0
#define A7R3_PB_WAVE_GREEN  1
#define A7R3_PB_WAVE_WHITE  2
#define A7R3_PB_WAVE_MODE_COUNT 3

int  a7r3_pb_wave_install(void);     /* 映射 /dev/mem（只读）并挂按键过滤器 */
void a7r3_pb_wave_remove(void);
void a7r3_pb_wave_tick(void);        /* 工作线程每 ~100ms 调一次 */

/* 0=关闭（DISP 循环保持原生三档），1=绿色，2=白色 */
void a7r3_pb_wave_set_mode(int mode);
int  a7r3_pb_wave_get_mode(void);

/* 在 UserGetLayoutMode(self, dev) 钩子里转发（只用 dev==2，回放）。 */
void a7r3_pb_wave_note_layout(void *self, int dev, int mode);

/* 在 GetDispType 钩子里转发（t==2 为连拍组封面，此时撤掉波形且不再显示）。 */
void a7r3_pb_wave_note_group_type(int t);

#endif
