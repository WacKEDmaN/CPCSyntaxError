// sound.h - the card's sound, sent with the picture over HDMI (dvi.c puts it in the lines' blanking)
//
// Three AY-3-8912s are copied from what the CPC writes, each a sound chip made in software:
//   - the CPC's own, from its PPI writes (&F4xx port A, &F6xx port C, &F7xx the control: the PSG's
//     register select and write), 1 MHz, A left, B both, C right (as the CPC's stereo socket);
//   - PlayCity's two (YMZ294s, AY-compatible): register select &F984 / &F988, data &F884 / &F888,
//     2 MHz (the CTC's channel 0 at &F880 changes it, as on the board); the first chip right, the
//     second left. The CTC's interrupts are not made.
// And a fourth, the card's own, for the start-up jingle (sound_jingle) and the console's test tone.
// And an OPL4 (opl4io.h) at &FFC4-&FFC7, &FF7E and &FF7F.
//
// The samples, 48 kHz stereo 16-bit, go to the scan-out through a small ring: made ahead (an
// interrupt below the scan-out's: sound_fill, in flash, so it waits while the flash is written),
// taken a few at a time by the scan-out at exactly 48 kHz of its own dot clock (sound_take).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define SOUND_RATE 48000u
#define SOUND_RING 128u                         // stereo samples (a power of two)

// how loud each kind of sound is on HDMI, 128 as made (settings 9 to 13, in per cent there): the CPC's AY, PlayCity's two, the
// OPL4's FM, its wave part, and what films and card programs play as samples
enum { VOL_AY, VOL_PC, VOL_FM, VOL_WAVE, VOL_PCM, VOLS };
extern uint16_t sound_gain[VOLS];
extern volatile bool sound_hdmi;                // HDMI with sound (setting 6), else plain DVI
extern volatile bool sound_jingle_on;           // the start-up jingle (setting 7)
extern int16_t sound_ring[SOUND_RING][2];
extern volatile uint32_t sound_wr, sound_rd;    // samples made and taken (counted on, the ring's index & (SOUND_RING - 1))
extern volatile uint32_t sound_under;           // samples the scan-out wanted that were not made in time (silence sent)

void sound_init(void);                          // core 0, before the scan-out starts
void sound_io_write(uint16_t a, uint8_t d, uint32_t t);   // core 1: an I/O write the card saw (A0-A13 in a; A15 A14 = 1), its time
void sound_reset(void);                         // the CPC's reset: its chips quiet
void sound_kick(void);                          // the scan-out: make more (pends sound_fill)
void sound_jingle(void);                        // the start-up jingle, from its start (if sound_jingle_on)
void sound_test_tone(int hz);                   // the console: a steady tone on the card's chip, 0 off
// Which chips go in the mix: the card always has both; the emulator leaves out what it already plays
// itself (its own AY, its own PlayCity card when that is fitted)
extern volatile bool sound_cpc_mix, sound_pc_mix;
#if defined(UB_DEVICE) && UB_DEVICE
// The console's "pctest" (sound.c): 0 off, 1 a tune on PlayCity and the PSG, 2 the heaviest load, 3 the
// tune with PlayCity at 1 MHz; written through sound_io_write by core 1 (main.c: while sound_test_run)
extern volatile uint8_t sound_test, sound_test_run;
void sound_test_poll(void);
extern volatile uint32_t sound_fill_ticks, sound_fill_max;   // the sample maker's time (bus ticks)
extern volatile bool sound_core1;               // the samples made on core 1 (its loop: sound_poll1), else core 0
void sound_poll1(void);
#else
// The emulator: the samples (48 kHz stereo) due by now (card ticks), at most max -> how many made
unsigned sound_host_make(uint32_t now, int16_t *out, unsigned max);
// the OPL4's level against the other chips' in those samples (1: as on the card)
extern float sound_host_opl4;
#endif
// the console's "sound": the chips' registers, the ring, the samples made each second
void sound_status(char *out, int n);

UB_EXTERN_C_END
