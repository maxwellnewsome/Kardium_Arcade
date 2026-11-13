// console/game_stages.c
// Platform layouts and placeholder backgrounds for the three stages.
//
// Layout rules (see physics constants in game_internal.h): the jump apex is ~56 px,
// so every platform is at most 40 px above something you can stand on, with at most
// ~48 px of horizontal gap from a lower platform's edge.

#include "display.h"
#include "game_colors.h"
#include "game_gfx.h"
#include "game_stages.h"

#define FLOOR { 0, STAGE_FLOOR_Y, DISPLAY_WIDTH, true }

const stage_t g_stages[NUM_STAGES] = {
    {
        .name = "ORBITAL STATION",
        .tagline = "CLASSIC TIERS. CONTROL THE TOP.",
        .plats = {
            FLOOR,
            {  80, 176, 160, false },   // wide center step
            {  32, 136,  64, false },   // left wing
            { 224, 136,  64, false },   // right wing
            { 128,  96,  64, false },   // summit
        },
        .num_plats = 5,
        .spawn_x = { 40, 268 },
    },
    {
        .name = "RED CANYON",
        .tagline = "CLIFF LEDGES AND A HIGH BRIDGE.",
        .plats = {
            FLOOR,
            {   0, 176,  72, false },   // left low ledge
            { 248, 176,  72, false },   // right low ledge
            {   0, 136,  40, false },   // left high ledge
            { 280, 136,  40, false },   // right high ledge
            { 120, 136,  80, false },   // floating rock
            {  96,  96, 128, false },   // bridge
        },
        .num_plats = 7,
        .spawn_x = { 90, 218 },
    },
    {
        .name = "NEON ROOFTOPS",
        .tagline = "OPEN MIDDLE. HIGH PERCHES.",
        .plats = {
            FLOOR,
            {   8, 176,  64, false },   // left awning
            { 248, 176,  64, false },   // right awning
            { 112, 136,  96, false },   // center billboard
            {  48,  96,  32, false },   // left antenna perch
            { 240,  96,  32, false },   // right antenna perch
        },
        .num_plats = 6,
        .spawn_x = { 40, 268 },
    },
};

typedef struct {
    uint8_t top, body, dark, floor;
} plat_colors_t;

static const plat_colors_t plat_colors[NUM_STAGES] = {
    { COL_ST1_PLAT_TOP, COL_ST1_PLAT, COL_ST1_PLAT_D, COL_ST1_FLOOR },
    { COL_ST2_PLAT_TOP, COL_ST2_PLAT, COL_ST2_PLAT_D, COL_ST2_FLOOR },
    { COL_ST3_PLAT_TOP, COL_ST3_PLAT, COL_ST3_PLAT_D, COL_ST3_FLOOR },
};

// Mesa skylines for the canyon, one height per 16 px column (17 columns)
static const uint8_t mesa_far[17]  = { 120,118,118,140,150,150,104,100,100,130,150,150,112,108,108,136,140 };
static const uint8_t mesa_near[17] = { 160,150,150,150,190,200,200,176,170,200,200,190,150,146,146,160,166 };

// Rooftops: { x, width, top } for far and near buildings
static const int16_t bldg_far[][3]  = {
    { 0,30,110 }, { 26,24,80 }, { 52,34,120 }, { 88,22,70 }, { 112,30,100 }, { 146,20,60 },
    { 168,36,96 }, { 206,26,76 }, { 234,30,112 }, { 266,22,84 }, { 290,30,104 },
};
static const int16_t bldg_near[][3] = {
    { 0,44,150 }, { 48,30,130 }, { 82,40,160 }, { 126,28,140 }, { 158,46,124 },
    { 208,30,156 }, { 242,36,136 }, { 282,38,150 },
};

static uint32_t hash32(uint32_t v)
{
    v ^= v >> 16; v *= 0x7feb352dU;
    v ^= v >> 15; v *= 0x846ca68bU;
    v ^= v >> 16;
    return v;
}

// Checkerboard of color c over rows [y0, y1): softens band edges in RGB332 gradients
static void dither_rows(int y0, int y1, uint8_t c)
{
    for (int y = y0; y < y1; y++) {
        for (int x = (y & 1); x < DISPLAY_WIDTH; x += 2) gfx_pixel(x, y, c);
    }
}

static void sky(const uint8_t *bands, const int16_t *edges, int n)
{
    // bands[i] fills [edges[i], edges[i+1]); 4-row dither at each boundary
    for (int i = 0; i < n; i++) {
        gfx_rows(edges[i], edges[i + 1], bands[i]);
        if (i > 0) dither_rows(edges[i], edges[i] + 4, bands[i - 1]);
    }
}

static void draw_station_bg(uint32_t frame)
{
    static const uint8_t bands[] = { COL_ST1_SKY0, COL_ST1_SKY1, COL_ST1_SKY2 };
    static const int16_t edges[] = { 0, 90, 170, STAGE_FLOOR_Y };
    sky(bands, edges, 3);

    for (uint32_t i = 0; i < 60; i++) {
        uint32_t h = hash32(i + 1);
        int x = (int)(h % DISPLAY_WIDTH);
        int y = (int)((h >> 9) % 200);
        bool bright = ((frame >> 4) + i) % 9 != 0;
        gfx_pixel(x, y, bright ? COL_ST1_STAR : COL_ST1_STAR_DIM);
    }

    // Banded gas giant
    const int cx = 262, cy = 58, r = 34;
    for (int dy = -r; dy <= r; dy++) {
        int ady = dy < 0 ? -dy : dy;
        int dx = 0;
        while ((dx + 1) * (dx + 1) + ady * ady <= r * r) dx++;
        uint8_t c = (((dy + r) / 7) & 1) ? COL_ST1_PLANET_D : COL_ST1_PLANET;
        gfx_rect(cx - dx, cy + dy, 2 * dx + 1, 1, c);
    }
    gfx_rect(cx - r - 16, cy + 3, 2 * r + 33, 2, COL_ST1_RING);
}

static void draw_canyon_bg(void)
{
    static const uint8_t bands[] = { COL_ST2_SKY0, COL_ST2_SKY1, COL_ST2_SKY2, COL_ST2_SKY3 };
    static const int16_t edges[] = { 0, 50, 100, 140, STAGE_FLOOR_Y };
    sky(bands, edges, 4);

    gfx_circle(200, 112, 24, COL_ST2_SUN);
    for (int i = 0; i < 17; i++) {
        gfx_rect(i * 16 + 8, mesa_far[i], 16, STAGE_FLOOR_Y - mesa_far[i], COL_ST2_MESA_FAR);
    }
    for (int i = 0; i < 17; i++) {
        gfx_rect(i * 16, mesa_near[i], 16, STAGE_FLOOR_Y - mesa_near[i], COL_ST2_MESA);
    }
}

static void draw_rooftops_bg(uint32_t frame)
{
    static const uint8_t bands[] = { COL_ST3_SKY0, COL_ST3_SKY1, COL_ST3_SKY2 };
    static const int16_t edges[] = { 0, 70, 150, STAGE_FLOOR_Y };
    sky(bands, edges, 3);

    gfx_circle(64, 40, 14, COL_ST3_MOON);
    gfx_circle(70, 36, 12, COL_ST3_SKY0);   // crescent bite

    for (unsigned i = 0; i < sizeof bldg_far / sizeof bldg_far[0]; i++) {
        gfx_rect(bldg_far[i][0], bldg_far[i][2], bldg_far[i][1], STAGE_FLOOR_Y - bldg_far[i][2], COL_ST3_BLDG_FAR);
    }
    for (unsigned i = 0; i < sizeof bldg_near / sizeof bldg_near[0]; i++) {
        int bx = bldg_near[i][0], bw = bldg_near[i][1], by = bldg_near[i][2];
        gfx_rect(bx, by, bw, STAGE_FLOOR_Y - by, COL_ST3_BLDG);
        // Window grid; a few flicker slowly
        for (int wy = by + 6; wy < STAGE_FLOOR_Y - 4; wy += 8) {
            for (int wx = bx + 4; wx + 3 <= bx + bw - 3; wx += 7) {
                uint32_t h = hash32((uint32_t)(wx * 977 + wy * 31));
                bool lit = (h % 5) < 2;
                if ((h % 23) == 0 && ((frame >> 5) + h) % 4 == 0) lit = !lit;
                if (lit) gfx_rect(wx, wy, 3, 4, COL_ST3_WINDOW);
            }
        }
    }
}

static void draw_platforms(int stage)
{
    const stage_t *s = &g_stages[stage];
    const plat_colors_t *pc = &plat_colors[stage];
    for (int i = 0; i < s->num_plats; i++) {
        const platform_t *p = &s->plats[i];
        if (p->solid) {
            gfx_rect(p->x, p->y, p->w, DISPLAY_HEIGHT - p->y, pc->floor);
            gfx_rect(p->x, p->y, p->w, 2, pc->top);
            for (int y = p->y + 8; y < DISPLAY_HEIGHT; y += 8) gfx_rect(p->x, y, p->w, 1, pc->dark);
            for (int x = p->x + ((p->y / 8) & 1) * 8; x < p->x + p->w; x += 16) {
                gfx_rect(x, p->y + 2, 1, DISPLAY_HEIGHT - p->y - 2, pc->dark);
            }
        } else {
            gfx_rect(p->x, p->y, p->w, PLATFORM_THICK, pc->body);
            gfx_rect(p->x, p->y, p->w, 2, pc->top);
            gfx_rect(p->x, p->y + PLATFORM_THICK - 1, p->w, 1, pc->dark);
            gfx_rect(p->x, p->y + 2, 1, PLATFORM_THICK - 2, pc->dark);
            gfx_rect(p->x + p->w - 1, p->y + 2, 1, PLATFORM_THICK - 2, pc->dark);
        }
    }
}

void stage_draw(int stage, uint32_t frame)
{
    if (stage < 0 || stage >= NUM_STAGES) stage = 0;
    switch (stage) {
        case 0: draw_station_bg(frame); break;
        case 1: draw_canyon_bg();       break;
        default: draw_rooftops_bg(frame); break;
    }
    draw_platforms(stage);
}

void stage_draw_thumbnail(int stage, int x, int y)
{
    static const uint8_t sky_top[NUM_STAGES] = { COL_ST1_SKY0, COL_ST2_SKY1, COL_ST3_SKY1 };
    static const uint8_t sky_low[NUM_STAGES] = { COL_ST1_SKY2, COL_ST2_SKY3, COL_ST3_SKY2 };
    if (stage < 0 || stage >= NUM_STAGES) stage = 0;

    const stage_t *s = &g_stages[stage];
    const plat_colors_t *pc = &plat_colors[stage];
    gfx_rect(x, y, 80, 30, sky_top[stage]);
    gfx_rect(x, y + 30, 80, 30, sky_low[stage]);
    for (int i = 0; i < s->num_plats; i++) {
        const platform_t *p = &s->plats[i];
        int h = p->solid ? (DISPLAY_HEIGHT - p->y) / 4 : 2;
        gfx_rect(x + p->x / 4, y + p->y / 4, p->w / 4, h, p->solid ? pc->floor : pc->body);
        gfx_rect(x + p->x / 4, y + p->y / 4, p->w / 4, 1, pc->top);
    }
}
