// console/game_art.c
// Placeholder sci-fi bounty hunter art. Each fighter = a unique 6-row head,
// a shared 8-row torso (blaster in hand) and a shared 6-row leg pose.
//
// Sprite letters (facing right):
//   .  transparent        K  outline           W  white
//   P  primary color      S  primary shade     A  accent
//   V  visor / eye        F  skin              G  blaster   D  blaster/boot dark

#include "game_art.h"
#include "game_colors.h"
#include "game_gfx.h"

#define HEAD_ROWS  6
#define TORSO_ROWS 8
#define LEG_ROWS   6
#define ROW_LEN    (FIGHTER_SPR_W + 1)

_Static_assert(HEAD_ROWS + TORSO_ROWS + LEG_ROWS == FIGHTER_SPR_H, "sprite parts must add up");

const character_info_t g_characters[NUM_CHARACTERS] = {
    { "VEGA", "ARMORED MERC"  },
    { "BOLT", "COMBAT DROID"  },
    { "ZYX",  "ALIEN TRACKER" },
    { "NOVA", "ACE PILOT"     },
};

static const char heads[NUM_CHARACTERS][HEAD_ROWS][ROW_LEN] = {
    {   // VEGA: full helmet, wide visor
        "....KKKKKK......",
        "...KPPPPPPK.....",
        "..KPPPPKKKKK....",
        "..KPPPKVVVVVK...",
        "..KSPPKVVWVVK...",
        "...KSSPKKKKK....",
    },
    {   // BOLT: box head, antenna, single optic
        "......KAK.......",
        ".......K........",
        "...KKKKKKKKK....",
        "...KPPPPPKVVK...",
        "...KPPPPPKVWK...",
        "...KSSSSSSSSK...",
    },
    {   // ZYX: bulb head, big eye
        "....KKKKKK......",
        "...KFFFFFFKK....",
        "..KFFFFFKKKFK...",
        "..KFFFFKVVWKFK..",
        "..KFFFFFKKKFFK..",
        "...KKFFFFFFKK...",
    },
    {   // NOVA: swept hair, goggles
        "....KKKKKK......",
        "...KAAAAAAKK....",
        "..KAAAAFFFFFK...",
        "..KAAAFKVVWKK...",
        "..KAAFFFFFFFK...",
        "...KAKKFFFFK....",
    },
};

static const char torso[TORSO_ROWS][ROW_LEN] = {
    "...KKPPPPPKK....",
    "..KPPSPPPPPKKKK.",
    "..KPPSPPPPFFGGGK",
    "..KPPSPPPPKKDGKK",
    "..KPPSPPPPK.KK..",
    "..KAAAAAAAK.....",
    "..KSSSSSSSK.....",
    "..KSSSKSSSK.....",
};

static const char legs[NUM_POSES][LEG_ROWS][ROW_LEN] = {
    {   // stand
        "..KSSK.KSSK.....",
        "..KSSK.KSSK.....",
        "..KSSK.KSSK.....",
        "..KDDK.KDDK.....",
        "..KDDDKKDDDK....",
        "..KKKKKKKKKK....",
    },
    {   // run 1: stride
        "..KSSK.KSSK.....",
        ".KSSK...KSSK....",
        ".KSSK....KSSK...",
        "KDDK......KDDK..",
        "KDDDK.....KDDDK.",
        "KKKKK.....KKKKK.",
    },
    {   // run 2: passing
        "...KSSKSSK......",
        "...KSSKSSK......",
        "....KSSSSK......",
        "....KDDDDK......",
        "....KDDDDDK.....",
        "....KKKKKKK.....",
    },
    {   // jump: knees tucked
        "..KSSK.KSSK.....",
        "..KSSSKKSSSK....",
        "...KSSK.KSSSK...",
        "...KDDK..KDDK...",
        "...KDDDK.KDDDK..",
        "....KKKK..KKKK..",
    },
};

// Per character: { primary, shade, accent, visor, skin }, normal then alt palette.
enum { SLOT_P, SLOT_S, SLOT_A, SLOT_V, SLOT_F, NUM_SLOTS };
static const uint8_t palettes[NUM_CHARACTERS][2][NUM_SLOTS] = {
    {   // VEGA: blue armor, gold trim, orange visor / alt: crimson
        { KA_RGB(64, 128, 255), KA_RGB(32, 64, 160), KA_RGB(255, 192, 0), KA_RGB(255, 128, 0), KA_RGB(255, 192, 128) },
        { KA_RGB(224, 32, 32),  KA_RGB(128, 0, 0),   KA_RGB(255, 224, 96), KA_RGB(0, 224, 255), KA_RGB(255, 192, 128) },
    },
    {   // BOLT: silver chassis, red trim, cyan optic / alt: gold chassis
        { KA_RGB(192, 192, 224), KA_RGB(96, 96, 128), KA_RGB(255, 0, 0),   KA_RGB(0, 255, 255), KA_RGB(160, 160, 160) },
        { KA_RGB(224, 192, 64),  KA_RGB(128, 96, 0),  KA_RGB(0, 96, 255),  KA_RGB(255, 0, 64),  KA_RGB(160, 160, 160) },
    },
    {   // ZYX: purple suit, green skin, red eye / alt: teal suit, pink skin
        { KA_RGB(160, 32, 224), KA_RGB(96, 0, 128),  KA_RGB(0, 255, 96),  KA_RGB(255, 32, 32), KA_RGB(96, 224, 64) },
        { KA_RGB(0, 192, 160),  KA_RGB(0, 96, 96),   KA_RGB(255, 96, 0),  KA_RGB(255, 255, 0), KA_RGB(255, 128, 192) },
    },
    {   // NOVA: orange flight suit, blonde, cyan goggles / alt: green suit, white hair
        { KA_RGB(255, 96, 32),  KA_RGB(160, 32, 32), KA_RGB(255, 224, 64),  KA_RGB(0, 224, 255), KA_RGB(255, 192, 128) },
        { KA_RGB(32, 192, 64),  KA_RGB(0, 96, 32),   KA_RGB(224, 224, 255), KA_RGB(255, 0, 192), KA_RGB(224, 160, 96) },
    },
};

static void build_lut(sprite_lut_t lut, const uint8_t *pal, fighter_tint_t tint)
{
    for (int i = 0; i < 128; i++) lut[i] = -1;

    if (tint == FIGHTER_FLASH) {
        const char opaque[] = "KPSAVFWGD";
        for (const char *c = opaque; *c; c++) lut[(int)*c] = COL_WHITE;
        return;
    }
    if (tint == FIGHTER_DIM) {
        lut['K'] = COL_OUTLINE;
        lut['P'] = lut['A'] = lut['F'] = lut['W'] = lut['G'] = COL_GREY;
        lut['S'] = lut['V'] = lut['D'] = COL_GREY_DARK;
        return;
    }
    lut['K'] = COL_SPR_OUTLINE;
    lut['W'] = COL_SPR_WHITE;
    lut['G'] = COL_SPR_GUN;
    lut['D'] = COL_SPR_GUN_DARK;
    lut['P'] = pal[SLOT_P];
    lut['S'] = pal[SLOT_S];
    lut['A'] = pal[SLOT_A];
    lut['V'] = pal[SLOT_V];
    lut['F'] = pal[SLOT_F];
}

void art_draw_fighter(int x, int y, int character, bool alt, pose_t pose,
                      bool facing_left, int scale, fighter_tint_t tint)
{
    if (character < 0 || character >= NUM_CHARACTERS) character = 0;
    if (pose >= NUM_POSES) pose = POSE_STAND;

    const char *rows[FIGHTER_SPR_H];
    int n = 0;
    for (int i = 0; i < HEAD_ROWS; i++)  rows[n++] = heads[character][i];
    for (int i = 0; i < TORSO_ROWS; i++) rows[n++] = torso[i];
    for (int i = 0; i < LEG_ROWS; i++)   rows[n++] = legs[pose][i];

    sprite_lut_t lut;
    build_lut(lut, palettes[character][alt ? 1 : 0], tint);
    gfx_sprite(x, y, rows, FIGHTER_SPR_W, FIGHTER_SPR_H, lut, facing_left, scale);
}
