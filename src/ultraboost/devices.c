// devices.c - event dispatch for the emulated devices (runs on core 1)
#include "devices.h"

#include "hal.h"
#include "rom.h"
#include "v9990_port.h"
#include "copro.h"
#include "cpcvid.h"
#include "splash.h"
#include "sound.h"                     // HDMI sound (the emulator builds it too)
#include "opl4io.h"
#include "cpcbus.h"

static bool reset_was_low;
volatile bool devices_ignore_reset;    // the bench: /RESET not looked at (devices.h)

volatile devices_stats_t devices_stats;
volatile uint32_t devices_log[DEVICES_LOG_SIZE];
volatile uint32_t devices_log_n;

void devices_set_int(bool asserted) { hal_set_int(asserted); }

void devices_init(void) {
    hal_control_init();
    reset_was_low = false;
    rom_init();
    devices_reset();
    copro_init();                       // power-on only: fonts kept in flash
    cpcvid_init();                      // the CPC's screen copy: cleared
    cpcbus_init();
}

void devices_reset(void) {
    for (int p = 0x40; p < 0x80; p++) bus_set_read((uint8_t)p, 0xFF);
    bus_set_read(PORT_TEST, 0x00);
    bus_set_read(PORT_ID, CARD_ID);
    rom_reset();
    copro_reset();
    v9990_reset();
    cpcvid_reset();
    sound_reset();
    devices_set_int(false);
}

// Every boot, hard or soft (CTRL+SHIFT+ESC never pulls /RESET), runs the card ROM's init, which
// writes BOOT_MARK: the card's V9990, coprocessor and HDMI output start again, and the start-up
// screen plays. The ROMs stay as they are (the CPC is walking them now). A bare module's /RESET
// floats, so the start-up screen is not tied to it.
void devices_cpc_booted(void) {
    devices_stats.boots++;
    cpcbus_booted();
    copro_reset();
    v9990_reset();
    cpcvid_reset();
    splash_restart();
    devices_set_int(false);
}

void UB_FAST(devices_event)(const bus_event_t *ev) {
    uint16_t a = ev->addr;              // A0..A13; A15 = A14 = 1 (checked by io_strobe)

    devices_stats.events++;
    devices_log[devices_log_n % DEVICES_LOG_SIZE] = (ev->is_read ? 1u << 24 : 0u) | (uint32_t)a << 8 | ev->data;
    devices_log_n++;
    if (!ev->is_read && !(a & 0x2000)) {
        devices_stats.rom_selects++;
        rom_cpc_select(ev->data);       // A13 = 0: upper ROM select (&DFxx), as the CPC decodes it
        return;
    }
    cpcbus_saw_io(a, ev->data, ev->is_read);
    if (!ev->is_read) sound_io_write(a, ev->data, ev->t);   // the PSG (through the PPI), PlayCity
    if (ev->is_read && a >= 0x3F7E) opl4io_after_read(a);
    if ((a & 0x3FC0) != 0x3F40) return; // not &FF40-&FF7F
    if (ev->is_read) devices_stats.card_reads++; else devices_stats.card_writes++;

    uint8_t port = (uint8_t)a;
    uint8_t p = port & 0x0F;
    switch (port & 0xF0) {
    case PORT_COPRO_BASE:
        if (ev->is_read) copro_after_read(p); else copro_write(p, ev->data);
        break;
    case PORT_ROM_MGR:
        if (p < 8) { if (ev->is_read) rom_after_read(p); else rom_write(p, ev->data); }
        else if (ev->is_read) break;
        else if (port == PORT_TEST) bus_set_read(PORT_TEST, ev->data);
        else if (port == PORT_ID && ev->data == BOOT_MARK) devices_cpc_booted();
        break;
    case PORT_V9990_BASE:
        if (ev->is_read) v9990_after_read(p); else v9990_write(p, ev->data);
        break;
    default: break;
    }
}

void UB_FAST(devices_poll)(void) {
    copro_poll();                       // results core 0 made
    v9990_poll();                       // the chip moved on (status, /INT)
    opl4io_poll();                      // the OPL4's timers
    bool low = hal_reset_low() && !devices_ignore_reset;
    if (low && !reset_was_low) { devices_stats.resets++; devices_reset(); }
    reset_was_low = low;
}
