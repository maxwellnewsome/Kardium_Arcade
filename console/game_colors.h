// console/game_colors.h
// Every color index the game's C code draws with. Change these (or KA_RGB) to remap.
// (The pixel art in game_assets_data.c is baked by console/assets/build_assets.py with
// the same RGB332 mapping; rerun it if the palette format changes.)
//
// The framebuffer byte goes straight to the HSTX TMDS encoder. With the expand_tmds
// setup in display.c (L2 rot 0 / L1 rot 29 / L0 rot 26) a byte is RGB332: RRRGGGBB.

#pragma once
#include <stdint.h>

#define KA_RGB(r, g, b) ((uint8_t)(((r) & 0xE0) | (((g) & 0xE0) >> 3) | (((b) & 0xC0) >> 6)))

// ---------------- Basics ----------------
#define COL_BLACK        KA_RGB(0, 0, 0)
#define COL_WHITE        KA_RGB(255, 255, 255)
#define COL_GREY         KA_RGB(128, 128, 128)
#define COL_RED          KA_RGB(255, 32, 0)
#define COL_GREEN        KA_RGB(0, 255, 0)
#define COL_YELLOW       KA_RGB(255, 255, 0)
#define COL_ORANGE       KA_RGB(255, 128, 0)
#define COL_CYAN         KA_RGB(0, 255, 255)
#define COL_PINK         KA_RGB(255, 96, 192)

// ---------------- UI (matches the character sheets: dark slate, pale text, Kardium red) ----------------
#define COL_SLATE        KA_RGB(32, 32, 64)     // panels and menu backgrounds
#define COL_SLATE_DARK   KA_RGB(0, 0, 64)
#define COL_SLATE_EDGE   KA_RGB(96, 96, 128)    // thin panel borders
#define COL_KARDIUM_RED  KA_RGB(192, 0, 0)
#define COL_TEXT         KA_RGB(224, 224, 255)
#define COL_TEXT_DIM     KA_RGB(128, 128, 192)
#define COL_TEXT_SHADOW  KA_RGB(0, 0, 0)
#define COL_HIGHLIGHT    KA_RGB(255, 224, 64)
#define COL_READY        KA_RGB(64, 224, 64)
#define COL_P1           KA_RGB(255, 64, 64)    // player 1 identity (frames, HUD, tags)
#define COL_P2           KA_RGB(64, 160, 255)   // player 2 identity
#define COL_HP_FULL      KA_RGB(64, 224, 64)
#define COL_HP_LOW       KA_RGB(255, 96, 0)
#define COL_HP_EMPTY     KA_RGB(64, 0, 0)
#define COL_PIP_ON       COL_HIGHLIGHT
#define COL_PIP_OFF      KA_RGB(64, 64, 96)

// ---------------- Effects ----------------
#define COL_OUTLINE      KA_RGB(0, 0, 0)        // 1 px outline around fighters
#define COL_SPARK        KA_RGB(255, 224, 64)
#define COL_SPOTLIGHT    KA_RGB(96, 96, 128)    // victory screen light cone (dithered)
#define COL_SNOW         COL_WHITE
