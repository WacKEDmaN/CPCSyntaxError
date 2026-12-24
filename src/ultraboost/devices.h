// devices.h - event dispatch for the emulated devices
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "bus.h"
#include "ub_port.h"

UB_EXTERN_C_BEGIN

// Port low bytes (high byte is always &FF)
#define PORT_COPRO_BASE  0x40   // &FF40-&FF4F coprocessor
#define PORT_ROM_MGR     0x50   // &FF50-&FF57 ROM manager (rom.h)
#define PORT_V9990_BASE  0x60   // &FF60-&FF6F V9990 / GFX9000
#define PORT_TEST        0x5E   // read = last byte written
#define PORT_ID          0x5F   // read = CARD_ID; write BOOT_MARK = the CPC booted (the ROM's init)
#define BOOT_MARK        0xA5   // (a hard or a soft reset: the V9990, coprocessor and HDMI start again)
#define CARD_ID          0x55

void devices_init(void);                // core 1, after bus_init
void devices_reset(void);               // core 1, CPC /RESET
void devices_cpc_booted(void);          // core 1, the ROM's init wrote BOOT_MARK (ROMs left as they are)
// true: /RESET not looked at (the bench: no CPC drives it, and on a bare module it floats)
extern volatile bool devices_ignore_reset;
void devices_event(const bus_event_t *ev); // core 1, one bus event
void devices_poll(void);                // core 1, between events (/RESET)

// /INT (open drain)
void devices_set_int(bool asserted);

// What core 1 has seen, for the USB console (console.c). Counts since power-on; core 1 writes,
// anything may read.
typedef struct {
    uint32_t events;                    // every bus record (I/O with A15 = A14 = 1)
    uint32_t rom_selects;               // OUT &DFxx (an upper ROM selected)
    uint32_t card_writes, card_reads;   // the card's own ports, &FF40-&FF7F
    uint32_t resets;                    // CPC /RESET seen going low
    uint32_t slow;                      // events done more than 3 us after they happened
    uint32_t wait_max;                  // the longest (bus ticks)
    uint32_t boots;                     // the ROM's init said the CPC booted (BOOT_MARK)
} devices_stats_t;
extern volatile devices_stats_t devices_stats;
// The last DEVICES_LOG_SIZE records: b24 = a read, b8-21 = A0-A13, b0-7 = data. Entry
// (devices_log_n - 1) % DEVICES_LOG_SIZE is the newest.
#define DEVICES_LOG_SIZE 64
extern volatile uint32_t devices_log[DEVICES_LOG_SIZE];
extern volatile uint32_t devices_log_n;

UB_EXTERN_C_END
