// console/game_colors.h
// Every color index the game draws with. Change these (or KA_RGB) to remap the palette.
//
// The framebuffer byte goes straight to the HSTX TMDS encoder. With the expand_tmds
// setup in display.c (L2 rot 0 / L1 rot 29 / L0 rot 26) a byte is RGB332: RRRGGGBB.
// If the firmware switches to a real lookup palette, redefine KA_RGB or the names below.

#pragma once
#include <stdint.h>

#define KA_RGB(r, g, b) ((uint8_t)(((r) & 0xE0) | (((g) & 0xE0) >> 3) | (((b) & 0xC0) >> 6)))

// ---------------- Basics ----------------
#define COL_BLACK        KA_RGB(0, 0, 0)
#define COL_WHITE        KA_RGB(255, 255, 255)
#define COL_OUTLINE      KA_RGB(0, 0, 32)
#define COL_GREY_DARK    KA_RGB(64, 64, 64)
#define COL_GREY         KA_RGB(128, 128, 128)
#define COL_GREY_LIGHT   KA_RGB(192, 192, 192)
#define COL_RED          KA_RGB(255, 32, 0)
#define COL_GREEN        KA_RGB(0, 255, 0)
#define COL_YELLOW       KA_RGB(255, 255, 0)
#define COL_ORANGE       KA_RGB(255, 128, 0)
#define COL_CYAN         KA_RGB(0, 255, 255)
#define COL_MAGENTA      KA_RGB(255, 0, 255)

// ---------------- UI ----------------
#define COL_P1           KA_RGB(255, 64, 64)    // player 1 identity (frames, HUD, text)
#define COL_P2           KA_RGB(64, 160, 255)   // player 2 identity
#define COL_TEXT         COL_WHITE
#define COL_TEXT_DIM     KA_RGB(128, 128, 160)
#define COL_TEXT_SHADOW  KA_RGB(0, 0, 64)
#define COL_HIGHLIGHT    COL_YELLOW
#define COL_READY        COL_GREEN
#define COL_PANEL        KA_RGB(0, 0, 64)
#define COL_PANEL_EDGE   KA_RGB(64, 64, 160)
#define COL_HP_FULL      KA_RGB(0, 224, 64)
#define COL_HP_LOW       KA_RGB(255, 64, 0)
#define COL_HP_EMPTY     KA_RGB(64, 0, 0)
#define COL_PIP_ON       COL_YELLOW
#define COL_PIP_OFF      KA_RGB(64, 64, 96)
#define COL_BANNER       KA_RGB(0, 0, 32)
#define COL_MENU_BG      KA_RGB(0, 0, 32)

// ---------------- Bullets / effects ----------------
#define COL_BULLET_P1    KA_RGB(255, 160, 0)
#define COL_BULLET_P2    KA_RGB(0, 224, 255)
#define COL_BULLET_CORE  COL_WHITE
#define COL_MUZZLE       KA_RGB(255, 255, 128)
#define COL_SPARK        KA_RGB(255, 224, 64)

// ---------------- Character sprite slots ----------------
#define COL_SPR_OUTLINE  KA_RGB(0, 0, 32)
#define COL_SPR_GUN      KA_RGB(160, 160, 192)
#define COL_SPR_GUN_DARK KA_RGB(64, 64, 96)
#define COL_SPR_WHITE    COL_WHITE

// ---------------- Stage 1: Orbital Station ----------------
#define COL_ST1_SKY0     KA_RGB(0, 0, 32)
#define COL_ST1_SKY1     KA_RGB(0, 0, 64)
#define COL_ST1_SKY2     KA_RGB(32, 0, 96)
#define COL_ST1_STAR     COL_WHITE
#define COL_ST1_STAR_DIM KA_RGB(96, 96, 160)
#define COL_ST1_PLANET   KA_RGB(192, 96, 64)
#define COL_ST1_PLANET_D KA_RGB(128, 32, 32)
#define COL_ST1_RING     KA_RGB(224, 192, 128)
#define COL_ST1_PLAT_TOP KA_RGB(0, 255, 255)
#define COL_ST1_PLAT     KA_RGB(96, 96, 128)
#define COL_ST1_PLAT_D   KA_RGB(32, 32, 64)
#define COL_ST1_FLOOR    KA_RGB(64, 64, 96)

// ---------------- Stage 2: Red Canyon ----------------
#define COL_ST2_SKY0     KA_RGB(96, 0, 64)
#define COL_ST2_SKY1     KA_RGB(192, 32, 32)
#define COL_ST2_SKY2     KA_RGB(255, 96, 0)
#define COL_ST2_SKY3     KA_RGB(255, 160, 64)
#define COL_ST2_SUN      KA_RGB(255, 224, 128)
#define COL_ST2_MESA_FAR KA_RGB(160, 32, 64)
#define COL_ST2_MESA     KA_RGB(96, 0, 32)
#define COL_ST2_PLAT_TOP KA_RGB(224, 160, 96)
#define COL_ST2_PLAT     KA_RGB(160, 64, 32)
#define COL_ST2_PLAT_D   KA_RGB(96, 32, 0)
#define COL_ST2_FLOOR    KA_RGB(128, 64, 32)

// ---------------- Stage 3: Neon Rooftops ----------------
#define COL_ST3_SKY0     KA_RGB(0, 0, 32)
#define COL_ST3_SKY1     KA_RGB(32, 0, 64)
#define COL_ST3_SKY2     KA_RGB(96, 0, 96)
#define COL_ST3_MOON     KA_RGB(224, 224, 255)
#define COL_ST3_BLDG_FAR KA_RGB(32, 32, 96)
#define COL_ST3_BLDG     KA_RGB(0, 0, 64)
#define COL_ST3_WINDOW   KA_RGB(255, 224, 96)
#define COL_ST3_PLAT_TOP KA_RGB(255, 0, 192)
#define COL_ST3_PLAT     KA_RGB(64, 32, 96)
#define COL_ST3_PLAT_D   KA_RGB(32, 0, 64)
#define COL_ST3_FLOOR    KA_RGB(32, 32, 64)
