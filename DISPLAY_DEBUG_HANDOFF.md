# Handoff: console display / frame-rate bug (Kardium Arcade)

Written 2026-11-18 by Claude (chat session) for Claude Code. Max (repo owner) wants Claude Code
to take over debugging. Read this whole file before changing anything.

## TL;DR

- The **console** Pico 2 W runs the game at **~7–20 fps instead of 60**.
- Root cause found with on-device instrumentation: the **DVI scanout DMA ping-pong in
  `console/display.c` falls out of step** ~33 ms after it starts and never recovers. After that
  the HSTX is fed garbage, drains it far too fast, and the display DMA IRQ fires ~3.4x too often
  ("display 205.7 Hz") and eats **71–74 % of the CPU**. Drawing gets the leftover ~25 %.
- Likely mechanism: with the original Raspberry Pi example structure (command list and pixels as
  **two separate DMA transfers per active line**), the IRQ has only **~1.3 µs** after a pixel
  transfer finishes to reload that channel before the next (9-word) command-list transfer
  completes and chains back into it. The official example meets that because its CPU sleeps in
  `__wfi()`. Ours also runs USB CDC, a 2 ms sound timer, BTstack/cyw43, and printf, so a missed
  deadline is near-certain.
- **Latest attempt** (last change before handoff, untested beyond one run): rewrote scanout so each
  active line is **one** DMA transfer (9 command words + 160 pixel words in the same `line_buf`).
  Result reported by Max: **nothing prints over USB serial at all** after flashing. Not diagnosed.
  It may be a crash, a USB/printing problem, or the serial monitor not catching it. See "Open
  questions".

## Project context (short)

- Repo: `Kardium_Arcade` (GitHub `maxwellnewsome/Kardium_Arcade`, branch `main`).
- Hardware: three Raspberry Pi **Pico 2 W** (RP2350 A2, CYW43439 radio).
  - 2 × controller (`controller/`, targets `controller_p1`, `controller_p2`): BLE GATT servers,
    buttons on GP2/3/4/5/18 (pressed = high, internal pull-downs, RP2350-E9 workaround in
    `controller/buttons.c`).
  - 1 × console (`console/`, target `console`): BLE GATT client (central), DVI out, game, buzzers.
- DVI: Adafruit 4984 DVI breakout (or DVI Sock) on **GP12–19** via HSTX. Pin map in
  `display.c` comments (D0 GP12/13, CK GP14/15, D2 GP16/17, D1 GP18/19). A monitor does not need to
  be connected for the scanout/IRQ logic to run; most testing below was done with **no monitor**.
- Video: 640×480 @ 60 Hz, `set_sys_clock_khz(126000)` → clk_hstx 126 MHz → 25.2 MHz pixel clock.
  Game draws a **320×240 RGB332** framebuffer (`fb[2][320*240]`, double-buffered). The IRQ expands
  each row 2× horizontally into a 640-px `line_buf` (`expand_row`) and sends each row twice
  (vertical 2×). `display_swap()` sets `swap_pending` and spins until the IRQ flips `front` at the
  end of the last visible line.
- Game logic (`game*.c`) was written by teammates; `GAME_INTEGRATION.md` / `GAME_HANDOFF.md` describe
  the interface (`game_init/update/draw`, `display_back_buffer/swap`, `console_get_input`).
- Buzzers: 5 piezos on GP20/21/22/26/27, non-blocking player in `console/sound.c` (2 ms repeating
  timer, PWM).
- Build: Pico SDK 2.3.1, `pico2_w`, Release (`-O3`). Flash: hold BOOTSEL,
  `picotool load build/console/console.uf2 -x`. USB CDC serial is **on** for the console right now
  (`console/CMakeLists.txt`: `pico_enable_stdio_usb(console 1)`, UART off). The 2 s
  `stdio_usb_connected()` wait at boot is intentional so early prints aren't lost.

## Max's machine gotcha (important)

Files were edited from outside VS Code. **VS Code repeatedly saved its stale open buffer over the
new files** (happened ~5 times). Before building, close all tabs without saving and make sure
`File → Auto Save` is off, or edit inside the editor. Files are CRLF on disk; the committed versions
in git are LF.

## Measurements so far (all on hardware, serial output)

Instrumentation prints once per 60 frames: average `update` / `draw` / `swap-wait` µs, plus display
scanout rate and % CPU spent in the display IRQ. A draw benchmark + hardware check prints every
600 frames.

| Run | Display IRQ CPU | "display Hz" | draw (title screen) | Notes |
|---|---|---|---|---|
| Original, BLE on, 100 % scan duty | (not measured) | (not measured) | ~121 ms | heartbeat beep ~80 s apart instead of 10 s |
| BLE off (`TEST_BLE_OFF 1`) | 71 % | 205.9 | ~69–78 ms | clocks measured correct |
| Display init moved after radio init | 71 % | 205.7 (already 202 at frame 60) | ~45 ms after gfx speedups | so not caused by radio init |
| + desync counters | 74 % | 205.6 | ~55 ms | **wrong-channel entries 2,358,383 (first at IRQ call 2059, v_scanline 48)**, reloads of an already-running channel 5,534,174, longest IRQ 14 µs |
| Single-transfer-per-line rewrite | ? | ? | ? | **no serial output at all** (not even the BTstack "scanning for controllers" line per Max; earlier run of the same rewrite showed only that line) |

Hardware check (stable across runs): `clk_sys 126000 kHz`, `clk_hstx 126000 kHz`, `hstx csr
0x50050203`, HSTX FIFO never overflowed (level 7), both DMA channels `treq 52` (DREQ_HSTX), chained
to each other. So clocks and DMA pacing config are correct; the state machine is what breaks.

Draw benchmark (taken while the IRQ was eating ~71 %, so absolute numbers are inflated ~3–4×):
memset 76.8 KB RAM 1.7 ms (should be ~0.15 ms), background copy from flash 22 ms, background via
dim LUT 40 ms, one fighter at 4× 9.5 ms. After the gfx speedups below, background from the RAM
cache ~1.8 ms.

## What was changed in this debugging session (uncommitted unless git says otherwise; run `git status`)

Last commit known: merge `395931d` on `main` (sound effects, E9 fix, loggers). Everything below is
local and should be reviewed.

Keep (real fixes / improvements):
1. `console/game_gfx.c` + `game_gfx.h`: `gfx_blit` / `gfx_blit_solid` rewritten to clip once per
   sprite pixel block and write bytes directly (was one `gfx_rect`/`gfx_pixel` call per sprite
   pixel). Verified pixel-identical to the old code on 20,000 random cases. Added
   `gfx_set_target()`.
2. `console/game_stages.c`: stage background rendered once per (stage, LUT) into a 76.8 KB RAM
   cache `bg_cache`, then `memcpy`'d each frame (was re-read from flash and remapped every frame).
   RAM use now ~254 KB of 520 KB.
3. `console/main.c`: BLE scan duty 100 % → 20 %: `gap_set_scan_parameters(0, 160, 32)`
   (controllers advertise every 100 ms). Scanning at 100 % cost ~50 ms of CPU per frame in an office
   full of BLE devices.
4. `console/main.c`: `display_init()` moved to after the radio init (harmless; did not fix the bug).

TEMP (remove when done):
5. `console/sound.c`: `#define SOUND_HEARTBEAT 1` mutes all game sounds; only `sound_heartbeat()`
   beeps (called every 600 frames from `main.c`). Set to 0 to restore game audio.
6. `console/main.c`: profiling prints, display Hz / IRQ % print, `bench_draw()` every 600 frames,
   heartbeat call, includes for `game_gfx.h` etc. `TEST_BLE_OFF` switch (currently **0**, BT on).
   The old LED pin test block is still there under `#if 0`.
7. `console/display.c` / `display.h`: `stat_frames`, `stat_irq_us`, `display_stats()`,
   `display_debug()` (measures clocks with `frequency_count_khz`, prints HSTX/DMA state), `dbg_*`
   desync counters in the IRQ, and a 200 ms stall reporter inside `display_swap()`.
8. `console/display.c` **structural change (latest, suspect)**: `line_buf` is now
   `[2][LINE_CMD_WORDS + LINE_PIX_WORDS]` = 9 + 160 words; the 9 `vactive_line` words are copied into
   the front of both buffers in `display_init()`; `expand_row` writes at offset `LINE_CMD_WORDS`; the
   IRQ posts one 169-word transfer per active line; `vactive_cmdlist_posted` removed; `v_scanline`
   increments on every IRQ. Logic was reviewed by hand (buffer reuse looks safe: when line y is
   posted, the buffer being expanded belongs to line y−2, which has just completed) but **this
   version produced no serial output** on Max's board. Treat as unverified.

Also in place from before this session: `display_swap()` swap at vblank, `expand_row` in
`__scratch_x`, DMA IRQ at `PICO_HIGHEST_IRQ_PRIORITY`, DMA channels claimed (radio also uses DMA).

## Open questions / suggested next steps

1. **Why no output after the single-transfer rewrite?** Check in this order:
   - Is the board running that build? (`picotool info -a` in BOOTSEL; `picotool verify`.)
   - Does it print anything before `display_init()`? Add a print right before and right after
     `display_init()` and before `game_init()`; the 2 s USB wait means the monitor should be open
     at power-up.
   - Hard fault? A debug probe (SWD) would answer this fastest. Without one, blink a GPIO / beep in
     a `HardFault` handler, or bisect by reverting just the `display.c` structural change
     (`git diff console/display.c`).
   - The previous (two-transfer) version did run and print, just at the wrong rate.
2. **Make scanout robust to IRQ latency.** Options, roughly in order of preference:
   - **Run the display on core 1**: `multicore_launch_core1()`, call `display_init()` (DMA IRQ setup)
     from core 1 so the IRQ is serviced on a core that does nothing else. USB, timers, BTstack and the
     game stay on core 0. This is the usual pattern for Pico DVI and removes the latency problem
     instead of widening the deadline. Mind `fb`/`swap_pending` sharing (already volatile) and that
     `irq_set_exclusive_handler` is per-core.
   - Single transfer per active line (the latest change), if it can be made to work.
   - Pad the command lists so no transfer can complete within ~1–2 µs of the previous one, or use a
     third "control block" DMA channel that reloads ping/pong from a list so no CPU deadline exists.
3. After scanout is at 60 Hz with low IRQ load, re-measure draw time. The title screen did
   ~45–55 ms with 71 % stolen; expect a few ms once fixed. If still > 16.7 ms, profile `game_draw`.
4. Then: `SOUND_HEARTBEAT 0`, remove TEMP instrumentation, confirm controllers connect with the 20 %
   scan duty, commit.

## Reference

- Raspberry Pi example this is based on: `pico-examples/hstx/dvi_out_hstx_encoder`
  (identical HSTX config, command lists and two-transfer IRQ state machine; it uses a 640×480
  framebuffer and `__wfi()` in main).
- RP2350 datasheet: HSTX (FIFO depth 8, command expander), DMA (TRANS_COUNT MODE bits 31:28 on
  RP2350), erratum RP2350-E9 (pull-down latch; relevant to controllers only).
