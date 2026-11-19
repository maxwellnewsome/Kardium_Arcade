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
#include "sound.h"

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
    bool         connected[NUM_PLAYERS];   // slot is playable: a real controller OR the CPU
    bool         real[NUM_PLAYERS];        // a real controller is connected to this slot
    bool         cpu[NUM_PLAYERS];         // slot is played by the CPU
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
    int          last_stage;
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
bool    input_is_cpu(int p)    { return G.cpu[p]; }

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

// With only one controller connected, the CPU plays the empty slot. If the second
// controller connects, it takes that slot over from the CPU.
static void read_inputs(void)
{
    Controller_input_t in[NUM_PLAYERS] = {0};
    for (int p = 0; p < NUM_PLAYERS; p++) {
        bool was_real = G.real[p];
        G.prev[p] = G.held[p];
        G.real[p] = console_get_input(p, &in[p]);
        if (G.real[p] != was_real) sound_play(G.real[p] ? SFX_CONNECT : SFX_DISCONNECT);
        if (in[p].buttons) G.rng ^= (uint32_t)in[p].buttons << ((G.frame & 7) * 4);   // stir in human timing
    }
    for (int p = 0; p < NUM_PLAYERS; p++) {
        G.cpu[p] = !G.real[p] && G.real[1 - p];
        G.connected[p] = G.real[p] || G.cpu[p];
        if (G.real[p])                           G.held[p] = in[p].buttons & BTN_ANY;
        else if (G.cpu[p] && G.state == GS_FIGHT) G.held[p] = fight_cpu_input(p) & BTN_ANY;
        else                                     G.held[p] = 0;   // CPU presses nothing in menus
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
    G.last_stage = fight_stage();
    for (int p = 0; p < NUM_PLAYERS; p++) G.last_wins[p] = fight_round_wins(p);
    for (int i = 0; i < NUM_CONFETTI; i++) {
        static const uint8_t colors[] = { COL_KARDIUM_RED, COL_YELLOW, COL_GREEN, COL_CYAN, COL_PINK, COL_ORANGE, COL_WHITE };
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
    art_init();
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
            if (pr & BTN_CROUCH) { G.ready[p] = false; sound_play(SFX_BACK); }
            continue;
        }
        if (pr & BTN_LEFT)  { G.cursor[p] = (G.cursor[p] + NUM_CHARACTERS - 1) % NUM_CHARACTERS; sound_play(SFX_BLIP); }
        if (pr & BTN_RIGHT) { G.cursor[p] = (G.cursor[p] + 1) % NUM_CHARACTERS; sound_play(SFX_BLIP); }
        if (pr & BTN_CONFIRM) { G.ready[p] = true; sound_play(SFX_CONFIRM); }
        if (pr & BTN_CROUCH) { sound_play(SFX_BACK); enter(GS_TITLE); return; }
    }

    // CPU picks a random fighter once the human locks in, and un-readies if they back out
    for (int p = 0; p < NUM_PLAYERS; p++) {
        if (!G.cpu[p]) continue;
        bool human_ready = G.ready[1 - p];
        if (human_ready && !G.ready[p]) {
            G.cursor[p] = (int)(game_rand() % NUM_CHARACTERS);
            G.ready[p] = true;
            sound_play(SFX_CONFIRM);
        } else if (!human_ready) {
            G.ready[p] = false;
        }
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
        if (pr & BTN_LEFT)  { G.stage = (G.stage + NUM_STAGES - 1) % NUM_STAGES; sound_play(SFX_BLIP); }
        if (pr & BTN_RIGHT) { G.stage = (G.stage + 1) % NUM_STAGES; sound_play(SFX_BLIP); }
        if (pr & BTN_CROUCH) { sound_play(SFX_BACK); enter_char_select(); return; }
        if ((pr & BTN_CONFIRM) && both_connected()) {
            fight_begin(G.stage, G.cursor);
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
    if (G.state_timer >= VICTORY_LOCK_FRAMES && any_pressed()) { sound_play(SFX_CONFIRM); enter_char_select(); }
}

void game_update(void)
{
    G.frame++;
    G.state_timer++;
    read_inputs();

    switch (G.state) {
        case GS_TITLE:
            if (any_pressed()) { sound_play(SFX_CONFIRM); enter_char_select(); }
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

    // Background music follows the screen: menus = lobby loop, fight = none (effects only),
    // winner screen = fanfare. Same track every frame = it just keeps playing.
    switch (G.state) {
        case GS_FIGHT:   sound_music(MUSIC_NONE);    break;
        case GS_VICTORY: sound_music(MUSIC_VICTORY); break;
        default:         sound_music(MUSIC_LOBBY);   break;
    }
}

// ---------------- Drawing helpers ----------------

static uint8_t player_color(int p) { return p == 0 ? COL_P1 : COL_P2; }

static bool blink(uint32_t period) { return (G.frame / period) & 1; }

// Slate card with a thin border, like the panels on the character sheets
static void panel(int x, int y, int w, int h, uint8_t accent)
{
    gfx_rect(x, y, w, h, COL_SLATE);
    gfx_frame(x, y, w, h, 1, COL_SLATE_EDGE);
    if (accent != COL_SLATE) gfx_rect(x, y, w, 2, accent);
}

static void title_bar(const char *text)
{
    gfx_rect(0, 0, DISPLAY_WIDTH, 22, COL_SLATE_DARK);
    gfx_rect(0, 22, DISPLAY_WIDTH, 1, COL_KARDIUM_RED);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 4, text, COL_TEXT, COL_TEXT_SHADOW, 2);
}

static void draw_controller_status(int y)
{
    for (int p = 0; p < NUM_PLAYERS; p++) {
        int cx = p == 0 ? 80 : 240;
        char buf[24];
        snprintf(buf, sizeof buf, "P%d %s", p + 1, G.cpu[p] ? "CPU" : G.connected[p] ? "CONNECTED" : "SEARCHING...");
        int w = gfx_text_width(buf, 1) + 14;
        panel(cx - w / 2, y - 3, w, 13, COL_SLATE);
        gfx_rect(cx - w / 2 + 3, y + 1, 4, 4, G.connected[p] ? COL_READY : COL_TEXT_DIM);
        gfx_text(cx - w / 2 + 10, y, buf, G.connected[p] ? player_color(p) : COL_TEXT_DIM, 1);
    }
}

// ---------------- Screens ----------------

static void draw_title(void)
{
    // The Atrium, dimmed, behind the whole roster
    stage_draw(STAGE_ATRIUM, G.frame, art_lut_dim(2));

    const sprite_t *logo = &g_spr_logo;
    int lx = DISPLAY_WIDTH / 2 - logo->w / 2;
    panel(lx - 10, 8, logo->w + 20, logo->h + 34, COL_KARDIUM_RED);
    gfx_blit(lx, 14, logo, false, 1, NULL);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 18 + logo->h, "ARCADE", COL_TEXT, COL_TEXT_SHADOW, 2);

    // Roster lineup along the bottom: the in-game sprites at 4x, facing the middle
    for (int i = 0; i < NUM_CHARACTERS; i++) {
        art_draw_fighter(40 + i * 80, DISPLAY_HEIGHT - 22, i, ANIM_IDLE, i >= NUM_CHARACTERS / 2,
                         FIGHTER_NORMAL, COL_OUTLINE, 4);
    }

    if (blink(30)) {
        gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 82 + logo->h - 30, "PRESS ANY BUTTON", COL_HIGHLIGHT, COL_TEXT_SHADOW, 1);
    }
    draw_controller_status(DISPLAY_HEIGHT - 12);
}

#define CARD_W   52
#define CARD_H   56
#define CARD_GAP 8
#define CARD_Y   28
static int card_x(int i) { return (DISPLAY_WIDTH - (NUM_CHARACTERS * CARD_W + (NUM_CHARACTERS - 1) * CARD_GAP)) / 2 + i * (CARD_W + CARD_GAP); }

static void draw_select_panel(int p)
{
    int x0 = p == 0 ? 4 : 162, w = 154, y0 = 90, h = 146;
    uint8_t pc = player_color(p);
    panel(x0, y0, w, h, G.ready[p] ? COL_READY : pc);

    char buf[24];
    if (G.cpu[p]) snprintf(buf, sizeof buf, "CPU");
    else          snprintf(buf, sizeof buf, "PLAYER %d", p + 1);
    gfx_text(x0 + 6, y0 + 6, buf, pc, 1);

    if (G.cpu[p] && !G.ready[p]) {
        gfx_text_centered(x0 + w / 2, y0 + 56, "CPU PICKS", COL_TEXT_DIM, 2);
        gfx_text_centered(x0 + w / 2, y0 + 76, "AFTER YOU", COL_TEXT_DIM, 2);
        return;
    }

    if (!G.connected[p]) {
        gfx_text_centered(x0 + w / 2, y0 + 56, "CONNECT", COL_TEXT_DIM, 2);
        gfx_text_centered(x0 + w / 2, y0 + 76, "CONTROLLER", COL_TEXT_DIM, 2);
        if (blink(20)) gfx_text_centered(x0 + w / 2, y0 + 102, "SEARCHING...", COL_TEXT_DIM, 1);
        return;
    }

    int c = G.cursor[p];
    const character_art_t *art = &g_char_art[c];

    // The in-game sprite at 3x on the left, facing the middle; hops when locked in
    int hop = G.ready[p] ? (int)((G.frame % 30) * (30 - G.frame % 30) / 40) : 0;
    gfx_rect(x0 + 8, y0 + h - 8, 50, 2, COL_SLATE_EDGE);
    art_draw_fighter(x0 + 33, y0 + h - 10 - hop, c, ANIM_IDLE, p == 1, FIGHTER_NORMAL, COL_OUTLINE, 3);

    // Info column on the right
    int ix = x0 + 66;
    gfx_text(ix, y0 + 22, g_characters[c].name, COL_TEXT, 2);
    gfx_text(ix, y0 + 44, "WEAPON", COL_TEXT_DIM, 1);
    gfx_rect(ix, y0 + 55, 30, 24, COL_SLATE_DARK);
    gfx_blit(ix + 15 - art->item.w, y0 + 67 - art->item.h, &art->item, false, 2, NULL);
    gfx_blit(ix + 40, y0 + 67 - art->projectile.h, &art->projectile, false, 2, NULL);
    gfx_text(ix, y0 + 84, g_characters[c].weapon, COL_HIGHLIGHT, 1);

    if (G.ready[p]) {
        gfx_text(ix, y0 + 108, "READY!", COL_READY, 2);
        if (!G.cpu[p]) gfx_text(ix, y0 + 128, "CROUCH: UNDO", COL_TEXT_DIM, 1);
    } else {
        gfx_text(ix, y0 + 104, "< >  PICK", COL_TEXT_DIM, 1);
        if (blink(24)) gfx_text(ix, y0 + 116, "SHOOT: LOCK IN", COL_HIGHLIGHT, 1);
        gfx_text(ix, y0 + 128, "CROUCH: BACK", COL_TEXT_DIM, 1);
    }
}

static void draw_char_select(void)
{
    gfx_clear(COL_SLATE_DARK);
    title_bar("CHOOSE YOUR FIGHTER");

    for (int i = 0; i < NUM_CHARACTERS; i++) {
        int x = card_x(i);
        bool p1 = G.connected[0] && G.cursor[0] == i;
        bool p2 = G.connected[1] && G.cursor[1] == i;
        panel(x, CARD_Y, CARD_W, CARD_H, COL_SLATE);
        if (p1 && p2) {
            gfx_frame(x - 3, CARD_Y - 3, CARD_W + 6, CARD_H + 6, 2, COL_P1);
            gfx_frame(x, CARD_Y, CARD_W, CARD_H, 2, COL_P2);
        } else if (p1 || p2) {
            gfx_frame(x - 2, CARD_Y - 2, CARD_W + 4, CARD_H + 4, 2, p1 ? COL_P1 : COL_P2);
        }
        const sprite_t *pt = &g_char_art[i].portrait;
        bool chosen = p1 || p2;
        gfx_blit(x + (CARD_W - pt->w) / 2, CARD_Y + 3, pt, false, 1, chosen ? NULL : art_lut_dim(1));
        gfx_text_centered(x + CARD_W / 2, CARD_Y + CARD_H - 11, g_characters[i].name, chosen ? COL_TEXT : COL_TEXT_DIM, 1);
        if (p1) gfx_text_shadow(x + 3, CARD_Y + 4, "1P", COL_P1, COL_TEXT_SHADOW, 1);
        if (p2) gfx_text_shadow(x + CARD_W - 14, CARD_Y + 4, "2P", COL_P2, COL_TEXT_SHADOW, 1);
    }

    draw_select_panel(0);
    draw_select_panel(1);

    if (G.ready[0] && G.ready[1]) {
        gfx_rect(0, 150, DISPLAY_WIDTH, 24, COL_SLATE);
        gfx_rect(0, 150, DISPLAY_WIDTH, 1, COL_KARDIUM_RED);
        gfx_rect(0, 173, DISPLAY_WIDTH, 1, COL_KARDIUM_RED);
        gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 155, "GET READY!", COL_HIGHLIGHT, COL_TEXT_SHADOW, 2);
    }
}

static void draw_stage_select(void)
{
    // Live preview of the highlighted stage behind everything
    stage_draw(G.stage, G.frame, art_lut_dim(2));
    title_bar("SELECT STAGE");

    for (int i = 0; i < NUM_STAGES; i++) {
        int x = 16 + i * 104, y = 36;
        bool sel = i == G.stage;
        gfx_frame(x - 3, y - 3, STAGE_THUMB_W + 6, STAGE_THUMB_H + 6, sel ? 2 : 1,
                  sel ? COL_HIGHLIGHT : COL_SLATE_EDGE);
        stage_draw_thumbnail(i, x, y, sel ? NULL : art_lut_dim(2));
    }
    int ax = 16 + G.stage * 104 + STAGE_THUMB_W / 2;
    int bob = blink(15) ? 1 : 0;
    gfx_rect(ax - 3, 101 + bob, 7, 1, COL_HIGHLIGHT);
    gfx_rect(ax - 2, 102 + bob, 5, 1, COL_HIGHLIGHT);
    gfx_rect(ax - 1, 103 + bob, 3, 1, COL_HIGHLIGHT);

    const stage_t *s = &g_stages[G.stage];
    panel(20, 110, DISPLAY_WIDTH - 40, 36, COL_KARDIUM_RED);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 117, s->name, COL_TEXT, COL_TEXT_SHADOW, 2);
    gfx_text_centered(DISPLAY_WIDTH / 2, 135, s->tagline, COL_TEXT_DIM, 1);

    // The matchup
    panel(20, 154, DISPLAY_WIDTH - 40, 62, COL_SLATE);
    for (int p = 0; p < NUM_PLAYERS; p++) {
        const sprite_t *pt = &g_char_art[G.cursor[p]].portrait;
        int px = p == 0 ? 40 : DISPLAY_WIDTH - 40 - pt->w;
        gfx_rect(px - 2, 158, pt->w + 4, pt->h + 4, player_color(p));
        gfx_blit(px, 160, pt, false, 1, NULL);
        int tx = p == 0 ? px + pt->w + 8 : px - 8 - gfx_text_width(g_characters[G.cursor[p]].name, 1);
        gfx_text(tx, 172, g_characters[G.cursor[p]].name, player_color(p), 1);
    }
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 172, "VS", COL_KARDIUM_RED, COL_WHITE, 3);

    if (!both_connected()) {
        gfx_text_centered(DISPLAY_WIDTH / 2, 226, "WAITING FOR BOTH CONTROLLERS", COL_HP_LOW, 1);
    } else {
        gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 226, "< > CHOOSE   SHOOT FIGHT   CROUCH BACK", COL_TEXT, COL_TEXT_SHADOW, 1);
    }
}

static void draw_victory(void)
{
    int w = G.last_winner < 0 ? 0 : G.last_winner;
    int c = G.cursor[w];
    uint8_t pc = player_color(w);
    stage_draw(G.last_stage, G.frame, art_lut_dim(3));

    // Spotlight cone over the winner, dithered so it reads as light, not a shape
    for (int y = 0; y < 214; y++) {
        int half = 18 + y / 4;
        for (int x = DISPLAY_WIDTH / 2 - half + (y & 1); x < DISPLAY_WIDTH / 2 + half; x += 2) {
            gfx_pixel(x, y, COL_SPOTLIGHT);
        }
    }
    gfx_rect(DISPLAY_WIDTH / 2 - 50, 212, 100, 8, COL_SLATE);   // podium
    gfx_rect(DISPLAY_WIDTH / 2 - 50, 212, 100, 2, pc);

    // Winner's in-game sprite at 5x, hopping on the podium
    uint32_t t = G.frame % 40;
    int hop = (int)(t * (40 - t) / 40);
    art_draw_fighter(DISPLAY_WIDTH / 2, 212 - hop, c, ANIM_IDLE, false, FIGHTER_NORMAL, COL_OUTLINE, 5);

    for (int i = 0; i < NUM_CONFETTI; i++) {
        const confetti_t *cf = &G.confetti[i];
        bool wide = ((G.frame >> 3) + cf->phase) & 1;     // flutter
        gfx_rect(cf->x, cf->y, wide ? 3 : 1, wide ? 1 : 3, cf->color);
    }

    char buf[24];
    if (G.cpu[w])                   snprintf(buf, sizeof buf, "CPU WINS!");
    else if (G.cursor[0] == G.cursor[1]) snprintf(buf, sizeof buf, "PLAYER %d WINS!", w + 1);
    else                            snprintf(buf, sizeof buf, "%s WINS!", g_characters[c].name);
    panel(0, 6, DISPLAY_WIDTH, 34, COL_KARDIUM_RED);
    gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 14, buf, pc, COL_TEXT_SHADOW, 3);

    // Score with both faces
    panel(DISPLAY_WIDTH / 2 - 60, 46, 120, 28, COL_SLATE);
    for (int p = 0; p < NUM_PLAYERS; p++) {
        const sprite_t *face = &g_char_art[G.cursor[p]].face;
        int fx = p == 0 ? DISPLAY_WIDTH / 2 - 56 : DISPLAY_WIDTH / 2 + 56 - face->w;
        gfx_rect(fx - 1, 49, face->w + 2, face->h + 2, player_color(p));
        gfx_blit(fx, 50, face, false, 1, p == w ? NULL : art_lut_grey());
    }
    snprintf(buf, sizeof buf, "%d - %d", G.last_wins[0], G.last_wins[1]);
    gfx_text_centered(DISPLAY_WIDTH / 2, 53, buf, COL_TEXT, 2);

    if (G.state_timer >= VICTORY_LOCK_FRAMES && blink(30)) {
        gfx_text_centered_shadow(DISPLAY_WIDTH / 2, 226, "PRESS ANY BUTTON", COL_HIGHLIGHT, COL_TEXT_SHADOW, 1);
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
