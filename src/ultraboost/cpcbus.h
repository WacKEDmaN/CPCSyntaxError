// cpcbus.h - the card in control of the CPC's bus: blocks of the CPC's memory read, written and
// filled with the Z80 stopped (hardware/FULL_BUS_PLAN.md). Core 0.
//
// A job is done a hold at a time (cpcbus_step): the bus taken, at most CPCBUS_HOLD_US, then the
// Z80 runs for CPCBUS_GAP_US at least. The card's other work goes on between the holds.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "ub_port.h"

UB_EXTERN_C_BEGIN

#define CPCBUS_HOLD_US  1000u           // the Gate Array's interrupts come each 3.3 ms: one that waits longer is lost
#define CPCBUS_GAP_US   250u            // the Z80's time between two holds: with less, the firmware's interrupts
                                        // (keys, sound, events) are not done before the next, and TIME runs slow
#define CPCBUS_QUIET_US 500u            // no hold until the disc controller has been left alone this long
#define CPCBUS_WAIT_US  2000000u        // disc or tape going on this long: give up

enum { CPCBUS_OK = 0, CPCBUS_NO_ANSWER = 1, CPCBUS_IN_USE = 2, CPCBUS_NO_BANKS = 3, CPCBUS_BAD = 4 };
enum { CPCBUS_PUT, CPCBUS_GET, CPCBUS_FILL, CPCBUS_LOOK, CPCBUS_LIST };
#define CPCBUS_AS_IS 0xFF               // bank: the banking as the program has it

typedef struct {
    uint8_t  kind;                      // PUT card -> CPC, GET CPC -> card, FILL, LOOK (is there banking?),
                                        // LIST single bytes anywhere
    uint8_t  bank;                      // 0-7: with OUT &7Fxx,&C0+bank; or CPCBUS_AS_IS
    uint8_t  value;                     // FILL's
    bool     at_once;                   // disc or tape in use: over (CPCBUS_IN_USE), no waiting
    uint32_t (*list)(uint32_t *out, uint32_t max);  // LIST: the next ones, address << 8 | byte -> how many, 0 the end
    uint8_t *card;                      // PUT, GET: where on the card
    uint16_t cpc;                       // the CPC's address (runs on from &FFFF to &0000)
    uint32_t n;                         // bytes
} cpcbus_job_t;

void cpcbus_init(void);                 // power-on
void cpcbus_start(const cpcbus_job_t *j);   // (the last one done)
bool cpcbus_busy(void);
bool cpcbus_step(void);                 // the job's next hold when it is due -> true: the job is over
int  cpcbus_result(void);               // CPCBUS_OK ...
void cpcbus_cancel(void);               // any core: no more holds (the CPC's reset)
extern volatile uint8_t cpcbus_banks;   // the CPC's RAM banking: 0 not looked at yet, 1 none (a 464, a 664), 2 there

// What core 1 sees go by: the disc controller and the tape motor (devices.c)
void cpcbus_saw_io(uint16_t a, uint8_t data, bool is_read);     // a = A0-A13 (A15 = A14 = 1)
void cpcbus_booted(void);

typedef struct { uint32_t holds, bytes, hold_max_us, no_answer; } cpcbus_stats_t;
extern cpcbus_stats_t cpcbus_stats;

UB_EXTERN_C_END
