// console/game_fight.c
// One best-of-3 match: fighter physics, shooting, hits, round flow and the in-fight HUD.
//
// Round flow:  INTRO ("ROUND n" / "FIGHT!")  ->  PLAY  ->  KO  ->  BANNER  ->  next INTRO or done
// If either controller disconnects during INTRO or PLAY the fight pauses until it's back.

#include <stdio.h>
#include <string.h>
#include "display.h"
#include "game_art.h"
#include "game_colors.h"
#include "game_gfx.h"
#include "game_internal.h"
#include "sound.h"

#define MAX_BULLETS       12
#define MAX_SPARKS        32

#define INTRO_FRAMES      60    // "ROUND n" shown, nobody can act
#define FIGHT_TEXT_FRAMES 40    // "FIGHT!" stays up this long once play starts
#define KO_FRAMES         60    // "K.O." with the loser flying
#define BANNER_FRAMES     120   // "PLAYER n WINS ROUND m"

typedef enum { FS_INTRO, FS_PLAY, FS_KO, FS_BANNER, FS_DONE } fight_phase_t;

typedef struct {
    int16_t x, y;           // top-left of the projectile sprite
    int8_t  vx;
    uint8_t owner;
    bool    active;
} bullet_t;

typedef struct {
    int32_t x, y, vx, vy;   // fixed point
    uint8_t life;
    uint8_t color;
} spark_t;

static struct {
    int           stage;
    int           chars[NUM_PLAYERS];
    bool          mirror;         // both picked the same character: outline each in their player color
    fighter_t     f[NUM_PLAYERS];
    bullet_t      bullets[MAX_BULLETS];
    spark_t       sparks[MAX_SPARKS];
    fight_phase_t phase;
    uint16_t      timer;          // frames in the current phase
    uint8_t       round;          // 1-based round being played
    uint8_t       wins[NUM_PLAYERS];
    int8_t        round_winner;   // -1 = draw
    int8_t        match_winner;   // -1 = undecided
    bool          paused;
} F;

// ---------------- Fighter physics ----------------

void fighter_reset(fighter_t *f, int feet_x, int feet_y, int8_t facing)
{
    *f = (fighter_t){0};
    f->x = TO_FP(feet_x - PLAYER_W / 2);
    f->y = TO_FP(feet_y);
    f->facing = facing;
    f->on_ground = f->on_solid = true;
    f->coyote = COYOTE_FRAMES;
    f->hp = MAX_HP;
}

void fighter_physics(fighter_t *f, const stage_t *s, uint8_t held, uint8_t pressed)
{
    // Run (instant start/stop keeps dodging responsive)
    int dir = ((held & BTN_RIGHT) ? 1 : 0) - ((held & BTN_LEFT) ? 1 : 0);
    if (dir) f->facing = (int8_t)dir;
    f->moving = dir != 0;
    f->anim = f->moving ? (uint8_t)(f->anim + 1) : 0;

    f->x += dir * RUN_SPEED + f->kb_vx;
    if (f->x < 0) f->x = 0;
    if (f->x > TO_FP(DISPLAY_WIDTH - PLAYER_W)) f->x = TO_FP(DISPLAY_WIDTH - PLAYER_W);
    if (f->kb_vx > 0)      { f->kb_vx -= KNOCKBACK_DECAY; if (f->kb_vx < 0) f->kb_vx = 0; }
    else if (f->kb_vx < 0) { f->kb_vx += KNOCKBACK_DECAY; if (f->kb_vx > 0) f->kb_vx = 0; }

    // Jump: buffered press, plus coyote time after walking off a ledge
    if (pressed & BTN_JUMP) f->jump_buf = JUMP_BUFFER_FRAMES;
    if (f->jump_buf && f->coyote) {
        f->vy = -JUMP_VEL;
        f->jump_buf = f->coyote = f->drop_timer = 0;
        f->on_ground = false;
    } else if (f->jump_buf) {
        f->jump_buf--;
    }
    if (!(held & BTN_JUMP) && f->vy < -JUMP_CUT) f->vy = -JUMP_CUT;   // short hop

    // Crouch on a one-way platform: fall through it (holding keeps dropping floor by floor)
    if ((held & BTN_CROUCH) && f->on_ground && !f->on_solid) {
        f->drop_timer = DROP_FRAMES;
        f->coyote = 0;
    }

    // Gravity, then land on whatever we crossed going down. Standing still re-lands every
    // frame, so walking off an edge just means nothing is under us any more.
    int32_t prev_y = f->y;
    f->vy += GRAVITY;
    if (f->vy > MAX_FALL) f->vy = MAX_FALL;
    f->y += f->vy;

    f->on_ground = f->on_solid = false;
    if (f->vy >= 0) {
        int left = FROM_FP(f->x);
        for (int i = 0; i < s->num_plats; i++) {
            const platform_t *p = &s->plats[i];
            if (!p->solid && f->drop_timer) continue;
            int32_t top = TO_FP(p->y);
            if (prev_y > top || f->y < top) continue;
            if (left + PLAYER_W - 3 <= p->x || left + 3 >= p->x + p->w) continue;   // need 3 px of foot on it
            f->y = top;
            f->vy = 0;
            f->on_ground = true;
            f->on_solid = p->solid;
            break;
        }
    }
    if (f->drop_timer) f->drop_timer--;
    if (f->on_ground) f->coyote = COYOTE_FRAMES;
    else if (f->coyote) f->coyote--;
}

static int feet_x(const fighter_t *f) { return FROM_FP(f->x) + PLAYER_W / 2; }

static anim_t fighter_anim(const fighter_t *f)
{
    if (!f->on_ground) return f->vy < 0 ? ANIM_JUMP_UP : ANIM_JUMP_DOWN;
    if (f->moving)     return ((f->anim >> 3) & 1) ? ANIM_RUN2 : ANIM_RUN1;
    if (f->shoot_pose) return ANIM_SHOOT;
    return ANIM_IDLE;
}

// Where the muzzle of the current frame is on screen
static void muzzle_point(const fighter_t *f, int character, int *mx, int *my)
{
    const sprite_t *s = &g_char_art[character].frames[fighter_anim(f)];
    bool left = f->facing < 0;
    int x = feet_x(f) - (left ? (s->w - 1 - s->ax) : s->ax);
    *mx = x + (left ? (s->w - 1 - s->mx) : s->mx);
    *my = FROM_FP(f->y) - s->h + s->my;
}

// ---------------- Effects ----------------

static void spawn_sparks(int x, int y, int dir, int count, uint8_t color)
{
    for (int i = 0; i < MAX_SPARKS && count > 0; i++) {
        spark_t *s = &F.sparks[i];
        if (s->life) continue;
        uint32_t r = game_rand();
        s->x = TO_FP(x);
        s->y = TO_FP(y);
        s->vx = dir * (int32_t)(128 + (r & 0x1FF));          // 0.5 .. 2.5 px/frame, away from the shot
        s->vy = -(int32_t)((r >> 9) & 0x2FF);                // up to 3 px/frame upward
        s->life = (uint8_t)(10 + ((r >> 20) & 0x0F));
        s->color = (r >> 24) & 1 ? color : COL_WHITE;
        count--;
    }
}

static void update_sparks(void)
{
    for (int i = 0; i < MAX_SPARKS; i++) {
        spark_t *s = &F.sparks[i];
        if (!s->life) continue;
        s->x += s->vx;
        s->y += s->vy;
        s->vy += GRAVITY / 2;
        s->life--;
    }
}

// ---------------- Bullets ----------------

static void try_shoot(int p, uint8_t held)
{
    fighter_t *f = &F.f[p];
    if (!(held & BTN_SHOOT) || f->cooldown || f->hp == 0) return;

    for (int i = 0; i < MAX_BULLETS; i++) {
        bullet_t *b = &F.bullets[i];
        if (b->active) continue;
        f->shoot_pose = SHOOT_POSE_FRAMES;                   // set first so the muzzle is the shoot frame's
        const sprite_t *proj = &g_char_art[F.chars[p]].projectile;
        int mx, my;
        muzzle_point(f, F.chars[p], &mx, &my);
        b->x = (int16_t)(f->facing > 0 ? mx : mx - proj->w);
        b->y = (int16_t)(my - proj->h / 2);
        b->vx = (int8_t)(f->facing * BULLET_SPEED);
        b->owner = (uint8_t)p;
        b->active = true;
        f->cooldown = SHOOT_COOLDOWN;
        f->muzzle = 5;
        sound_play(SFX_SHOOT);
        return;
    }
}

static bool overlaps(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh)
{
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

static void update_bullets(bool hits_enabled)
{
    for (int i = 0; i < MAX_BULLETS; i++) {
        bullet_t *b = &F.bullets[i];
        if (!b->active) continue;
        const sprite_t *proj = &g_char_art[F.chars[b->owner]].projectile;
        b->x = (int16_t)(b->x + b->vx);
        if (b->x + proj->w < 0 || b->x >= DISPLAY_WIDTH) { b->active = false; continue; }
        if (!hits_enabled) continue;

        int target = 1 - b->owner;
        fighter_t *t = &F.f[target];
        if (t->invuln || t->hp == 0) continue;
        int tx = FROM_FP(t->x), ty = FROM_FP(t->y) - PLAYER_H;
        // projectile hitbox is its sprite minus a 1 px margin, so near-misses stay misses
        if (!overlaps(b->x + 1, b->y + 1, proj->w - 2, proj->h - 2, tx, ty, PLAYER_W, PLAYER_H)) continue;

        b->active = false;
        t->hp--;
        t->invuln = INVULN_FRAMES;
        t->hurt = HURT_FLASH_FRAMES;
        int dir = b->vx > 0 ? 1 : -1;
        t->kb_vx = dir * KNOCKBACK;
        spawn_sparks(b->vx > 0 ? b->x + proj->w : b->x, b->y + proj->h / 2, dir, 10, COL_SPARK);
        sound_play(SFX_HIT);
    }
}

// ---------------- CPU opponent ----------------
// Plays an empty player slot by producing button bits, exactly like a controller would.
// It sees where the human was CPU_REACT_FRAMES ago (human-like reaction time), climbs or
// drops to the human's level (bullets fly straight across), keeps a mid-range distance,
// shoots when a shot would connect, and jumps over some of the incoming bullets.
//
// Difficulty knobs: raise REACT / lower DODGE / lower SHOOT to make it easier.
#define CPU_REACT_FRAMES   10   // how stale the CPU's view of the human is (~0.17 s)
#define CPU_DODGE_CHANCE   55   // % of incoming bullets it tries to jump over
#define CPU_DODGE_FRAMES   12   // starts its dodge jump when the bullet is this many frames away
#define CPU_SHOOT_CHANCE   20   // % per frame it pulls the trigger once lined up (adds hesitation)
#define CPU_IDLE_PERMILLE  4    // per-mille chance per frame to hesitate briefly
#define CPU_NEAR           48   // px: closer than this, back off
#define CPU_FAR            130  // px: farther than this, close in
#define CPU_LEVEL_TOL      10   // px: feet this close in height = same level
#define CPU_MAX_CLIMB      60   // px: highest platform it will try to jump onto (apex is ~68)

typedef struct {
    int16_t  hist_x[CPU_REACT_FRAMES], hist_y[CPU_REACT_FRAMES];   // opponent feet, ring buffer
    uint8_t  hist_pos, hist_count;
    uint8_t  jump_hold;                 // frames left holding JUMP
    uint8_t  idle;                      // frames left hesitating
    uint8_t  wander;                    // frames left on a random strafe
    int8_t   wander_dir;
    uint8_t  stuck;                     // frames trying to climb without getting there
    uint8_t  dodge[MAX_BULLETS];        // 0 = not judged yet, 1 = dodge it, 2 = ignore it
    uint8_t  last_held;                 // what we returned last frame (a jump needs a fresh press)
} cpu_t;

static cpu_t CPU[NUM_PLAYERS];

static void cpu_reset(void)
{
    memset(CPU, 0, sizeof CPU);
}

static int cpu_rand(int n) { return (int)(game_rand() % (uint32_t)n); }

// Would a bullet fired by f right now pass through a fighter whose feet are at target_feet_y?
static bool shot_lines_up(const fighter_t *f, int character, int target_feet_y)
{
    const sprite_t *proj = &g_char_art[character].projectile;
    int mx, my;
    muzzle_point(f, character, &mx, &my);
    int top = my - proj->h / 2 + 1, h = proj->h - 2;
    int ty = target_feet_y - PLAYER_H;
    return top < ty + PLAYER_H && ty < top + h;
}

// Best one-way platform to jump onto when the opponent is above us, or NULL
static const platform_t *cpu_pick_platform(const stage_t *s, int mx, int my, int ox, int oy)
{
    const platform_t *best = NULL;
    int best_score = 0;
    for (int i = 1; i < s->num_plats; i++) {
        const platform_t *pl = &s->plats[i];
        int rise = my - pl->y;
        if (rise < 6 || rise > CPU_MAX_CLIMB) continue;      // not above us, or out of reach
        if (pl->y < oy - CPU_LEVEL_TOL) continue;             // would overshoot the opponent
        int cx = pl->x + pl->w / 2;
        int score = (cx > ox ? cx - ox : ox - cx) + (cx > mx ? cx - mx : mx - cx) / 2;
        if (!best || score < best_score) { best = pl; best_score = score; }
    }
    return best;
}

static uint8_t cpu_think(int p);

uint8_t fight_cpu_input(int p)
{
    uint8_t held = cpu_think(p);
    CPU[p].last_held = held;
    return held;
}

static uint8_t cpu_think(int p)
{
    fighter_t *me = &F.f[p];
    const fighter_t *op = &F.f[1 - p];
    cpu_t *c = &CPU[p];

    // Remember where the opponent is; act on where they were CPU_REACT_FRAMES ago
    int ox = FROM_FP(op->x) + PLAYER_W / 2, oy = FROM_FP(op->y);
    if (c->hist_count == CPU_REACT_FRAMES) {
        int16_t old_x = c->hist_x[c->hist_pos], old_y = c->hist_y[c->hist_pos];
        c->hist_x[c->hist_pos] = (int16_t)ox;
        c->hist_y[c->hist_pos] = (int16_t)oy;
        ox = old_x;
        oy = old_y;
    } else {
        c->hist_x[c->hist_pos] = (int16_t)ox;
        c->hist_y[c->hist_pos] = (int16_t)oy;
        c->hist_count++;
    }
    c->hist_pos = (uint8_t)((c->hist_pos + 1) % CPU_REACT_FRAMES);

    if (F.phase != FS_PLAY || F.paused || me->hp == 0) return 0;

    const stage_t *s = &g_stages[F.stage];
    int mx = feet_x(me), my = FROM_FP(me->y);
    int to_op = ox >= mx ? 1 : -1;
    uint8_t held = 0;
    int move = 0;

    // Keep holding a jump we started (full height), then release so the next one registers.
    // A new jump can't start the frame after JUMP was held: it wouldn't count as a press.
    bool jumping = c->jump_hold > 0 || (c->last_held & BTN_JUMP);
    if (c->jump_hold) { c->jump_hold--; held |= BTN_JUMP; }

    // Dodge: jump over bullets that will hit us. Each bullet is judged once.
    for (int i = 0; i < MAX_BULLETS; i++) {
        const bullet_t *b = &F.bullets[i];
        if (!b->active || b->owner == p) { c->dodge[i] = 0; continue; }
        const sprite_t *proj = &g_char_art[F.chars[b->owner]].projectile;
        int bx = b->vx > 0 ? b->x + proj->w : b->x;          // leading edge
        int gap = b->vx > 0 ? FROM_FP(me->x) - bx : bx - (FROM_FP(me->x) + PLAYER_W);
        if (gap < 0) continue;                                // already past us
        int ty = my - PLAYER_H;
        if (!(b->y + 1 < ty + PLAYER_H && ty < b->y + proj->h - 1)) continue;   // won't hit our height
        int frames = gap / BULLET_SPEED;
        if (frames > CPU_DODGE_FRAMES) continue;
        if (!c->dodge[i]) c->dodge[i] = cpu_rand(100) < CPU_DODGE_CHANCE ? 1 : 2;
        if (c->dodge[i] == 1 && me->on_ground && !jumping && !me->invuln) {
            c->jump_hold = 16;
            held |= BTN_JUMP;
            jumping = true;
        }
    }

    // Occasional hesitation, like a human thinking
    if (c->idle) { c->idle--; return held; }
    if (cpu_rand(1000) < CPU_IDLE_PERMILLE) c->idle = (uint8_t)(10 + cpu_rand(20));

    int dy = oy - my;                                         // > 0: opponent is below us
    if (dy < -CPU_LEVEL_TOL) {
        // Opponent above: get under a reachable platform and jump onto it
        const platform_t *pl = cpu_pick_platform(s, mx, my, ox, oy);
        if (pl) {
            int lo = pl->x + 6, hi = pl->x + pl->w - 6;
            int target = mx < lo ? lo : (mx > hi ? hi : mx);
            if (target > mx + 2) move = 1; else if (target < mx - 2) move = -1;
            if (me->on_ground && !jumping && mx > pl->x - 8 && mx < pl->x + pl->w + 8) {
                c->jump_hold = 22;
                held |= BTN_JUMP;
                jumping = true;
            }
        } else {
            move = to_op;
        }
        if (me->on_ground && ++c->stuck > 120) {              // not getting anywhere: shake it up
            c->stuck = 0;
            c->wander = 30;
            c->wander_dir = (int8_t)(cpu_rand(2) ? 1 : -1);
        }
    } else if (dy > CPU_LEVEL_TOL) {
        // Opponent below: drop through this platform, drift toward them
        c->stuck = 0;
        if (me->on_ground && !me->on_solid) held |= BTN_CROUCH;
        int ad = ox > mx ? ox - mx : mx - ox;
        if (ad > CPU_NEAR) move = to_op;
    } else {
        // Same level: hold a mid-range spacing, strafe a little so we're not a sitting duck
        c->stuck = 0;
        int ad = ox > mx ? ox - mx : mx - ox;
        bool wall_behind = (to_op > 0 && mx < 24) || (to_op < 0 && mx > DISPLAY_WIDTH - 24);
        if (ad < CPU_NEAR && !wall_behind)  move = -to_op;
        else if (ad > CPU_FAR)              move = to_op;
        else if (!c->wander && cpu_rand(100) < 3) {
            c->wander = (uint8_t)(8 + cpu_rand(16));
            c->wander_dir = (int8_t)(cpu_rand(2) ? 1 : -1);
        }
    }
    if (c->wander) { c->wander--; move = c->wander_dir; }

    // Shoot when lined up and ready; turn to face them first if needed
    if (me->cooldown == 0 && op->hp && op->invuln < 6 && shot_lines_up(me, F.chars[p], oy)
        && cpu_rand(100) < CPU_SHOOT_CHANCE) {
        held |= BTN_SHOOT;
        if (me->facing != to_op) move = to_op;
    }

    if (move > 0) held |= BTN_RIGHT;
    if (move < 0) held |= BTN_LEFT;
    return held;
}

// ---------------- Round flow ----------------

static void start_round(void)
{
    const stage_t *s = &g_stages[F.stage];
    fighter_reset(&F.f[0], s->spawn_x[0], s->plats[0].y, 1);
    fighter_reset(&F.f[1], s->spawn_x[1], s->plats[0].y, -1);
    for (int i = 0; i < MAX_BULLETS; i++) F.bullets[i].active = false;
    for (int i = 0; i < MAX_SPARKS; i++)  F.sparks[i].life = 0;
    F.phase = FS_INTRO;
    F.timer = 0;
    cpu_reset();
    sound_play(SFX_ROUND);
}

void fight_begin(int stage, const int chars[NUM_PLAYERS])
{
    F.stage = stage;
    for (int p = 0; p < NUM_PLAYERS; p++) {
        F.chars[p] = chars[p];
        F.wins[p] = 0;
    }
    F.mirror = chars[0] == chars[1];
    F.round = 1;
    F.match_winner = -1;
    F.round_winner = -1;
    F.paused = false;
    start_round();
}

static void check_ko(void)
{
    bool dead0 = F.f[0].hp == 0, dead1 = F.f[1].hp == 0;
    if (!dead0 && !dead1) return;

    F.round_winner = (dead0 && dead1) ? -1 : (dead0 ? 1 : 0);
    for (int p = 0; p < NUM_PLAYERS; p++) {
        fighter_t *f = &F.f[p];
        if (f->hp) continue;
        f->vy = -TO_FP(3);                         // pop the loser up and away
        f->kb_vx = f->kb_vx >= 0 ? TO_FP(3) : -TO_FP(3);
        f->on_ground = false;
    }
    if (F.round_winner >= 0) F.wins[F.round_winner]++;
    F.phase = FS_KO;
    F.timer = 0;
    sound_play(SFX_DEATH);
}

void fight_update(void)
{
    bool live = F.phase == FS_INTRO || F.phase == FS_PLAY;
    F.paused = live && !(input_connected(0) && input_connected(1));
    if (F.paused || F.phase == FS_DONE) return;

    F.timer++;
    bool controls = F.phase == FS_PLAY;
    const stage_t *s = &g_stages[F.stage];

    for (int p = 0; p < NUM_PLAYERS; p++) {
        fighter_t *f = &F.f[p];
        bool can_act = controls && f->hp > 0;
        uint8_t held    = can_act ? input_held(p) : 0;
        uint8_t pressed = can_act ? input_pressed(p) : 0;

        fighter_physics(f, s, held, pressed);
        if (f->cooldown)   f->cooldown--;
        if (f->invuln)     f->invuln--;
        if (f->hurt)       f->hurt--;
        if (f->muzzle)     f->muzzle--;
        if (f->shoot_pose) f->shoot_pose--;
        if (can_act) try_shoot(p, held);
    }
    update_bullets(controls);
    update_sparks();

    switch (F.phase) {
        case FS_INTRO:
            if (F.timer >= INTRO_FRAMES) { F.phase = FS_PLAY; F.timer = 0; sound_play(SFX_FIGHT); }
            break;
        case FS_PLAY:
            check_ko();
            break;
        case FS_KO:
            if (F.timer >= KO_FRAMES) { F.phase = FS_BANNER; F.timer = 0; }
            break;
        case FS_BANNER:
            if (F.timer < BANNER_FRAMES) break;
            for (int p = 0; p < NUM_PLAYERS; p++) {
                if (F.wins[p] >= ROUNDS_TO_WIN) F.match_winner = (int8_t)p;
            }
            if (F.match_winner >= 0) {
                F.phase = FS_DONE;
            } else {
                if (F.round_winner >= 0) F.round++;   // a draw replays the same round
                start_round();
            }
            break;
        case FS_DONE:
            break;
    }
}

bool fight_finished(void)    { return F.phase == FS_DONE; }
int  fight_winner(void)      { return F.match_winner; }
int  fight_round_wins(int p) { return (p >= 0 && p < NUM_PLAYERS) ? F.wins[p] : 0; }
int  fight_stage(void)       { return F.stage; }

// ---------------- Drawing ----------------

static uint8_t player_color(int p) { return p == 0 ? COL_P1 : COL_P2; }

static void draw_fighter(int p)
{
    const fighter_t *f = &F.f[p];
    fighter_tint_t tint = FIGHTER_NORMAL;
    if (f->hp == 0)   tint = f->hurt ? FIGHTER_FLASH : FIGHTER_DIM;
    else if (f->hurt) tint = FIGHTER_FLASH;
    else if (f->invuln && (f->invuln & 4)) return;          // blink while invulnerable

    int fx = feet_x(f), fy = FROM_FP(f->y);
    art_draw_fighter(fx, fy, F.chars[p], fighter_anim(f), f->facing < 0, tint,
                     F.mirror ? player_color(p) : COL_OUTLINE, 1);

    if (f->muzzle && f->hp) {
        int mx, my;
        muzzle_point(f, F.chars[p], &mx, &my);
        const sprite_t *fl = &g_spr_muzzle_flash;
        gfx_blit(mx - fl->w / 2 + f->facing * 2, my - fl->h / 2, fl, f->facing < 0, 1, NULL);
    }

    // Player tag above the head
    const sprite_t *s = &g_char_art[F.chars[p]].frames[fighter_anim(f)];
    int ty = fy - s->h - 10;
    gfx_text_centered_shadow(fx, ty, input_is_cpu(p) ? "CPU" : p == 0 ? "P1" : "P2", player_color(p), COL_TEXT_SHADOW, 1);
}

static void draw_bullets(void)
{
    for (int i = 0; i < MAX_BULLETS; i++) {
        const bullet_t *b = &F.bullets[i];
        if (!b->active) continue;
        gfx_blit(b->x, b->y, &g_char_art[F.chars[b->owner]].projectile, b->vx < 0, 1, NULL);
    }
}

static void draw_sparks(void)
{
    for (int i = 0; i < MAX_SPARKS; i++) {
        const spark_t *s = &F.sparks[i];
        if (!s->life) continue;
        int sz = s->life > 8 ? 2 : 1;
        gfx_rect(FROM_FP(s->x), FROM_FP(s->y), sz, sz, s->color);
    }
}

#define HUD_W     124
#define HUD_H     30
#define HP_SEG_W  15
#define HP_SEG_H  5
#define HP_GAP    2

// Slate card per player: face, name, health segments, round pips. P2's card mirrors P1's.
static void draw_player_hud(int p)
{
    const fighter_t *f = &F.f[p];
    const character_art_t *art = &g_char_art[F.chars[p]];
    bool right = p == 1;
    uint8_t pc = player_color(p);
    int x0 = right ? DISPLAY_WIDTH - 3 - HUD_W : 3;

    gfx_rect(x0, 3, HUD_W, HUD_H, COL_SLATE);
    gfx_frame(x0, 3, HUD_W, HUD_H, 1, COL_SLATE_EDGE);
    gfx_rect(x0, 3, HUD_W, 1, pc);

    int face_x = right ? x0 + HUD_W - 5 - art->face.w : x0 + 5;
    gfx_rect(face_x - 1, 7, art->face.w + 2, art->face.h + 2, pc);
    gfx_blit(face_x, 8, &art->face, false, 1, f->hp ? NULL : art_lut_grey());

    int info_x = right ? x0 + 5 : face_x + art->face.w + 5;
    int info_r = right ? face_x - 5 : x0 + HUD_W - 5;
    const char *name = g_characters[F.chars[p]].name;
    gfx_text(right ? info_r - gfx_text_width(name, 1) : info_x, 8, name, pc, 1);

    // Round pips on the outer side of the name row
    for (int i = 0; i < ROUNDS_TO_WIN; i++) {
        int px = right ? info_x + i * 8 : info_r - 6 - i * 8;
        gfx_rect(px, 8, 6, 6, COL_BLACK);
        gfx_rect(px + 1, 9, 4, 4, i < F.wins[p] ? COL_PIP_ON : COL_PIP_OFF);
    }

    // Health segments drain toward the outside edge of the screen
    int bar_w = MAX_HP * HP_SEG_W + (MAX_HP - 1) * HP_GAP;
    int bar_x = right ? info_r - bar_w : info_x;
    gfx_rect(bar_x - 1, 19, bar_w + 2, HP_SEG_H + 2, COL_BLACK);
    for (int i = 0; i < MAX_HP; i++) {
        int seg = right ? i : (MAX_HP - 1 - i);
        int sx = bar_x + seg * (HP_SEG_W + HP_GAP);
        uint8_t c = COL_HP_EMPTY;
        if (i < f->hp) c = f->hp <= 2 ? COL_HP_LOW : COL_HP_FULL;
        gfx_rect(sx, 20, HP_SEG_W, HP_SEG_H, c);
    }
}

static void draw_banner(const char *line1, uint8_t c1, const char *line2, uint8_t c2)
{
    gfx_rect(0, 92, DISPLAY_WIDTH, 56, COL_SLATE);
    gfx_rect(0, 92, DISPLAY_WIDTH, 2, COL_KARDIUM_RED);
    gfx_rect(0, 146, DISPLAY_WIDTH, 2, COL_KARDIUM_RED);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, line2 ? 100 : 110, line1, c1, COL_TEXT_SHADOW, 2);
    if (line2) gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 124, line2, c2, COL_TEXT_SHADOW, 2);
}

void fight_draw(void)
{
    stage_draw(F.stage, game_frame(), NULL);
    draw_bullets();
    // Loser drawn first during KO so the winner stays on top
    for (int p = 0; p < NUM_PLAYERS; p++) if (F.f[p].hp == 0) draw_fighter(p);
    for (int p = 0; p < NUM_PLAYERS; p++) if (F.f[p].hp != 0) draw_fighter(p);
    draw_sparks();

    draw_player_hud(0);
    draw_player_hud(1);

    char buf[32];
    bool final_round = F.wins[0] == ROUNDS_TO_WIN - 1 && F.wins[1] == ROUNDS_TO_WIN - 1;
    if (final_round) snprintf(buf, sizeof buf, "FINAL");
    else             snprintf(buf, sizeof buf, "RD %d", F.round);
    gfx_rect(DISPLAY_WIDTH / 2 - 20, 3, 40, 13, COL_SLATE);
    gfx_frame(DISPLAY_WIDTH / 2 - 20, 3, 40, 13, 1, COL_SLATE_EDGE);
    gfx_text_centered(DISPLAY_WIDTH / 2, 6, buf, COL_TEXT, 1);

    switch (F.phase) {
        case FS_INTRO:
            if (final_round) snprintf(buf, sizeof buf, "FINAL ROUND");
            else             snprintf(buf, sizeof buf, "ROUND %d", F.round);
            gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 92, buf, COL_HIGHLIGHT, COL_TEXT_SHADOW, final_round ? 3 : 4);
            break;
        case FS_PLAY:
            if (F.timer < FIGHT_TEXT_FRAMES) {
                gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 92, "FIGHT!", COL_KARDIUM_RED, COL_TEXT_SHADOW, 5);
            }
            break;
        case FS_KO:
            gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 88, F.round_winner < 0 ? "DOUBLE K.O." : "K.O.",
                                     COL_KARDIUM_RED, COL_TEXT_SHADOW, F.round_winner < 0 ? 3 : 6);
            break;
        case FS_BANNER:
        case FS_DONE:
            if (F.round_winner < 0) {
                draw_banner("DRAW!", COL_HIGHLIGHT, "ROUND REPLAYS", COL_TEXT);
            } else {
                char l1[24], l2[24];
                if (input_is_cpu(F.round_winner)) snprintf(l1, sizeof l1, "CPU");
                else if (F.mirror) snprintf(l1, sizeof l1, "PLAYER %d", F.round_winner + 1);
                else          snprintf(l1, sizeof l1, "%s", g_characters[F.chars[F.round_winner]].name);
                snprintf(l2, sizeof l2, "WINS ROUND %d", F.round);
                draw_banner(l1, player_color(F.round_winner), l2, COL_TEXT);
            }
            break;
    }

    if (F.paused) {
        gfx_rect(40, 96, DISPLAY_WIDTH - 80, 48, COL_SLATE);
        gfx_frame(40, 96, DISPLAY_WIDTH - 80, 48, 1, COL_SLATE_EDGE);
        gfx_rect(40, 96, DISPLAY_WIDTH - 80, 2, COL_KARDIUM_RED);
        gfx_text_centered(DISPLAY_WIDTH / 2, 106, "PAUSED", COL_HIGHLIGHT, 2);
        snprintf(buf, sizeof buf, "WAITING FOR P%d CONTROLLER", input_connected(0) ? 2 : 1);
        gfx_text_centered(DISPLAY_WIDTH / 2, 128, buf, COL_TEXT, 1);
    }
}
