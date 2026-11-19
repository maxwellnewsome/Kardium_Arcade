#include "display.h"

// Copyright (c) 2024 Raspberry Pi (Trading) Ltd.

// Generate DVI output using the command expander and TMDS encoder in HSTX.

// This example requires an external digital video connector connected to
// GPIOs 12 through 19 (the HSTX-capable GPIOs) with appropriate
// current-limiting resistors, e.g. 270 ohms. The pinout used in this example
// matches the Pico DVI Sock board, which can be soldered onto a Pico 2:
// https://github.com/Wren6991/Pico-DVI-Sock

#include <stdio.h>               // TEMP: display_debug()
#include "hardware/clocks.h"      // TEMP: display_debug()
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/structs/hstx_ctrl.h"
#include "hardware/structs/hstx_fifo.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"        // __wfi, __dmb
#include "hardware/timer.h"       // timer_hw (IRQ stats)
#include "pico/multicore.h"
#include "pico/sem.h"

static uint8_t fb[2][DISPLAY_WIDTH * DISPLAY_HEIGHT];
static volatile uint8_t front = 0; //which buffer scanout reads
static volatile bool swap_pending = false; //set by display_swap(), cleared by the IRQ at vblank

// TEMP stats: frames scanned out, and total microseconds spent inside the DMA IRQ
static volatile uint32_t stat_frames = 0;
static volatile uint32_t stat_irq_us = 0;

// TEMP: catch the moment the DMA ping-pong goes out of step
static volatile uint32_t dbg_irqs = 0;          // handler calls since start
static volatile uint32_t dbg_wrong_ch = 0;      // entered, but the channel we're about to reload had NOT finished
static volatile uint32_t dbg_first_wrong = 0;   // handler call number of the first one
static volatile uint32_t dbg_first_line = 0;    // v_scanline at that moment
static volatile uint32_t dbg_reload_busy = 0;   // we rewrote a channel that was already running again (reload too late)
static volatile uint32_t dbg_max_us = 0;        // longest handler run

// ----------------------------------------------------------------------------
// DVI constants

#define TMDS_CTRL_00 0x354u
#define TMDS_CTRL_01 0x0abu
#define TMDS_CTRL_10 0x154u
#define TMDS_CTRL_11 0x2abu

#define SYNC_V0_H0 (TMDS_CTRL_00 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V0_H1 (TMDS_CTRL_01 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V1_H0 (TMDS_CTRL_10 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V1_H1 (TMDS_CTRL_11 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))

#define MODE_H_SYNC_POLARITY 0
#define MODE_H_FRONT_PORCH   16
#define MODE_H_SYNC_WIDTH    96
#define MODE_H_BACK_PORCH    48
#define MODE_H_ACTIVE_PIXELS 640

#define MODE_V_SYNC_POLARITY 0
#define MODE_V_FRONT_PORCH   10
#define MODE_V_SYNC_WIDTH    2
#define MODE_V_BACK_PORCH    33
#define MODE_V_ACTIVE_LINES  480

#define MODE_H_TOTAL_PIXELS ( \
    MODE_H_FRONT_PORCH + MODE_H_SYNC_WIDTH + \
    MODE_H_BACK_PORCH  + MODE_H_ACTIVE_PIXELS \
)
#define MODE_V_TOTAL_LINES  ( \
    MODE_V_FRONT_PORCH + MODE_V_SYNC_WIDTH + \
    MODE_V_BACK_PORCH  + MODE_V_ACTIVE_LINES \
)

#define HSTX_CMD_RAW         (0x0u << 12)
#define HSTX_CMD_RAW_REPEAT  (0x1u << 12)
#define HSTX_CMD_TMDS        (0x2u << 12)
#define HSTX_CMD_TMDS_REPEAT (0x3u << 12)
#define HSTX_CMD_NOP         (0xfu << 12)

// ----------------------------------------------------------------------------
// HSTX command lists

// Lists are padded with NOPs to be >= HSTX FIFO size, to avoid DMA rapidly
// pingponging and tripping up the IRQs.

// One active scanline = the 9 HSTX command words (vactive_line below) followed by 160 pixel words
// (640 pixels, 1 byte each, 4 per word). Keeping both in ONE buffer lets a single DMA transfer send
// the whole line. With separate transfers, the IRQ had only ~1.3 us to reload a channel after the
// pixels finished; any interrupt held off longer than that (USB, timers, radio locks) broke the
// stream for good. As one transfer, the deadline is a whole scanline (~31 us).
#define LINE_CMD_WORDS 9
#define LINE_PIX_WORDS (MODE_H_ACTIVE_PIXELS / 4)
static uint32_t line_buf[2][LINE_CMD_WORDS + LINE_PIX_WORDS];

static void __scratch_x("") expand_row(uint32_t *dst, const uint8_t *src){ //scratch is a Pico SDK attritube meaning store in fast RAM block instead of slower flash
    //DMA writes a word at a time, so the index in the destition we are writing to must also be worth one word, there we must write 4 pixels (bytes) at a time
    for(int i = 0; i < DISPLAY_WIDTH; i += 2){
        uint32_t a = src[i];
        uint32_t b = src[i+1];
        dst[i / 2] = a | (a << 8) | (b << 16) | (b << 24);
    }
}

static uint32_t vblank_line_vsync_off[] = {
    HSTX_CMD_RAW_REPEAT | MODE_H_FRONT_PORCH,
    SYNC_V1_H1,
    HSTX_CMD_RAW_REPEAT | MODE_H_SYNC_WIDTH,
    SYNC_V1_H0,
    HSTX_CMD_RAW_REPEAT | (MODE_H_BACK_PORCH + MODE_H_ACTIVE_PIXELS),
    SYNC_V1_H1,
    HSTX_CMD_NOP
};

static uint32_t vblank_line_vsync_on[] = {
    HSTX_CMD_RAW_REPEAT | MODE_H_FRONT_PORCH,
    SYNC_V0_H1,
    HSTX_CMD_RAW_REPEAT | MODE_H_SYNC_WIDTH,
    SYNC_V0_H0,
    HSTX_CMD_RAW_REPEAT | (MODE_H_BACK_PORCH + MODE_H_ACTIVE_PIXELS),
    SYNC_V0_H1,
    HSTX_CMD_NOP
};

static uint32_t vactive_line[] = {
    HSTX_CMD_RAW_REPEAT | MODE_H_FRONT_PORCH,
    SYNC_V1_H1,
    HSTX_CMD_NOP,
    HSTX_CMD_RAW_REPEAT | MODE_H_SYNC_WIDTH,
    SYNC_V1_H0,
    HSTX_CMD_NOP,
    HSTX_CMD_RAW_REPEAT | MODE_H_BACK_PORCH,
    SYNC_V1_H1,
    HSTX_CMD_TMDS       | MODE_H_ACTIVE_PIXELS
};
_Static_assert(count_of(vactive_line) == LINE_CMD_WORDS, "LINE_CMD_WORDS must match vactive_line");

// ----------------------------------------------------------------------------
// DMA logic

static uint ch_ping;
static uint ch_pong; //DMA channel variables. do not hardcode 0 or 1 because radio uses DMA channels as well

// First we ping. Then we pong. Then... we ping again.
static bool dma_pong = false;

// A ping and a pong are cued up initially, so the first time we enter this
// handler it is to cue up the second ping after the first ping has completed.
// This is the third scanline overall (-> =2 because zero-based).
static uint v_scanline = 2;

// Every scanline (blanking or active) is one DMA transfer, so one IRQ per scanline.

void __scratch_x("") dma_irq_handler() {
    uint32_t irq_t0 = timer_hw->timerawl;   // TEMP stats
    // dma_pong indicates the channel that just finished, which is the one
    // we're about to reload.
    uint ch_num = dma_pong ? ch_pong : ch_ping;
    dma_channel_hw_t *ch = &dma_hw->ch[ch_num];
    if (!(dma_hw->intr & (1u << ch_num))) {             // TEMP debug
        if (!dbg_wrong_ch) { dbg_first_wrong = dbg_irqs; dbg_first_line = v_scanline; }
        dbg_wrong_ch++;
    }
    if (ch->ctrl_trig & DMA_CH0_CTRL_TRIG_BUSY_BITS) dbg_reload_busy++;   // TEMP debug
    dbg_irqs++;                                          // TEMP debug
    dma_hw->intr = 1u << ch_num;
    dma_pong = !dma_pong;

    if (v_scanline >= MODE_V_FRONT_PORCH && v_scanline < (MODE_V_FRONT_PORCH + MODE_V_SYNC_WIDTH)) {
        ch->read_addr = (uintptr_t)vblank_line_vsync_on;
        ch->transfer_count = count_of(vblank_line_vsync_on);
    } else if (v_scanline < MODE_V_FRONT_PORCH + MODE_V_SYNC_WIDTH + MODE_V_BACK_PORCH) {
        ch->read_addr = (uintptr_t)vblank_line_vsync_off;
        ch->transfer_count = count_of(vblank_line_vsync_off);
    } else {
        uint y = v_scanline - (MODE_V_TOTAL_LINES - MODE_V_ACTIVE_LINES); //v_scanline starts at 45 (first visible pixel), so 45 - (525 - 480) = 0 (starting row)
        uint row = y / 2; //integer division will drop decimals, so odd division will round down eg 2/2 = 1, 3/2 = 1 (-> row 1 from frame buffer
        // is row 2 and 3 on the monitor (becuase we expanded), so each row is read twice)
        ch->read_addr = (uintptr_t)line_buf[row & 1]; //read even rows from line_buf[0] and odd rows from line_buf[1]
        ch->transfer_count = LINE_CMD_WORDS + LINE_PIX_WORDS; //9 command words + 160 pixel words, one transfer

        //meaning if line is odd, y + 1 is the next "pair" of rows to be written which is one expanded row
        //we only do it on odd becuase if y is even, there is still one more row to write (we use each expanded row twice, hence "expanded")
        if(y & 1) {
            uint next = row + 1;
            if (next == DISPLAY_HEIGHT) {          //last visible line just posted -> vblank starts
                stat_frames++;                     //TEMP stats
                if (swap_pending) {                //row 239 of the old front is already in line_buf, safe to switch
                    front ^= 1;                    //finished back buffer becomes front
                    swap_pending = false;          //release display_swap()
                }
                next = 0;                          //next frame starts at row 0 (of the new front)
            }
            expand_row(&line_buf[next & 1][LINE_CMD_WORDS], &fb[front][next * DISPLAY_WIDTH]); //pixels go after the command words
        }
    }

    v_scanline = (v_scanline + 1) % MODE_V_TOTAL_LINES;
    uint32_t irq_dt = timer_hw->timerawl - irq_t0;
    stat_irq_us += irq_dt;                         // TEMP stats
    if (irq_dt > dbg_max_us) dbg_max_us = irq_dt;  // TEMP debug
}

// ----------------------------------------------------------------------------
// Main program

static __force_inline uint16_t colour_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint16_t)r & 0xf8) >> 3 | ((uint16_t)g & 0xfc) << 3 | ((uint16_t)b & 0xf8) << 8;
}

static __force_inline uint8_t colour_rgb332(uint8_t r, uint8_t g, uint8_t b) {
    return (r & 0xc0) >> 6 | (g & 0xe0) >> 3 | (b & 0xe0) >> 0;
}

void scroll_framebuffer(void);

// Sets up HSTX + DMA and enables the DMA IRQ on the core that calls it (core 1, see display_init).
static void display_hw_init(void) {
    // Configure HSTX's TMDS encoder for RGB332
    hstx_ctrl_hw->expand_tmds =
        2  << HSTX_CTRL_EXPAND_TMDS_L2_NBITS_LSB |
        0  << HSTX_CTRL_EXPAND_TMDS_L2_ROT_LSB   |
        2  << HSTX_CTRL_EXPAND_TMDS_L1_NBITS_LSB |
        29 << HSTX_CTRL_EXPAND_TMDS_L1_ROT_LSB   |
        1  << HSTX_CTRL_EXPAND_TMDS_L0_NBITS_LSB |
        26 << HSTX_CTRL_EXPAND_TMDS_L0_ROT_LSB;

    // Pixels (TMDS) come in 4 8-bit chunks. Control symbols (RAW) are an
    // entire 32-bit word.
    hstx_ctrl_hw->expand_shift =
        4 << HSTX_CTRL_EXPAND_SHIFT_ENC_N_SHIFTS_LSB |
        8 << HSTX_CTRL_EXPAND_SHIFT_ENC_SHIFT_LSB |
        1 << HSTX_CTRL_EXPAND_SHIFT_RAW_N_SHIFTS_LSB |
        0 << HSTX_CTRL_EXPAND_SHIFT_RAW_SHIFT_LSB;

    // Serial output config: clock period of 5 cycles, pop from command
    // expander every 5 cycles, shift the output shiftreg by 2 every cycle.
    hstx_ctrl_hw->csr = 0;
    hstx_ctrl_hw->csr =
        HSTX_CTRL_CSR_EXPAND_EN_BITS |
        5u << HSTX_CTRL_CSR_CLKDIV_LSB |
        5u << HSTX_CTRL_CSR_N_SHIFTS_LSB |
        2u << HSTX_CTRL_CSR_SHIFT_LSB |
        HSTX_CTRL_CSR_EN_BITS;

    // HSTX clock = clk_sys. main() sets it to 126 MHz (set_sys_clock_khz) before this runs:
    // 2 bits per cycle -> 252 Mbps -> 25.2 MHz pixel clock = exact 640x480 @ 60 Hz.

    // HSTX outputs 0 through 7 appear on GPIO 12 through 19.
    // Pinout on Pico DVI sock:
    //
    //   GP12 D0+  GP13 D0-
    //   GP14 CK+  GP15 CK-
    //   GP16 D2+  GP17 D2-
    //   GP18 D1+  GP19 D1-

    // Assign clock pair to two neighbouring pins:
    hstx_ctrl_hw->bit[2] = HSTX_CTRL_BIT0_CLK_BITS;
    hstx_ctrl_hw->bit[3] = HSTX_CTRL_BIT0_CLK_BITS | HSTX_CTRL_BIT0_INV_BITS;
    for (uint lane = 0; lane < 3; ++lane) {
        // For each TMDS lane, assign it to the correct GPIO pair based on the
        // desired pinout:
        static const int lane_to_output_bit[3] = {0, 6, 4};
        int bit = lane_to_output_bit[lane];
        // Output even bits during first half of each HSTX cycle, and odd bits
        // during second half. The shifter advances by two bits each cycle.
        uint32_t lane_data_sel_bits =
            (lane * 10    ) << HSTX_CTRL_BIT0_SEL_P_LSB |
            (lane * 10 + 1) << HSTX_CTRL_BIT0_SEL_N_LSB;
        // The two halves of each pair get identical data, but one pin is inverted.
        hstx_ctrl_hw->bit[bit    ] = lane_data_sel_bits;
        hstx_ctrl_hw->bit[bit + 1] = lane_data_sel_bits | HSTX_CTRL_BIT0_INV_BITS;
    }

    for (int i = 12; i <= 19; ++i) {
        gpio_set_function(i, 0); // HSTX
    }

    ch_ping = dma_claim_unused_channel(true);
    ch_pong = dma_claim_unused_channel(true);

    // Both channels are set up identically, to transfer a whole scanline and
    // then chain to the opposite channel. Each time a channel finishes, we
    // reconfigure the one that just finished, meanwhile the opposite channel
    // is already making progress.
    dma_channel_config c;
    c = dma_channel_get_default_config(ch_ping);
    channel_config_set_chain_to(&c, ch_pong);
    channel_config_set_dreq(&c, DREQ_HSTX);
    dma_channel_configure(
        ch_ping,
        &c,
        &hstx_fifo_hw->fifo,
        vblank_line_vsync_off,
        count_of(vblank_line_vsync_off),
        false
    );
    c = dma_channel_get_default_config(ch_pong);
    channel_config_set_chain_to(&c, ch_ping);
    channel_config_set_dreq(&c, DREQ_HSTX);
    dma_channel_configure(
        ch_pong,
        &c,
        &hstx_fifo_hw->fifo,
        vblank_line_vsync_off,
        count_of(vblank_line_vsync_off),
        false
    );

    dma_hw->ints0 = (1u << ch_ping) | (1u << ch_pong);
    dma_channel_set_irq0_enabled(ch_ping, true);         // our channels raise DMA_IRQ_0 when done
    dma_channel_set_irq0_enabled(ch_pong, true);
    irq_set_exclusive_handler(DMA_IRQ_0, dma_irq_handler);
    irq_set_priority(DMA_IRQ_0, PICO_HIGHEST_IRQ_PRIORITY);  //dma irq cannot wait for other interrupts, or it could mess up display
    irq_set_enabled(DMA_IRQ_0, true);

    bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;

    // Command words at the front of both line buffers never change: copy them in once
    for (int b = 0; b < 2; b++) {
        for (int i = 0; i < LINE_CMD_WORDS; i++) line_buf[b][i] = vactive_line[i];
    }
    expand_row(&line_buf[0][LINE_CMD_WORDS], &fb[front][0]);   //row 0 ready before the first active line
    dma_channel_start(ch_ping);
}

// ----------------------------------------------------------------------------
// Core 1: the display IRQ gets a whole CPU to itself
//
// The DMA ping-pong must be reloaded within ~1 us at one point per frame (end of the last
// visible line, when the short vblank list drains straight into the FIFO). On core 0 that
// deadline was missed (USB, the 2 ms sound timer, BTstack/cyw43 and printf all hold the CPU
// or mask interrupts), the stream fell out of step for good, the HSTX drained garbage and the
// IRQ swallowed most of the CPU -- with one transfer per line, ALL of it, so USB serial died.
// Core 1 does nothing but this IRQ, so its latency is a few hundred ns, every time.
//
// Flash: BTstack writes its key store to flash from core 0. Core 1 runs only from RAM after
// init (this loop + dma_irq_handler/expand_row in scratch X, all data in SRAM), so it is safe
// to leave it running during flash writes: PICO_FLASH_ASSUME_CORE1_SAFE=1 in CMakeLists.txt.

static volatile bool display_running = false;

static void __not_in_flash_func(display_core1_main)(void) {
    display_hw_init();          // runs from flash: core 0 waits in display_init() until it's done
    display_running = true;
    while (true) {
        __wfi();                // sleep until the next DMA IRQ (handler is in RAM)
    }
}

void display_init(void) {
    multicore_launch_core1(display_core1_main);
    while (!display_running) {
        tight_loop_contents();  // don't touch flash-writing code (BTstack) until core 1 is in RAM
    }
}

// ----------------------------------------------------------------------------
// Double buffering (called from the game loop)

// TEMP: print what the hardware is actually doing (clocks measured, not assumed)
void display_debug(void)
{
    printf("display hardware check:\n");
    printf("  clk_sys   %lu kHz (expect 126000)\n", (unsigned long)frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS));
    printf("  clk_hstx  %lu kHz (expect 126000)\n", (unsigned long)frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_HSTX));
    printf("  hstx csr  0x%08lx\n", (unsigned long)hstx_ctrl_hw->csr);
    uint32_t st = hstx_fifo_hw->stat;
    printf("  HSTX FIFO overflowed since last check: %s (level %lu)\n",
           (st & HSTX_FIFO_STAT_WOF_BITS) ? "YES" : "no", (unsigned long)(st & HSTX_FIFO_STAT_LEVEL_BITS));
    hstx_fifo_hw->stat = HSTX_FIFO_STAT_WOF_BITS;   // write 1 to clear the flag
    printf("  IRQ calls %lu, wrong-channel entries %lu (first at call %lu, v_scanline %lu)\n",
           (unsigned long)dbg_irqs, (unsigned long)dbg_wrong_ch, (unsigned long)dbg_first_wrong, (unsigned long)dbg_first_line);
    printf("  reloads of an already-running channel %lu, longest IRQ %lu us (budget ~25 us; wrong-channel should stay 0)\n",
           (unsigned long)dbg_reload_busy, (unsigned long)dbg_max_us);
    for (int i = 0; i < 2; i++) {
        uint ch = i ? ch_pong : ch_ping;
        uint32_t ctrl = dma_hw->ch[ch].ctrl_trig;
        printf("  DMA ch %u  treq %lu (expect %u)  chain_to %lu\n", ch,
               (unsigned long)((ctrl & DMA_CH0_CTRL_TRIG_TREQ_SEL_BITS) >> DMA_CH0_CTRL_TRIG_TREQ_SEL_LSB), DREQ_HSTX,
               (unsigned long)((ctrl & DMA_CH0_CTRL_TRIG_CHAIN_TO_BITS) >> DMA_CH0_CTRL_TRIG_CHAIN_TO_LSB));
    }
}

// TEMP: totals since boot (see display.h)
void display_stats(uint32_t *frames, uint32_t *irq_us)
{
    *frames = stat_frames;
    *irq_us = stat_irq_us;
}

// The buffer NOT on screen: draw the next frame here.
uint8_t *display_back_buffer(void)
{
    return fb[front ^ 1];
}

// Finished drawing: show the back buffer at the next vblank, wait until it's swapped.
// Waiting here also paces the game loop to the monitor (60 fps).
void display_swap(void)
{
    __dmb();                // all pixel writes land before core 1 can see swap_pending
    swap_pending = true;
    uint32_t t0 = time_us_32();
    while (swap_pending) {
        tight_loop_contents();
        if (time_us_32() - t0 > 200000) {   // TEMP: no vblank for 200 ms = scanout stalled, say why
            printf("display STALL: irq calls %lu, v_scanline %lu, swap_pending %d\n",
                   (unsigned long)dbg_irqs, (unsigned long)v_scanline, (int)swap_pending);
            for (int i = 0; i < 2; i++) {
                uint ch = i ? ch_pong : ch_ping;
                printf("  ch %u busy %d  read_addr 0x%08lx  count %lu  intr %d\n", ch,
                       (int)!!(dma_hw->ch[ch].ctrl_trig & DMA_CH0_CTRL_TRIG_BUSY_BITS),
                       (unsigned long)dma_hw->ch[ch].read_addr, (unsigned long)(dma_hw->ch[ch].transfer_count & 0x0fffffff),
                       (int)!!(dma_hw->intr & (1u << ch)));
            }
            printf("  line_buf 0x%08lx / 0x%08lx, vsync lists 0x%08lx / 0x%08lx, hstx fifo stat 0x%03lx\n",
                   (unsigned long)line_buf[0], (unsigned long)line_buf[1],
                   (unsigned long)vblank_line_vsync_on, (unsigned long)vblank_line_vsync_off,
                   (unsigned long)hstx_fifo_hw->stat);
            t0 = time_us_32();
        }
    }
}