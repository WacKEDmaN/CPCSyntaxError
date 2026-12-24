// cpcvid.h - the CPC's own screen, rebuilt from what the card sees on the bus
//
// The card runs its own copy of the CPC's CRTC and Gate Array, a microsecond (one character) at
// a time, in step with the real ones, and records each line as the CPC's monitor would show it.
// So raster colour changes, mode splits, hardware scrolling, overscan, R2/R12/R13 tricks and
// the like come out where the CPC made them, not just the screen as it is at the end.
//
// What it is fed, each with the time it happened (card ticks, CPCVID_TICK_HZ):
//   - every Z80 write (memory and I/O: the bus engine's write stream, or the emulator's hooks):
//     memory writes land in a copy of the CPC's 64K (card memory, CPCVID_MEM) as the 6128's
//     banking places them; the Gate Array (&7Fxx: pens, inks, mode, banking), the CRTC (&BCxx/
//     &BDxx) and, on a Plus, the ASIC's palette set the model;
//   - each /INT the Gate Array raises (the falling edge: the card doesn't drive it then): the
//     Gate Array raises it a microsecond after an HSYNC ends, so it says where the CRTC is in
//     the line;
//   - reads of the PPI's port B (&F5xx): bit 0 is the VSYNC, which says where it is in the frame.
// The expansion port has no sync signals: those are how the model finds and keeps the CPC's beam.
// The Z80's bus cycles keep a fixed place in the CPC's microsecond (the Gate Array's wait
// states), so the memory writes also keep the card's clock in step with the CPC's to well under
// a microsecond, between interrupts.
//
// The lines are recorded in a frame store (three frames: one being recorded, the newest, and the
// one on the HDMI output), lent by dvi.c while the CPC's screen is shown. A line is 48 characters
// (the screen bytes or border or black, as the monitor sees it from its HSYNC) and the colour
// and mode changes made in it, to the dot. cpcvid_render_line draws them.
//
// Not done: Plus sprites, the Plus's split screen and soft scroll; interlace; a 464's lack of
// banking (writes to &7Fxx %11xxxxxx are followed as on a 6128).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define CPCVID_MEM 0x580000u            // card memory: the copy of the CPC's 64K (base RAM)
#define CPCVID_W   768                  // the picture: 768 x 288 CPC dots (mode 2 dots; a line
#define CPCVID_H   288                  // shown twice), the monitor's view around the screen
#define CPCVID_TICK_HZ 12000000u        // the event times' clock (the card: TIMER1 from clk_ref)
#define CPCVID_STORE_MIN 120000u        // the frame store: at least this (3 frames + events)

void cpcvid_init(void);                 // power-on: the copy cleared, then as cpcvid_reset
void cpcvid_reset(void);                // the CPC's reset (RAM kept, the model keeps running)
void cpcvid_set_store(void *mem, uint32_t bytes);   // where the frames are recorded (NULL: none)

// In time order (each later than or as late as the one before, whichever function). Core 1.
// One Z80 write: addr = A0-A15, io = an I/O write (/IORQ low), else a memory write.
void cpcvid_write(uint16_t addr, uint8_t data, bool io, uint32_t t);
void cpcvid_int(uint32_t t);            // the Gate Array raised /INT
void cpcvid_ppi(uint8_t port_b, uint32_t t);   // a read of the PPI's port B
void cpcvid_run(uint32_t t);            // nothing earlier than t is still to come: the beam to t

// Line y (0 .. CPCVID_H-1) of the newest whole frame, dots x0 .. x0+w-1 (0 .. CPCVID_W-1) as
// 0x00RRGGBB. Called for a picture's lines in order (a lower y starts the next picture).
// Core 0 (the DVI interrupt) or the emulator.
void cpcvid_render_line(int y, uint32_t *out, int x0, int w);

// What the card's HDMI output shows (|SCREEN): 0 the V9990's picture, 1 the CPC's own screen.
// Output: 0 720x576 at 50 Hz, 1 640x480 at 60 Hz. Set by the coprocessor (core 0).
extern volatile uint8_t cpcvid_screen, cpcvid_output;
// The picture's shape on the output (|ASPECT): 0 4:3, 1 16:9, 2 every dot the same whole size
// (dvi.h, dvi_picture). Output and shape can be kept in flash (copro.c, CMD_HDMI)
extern volatile uint8_t cpcvid_shape;
// What it shows after power-on and each CPC reset (CMD_CONFIG): 0 the V9990 (its start-up screen first), 1 the CPC's screen,
// 2 the CPC's, and the V9990's picture while that chip's display is on (until a |SCREEN: cpcvid_auto)
extern volatile uint8_t cpcvid_start, cpcvid_auto;
// Set by dvi.c while its output is the CPC's (the frame store is lent): lines are recorded.
extern volatile uint8_t cpcvid_recording;
// What the screen has been using of the picture's edge lately (overscan), beyond b0: the middle 720 dots; b1: the
// middle 640 x 240. Set as each frame is recorded, cleared 100 frames after the last that did (dvi.h, dvi_cpc_fit)
extern volatile uint8_t cpcvid_edges;
// The CRTC fitted (0-2; 3 and 4, the Plus's, as 0): its HSYNC and VSYNC widths and start address
// reload differ. The console's "crtc" sets it; 1 to start with (the UM6845R, the commonest 6128).
extern uint8_t cpcvid_crtc;
// The Gate Array's settings as the CPC last wrote them (whole bytes): modes and ROMs, RAM banking; and
// whether the CPC has banking at all (cpcbus.c finds out: a 464's writes with a bank in go to its main RAM)
extern volatile uint8_t cpcvid_ga_rom, cpcvid_ga_ram, cpcvid_no_banks;
// The console's test picture ("cpctest"; 2: an overscan one; 3: a bar that moves a byte each CPC frame, called over and over): core 1 writes it (cpcvid's calls are core 1's)
extern volatile uint8_t cpcvid_test_req;
void cpcvid_test_picture(int which, uint32_t t);

typedef struct {
    uint32_t frames;                    // frames recorded
    uint32_t ints, int_moves;           // /INTs seen; those that moved the model's line timing
    uint32_t vsync_moves;               // PPI reads that moved the model's frame timing
    uint32_t late, lost;                // events behind the beam (applied late); jumps over 1 s
    uint32_t ev_full;                   // colour changes not recorded (a frame's list full)
    int32_t ppm;                        // the CPC's clock against the card's (parts per million)
    uint16_t load;                      // core 1's time in the model (per mille; the card)
    uint8_t locked;                     // b0 the line timing found, b1 the frame timing
} cpcvid_stats_t;
extern cpcvid_stats_t cpcvid_stats;

UB_EXTERN_C_END
