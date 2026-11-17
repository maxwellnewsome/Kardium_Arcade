// console/sim/play.c
// Desktop play-test harness: runs the real game_*.c code in an SDL2 window with
// the keyboard standing in for both controllers. Not part of the firmware build.
//
// Build and run from the repo root:   ./console/sim/play.sh
//
//   P1:  A / D move   W jump   S crouch   SPACE shoot
//   P2:  arrows move  UP jump  DOWN crouch  ENTER or RIGHT SHIFT shoot
//   1 / 2   unplug / replug that controller (test the pause screen)
//   ESC     quit

#include <stdbool.h>
#include <stdint.h>
#include <SDL.h>
#include "display.h"
#include "game.h"
#include "inputs.h"
#include "sound.h"

// No buzzers on the desktop: sounds are silent here.
void sound_play(sfx_t s)     { (void)s; }
void sound_music(music_t m)  { (void)m; }

#define SCALE 3

static uint8_t keys_held[KA_MAX_PLAYERS];
static bool    connected[KA_MAX_PLAYERS] = { true, true };

// Stand-in for the firmware's BLE input (console/main.c)
bool console_get_input(int player_idx, Controller_input_t *out)
{
    out->buttons = connected[player_idx] ? keys_held[player_idx] : 0;
    return connected[player_idx];
}

static void read_keyboard(void)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    uint8_t p1 = 0, p2 = 0;
    if (k[SDL_SCANCODE_A])      p1 |= BTN_LEFT;
    if (k[SDL_SCANCODE_D])      p1 |= BTN_RIGHT;
    if (k[SDL_SCANCODE_W])      p1 |= BTN_JUMP;
    if (k[SDL_SCANCODE_S])      p1 |= BTN_CROUCH;
    if (k[SDL_SCANCODE_SPACE])  p1 |= BTN_SHOOT;
    if (k[SDL_SCANCODE_LEFT])   p2 |= BTN_LEFT;
    if (k[SDL_SCANCODE_RIGHT])  p2 |= BTN_RIGHT;
    if (k[SDL_SCANCODE_UP])     p2 |= BTN_JUMP;
    if (k[SDL_SCANCODE_DOWN])   p2 |= BTN_CROUCH;
    if (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_RSHIFT]) p2 |= BTN_SHOOT;
    keys_held[0] = p1;
    keys_held[1] = p2;
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("Kardium Arcade (sim)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       DISPLAY_WIDTH * SCALE, DISPLAY_HEIGHT * SCALE, 0);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    SDL_RenderSetLogicalSize(ren, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                         DISPLAY_WIDTH, DISPLAY_HEIGHT);

    // RGB332 byte -> ARGB, same decoding as the HSTX encoder setup in display.c
    uint32_t lut[256];
    for (int c = 0; c < 256; c++) {
        uint32_t r = (uint32_t)((c >> 5) & 7) * 255 / 7;
        uint32_t g = (uint32_t)((c >> 2) & 7) * 255 / 7;
        uint32_t b = (uint32_t)(c & 3) * 255 / 3;
        lut[c] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    static uint8_t  fb[DISPLAY_WIDTH * DISPLAY_HEIGHT];
    static uint32_t pixels[DISPLAY_WIDTH * DISPLAY_HEIGHT];

    game_init();
    const Uint64 freq = SDL_GetPerformanceFrequency();
    const Uint64 frame_ticks = freq / 60;
    Uint64 next = SDL_GetPerformanceCounter();
    bool running = true;

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = false;
            if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                if (e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) running = false;
                if (e.key.keysym.scancode == SDL_SCANCODE_1) connected[0] = !connected[0];
                if (e.key.keysym.scancode == SDL_SCANCODE_2) connected[1] = !connected[1];
            }
        }
        read_keyboard();

        // Same order as the console main loop
        game_update();
        game_draw(fb);

        for (int i = 0; i < DISPLAY_WIDTH * DISPLAY_HEIGHT; i++) pixels[i] = lut[fb[i]];
        SDL_UpdateTexture(tex, NULL, pixels, DISPLAY_WIDTH * (int)sizeof(uint32_t));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);

        // Pace to 60 fps regardless of monitor refresh rate
        next += frame_ticks;
        Uint64 now = SDL_GetPerformanceCounter();
        if (now < next) SDL_Delay((Uint32)((next - now) * 1000 / freq));
        else            next = now;
    }

    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
