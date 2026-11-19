// console/sound.c
// Non-blocking buzzer player. See sound.h for how the game uses it.
//
// How it works:
//   - Every sound is a list of segments: "glide from f0 to f1 Hz over ms" (f0 == f1 = a plain note, 0 = rest).
//   - A repeating timer fires every 2 ms (timer IRQ). Each tick it works out the pitch
//     for "now" and sets the PWM to that pitch (or silence).
//   - The game never touches the PWM. sound_play()/sound_music() only leave a request
//     in a variable; the next tick picks it up. A single pointer/byte write is atomic,
//     so no locks are needed (and the display's DMA IRQ is never held off).

#include "pico/stdlib.h"
#include "hardware/pwm.h"
#include "hardware/clocks.h"
#include "sound.h"

#define TICK_MS 2

// TEMP: 1 = all game sounds and music muted; only sound_heartbeat() beeps.
// main.c calls it every 600 frames (10 s at 60 fps) to show the game loop is alive.
// Set to 0 to get the normal game sounds back.
#define SOUND_HEARTBEAT 1

// Wiring for each: GPIO -> 100 ohm -> buzzer -> GND.
//   GP20 = pin 26, GP21 = pin 27, GP22 = pin 29, GP26 = pin 31, GP27 = pin 32. GND = pin 28 or 33.
static const uint buzzer_pins[] = { 20, 21, 22, 26, 27 };

// ---------------- Sound data ----------------

typedef struct {
    uint16_t f0, f1;    // start and end pitch in Hz (0 = rest)
    uint16_t ms;        // length
    uint8_t  wobble;    // % pitch wobble, flips every 24 ms (0 = none)
} seg_t;

typedef struct {
    const seg_t *segs;
    uint8_t      count;
    uint8_t      prio;  // effects only: higher interrupts lower
    bool         loop;
} sound_t;

#define NOTE(f, ms)       { (f), (f), (ms), 0 }
#define REST(ms)          { 0, 0, (ms), 0 }
#define GLIDE(a, b, ms)   { (a), (b), (ms), 0 }
#define SOUND(arr, prio, loop) { (arr), (uint8_t)count_of(arr), (prio), (loop) }

// Lobby: bouncy arpeggio, each note 110 ms + 15 ms gap. C E G E | D F# A F# | C E G C | B G E -
#define LN(f) NOTE(f, 110), REST(15)
static const seg_t lobby[] = {
    LN(523), LN(659), LN(784), LN(659),   LN(587), LN(740), LN(880), LN(740),
    LN(523), LN(659), LN(784), LN(1047),  LN(988), LN(784), LN(659), REST(125),
};

// Victory: rising fanfare, then a held high C
static const seg_t victory[] = {
    NOTE(392, 120), NOTE(523, 120), NOTE(659, 120), NOTE(784, 240), REST(60),
    NOTE(659, 120), NOTE(784, 500), REST(100), NOTE(1047, 700),
};

static const seg_t blip[]    = { NOTE(1500, 25) };
static const seg_t confirm[] = { NOTE(988, 60), NOTE(1319, 90) };
static const seg_t back[]    = { NOTE(784, 50), NOTE(523, 80) };
static const seg_t connect[] = { NOTE(659, 60), NOTE(988, 60), NOTE(1319, 100) };
static const seg_t disconn[] = { NOTE(988, 80), NOTE(494, 150) };
static const seg_t round_[]  = { NOTE(880, 120), REST(60), NOTE(880, 120) };
static const seg_t fight[]   = { GLIDE(523, 1047, 150), NOTE(1047, 200) };

// "Pew": fast drop 2000 -> 300 Hz in ~70 ms (3 glides approximate the curve)
static const seg_t shoot[]   = { GLIDE(2000, 1100, 20), GLIDE(1100, 600, 20), GLIDE(600, 300, 30) };

// Hit: harsh crunch made of alternating high/low blips
static const seg_t hit[]     = { NOTE(700, 10), NOTE(180, 10), NOTE(600, 10), NOTE(150, 10), NOTE(500, 10), NOTE(120, 15) };

// Death: warbling slide 900 -> 120 Hz (~1.6 s), then three falling low notes
static const seg_t death[]   = {
    { 900, 500, 400, 12 }, { 500, 280, 500, 12 }, { 280, 120, 700, 12 },
    REST(120), NOTE(196, 250), REST(60), NOTE(165, 250), REST(60), NOTE(131, 600),
};

// Indexed by sfx_t (same order as the enum)
static const sound_t sfx_table[] = {
    [SFX_BLIP]       = SOUND(blip,    1, false),
    [SFX_CONFIRM]    = SOUND(confirm, 2, false),
    [SFX_BACK]       = SOUND(back,    2, false),
    [SFX_CONNECT]    = SOUND(connect, 2, false),
    [SFX_DISCONNECT] = SOUND(disconn, 2, false),
    [SFX_ROUND]      = SOUND(round_,  3, false),
    [SFX_FIGHT]      = SOUND(fight,   3, false),
    [SFX_SHOOT]      = SOUND(shoot,   1, false),
    [SFX_HIT]        = SOUND(hit,     3, false),
    [SFX_DEATH]      = SOUND(death,   4, false),
};

// Indexed by music_t (NULL = silence)
static const sound_t music_lobby   = SOUND(lobby,   0, true);
static const sound_t music_victory = SOUND(victory, 0, false);
static const sound_t *const music_table[] = {
    [MUSIC_NONE]    = NULL,
    [MUSIC_LOBBY]   = &music_lobby,
    [MUSIC_VICTORY] = &music_victory,
};

// ---------------- Requests (game -> timer) ----------------

#define MUSIC_NO_CHANGE 0xFF
static const sound_t *volatile sfx_req = NULL;      // effect waiting to start
static volatile uint8_t music_req = MUSIC_NO_CHANGE;
static music_t music_current = MUSIC_NONE;          // game side: last track asked for

void sound_play(sfx_t s)
{
#if SOUND_HEARTBEAT
    (void)s;
    return;                             // muted for the heartbeat test
#endif
    const sound_t *want = &sfx_table[s];
    const sound_t *pending = sfx_req;
    if (!pending || want->prio >= pending->prio) sfx_req = want;   // two in one frame: keep the important one
}

void sound_music(music_t m)
{
#if SOUND_HEARTBEAT
    (void)m;
    return;                             // muted for the heartbeat test
#endif
    if (m == music_current) return;     // already playing: keep going, don't restart
    music_current = m;
    music_req = (uint8_t)m;
}

// TEMP heartbeat: one 1 kHz beep, 150 ms
static const seg_t beep[] = { NOTE(1000, 150) };
static const sound_t beep_sound = SOUND(beep, 255, false);

void sound_heartbeat(void)
{
#if SOUND_HEARTBEAT
    sfx_req = &beep_sound;
#endif
}

// ---------------- Player (timer side) ----------------

typedef struct {
    const sound_t *snd;   // NULL = nothing playing
    uint8_t        seg;   // current segment
    uint16_t       t;     // ms into that segment
} track_t;

static track_t sfx_track, music_track;
static uint32_t pwm_ticks_per_s;
static repeating_timer_t timer;

static void track_start(track_t *tr, const sound_t *snd)
{
    tr->snd = snd;
    tr->seg = 0;
    tr->t = 0;
}

// Pitch at this moment, then move time forward one tick
static uint track_step(track_t *tr)
{
    const seg_t *s = &tr->snd->segs[tr->seg];
    uint f = s->f0 + ((int)s->f1 - (int)s->f0) * (int)tr->t / (int)s->ms;   // linear glide
    if (s->wobble && ((tr->t / 24) & 1)) f += f * s->wobble / 100;

    tr->t += TICK_MS;
    if (tr->t >= s->ms) {                       // segment done
        tr->t = 0;
        if (++tr->seg >= tr->snd->count) {      // sound done
            tr->seg = 0;
            if (!tr->snd->loop) tr->snd = NULL;
        }
    }
    return f;
}

// Same pitch on every buzzer (0 = silence). PWM counts clk_sys/64 ticks; one period = wrap + 1 ticks.
// TOP and level are double-buffered in hardware, so changing them mid-period never glitches.
static void set_pitch(uint f)
{
    static uint last = 0;
    if (f == last) return;
    last = f;
    uint32_t wrap = f ? pwm_ticks_per_s / f - 1 : 0xFFFF;
    for (uint i = 0; i < count_of(buzzer_pins); i++) {
        pwm_set_wrap(pwm_gpio_to_slice_num(buzzer_pins[i]), (uint16_t)wrap);
        pwm_set_gpio_level(buzzer_pins[i], f ? wrap / 2 : 0);   // 50% duty, or held low
    }
}

static bool tick(repeating_timer_t *rt)
{
    (void)rt;

    const sound_t *req = sfx_req;
    if (req) {
        sfx_req = NULL;
        if (!sfx_track.snd || req->prio >= sfx_track.snd->prio) track_start(&sfx_track, req);
    }
    uint8_t m = music_req;
    if (m != MUSIC_NO_CHANGE) {
        music_req = MUSIC_NO_CHANGE;
        track_start(&music_track, music_table[m]);
    }

    uint f = 0;
    if (sfx_track.snd)        f = track_step(&sfx_track);     // effect wins; music waits (paused)
    else if (music_track.snd) f = track_step(&music_track);
    set_pitch(f);
    return true;    // keep repeating
}

void sound_init(void)
{
    pwm_ticks_per_s = clock_get_hz(clk_sys) / 64;   // 126 MHz / 64 = ~1.97 MHz -> lowest pitch ~30 Hz
    for (uint i = 0; i < count_of(buzzer_pins); i++) {
        uint pin = buzzer_pins[i];
        uint slice = pwm_gpio_to_slice_num(pin);
        gpio_set_function(pin, GPIO_FUNC_PWM);
        pwm_set_clkdiv(slice, 64.0f);
        pwm_set_wrap(slice, 0xFFFF);
        pwm_set_gpio_level(pin, 0);                 // silent
        pwm_set_enabled(slice, true);
    }
    add_repeating_timer_ms(-TICK_MS, tick, NULL, &timer);   // negative = every 2 ms start-to-start
}
