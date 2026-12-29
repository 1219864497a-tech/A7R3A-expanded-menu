#ifndef A7R3_PB_WAVE_H
#define A7R3_PB_WAVE_H

/* 回放专业示波器套件（实验性）：在相册独立 DISP 示波器页叠加 256x128 的示波器/伪色画面，
 * 翻页后自动刷新；单击小窗切换模式，双击横向顶满 640x320（伪色为 640x480 全屏 1:1 贴合）。
 * 模式由设置菜单控制：关 / 亮度波形 / RGB分量图 / 波形+矢量图 / 伪色曝光图。
 *
 * 数据源：回放平面 UYVY 1920x1080，Y 为奇数字节、U/V 为偶数字节；VPH 块 +0x500/+0x520 给出当前显示的缓冲（双缓冲：
 * 0x3a800000 与 0x3ac00000，描述符 base 低 12 位随画幅变，数据从页对齐的缓冲起点开始）。只读映射 /dev/mem。
 * 纯 RAM：不写 Flash；只写 OSD 缓冲（与 toast / 对焦框同一路径）。
 * 依赖：a7r3_fb_open()+a7r3_fb_install_ioctl_hook()、a7r3_pb_focus_install()
 *       （用 a7r3_pb_focus_in_playback() 判断单张回放且无菜单/放大），并在布局钩子里调用 note_layout。 */

#define A7R3_PB_WAVE_OFF         0
#define A7R3_PB_WAVE_LUMA        1
#define A7R3_PB_WAVE_PARADE      2
#define A7R3_PB_WAVE_WAVE_VEC    3
#define A7R3_PB_WAVE_FALSE_COLOR 4
#define A7R3_PB_WAVE_MODE_COUNT  5

int  a7r3_pb_wave_install(void);     /* 映射 /dev/mem（只读）并挂按键过滤器 */
int  a7r3_pb_wave_is_ready(void);
void a7r3_pb_wave_remove(void);
void a7r3_pb_wave_tick(void);        /* 工作线程每 ~100ms 调一次 */

/* 0=关闭，1=亮度波形(白)，2=RGB分量图，3=波形+矢量图，4=伪色曝光图 */
void a7r3_pb_wave_set_mode(int mode);
int  a7r3_pb_wave_get_mode(void);
int  a7r3_pb_wave_is_enlarged(void);

/* 在 UserGetLayoutMode(self, dev) 钩子里转发（只用 dev==2，回放）。 */
void a7r3_pb_wave_note_layout(void *self, int dev, int mode);

/* 在 GetDispType 钩子里转发（t==2 为连拍组封面，此时撤掉波形且不再显示）。 */
void a7r3_pb_wave_note_group_type(int t);

#endif
