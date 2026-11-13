// console/game.c
// Screen flow and menus. The fight itself lives in game_fight.c.
//
//   TITLE --any button--> CHARACTER SELECT --both ready--> STAGE SELECT --confirm--> FIGHT
//     ^                     ^      |                         |                       |
//     +------ crouch -------+------+                         +-- crouch: back        |
//                           +---- any button after the winner screen <-- VICTORY <--+
//
// Menu controls: LEFT/RIGHT = change, SHOOT or JUMP = confirm, CROUCH = back.

#include <stdio.h>
#include <string.h>
#include "display.h"
#include "game.h"
#include "game_art.h"
#include "game_colors.h"
#include "game_gfx.h"
#include "game_internal.h"
#include "inputs.h"

#define BTN_ANY      (BTN_LEFT | BTN_RIGHT | BTN_JUMP | BTN_CROUCH | BTN_SHOOT)
#define BTN_CONFIRM  (BTN_SHOOT | BTN_JUMP)

#define SELECT_ADVANCE_FRAMES  45   // both ready -> stage select after this pause
#define VICTORY_LOCK_FRAMES    90   // ignore buttons this long so nobody skips the winner screen by accident
#define NUM_CONFETTI           64

typedef enum {
    GS_TITLE,
    GS_CHAR_SELECT,
    GS_STAGE_SELECT,
    GS_FIGHT,
    GS_VICTORY,
} game_state_t;

typedef struct {
    int16_t x, y;       // pixels
    int8_t  vx, vy;     // pixels per 4 frames
    uint8_t color, phase;
} confetti_t;

static struct {
    game_state_t state;
    uint32_t     frame;          // frames since boot
    uint32_t     state_timer;    // frames since entering state
    uint32_t     rng;

    // input
    bool         connected[NUM_PLAYERS];
    uint8_t      held[NUM_PLAYERS];
    uint8_t      prev[NUM_PLAYERS];

    // selections
    int          cursor[NUM_PLAYERS];   // character highlighted by each player
    bool         ready[NUM_PLAYERS];
    uint32_t     both_ready_timer;
    int          stage;

    // results
    int          last_winner;           // -1 until a match finishes
    int          last_wins[NUM_PLAYERS];
    confetti_t   confetti[NUM_CONFETTI];
} G;

// ---------------- Services for the other game files ----------------

uint32_t game_frame(void) { return G.frame; }

uint32_t game_rand(void)
{
    // xorshift32
    uint32_t x = G.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return G.rng = x;
}

bool    input_connected(int p) { return G.connected[p]; }
uint8_t input_held(int p)      { return G.held[p]; }
uint8_t input_pressed(int p)   { return G.held[p] & (uint8_t)~G.prev[p]; }

static uint8_t any_pressed(void)
{
    uint8_t bits = 0;
    for (int p = 0; p < NUM_PLAYERS; p++) bits |= input_pressed(p);
    return bits;
}

static bool both_connected(void)
{
    return G.connected[0] && G.connected[1];
}

// Player 2 gets the alternate palette only when both picked the same fighter
static bool uses_alt(int p)
{
    return p == 1 && G.cursor[0] == G.cursor[1];
}

static void read_inputs(void)
{
    for (int p = 0; p < NUM_PLAYERS; p++) {
        Controller_input_t in = {0};
        G.prev[p] = G.held[p];
        G.connected[p] = console_get_input(p, &in);
        G.held[p] = G.connected[p] ? (in.buttons & BTN_ANY) : 0;
        if (in.buttons) G.rng ^= (uint32_t)in.buttons << ((G.frame & 7) * 4);   // stir in human timing
    }
}

static void enter(game_state_t s)
{
    G.state = s;
    G.state_timer = 0;
}

static void enter_char_select(void)
{
    G.ready[0] = G.ready[1] = false;
    G.both_ready_timer = 0;
    enter(GS_CHAR_SELECT);
}

static void start_victory(void)
{
    G.last_winner = fight_winner();
    for (int p = 0; p < NUM_PLAYERS; p++) G.last_wins[p] = fight_round_wins(p);
    for (int i = 0; i < NUM_CONFETTI; i++) {
        static const uint8_t colors[] = { COL_RED, COL_YELLOW, COL_GREEN, COL_CYAN, COL_MAGENTA, COL_ORANGE, COL_WHITE };
        uint32_t r = game_rand();
        confetti_t *c = &G.confetti[i];
        c->x = (int16_t)(r % DISPLAY_WIDTH);
        c->y = (int16_t)(-(int)((r >> 9) % 240));
        c->vx = (int8_t)((int)((r >> 17) % 5) - 2);
        c->vy = (int8_t)(4 + (r >> 20) % 5);
        c->color = colors[(r >> 24) % sizeof colors];
        c->phase = (uint8_t)(r >> 28);
    }
    enter(GS_VICTORY);
}

// ---------------- Entry points ----------------

void game_init(void)
{
    memset(&G, 0, sizeof G);
    G.rng = 0x9E3779B9u;
    G.cursor[0] = 0;
    G.cursor[1] = 1;
    G.last_winner = -1;
    enter(GS_TITLE);
}

static void update_char_select(void)
{
    for (int p = 0; p < NUM_PLAYERS; p++) {
        if (!G.connected[p]) { G.ready[p] = false; continue; }
        uint8_t pr = input_pressed(p);
        if (G.ready[p]) {
            if (pr & BTN_CROUCH) G.ready[p] = false;
            continue;
        }
        if (pr & BTN_LEFT)  G.cursor[p] = (G.cursor[p] + NUM_CHARACTERS - 1) % NUM_CHARACTERS;
        if (pr & BTN_RIGHT) G.cursor[p] = (G.cursor[p] + 1) % NUM_CHARACTERS;
        if (pr & BTN_CONFIRM) G.ready[p] = true;
        if (pr & BTN_CROUCH) { enter(GS_TITLE); return; }
    }

    if (G.ready[0] && G.ready[1]) {
        if (++G.both_ready_timer >= SELECT_ADVANCE_FRAMES) enter(GS_STAGE_SELECT);
    } else {
        G.both_ready_timer = 0;
    }
}

static void update_stage_select(void)
{
    for (int p = 0; p < NUM_PLAYERS; p++) {
        uint8_t pr = input_pressed(p);
        if (pr & BTN_LEFT)  G.stage = (G.stage + NUM_STAGES - 1) % NUM_STAGES;
        if (pr & BTN_RIGHT) G.stage = (G.stage + 1) % NUM_STAGES;
        if (pr & BTN_CROUCH) { enter_char_select(); return; }
        if ((pr & BTN_CONFIRM) && both_connected()) {
            bool alt[NUM_PLAYERS] = { uses_alt(0), uses_alt(1) };
            fight_begin(G.stage, G.cursor, alt);
            enter(GS_FIGHT);
            return;
        }
    }
}

static void update_victory(void)
{
    for (int i = 0; i < NUM_CONFETTI; i++) {
        confetti_t *c = &G.confetti[i];
        if ((G.frame & 3) == 0) {
            c->x = (int16_t)(c->x + c->vx);
            c->y = (int16_t)(c->y + c->vy / 2);
        }
        if (c->y > DISPLAY_HEIGHT) { c->y = -4; c->x = (int16_t)(game_rand() % DISPLAY_WIDTH); }
        if (c->x < -4) c->x = DISPLAY_WIDTH;
        if (c->x > DISPLAY_WIDTH) c->x = -4;
    }
    if (G.state_timer >= VICTORY_LOCK_FRAMES && any_pressed()) enter_char_select();
}

void game_update(void)
{
    G.frame++;
    G.state_timer++;
    read_inputs();

    switch (G.state) {
        case GS_TITLE:
            if (any_pressed()) enter_char_select();
            break;
        case GS_CHAR_SELECT:
            update_char_select();
            break;
        case GS_STAGE_SELECT:
            update_stage_select();
            break;
        case GS_FIGHT:
            fight_update();
            if (fight_finished()) start_victory();
            break;
        case GS_VICTORY:
            update_victory();
            break;
    }
}

// ---------------- Drawing helpers ----------------

static uint8_t player_color(int p) { return p == 0 ? COL_P1 : COL_P2; }

static bool blink(uint32_t period) { return (G.frame / period) & 1; }

// Starfield that drifts left, three depths
static void draw_starfield(uint8_t bg)
{
    gfx_clear(bg);
    for (uint32_t i = 0; i < 90; i++) {
        uint32_t h = (i + 1) * 2654435761u;
        int depth = (int)(i % 3) + 1;
        int x = (int)((h >> 8) % DISPLAY_WIDTH) - (int)((G.frame * (uint32_t)depth / 2) % DISPLAY_WIDTH);
        if (x < 0) x += DISPLAY_WIDTH;
        int y = (int)((h >> 20) % DISPLAY_HEIGHT);
        uint8_t c = depth == 3 ? COL_WHITE : (depth == 2 ? COL_GREY_LIGHT : COL_GREY);
        gfx_pixel(x, y, c);
    }
}

static void draw_controller_status(int y)
{
    for (int p = 0; p < NUM_PLAYERS; p++) {
        int cx = p == 0 ? 80 : 240;
        char buf[24];
        snprintf(buf, sizeof buf, "P%d %s", p + 1, G.connected[p] ? "CONNECTED" : "SEARCHING...");
        gfx_rect(cx - 4 - gfx_text_width(buf, 1) / 2 - 6, y + 1, 5, 5, G.connected[p] ? COL_READY : COL_GREY);
        gfx_text_centered(cx + 4, y, buf, G.connected[p] ? player_color(p) : COL_TEXT_DIM, 1);
    }
}

// ---------------- Screens ----------------

static void draw_title(void)
{
    draw_starfield(COL_MENU_BG);

    // Horizon glow
    gfx_rect(0, 196, DISPLAY_WIDTH, 44, KA_RGB(32, 0, 64));
    gfx_rect(0, 196, DISPLAY_WIDTH, 2, COL_MAGENTA);

    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 34, "KARDIUM", COL_HIGHLIGHT, COL_RED, 5);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 76, "ARCADE", COL_CYAN, COL_TEXT_SHADOW, 3);
    gfx_text_centered(DISPLAY_WIDTH / 2, 106, "BOUNTY HUNTER SHOWDOWN", COL_TEXT_DIM, 1);

    // Two hunters facing off
    art_draw_fighter(36, 136, 0, false, POSE_STAND, false, 3, FIGHTER_NORMAL);
    art_draw_fighter(DISPLAY_WIDTH - 36 - 48, 136, 3, false, POSE_STAND, true, 3, FIGHTER_NORMAL);

    if (blink(30)) gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 150, "PRESS ANY BUTTON", COL_TEXT, COL_TEXT_SHADOW, 1);
    draw_controller_status(220);
}

#define CARD_W   64
#define CARD_H   60
#define CARD_GAP 10
#define CARD_Y   28
static int card_x(int i) { return (DISPLAY_WIDTH - (NUM_CHARACTERS * CARD_W + (NUM_CHARACTERS - 1) * CARD_GAP)) / 2 + i * (CARD_W + CARD_GAP); }

static void draw_select_panel(int p)
{
    int x0 = p == 0 ? 6 : 164, w = 150, y0 = 98, h = 128;
    uint8_t pc = player_color(p);
    gfx_rect(x0, y0, w, h, COL_PANEL);
    gfx_frame(x0, y0, w, h, 2, G.ready[p] ? COL_READY : pc);

    char buf[24];
    snprintf(buf, sizeof buf, "PLAYER %d", p + 1);
    gfx_text_centered(x0 + w / 2, y0 + 6, buf, pc, 1);

    if (!G.connected[p]) {
        gfx_text_centered(x0 + w / 2, y0 + 50, "CONNECT", COL_TEXT_DIM, 2);
        gfx_text_centered(x0 + w / 2, y0 + 70, "CONTROLLER", COL_TEXT_DIM, 2);
        if (blink(20)) gfx_text_centered(x0 + w / 2, y0 + 96, "SEARCHING...", COL_TEXT_DIM, 1);
        return;
    }

    int c = G.cursor[p];
    // Big preview faces the middle of the screen; hops while ready
    int hop = G.ready[p] ? (int)((G.frame % 30) * (30 - G.frame % 30) / 40) : 0;
    pose_t pose = hop > 2 ? POSE_JUMP : POSE_STAND;
    art_draw_fighter(x0 + w / 2 - 24, y0 + 18 - hop, c, uses_alt(p), pose, p == 1, 3, FIGHTER_NORMAL);
    gfx_rect(x0 + w / 2 - 20, y0 + 79, 40, 2, COL_PANEL_EDGE);   // floor shadow

    if (!G.ready[p]) {
        gfx_text(x0 + 8, y0 + 46, "<", blink(16) ? COL_HIGHLIGHT : COL_TEXT_DIM, 2);
        gfx_text(x0 + w - 18, y0 + 46, ">", blink(16) ? COL_HIGHLIGHT : COL_TEXT_DIM, 2);
    }
    gfx_text_centered(x0 + w / 2, y0 + 86, g_characters[c].name, COL_TEXT, 2);
    gfx_text_centered(x0 + w / 2, y0 + 104, g_characters[c].title, COL_TEXT_DIM, 1);

    if (G.ready[p])     gfx_text_centered(x0 + w / 2, y0 + 116, "READY!", COL_READY, 1);
    else if (blink(24)) gfx_text_centered(x0 + w / 2, y0 + 116, "SHOOT TO LOCK IN", COL_HIGHLIGHT, 1);
}

static void draw_char_select(void)
{
    gfx_clear(COL_MENU_BG);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 6, "CHOOSE YOUR FIGHTER", COL_HIGHLIGHT, COL_RED, 2);

    for (int i = 0; i < NUM_CHARACTERS; i++) {
        int x = card_x(i);
        gfx_rect(x, CARD_Y, CARD_W, CARD_H, COL_PANEL);
        bool p1 = G.connected[0] && G.cursor[0] == i;
        bool p2 = G.connected[1] && G.cursor[1] == i;
        if (p1 && p2) {
            gfx_frame(x - 3, CARD_Y - 3, CARD_W + 6, CARD_H + 6, 2, COL_P1);
            gfx_frame(x, CARD_Y, CARD_W, CARD_H, 2, COL_P2);
        } else if (p1 || p2) {
            gfx_frame(x - 2, CARD_Y - 2, CARD_W + 4, CARD_H + 4, 2, p1 ? COL_P1 : COL_P2);
        } else {
            gfx_frame(x, CARD_Y, CARD_W, CARD_H, 1, COL_PANEL_EDGE);
        }
        art_draw_fighter(x + CARD_W / 2 - 16, CARD_Y + 6, i, false, POSE_STAND, false, 2, FIGHTER_NORMAL);
        gfx_text_centered(x + CARD_W / 2, CARD_Y + CARD_H - 11, g_characters[i].name, COL_TEXT, 1);
        if (p1) gfx_text(x + 3, CARD_Y + 3, "1P", COL_P1, 1);
        if (p2) gfx_text(x + CARD_W - 14, CARD_Y + 3, "2P", COL_P2, 1);
    }

    draw_select_panel(0);
    draw_select_panel(1);
    gfx_text_centered(DISPLAY_WIDTH / 2, 230, "< > PICK   SHOOT READY   CROUCH BACK", COL_TEXT_DIM, 1);

    if (G.ready[0] && G.ready[1]) {
        gfx_rect(0, 148, DISPLAY_WIDTH, 22, COL_BANNER);
        gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 152, "GET READY!", COL_HIGHLIGHT, COL_RED, 2);
    }
}

static void draw_stage_select(void)
{
    draw_starfield(COL_MENU_BG);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 8, "SELECT STAGE", COL_HIGHLIGHT, COL_RED, 2);

    for (int i = 0; i < NUM_STAGES; i++) {
        int x = 16 + i * 104, y = 36;
        bool sel = i == G.stage;
        gfx_frame(x - 3, y - 3, 86, 66, sel ? 3 : 1, sel ? COL_HIGHLIGHT : COL_PANEL_EDGE);
        stage_draw_thumbnail(i, x, y);
        char num[4];
        snprintf(num, sizeof num, "%d", i + 1);
        gfx_text_centered(x + 40, y + 66, num, sel ? COL_HIGHLIGHT : COL_TEXT_DIM, 1);
    }
    // Arrow over the selected stage
    int ax = 16 + G.stage * 104 + 40;
    int bob = blink(15) ? 1 : 0;
    gfx_rect(ax - 3, 26 + bob, 7, 1, COL_HIGHLIGHT);
    gfx_rect(ax - 2, 27 + bob, 5, 1, COL_HIGHLIGHT);
    gfx_rect(ax - 1, 28 + bob, 3, 1, COL_HIGHLIGHT);

    const stage_t *s = &g_stages[G.stage];
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 120, s->name, COL_TEXT, COL_TEXT_SHADOW, 2);
    gfx_text_centered(DISPLAY_WIDTH / 2, 140, s->tagline, COL_TEXT_DIM, 1);

    // The matchup
    gfx_rect(0, 156, DISPLAY_WIDTH, 60, COL_PANEL);
    art_draw_fighter(70, 160, G.cursor[0], uses_alt(0), POSE_STAND, false, 2, FIGHTER_NORMAL);
    art_draw_fighter(DISPLAY_WIDTH - 70 - 32, 160, G.cursor[1], uses_alt(1), POSE_STAND, true, 2, FIGHTER_NORMAL);
    gfx_text_centered(86, 204, g_characters[G.cursor[0]].name, COL_P1, 1);
    gfx_text_centered(DISPLAY_WIDTH - 86, 204, g_characters[G.cursor[1]].name, COL_P2, 1);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 174, "VS", COL_RED, COL_TEXT_SHADOW, 3);

    if (!both_connected()) {
        gfx_text_centered(DISPLAY_WIDTH / 2, 222, "WAITING FOR BOTH CONTROLLERS", COL_HP_LOW, 1);
    } else {
        gfx_text_centered(DISPLAY_WIDTH / 2, 222, "< > CHOOSE   SHOOT FIGHT   CROUCH BACK", COL_TEXT_DIM, 1);
    }
}

static void draw_victory(void)
{
    int w = G.last_winner < 0 ? 0 : G.last_winner;
    uint8_t pc = player_color(w);
    gfx_clear(COL_MENU_BG);

    // Spotlight: a widening cone from the top
    for (int y = 0; y < 200; y++) {
        int half = 20 + y / 3;
        gfx_rect(DISPLAY_WIDTH / 2 - half, y, half * 2, 1, (y & 1) ? KA_RGB(32, 32, 96) : KA_RGB(0, 0, 64));
    }
    gfx_rect(DISPLAY_WIDTH / 2 - 70, 196, 140, 6, KA_RGB(64, 64, 128));   // podium
    gfx_rect(DISPLAY_WIDTH / 2 - 70, 196, 140, 1, pc);

    // Winner hops, facing the crowd
    uint32_t t = G.frame % 36;
    int hop = (int)(t * (36 - t) / 12);
    pose_t pose = hop > 4 ? POSE_JUMP : POSE_STAND;
    art_draw_fighter(DISPLAY_WIDTH / 2 - 32, 116 - hop, G.cursor[w], uses_alt(w), pose, false, 4, FIGHTER_NORMAL);

    for (int i = 0; i < NUM_CONFETTI; i++) {
        const confetti_t *c = &G.confetti[i];
        bool wide = ((G.frame >> 3) + c->phase) & 1;     // flutter
        gfx_rect(c->x, c->y, wide ? 3 : 1, wide ? 1 : 3, c->color);
    }

    char buf[24];
    snprintf(buf, sizeof buf, "PLAYER %d WINS!", w + 1);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 12, buf, pc, COL_TEXT_SHADOW, 3);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 44, g_characters[G.cursor[w]].name, COL_HIGHLIGHT, COL_TEXT_SHADOW, 2);

    snprintf(buf, sizeof buf, "%d - %d", G.last_wins[0], G.last_wins[1]);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 66, buf, COL_TEXT, COL_TEXT_SHADOW, 3);
    gfx_text(DISPLAY_WIDTH / 2 - 80, 72, "P1", COL_P1, 2);
    gfx_text(DISPLAY_WIDTH / 2 + 58, 72, "P2", COL_P2, 2);

    if (G.state_timer >= VICTORY_LOCK_FRAMES && blink(30)) {
        gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 214, "PRESS ANY BUTTON", COL_TEXT, COL_TEXT_SHADOW, 1);
    }
}

void game_draw(uint8_t *fb)
{
    gfx_begin(fb);
    switch (G.state) {
        case GS_TITLE:        draw_title();        break;
        case GS_CHAR_SELECT:  draw_char_select();  break;
        case GS_STAGE_SELECT: draw_stage_select(); break;
        case GS_FIGHT:        fight_draw();        break;
        case GS_VICTORY:      draw_victory();      break;
    }
}

// ---------------- Getters for firmware ----------------

bool game_in_match(void) { return G.state == GS_FIGHT; }
bool game_is_over(void)  { return G.state == GS_VICTORY; }
int  game_winner(void)   { return G.state == GS_VICTORY ? G.last_winner : -1; }

int game_round_wins(int player_idx)
{
    if (player_idx < 0 || player_idx >= NUM_PLAYERS) return 0;
    return G.state == GS_FIGHT ? fight_round_wins(player_idx) : G.last_wins[player_idx];
}
