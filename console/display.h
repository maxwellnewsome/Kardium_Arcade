#pragma once

#include <stdint.h>

#define DISPLAY_WIDTH 320
#define DISPLAY_HEIGHT 240

// One byte per pixel, RGB332: bits 7-5 red, 4-2 green, 1-0 blue (matches the HSTX encoder setup in display.c).
// r, g, b are 0-255. Example: RGB332(255, 0, 0) = red.
#define RGB332(r, g, b) ((uint8_t)(((r) & 0xE0) | (((g) & 0xE0) >> 3) | (((b) & 0xFF) >> 6)))

void display_init(void); //initialize dvi etc
uint8_t *display_back_buffer(void); //returns pointer to back buffer, where software writes display into
void display_swap(void); //swaps back buffer with front buffer (where front buffer is used for what is currently displayed)
void display_stats(uint32_t *frames, uint32_t *irq_us);   // TEMP: frames scanned out, us spent in the display IRQ (since boot)
void display_debug(void);   // TEMP: prints measured clocks, HSTX FIFO overflow flag, DMA pacing
