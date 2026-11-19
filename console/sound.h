// console/sound.h
// Buzzer sounds for the game. Calls return immediately: a 2 ms timer plays the
// sound in the background, so the game loop never waits on audio.
//
// One voice (all 5 buzzers play the same pitch, for volume):
//   - music loops underneath
//   - an effect interrupts the music, then the music carries on where it paused
//   - a new effect only replaces the current one if it is at least as important

#pragma once

typedef enum {
    SFX_BLIP,         // menu cursor moved
    SFX_CONFIRM,      // pick / lock in / continue
    SFX_BACK,         // crouch = back or undo
    SFX_CONNECT,      // a controller connected
    SFX_DISCONNECT,   // a controller dropped
    SFX_ROUND,        // "ROUND n" appears
    SFX_FIGHT,        // "FIGHT!"
    SFX_SHOOT,        // a shot fired
    SFX_HIT,          // a bullet hit a fighter
    SFX_DEATH,        // K.O.
} sfx_t;

typedef enum {
    MUSIC_NONE,       // silence
    MUSIC_LOBBY,      // looping arpeggio for the menus
    MUSIC_VICTORY,    // fanfare, plays once
} music_t;

void sound_init(void);          // firmware only: once at startup, after set_sys_clock_khz()
void sound_play(sfx_t s);       // start a one-shot effect
void sound_music(music_t m);    // change the background track (same track again = no restart)
void sound_heartbeat(void);     // TEMP: one short beep (only does anything while SOUND_HEARTBEAT is 1)
