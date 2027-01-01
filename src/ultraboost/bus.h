// bus.h - CPC bus engine: upper ROM emulation + I/O decode (PIO + DMA)
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "pins.h"
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define BUS_RING_WORDS 512u             // 2 KB ring per record stream
#define BUS_RING_BITS  11u              // log2(BUS_RING_WORDS * 4)
#define ROM_IMAGE_SIZE 16384u

typedef struct {
    bool     is_read;
    uint16_t addr;                      // A0..A13 (A14 = A15 = 1 always)
    uint8_t  data;                      // byte written, or byte the CPC read
    uint32_t t;                         // when (TIMER1: BUS_TICK_HZ)
} bus_event_t;

typedef struct {                        // a Z80 write (memory or I/O): the CPC's screen copy
    uint16_t addr;                      // A0..A15
    uint8_t  data;
    bool     io;                        // an I/O write (/IORQ low), else a memory write
    uint32_t t;                         // when (TIMER1: BUS_TICK_HZ)
} bus_write_t;

// The records' times: TIMER1, ticked from clk_ref (the 12 MHz crystal) every cycle, copied by DMA
// as each record lands (the CPC's screen model times its writes and port reads with it)
#define BUS_TICK_HZ 12000000u
uint32_t bus_now(void);                 // TIMER1 now
// /INT falling edges the card didn't make (the Gate Array's interrupts), each time; core 1
bool bus_peek_int(uint32_t *t);         // the oldest not taken (false: none)
void bus_pop_int(void);

// Value that the NEXT CPC read of port &FFxx returns (index = low byte).
// Change it only from core 1.
extern uint8_t io_read_table[256];

void bus_init(void);                    // core 1
bool bus_next_event(bus_event_t *ev);   // core 1; false when no event is waiting
bool bus_next_write(bus_write_t *w);    // core 1; every Z80 write, in order; false: none waiting
// The events also as an interrupt, which core 1 lets in while it is at its long jobs (sound, the CPC's
// picture): a port's next value is ready within a microsecond or so of the write that changes it.
// Outside those windows the main loop takes them, so the devices' own code never runs inside itself
void bus_irq_init(void (*handler)(void));   // core 1
void bus_irq_ack(void);                 // (the handler's first line)
void bus_irq_window(bool open);
extern uint32_t bus_irq_more;               // other interrupts let in with the bus's (a bit each: v9990_bench.cpp's)
extern volatile bool bus_irq_use;       // (false: the console's busbench, to compare)
void bus_poll(void);                    // core 1; call often (pushes a waiting ROM switch)

// Select the 16 KB image the card serves for upper ROM reads, or NULL = no card ROM.
// The image must be 16 KB aligned and in SRAM. Core 1 only.
void bus_select_rom(const uint8_t *image);

static inline void bus_set_read(uint8_t port, uint8_t value) { io_read_table[port] = value; }
static inline uint8_t bus_get_read(uint8_t port) { return (uint8_t)io_read_table[port]; }

// The USB console (firmware only): every state machine's state and FIFOs, the DMA channels,
// the sticky FIFO error flags (cleared once shown), the record rings' fill
void bus_dump(void);

UB_EXTERN_C_END
