// console/game_internal.h
// Shared between the game_*.c files only. Firmware should include game.h instead.

#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "protocol.h"
#include "game_stages.h"

#define NUM_PLAYERS KA_MAX_PLAYERS

// ---------------- Fixed point (8 fractional bits) ----------------
#define FP_SHIFT    8
#define TO_FP(px)   ((int32_t)(px) * (1 << FP_SHIFT))
#define FROM_FP(v)  ((int)((v) >> FP_SHIFT))

// ---------------- Movement tuning (per frame at 60 fps) ----------------
#define PLAYER_W            10      // hitbox, pixels (sprites are ~24 px tall)
#define PLAYER_H            22
#define RUN_SPEED           448     // 1.75 px/frame
#define GRAVITY             79      // 0.31 px/frame^2
#define JUMP_VEL            1659    // 6.5 px/frame: apex = v^2 / 2g = ~68 px, ~42 frames airborne
#define JUMP_CUT            512     // let go of jump early: upward speed capped at 2 px/frame
#define MAX_FALL            1792    // 7 px/frame
#define COYOTE_FRAMES       5       // can still jump this long after walking off a ledge
#define JUMP_BUFFER_FRAMES  6       // jump pressed this early before landing still counts
#define DROP_FRAMES         10      // one-way platforms ignored this long after crouching
#define KNOCKBACK           640     // 2.5 px/frame shove when hit
#define KNOCKBACK_DECAY     48

// ---------------- Combat tuning ----------------
#define MAX_HP              5
#define ROUNDS_TO_WIN       2       // best of 3
#define SHOOT_COOLDOWN      24      // frames between shots (0.4 s); holding shoot auto-fires at this rate
#define BULLET_SPEED        4       // px/frame (projectile size comes from its sprite)
#define INVULN_FRAMES       30      // after a hit, further bullets pass through
#define HURT_FLASH_FRAMES   8
#define SHOOT_POSE_FRAMES   12      // arm-out pose after firing (when standing still)

typedef struct {
    int32_t x, y;           // fixed point: x = hitbox left edge, y = feet
    int32_t vy, kb_vx;
    int8_t  facing;         // +1 right, -1 left
    bool    on_ground, on_solid, moving;
    uint8_t coyote, jump_buf, drop_timer;
    uint8_t cooldown, invuln, hurt, muzzle, shoot_pose;
    uint8_t hp;
    uint8_t anim;
} fighter_t;

// ---------------- game.c ----------------
uint32_t game_frame(void);           // frames since boot, for animation
uint32_t game_rand(void);
bool     input_connected(int p);
uint8_t  input_held(int p);          // BTN_* bits held this frame (0 if disconnected)
uint8_t  input_pressed(int p);       // BTN_* bits that went down this frame
bool     input_is_cpu(int p);        // slot is played by the CPU (only one controller connected)

// ---------------- game_fight.c ----------------
void fighter_reset(fighter_t *f, int feet_x, int feet_y, int8_t facing);
void fighter_physics(fighter_t *f, const stage_t *s, uint8_t held, uint8_t pressed);

void fight_begin(int stage, const int chars[NUM_PLAYERS]);
void fight_update(void);
void fight_draw(void);
bool fight_finished(void);           // match decided and the last round banner is done
int  fight_winner(void);             // -1 until decided
int  fight_round_wins(int p);
int  fight_stage(void);
uint8_t fight_cpu_input(int p);      // BTN_* bits the CPU holds this frame for player slot p
