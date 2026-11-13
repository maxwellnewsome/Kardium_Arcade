// console/game.h
// Game logic entry points for the console main loop:
//
//     display_init();
//     game_init();
//     while (true) {
//         game_update();
//         game_draw(display_back_buffer());
//         display_swap();
//     }

#pragma once
#include <stdbool.h>
#include <stdint.h>

void game_init(void);           // once at startup: reset world, players, stage
void game_update(void);         // once per frame: read inputs, run physics/rules
void game_draw(uint8_t *fb);    // once per frame: draw the whole frame into fb

// Optional getters for firmware (none of them call into firmware)
bool game_in_match(void);       // a best-of-3 is being played (round intro, fight or round banner)
bool game_is_over(void);        // a match just ended: the winner screen is showing
int  game_winner(void);         // 0 = player 1, 1 = player 2, -1 = no finished match
int  game_round_wins(int player_idx);  // rounds won in the current/last match (0..2)
