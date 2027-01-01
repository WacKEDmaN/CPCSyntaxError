// card_prog.h - what a card program and the firmware know of each other. A card program is code of its own in the card's flash, apart
// from the firmware (its own licence, its own .uf2), started by a command. This file may be used by any program, under any licence.
//
// The program runs on core 0 between the firmware's own work, on a stack of its own: it must call idle (or CARD_TICK) every
// millisecond or two, from its own stack only (never from an interrupt). Its picture is its own memory; frame() has core 1 copy it to the window.
#ifndef CARD_PROG_H
#define CARD_PROG_H
#include <stdint.h>
#define CARD_PROG_AT    0x10E00000u         // the program: 1 MB at 14 MB into the flash
#define CARD_PROG_MAX   0x00100000u
#define CARD_DATA_AT    0x10140000u         // its data (a file as it is): up to the OPL4's wave ROM
#define CARD_DATA_MAX   0x00AC0000u
#define CARD_PROG_MAGIC 0x31504255u         // "UBP1"
#define CARD_PROG_ABI   1u
// Memory it may ask for (linked to these addresses; the firmware refuses what does not fit):
#define CARD_PLACE_AT   0x2003D000u         // SRAM lent: place_n bytes. Kept over a loan to someone else (it can move away between two idles)
#define CARD_FAST_END   0x2006EF00u         // SRAM: from fast_lo to here. Always there: its stack, its quickest code
#define CARD_MEM_AT     0x116A2000u         // card memory (PSRAM, through the cache), to CARD_MEM_END: only this program's while it runs
#define CARD_MEM_END    0x11800000u

typedef struct {
    uint32_t abi;
    volatile const uint32_t *timer;         // microseconds
    volatile const uint32_t *turn_end;      // when its turn ends (CARD_TICK)
    const uint8_t *data;                    // CARD_DATA_AT
    uint32_t data_max;
    void (*print)(const char *s, int n);    // the console
    void (*idle)(void);                     // lets the firmware work, if it is time; may take milliseconds
    void (*pause)(void);                    // the same, whatever the time: the turn is given up
    int (*key)(void);                       // -1: none; else a key's code, + 256 pressed
    void (*frame)(const uint8_t *px, int w, int h, const uint16_t *colours);    // shown: w x h dots (a byte each, rows of w), 256 colours G5 R5 B5
                                            // (w a multiple of 4 and h up to 255 where it is shown 200 rows high or more: it is stretched as HDMI's lines are drawn)
    int (*frame_busy)(void);                // the last one is still being read
    void (*sound)(int ch, const uint8_t *pcm, uint32_t n, uint32_t rate, int left, int right);   // 8 channels: 8 bits unsigned, volumes 0-256; n 0: silence
    int (*sound_on)(int ch);
    int (*opl)(uint32_t at, int reg, int value);    // an OPL4's register (0-&1FF FM, &200-&2FF its wave part) written at that microsecond; 0: no room, try later.
                                            // reg -1: silence, all waiting forgotten; -2: 1 if there is a wave ROM (YRW801); -3: how loud all of it is, 16 as the chip; -4: a room for it, 0 none to 16 (8: as meant):
                                            // chorus, reverb, more low end
    const char *(*args)(void);              // what it was started with
    void (*save)(uint32_t at, const void *p, uint32_t n);   // 4 KB pieces of its own flash (CARD_SAVE_AT), 4 KB lines
} card_host_t;
#define CARD_SAVE_AT    0x10EC0000u         // the last 256 KB of the program's flash: what it saves
#define CARD_SAVE_MAX   0x00040000u
#define CARD_TICK(h) do { if ((int32_t)(*(h)->timer - *(h)->turn_end) >= 0) (h)->idle(); } while (0)

typedef struct {                            // at CARD_PROG_AT
    uint32_t magic, abi, size;              // bytes of flash
    char name[20];
    void (*entry)(const card_host_t *h);    // returns: ended
    struct { uint32_t from, to, n; } copy[3];       // before it starts
    struct { uint32_t to, n; } clear[2];
    uint32_t place_n, fast_lo, stack_lo, stack_top; // (the stack in CARD_FAST)
} card_prog_t;
#endif
