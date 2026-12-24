// song.h - song files played by the card on its OPL4, by themselves (the CPC only loads them):
//   Amiga modules (MOD, 4 to 8 channels), on the sample channels, their samples in the OPL4's own memory;
//   VGM (AdLib, Sound Blaster and OPL4 recordings: YM3812, YM3526, two YM3812, YMF262, YMF278B), and VGZ.
// A gzipped file (.vgz, .gz) is unpacked first.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

enum { SONG_OK, SONG_UNKNOWN, SONG_BAD, SONG_BIG };   // song_start's answers
enum { SONG_STOPPED, SONG_PLAYING };

typedef struct { uint8_t state, kind, pos, length; uint16_t seconds; char title[33]; } song_info_t;   // kind 1 MOD, 2 VGM; pos of length: a MOD's

// core 0. mem .. end: where the file is, and how far it may unpack (after the file)
int song_start(uint8_t *file, uint32_t len, uint8_t *end);
void song_stop(void);
void song_info(song_info_t *i);
// a gzip (or raw deflate) stream unpacked -> its length, 0: bad, or over room
uint32_t inflate(const uint8_t *src, uint32_t len, uint8_t *dst, uint32_t room);
// core 1
void song_block(void);                          // 8 samples on: the notes due
void song_stop_now(void);

UB_EXTERN_C_END
