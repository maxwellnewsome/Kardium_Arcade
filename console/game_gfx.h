// console/game_gfx.h
// Clipped drawing primitives for the 320x240, 1-byte-per-pixel framebuffer.
// Every function clips to the screen, so coordinates may be negative or off-screen.

#pragma once
#include <stdbool.h>
#include <stdint.h>

// Sprite color lookup: lut[ch] is the color for sprite character ch, or -1 for transparent.
typedef int16_t sprite_lut_t[128];

void gfx_begin(uint8_t *fb);                 // set the buffer the calls below draw into
void gfx_clear(uint8_t color);
void gfx_rows(int y0, int y1, uint8_t color);  // fill full-width rows [y0, y1)
void gfx_pixel(int x, int y, uint8_t color);
void gfx_rect(int x, int y, int w, int h, uint8_t color);
void gfx_frame(int x, int y, int w, int h, int thickness, uint8_t color);  // hollow rectangle
void gfx_circle(int cx, int cy, int r, uint8_t color);                     // filled

// Sprite: h strings of w characters each, mapped through lut. flip mirrors horizontally.
void gfx_sprite(int x, int y, const char *const *rows, int w, int h,
                const sprite_lut_t lut, bool flip, int scale);

// Text: 5x7 font on a 6x8 cell, times scale. Lowercase draws as uppercase.
int  gfx_text_width(const char *s, int scale);
void gfx_text(int x, int y, const char *s, uint8_t color, int scale);
void gfx_text_centered(int cx, int y, const char *s, uint8_t color, int scale);
void gfx_text_shadow(int x, int y, const char *s, uint8_t color, uint8_t shadow, int scale);
void gfx_text_centered_shadow(int cx, int y, const char *s, uint8_t color, uint8_t shadow, int scale);
