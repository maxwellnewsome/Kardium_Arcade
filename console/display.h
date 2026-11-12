#pragma once

#include "stdint.h"

#define DISPLAY_WIDTH 320
#define DISPLAY_HEIGHT 240~

void display_init(void); //initialize dvi etc
uint8_t *display_back_buffer(void); //returns pointer to back buffer, where software writes display into
void display_swap(void); //swaps back buffer with front buffer (where front buffer is used for what is currently displayed)