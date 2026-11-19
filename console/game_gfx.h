// console/game_gfx.h
// Clipped drawing primitives for the 320x240, 1-byte-per-pixel framebuffer.
// Every function clips to the screen, so coordinates may be negative or off-screen.

#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "game_assets.h"

void gfx_begin(uint8_t *fb);                 // set the buffer the calls below draw into
uint8_t *gfx_set_target(uint8_t *buf);      // draw into buf instead; returns the previous target
void gfx_clear(uint8_t color);
void gfx_pixel(int x, int y, uint8_t color);
void gfx_rect(int x, int y, int w, int h, uint8_t color);
void gfx_frame(int x, int y, int w, int h, int thickness, uint8_t color);  // hollow rectangle

// Full-screen 320x240 image (a stage background). lut remaps every pixel (e.g. to dim
// it for a menu backdrop); NULL copies it as is.
void gfx_image(const uint8_t *src, const uint8_t *lut);

// Sprite with SPR_TRANSPARENT holes. flip mirrors horizontally, scale is an integer
// zoom, lut (or NULL) remaps colors.
void gfx_blit(int x, int y, const sprite_t *s, bool flip, int scale, const uint8_t *lut);
// Same shape, every opaque pixel drawn in one color (outlines, hit flash)
void gfx_blit_solid(int x, int y, const sprite_t *s, bool flip, int scale, uint8_t color);

// Text: 5x7 font on a 6x8 cell, times scale. Lowercase draws as uppercase.
int  gfx_text_width(const char *s, int scale);
void gfx_text(int x, int y, const char *s, uint8_t color, int scale);
void gfx_text_centered(int cx, int y, const char *s, uint8_t color, int scale);
void gfx_text_shadow(int x, int y, const char *s, uint8_t color, uint8_t shadow, int scale);
void gfx_text_centered_shadow(int cx, int y, const char *s, uint8_t color, uint8_t shadow, int scale);
