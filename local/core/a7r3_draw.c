#include "a7r3_draw.h"
#include "a7r3_fb.h"

void a7r3_draw_clear(uint16_t *canvas, uint16_t color)
{
    unsigned i;
    if (!canvas)
        return;
    for (i = 0; i < A7R3_FB_PIXELS; i++)
        canvas[i] = color;
}

static void clip_rect_bounds(int cw, int ch, int *x, int *y, int *w, int *h)
{
    int x0 = *x, y0 = *y;
    int x1 = x0 + *w, y1 = y0 + *h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > cw) x1 = cw;
    if (y1 > ch) y1 = ch;
    *x = x0;
    *y = y0;
    *w = (x1 > x0) ? (x1 - x0) : 0;
    *h = (y1 > y0) ? (y1 - y0) : 0;
}

void a7r3_draw_fill_rect_s(uint16_t *buf, int stride, int cw, int ch,
                           int x, int y, int w, int h, uint16_t color)
{
    int px, py;
    if (!buf || stride <= 0 || cw <= 0 || ch <= 0)
        return;
    clip_rect_bounds(cw, ch, &x, &y, &w, &h);
    for (py = y; py < y + h; py++) {
        uint16_t *row = buf + (unsigned)py * (unsigned)stride + (unsigned)x;
        for (px = 0; px < w; px++)
            row[px] = color;
    }
}

void a7r3_draw_fill_rect(uint16_t *canvas, int x, int y, int w, int h, uint16_t color)
{
    a7r3_draw_fill_rect_s(canvas, (int)A7R3_FB_W, (int)A7R3_FB_W, (int)A7R3_FB_H,
                          x, y, w, h, color);
}

void a7r3_draw_stroke_rect_s(uint16_t *buf, int stride, int cw, int ch,
                             int x, int y, int w, int h, int thickness, uint16_t color)
{
    if (!buf || w <= 0 || h <= 0 || thickness <= 0)
        return;
    a7r3_draw_fill_rect_s(buf, stride, cw, ch, x, y, w, thickness, color);
    a7r3_draw_fill_rect_s(buf, stride, cw, ch, x, y + h - thickness, w, thickness, color);
    a7r3_draw_fill_rect_s(buf, stride, cw, ch, x, y, thickness, h, color);
    a7r3_draw_fill_rect_s(buf, stride, cw, ch, x + w - thickness, y, thickness, h, color);
}

void a7r3_draw_stroke_rect(uint16_t *canvas, int x, int y, int w, int h, int thickness, uint16_t color)
{
    a7r3_draw_stroke_rect_s(canvas, (int)A7R3_FB_W, (int)A7R3_FB_W, (int)A7R3_FB_H,
                            x, y, w, h, thickness, color);
}

void a7r3_draw_dim_rect(uint16_t *canvas, int x, int y, int w, int h)
{
    int px, py;
    if (!canvas)
        return;
    clip_rect_bounds((int)A7R3_FB_W, (int)A7R3_FB_H, &x, &y, &w, &h);
    for (py = y; py < y + h; py++) {
        uint16_t *row = canvas + (unsigned)py * A7R3_FB_W + (unsigned)x;
        for (px = 0; px < w; px++)
            row[px] = (uint16_t)(((row[px] >> 1) & 0x7777u) | 0x000fu);
    }
}

void a7r3_draw_blit_sprite(uint16_t *canvas, int dx, int dy, int w, int h, const uint16_t *rgba4444)
{
    int x, y;
    if (!canvas || !rgba4444 || w <= 0 || h <= 0)
        return;
    for (y = 0; y < h; y++) {
        int cy = dy + y;
        if (cy < 0 || cy >= (int)A7R3_FB_H)
            continue;
        for (x = 0; x < w; x++) {
            int cx = dx + x;
            uint16_t sp;
            unsigned a;
            if (cx < 0 || cx >= (int)A7R3_FB_W)
                continue;
            sp = rgba4444[y * w + x];
            a = sp & 0xfu;
            if (a == 0u)
                continue;
            if (a == 0xfu) {
                canvas[(unsigned)cy * A7R3_FB_W + (unsigned)cx] = sp;
            } else {
                uint16_t bg = canvas[(unsigned)cy * A7R3_FB_W + (unsigned)cx];
                unsigned inv = 15u - a;
                unsigned r = (((sp >> 12) & 0xfu) * a + ((bg >> 12) & 0xfu) * inv + 7u) / 15u;
                unsigned g = (((sp >> 8) & 0xfu) * a + ((bg >> 8) & 0xfu) * inv + 7u) / 15u;
                unsigned b = (((sp >> 4) & 0xfu) * a + ((bg >> 4) & 0xfu) * inv + 7u) / 15u;
                canvas[(unsigned)cy * A7R3_FB_W + (unsigned)cx] = A7R3_RGBA4444(r, g, b, 0xfu);
            }
        }
    }
}

void a7r3_draw_alpha4_s(uint16_t *buf, int stride, int cw, int ch,
                        int dx, int dy, int w, int h, const uint8_t *alpha4, uint16_t fg)
{
    unsigned fr = (fg >> 12) & 0xfu;
    unsigned fg_c = (fg >> 8) & 0xfu;
    unsigned fb = (fg >> 4) & 0xfu;
    int x, y;

    if (!buf || !alpha4 || stride <= 0 || cw <= 0 || ch <= 0 || w <= 0 || h <= 0)
        return;
    for (y = 0; y < h; y++) {
        int cy = dy + y;
        if (cy < 0 || cy >= ch)
            continue;
        for (x = 0; x < w; x++) {
            int cx = dx + x;
            unsigned a;
            if (cx < 0 || cx >= cw)
                continue;
            a = alpha4[y * w + x] & 0xfu;
            if (a == 0u)
                continue;
            if (a == 0xfu) {
                buf[(unsigned)cy * (unsigned)stride + (unsigned)cx] = fg | 0x000fu;
            } else {
                uint16_t bg = buf[(unsigned)cy * (unsigned)stride + (unsigned)cx];
                unsigned inv = 15u - a;
                unsigned r = (fr * a + ((bg >> 12) & 0xfu) * inv + 7u) / 15u;
                unsigned g = (fg_c * a + ((bg >> 8) & 0xfu) * inv + 7u) / 15u;
                unsigned b = (fb * a + ((bg >> 4) & 0xfu) * inv + 7u) / 15u;
                buf[(unsigned)cy * (unsigned)stride + (unsigned)cx] = A7R3_RGBA4444(r, g, b, 0xfu);
            }
        }
    }
}

void a7r3_draw_alpha4(uint16_t *canvas, int dx, int dy, int w, int h,
                      const uint8_t *alpha4, uint16_t fg)
{
    a7r3_draw_alpha4_s(canvas, (int)A7R3_FB_W, (int)A7R3_FB_W, (int)A7R3_FB_H,
                       dx, dy, w, h, alpha4, fg);
}

/* Compact 5x7 column-major ASCII font for printable chars 0x20..0x7E */
static const uint8_t g_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x00,0x00,0x5f,0x00,0x00}, /* '!' */
    {0x00,0x07,0x00,0x07,0x00}, /* '"' */
    {0x14,0x7f,0x14,0x7f,0x14}, /* '#' */
    {0x24,0x2a,0x7f,0x2a,0x12}, /* '$' */
    {0x23,0x13,0x08,0x64,0x62}, /* '%' */
    {0x36,0x49,0x55,0x22,0x50}, /* '&' */
    {0x00,0x05,0x03,0x00,0x00}, /* ''' */
    {0x00,0x1c,0x22,0x41,0x00}, /* '(' */
    {0x00,0x41,0x22,0x1c,0x00}, /* ')' */
    {0x14,0x08,0x3e,0x08,0x14}, /* '*' */
    {0x08,0x08,0x3e,0x08,0x08}, /* '+' */
    {0x00,0x50,0x30,0x00,0x00}, /* ',' */
    {0x08,0x08,0x08,0x08,0x08}, /* '-' */
    {0x00,0x60,0x60,0x00,0x00}, /* '.' */
    {0x20,0x10,0x08,0x04,0x02}, /* '/' */
    {0x3e,0x51,0x49,0x45,0x3e}, /* '0' */
    {0x00,0x42,0x7f,0x40,0x00}, /* '1' */
    {0x42,0x61,0x51,0x49,0x46}, /* '2' */
    {0x21,0x41,0x45,0x4b,0x31}, /* '3' */
    {0x18,0x14,0x12,0x7f,0x10}, /* '4' */
    {0x27,0x45,0x45,0x45,0x39}, /* '5' */
    {0x3c,0x4a,0x49,0x49,0x30}, /* '6' */
    {0x01,0x71,0x09,0x05,0x03}, /* '7' */
    {0x36,0x49,0x49,0x49,0x36}, /* '8' */
    {0x06,0x49,0x49,0x29,0x1e}, /* '9' */
    {0x00,0x36,0x36,0x00,0x00}, /* ':' */
    {0x00,0x56,0x36,0x00,0x00}, /* ';' */
    {0x08,0x14,0x22,0x41,0x00}, /* '<' */
    {0x14,0x14,0x14,0x14,0x14}, /* '=' */
    {0x00,0x41,0x22,0x14,0x08}, /* '>' */
    {0x02,0x01,0x51,0x09,0x06}, /* '?' */
    {0x32,0x49,0x79,0x41,0x3e}, /* '@' */
    {0x7e,0x11,0x11,0x11,0x7e}, /* 'A' */
    {0x7f,0x49,0x49,0x49,0x36}, /* 'B' */
    {0x3e,0x41,0x41,0x41,0x22}, /* 'C' */
    {0x7f,0x41,0x41,0x22,0x1c}, /* 'D' */
    {0x7f,0x49,0x49,0x49,0x41}, /* 'E' */
    {0x7f,0x09,0x09,0x09,0x01}, /* 'F' */
    {0x3e,0x41,0x49,0x49,0x7a}, /* 'G' */
    {0x7f,0x08,0x08,0x08,0x7f}, /* 'H' */
    {0x00,0x41,0x7f,0x41,0x00}, /* 'I' */
    {0x20,0x40,0x41,0x3f,0x01}, /* 'J' */
    {0x7f,0x08,0x14,0x22,0x41}, /* 'K' */
    {0x7f,0x40,0x40,0x40,0x40}, /* 'L' */
    {0x7f,0x02,0x0c,0x02,0x7f}, /* 'M' */
    {0x7f,0x04,0x08,0x10,0x7f}, /* 'N' */
    {0x3e,0x41,0x41,0x41,0x3e}, /* 'O' */
    {0x7f,0x09,0x09,0x09,0x06}, /* 'P' */
    {0x3e,0x41,0x51,0x21,0x5e}, /* 'Q' */
    {0x7f,0x09,0x19,0x29,0x46}, /* 'R' */
    {0x46,0x49,0x49,0x49,0x31}, /* 'S' */
    {0x01,0x01,0x7f,0x01,0x01}, /* 'T' */
    {0x3f,0x40,0x40,0x40,0x3f}, /* 'U' */
    {0x1f,0x20,0x40,0x20,0x1f}, /* 'V' */
    {0x3f,0x40,0x38,0x40,0x3f}, /* 'W' */
    {0x63,0x14,0x08,0x14,0x63}, /* 'X' */
    {0x07,0x08,0x70,0x08,0x07}, /* 'Y' */
    {0x61,0x51,0x49,0x45,0x43}, /* 'Z' */
    {0x00,0x7f,0x41,0x41,0x00}, /* '[' */
    {0x02,0x04,0x08,0x10,0x20}, /* '\' */
    {0x00,0x41,0x41,0x7f,0x00}, /* ']' */
    {0x04,0x02,0x01,0x02,0x04}, /* '^' */
    {0x40,0x40,0x40,0x40,0x40}, /* '_' */
    {0x00,0x01,0x02,0x04,0x00}, /* '`' */
    {0x20,0x54,0x54,0x54,0x78}, /* 'a' */
    {0x7f,0x48,0x44,0x44,0x38}, /* 'b' */
    {0x38,0x44,0x44,0x44,0x20}, /* 'c' */
    {0x38,0x44,0x44,0x48,0x7f}, /* 'd' */
    {0x38,0x54,0x54,0x54,0x18}, /* 'e' */
    {0x08,0x7e,0x09,0x01,0x02}, /* 'f' */
    {0x0c,0x52,0x52,0x52,0x3e}, /* 'g' */
    {0x7f,0x08,0x04,0x04,0x78}, /* 'h' */
    {0x00,0x44,0x7d,0x40,0x00}, /* 'i' */
    {0x20,0x40,0x44,0x3d,0x00}, /* 'j' */
    {0x7f,0x10,0x28,0x44,0x00}, /* 'k' */
    {0x00,0x41,0x7f,0x40,0x00}, /* 'l' */
    {0x7c,0x04,0x18,0x04,0x78}, /* 'm' */
    {0x7c,0x08,0x04,0x04,0x78}, /* 'n' */
    {0x38,0x44,0x44,0x44,0x38}, /* 'o' */
    {0x7c,0x14,0x14,0x14,0x08}, /* 'p' */
    {0x08,0x14,0x14,0x18,0x7c}, /* 'q' */
    {0x7c,0x08,0x04,0x04,0x08}, /* 'r' */
    {0x48,0x54,0x54,0x54,0x20}, /* 's' */
    {0x04,0x3f,0x44,0x40,0x20}, /* 't' */
    {0x3c,0x40,0x40,0x20,0x7c}, /* 'u' */
    {0x1c,0x20,0x40,0x20,0x1c}, /* 'v' */
    {0x3c,0x40,0x30,0x40,0x3c}, /* 'w' */
    {0x44,0x28,0x10,0x28,0x44}, /* 'x' */
    {0x0c,0x50,0x50,0x50,0x3c}, /* 'y' */
    {0x44,0x64,0x54,0x4c,0x44}, /* 'z' */
    {0x00,0x08,0x36,0x41,0x00}, /* '{' */
    {0x00,0x00,0x7f,0x00,0x00}, /* '|' */
    {0x00,0x41,0x36,0x08,0x00}, /* '}' */
    {0x10,0x08,0x08,0x10,0x08}, /* '~' */
};

void a7r3_draw_text_ascii_s(uint16_t *buf, int stride, int cw, int ch,
                            int x, int y, const char *s, uint16_t color, int scale)
{
    int cx = x;
    int col, row;
    if (!buf || !s || stride <= 0 || cw <= 0 || ch <= 0)
        return;
    if (scale < 1)
        scale = 1;
    while (*s) {
        unsigned ch_c = (unsigned char)*s++;
        if (ch_c < 0x20u || ch_c > 0x7eu)
            ch_c = '?';
        const uint8_t *g = g_font5x7[ch_c - 0x20u];
        for (col = 0; col < 5; col++) {
            uint8_t bits = g[col];
            for (row = 0; row < 7; row++) {
                if (bits & (1u << row))
                    a7r3_draw_fill_rect_s(buf, stride, cw, ch,
                                          cx + col * scale, y + row * scale,
                                          scale, scale, color);
            }
        }
        cx += 6 * scale;
    }
}

void a7r3_draw_text_ascii(uint16_t *canvas, int x, int y, const char *s,
                          uint16_t color, int scale)
{
    a7r3_draw_text_ascii_s(canvas, (int)A7R3_FB_W, (int)A7R3_FB_W, (int)A7R3_FB_H,
                           x, y, s, color, scale);
}
