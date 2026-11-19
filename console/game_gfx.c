// console/game_gfx.c
// Clipped drawing primitives and the 5x7 font.

#include <string.h>
#include "display.h"
#include "game_gfx.h"

#define W DISPLAY_WIDTH
#define H DISPLAY_HEIGHT

static uint8_t *fb_ptr;

// 5x7 font, ASCII 0x20..0x5A. One byte per column, bit 0 = top row.
static const uint8_t font5x7[][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // !
    {0x00,0x07,0x00,0x07,0x00}, // "
    {0x14,0x7F,0x14,0x7F,0x14}, // #
    {0x24,0x2A,0x7F,0x2A,0x12}, // $
    {0x23,0x13,0x08,0x64,0x62}, // %
    {0x36,0x49,0x56,0x20,0x50}, // &
    {0x00,0x05,0x03,0x00,0x00}, // '
    {0x00,0x1C,0x22,0x41,0x00}, // (
    {0x00,0x41,0x22,0x1C,0x00}, // )
    {0x2A,0x1C,0x7F,0x1C,0x2A}, // *
    {0x08,0x08,0x3E,0x08,0x08}, // +
    {0x00,0x50,0x30,0x00,0x00}, // ,
    {0x08,0x08,0x08,0x08,0x08}, // -
    {0x00,0x60,0x60,0x00,0x00}, // .
    {0x20,0x10,0x08,0x04,0x02}, // /
    {0x3E,0x51,0x49,0x45,0x3E}, // 0
    {0x00,0x42,0x7F,0x40,0x00}, // 1
    {0x42,0x61,0x51,0x49,0x46}, // 2
    {0x21,0x41,0x45,0x4B,0x31}, // 3
    {0x18,0x14,0x12,0x7F,0x10}, // 4
    {0x27,0x45,0x45,0x45,0x39}, // 5
    {0x3C,0x4A,0x49,0x49,0x30}, // 6
    {0x01,0x71,0x09,0x05,0x03}, // 7
    {0x36,0x49,0x49,0x49,0x36}, // 8
    {0x06,0x49,0x49,0x29,0x1E}, // 9
    {0x00,0x36,0x36,0x00,0x00}, // :
    {0x00,0x56,0x36,0x00,0x00}, // ;
    {0x08,0x14,0x22,0x41,0x00}, // <
    {0x14,0x14,0x14,0x14,0x14}, // =
    {0x00,0x41,0x22,0x14,0x08}, // >
    {0x02,0x01,0x51,0x09,0x06}, // ?
    {0x3E,0x41,0x5D,0x59,0x4E}, // @
    {0x7E,0x11,0x11,0x11,0x7E}, // A
    {0x7F,0x49,0x49,0x49,0x36}, // B
    {0x3E,0x41,0x41,0x41,0x22}, // C
    {0x7F,0x41,0x41,0x22,0x1C}, // D
    {0x7F,0x49,0x49,0x49,0x41}, // E
    {0x7F,0x09,0x09,0x09,0x01}, // F
    {0x3E,0x41,0x49,0x49,0x7A}, // G
    {0x7F,0x08,0x08,0x08,0x7F}, // H
    {0x00,0x41,0x7F,0x41,0x00}, // I
    {0x20,0x40,0x41,0x3F,0x01}, // J
    {0x7F,0x08,0x14,0x22,0x41}, // K
    {0x7F,0x40,0x40,0x40,0x40}, // L
    {0x7F,0x02,0x0C,0x02,0x7F}, // M
    {0x7F,0x04,0x08,0x10,0x7F}, // N
    {0x3E,0x41,0x41,0x41,0x3E}, // O
    {0x7F,0x09,0x09,0x09,0x06}, // P
    {0x3E,0x41,0x51,0x21,0x5E}, // Q
    {0x7F,0x09,0x19,0x29,0x46}, // R
    {0x46,0x49,0x49,0x49,0x31}, // S
    {0x01,0x01,0x7F,0x01,0x01}, // T
    {0x3F,0x40,0x40,0x40,0x3F}, // U
    {0x1F,0x20,0x40,0x20,0x1F}, // V
    {0x3F,0x40,0x38,0x40,0x3F}, // W
    {0x63,0x14,0x08,0x14,0x63}, // X
    {0x07,0x08,0x70,0x08,0x07}, // Y
    {0x61,0x51,0x49,0x45,0x43}, // Z
};
#define FONT_FIRST ' '
#define FONT_LAST  'Z'

void gfx_begin(uint8_t *fb)
{
    fb_ptr = fb;
}

uint8_t *gfx_set_target(uint8_t *buf)
{
    uint8_t *prev = fb_ptr;
    fb_ptr = buf;
    return prev;
}

void gfx_clear(uint8_t color)
{
    memset(fb_ptr, color, W * H);
}

void gfx_pixel(int x, int y, uint8_t color)
{
    if ((unsigned)x < W && (unsigned)y < H) fb_ptr[y * W + x] = color;
}

void gfx_rect(int x, int y, int w, int h, uint8_t color)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > W ? W : x + w;
    int y1 = y + h > H ? H : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    for (int yy = y0; yy < y1; yy++) {
        memset(&fb_ptr[yy * W + x0], color, (size_t)(x1 - x0));
    }
}

void gfx_frame(int x, int y, int w, int h, int t, uint8_t color)
{
    gfx_rect(x, y, w, t, color);
    gfx_rect(x, y + h - t, w, t, color);
    gfx_rect(x, y + t, t, h - 2 * t, color);
    gfx_rect(x + w - t, y + t, t, h - 2 * t, color);
}

void gfx_image(const uint8_t *src, const uint8_t *lut)
{
    if (!lut) {
        memcpy(fb_ptr, src, W * H);
        return;
    }
    for (int i = 0; i < W * H; i++) fb_ptr[i] = lut[src[i]];
}

// Sprite drawing, shared by gfx_blit and gfx_blit_solid. Same result as drawing every
// sprite pixel as a scale x scale gfx_rect, but clips each block once and writes the
// bytes directly (no function call per pixel), which is several times faster.
// solid >= 0: every opaque pixel becomes that color (outlines, flashes); -1: use the sprite's colors.
static void blit(int x, int y, const sprite_t *s, bool flip, int scale, const uint8_t *lut, int solid)
{
    const int w = s->w, h = s->h;
    if (x >= W || y >= H || x + w * scale <= 0 || y + h * scale <= 0) return;
    for (int r = 0; r < h; r++) {
        int y0 = y + r * scale, y1 = y0 + scale;      // screen rows for this sprite row
        if (y1 <= 0) continue;
        if (y0 >= H) break;
        if (y0 < 0) y0 = 0;
        if (y1 > H) y1 = H;
        const uint8_t *row = &s->px[r * w];
        for (int k = 0; k < w; k++) {                 // k = screen column, left to right
            uint8_t color = row[flip ? (w - 1 - k) : k];
            if (color == SPR_TRANSPARENT) continue;
            if (solid >= 0)  color = (uint8_t)solid;
            else if (lut)    color = lut[color];
            int x0 = x + k * scale, x1 = x0 + scale;  // screen columns for this pixel
            if (x1 <= 0) continue;
            if (x0 >= W) break;
            if (x0 < 0) x0 = 0;
            if (x1 > W) x1 = W;
            for (int yy = y0; yy < y1; yy++) {
                uint8_t *p = &fb_ptr[yy * W];
                for (int xx = x0; xx < x1; xx++) p[xx] = color;
            }
        }
    }
}

void gfx_blit(int x, int y, const sprite_t *s, bool flip, int scale, const uint8_t *lut)
{
    blit(x, y, s, flip, scale, lut, -1);
}

void gfx_blit_solid(int x, int y, const sprite_t *s, bool flip, int scale, uint8_t color)
{
    blit(x, y, s, flip, scale, NULL, color);
}

int gfx_text_width(const char *s, int scale)
{
    int n = (int)strlen(s);
    return n ? (n * 6 - 1) * scale : 0;
}

void gfx_text(int x, int y, const char *s, uint8_t color, int scale)
{
    for (; *s; s++, x += 6 * scale) {
        char ch = *s;
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        if (ch < FONT_FIRST || ch > FONT_LAST) continue;
        const uint8_t *glyph = font5x7[ch - FONT_FIRST];
        for (int c = 0; c < 5; c++) {
            uint8_t bits = glyph[c];
            for (int r = 0; r < 7; r++) {
                if (!(bits & (1u << r))) continue;
                if (scale == 1) gfx_pixel(x + c, y + r, color);
                else            gfx_rect(x + c * scale, y + r * scale, scale, scale, color);
            }
        }
    }
}

void gfx_text_centered(int cx, int y, const char *s, uint8_t color, int scale)
{
    gfx_text(cx - gfx_text_width(s, scale) / 2, y, s, color, scale);
}

void gfx_text_shadow(int x, int y, const char *s, uint8_t color, uint8_t shadow, int scale)
{
    gfx_text(x + scale, y + scale, s, shadow, scale);
    gfx_text(x, y, s, color, scale);
}

void gfx_text_centered_shadow(int cx, int y, const char *s, uint8_t color, uint8_t shadow, int scale)
{
    gfx_text_shadow(cx - gfx_text_width(s, scale) / 2, y, s, color, shadow, scale);
}
