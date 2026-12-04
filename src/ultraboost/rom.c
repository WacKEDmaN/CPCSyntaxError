// rom.c - upper ROM manager (see rom.h)
#include "rom.h"

#include <string.h>
#include "ub_port.h"
#include "bus.h"
#include "roms_builtin.h"

// (on the card in their own 16K-aligned region at the top of SRAM: firmware/ld/memory_extra.incl)
#if defined(UB_DEVICE) && UB_DEVICE
static uint8_t slot_mem[ROM_SLOTS][ROM_IMAGE_SIZE] __attribute__((section(".ub_slots"), aligned(ROM_IMAGE_SIZE)));
#else
static uint8_t slot_mem[ROM_SLOTS][ROM_IMAGE_SIZE] UB_ALIGNED(ROM_IMAGE_SIZE);
#endif
static int16_t rom_map[256];            // ROM number -> slot, -1 = not on the card
static uint8_t selected;                // last OUT &DFxx value

static uint8_t  edit_rom;
static uint16_t edit_off;
static uint8_t  status;

#define PORT(p) ((uint8_t)(PORT_ROM_BASE | (p)))
#define ST_MAPPED  0x01
#define ST_FAILED  0x02
#define ST_BUILTIN 0x04

static const rom_builtin_t *builtin_for(uint8_t n) {
    for (unsigned i = 0; i < rom_builtin_count; i++)
        if (rom_builtin[i].number == n) return &rom_builtin[i];
    return NULL;
}

// A slot made by rom_canvas (the coprocessor's CPC canvas): screen bytes, not a ROM. Dropped at
// a reset: left mapped, the CPC firmware's ROM scan would take its first byte (the screen's top
// left) for a ROM type, and a 1 or 2 has it call into the picture.
static bool slot_canvas[ROM_SLOTS];

static int free_slot(void) {
    bool used[ROM_SLOTS] = {0};
    for (int n = 0; n < 256; n++) if (rom_map[n] >= 0) used[rom_map[n]] = true;
    for (int s = 0; s < ROM_SLOTS; s++) if (!used[s]) return s;
    return -1;
}

static int free_count(void) {
    int n = 0;
    for (int s = 0; s < ROM_SLOTS; s++) {
        bool used = false;
        for (int r = 0; r < 256 && !used; r++) used = rom_map[r] == s;
        if (!used) n++;
    }
    return n;
}

static void load_builtin(int slot, const rom_builtin_t *b) {
    uint32_t n = b->size < ROM_IMAGE_SIZE ? b->size : ROM_IMAGE_SIZE;
    memcpy(slot_mem[slot], b->data, n);
    memset(slot_mem[slot] + n, 0xFF, ROM_IMAGE_SIZE - n);
}

// The bus must follow a change to the ROM that is selected now
static void refresh_bus(void) {
    int s = rom_map[selected];
    bus_select_rom(s >= 0 ? slot_mem[s] : NULL);
}

static void publish(void) {
    int s = rom_map[edit_rom];
    uint8_t st = status & ST_FAILED;
    if (s >= 0) st |= ST_MAPPED;
    if (builtin_for(edit_rom)) st |= ST_BUILTIN;
    bus_set_read(PORT(ROM_P_STATUS), st);
    bus_set_read(PORT(ROM_P_DATA), s >= 0 ? slot_mem[s][edit_off] : 0xFF);
    bus_set_read(PORT(ROM_P_FREE), (uint8_t)free_count());
    bus_set_read(PORT(ROM_P_SLOTS), ROM_SLOTS);
}

void rom_init(void) {
    for (int n = 0; n < 256; n++) rom_map[n] = -1;
    for (unsigned i = 0; i < rom_builtin_count; i++) {
        const rom_builtin_t *b = &rom_builtin[i];
        if (rom_map[b->number] >= 0) continue;
        int s = free_slot();
        if (s < 0) break;
        load_builtin(s, b);
        slot_canvas[s] = false;
        rom_map[b->number] = (int16_t)s;
    }
    selected = 0;
    edit_rom = 0;
    edit_off = 0;
    status = 0;
    rom_reset();
}

void rom_reset(void) {
    for (int n = 0; n < 256; n++)       // the canvases go (see slot_canvas)
        if (rom_map[n] >= 0 && slot_canvas[rom_map[n]]) { slot_canvas[rom_map[n]] = false; rom_map[n] = -1; }
    selected = 0;                       // the CPC firmware selects ROM 0 at start
    refresh_bus();
    publish();
}

uint8_t *rom_canvas(uint8_t n) {
    int s = rom_map[n];
    if (s < 0) {
        s = free_slot();
        if (s < 0) return NULL;
        memset(slot_mem[s], 0, ROM_IMAGE_SIZE);   // a black screen
        slot_canvas[s] = true;
        rom_map[n] = (int16_t)s;
        if (n == selected) refresh_bus();
    }
    publish();
    return slot_mem[s];
}

int rom_slot_of(uint8_t n) { return rom_map[n]; }
bool rom_slot_is_canvas(int slot) { return slot >= 0 && slot < ROM_SLOTS && slot_canvas[slot]; }
uint8_t rom_selected(void) { return selected; }

void UB_FAST(rom_cpc_select)(uint8_t n) {
    selected = n;
    int s = rom_map[n];
    bus_select_rom(s >= 0 ? slot_mem[s] : NULL);
}

static void command(uint8_t cmd) {
    int s = rom_map[edit_rom];
    status = 0;
    switch (cmd) {
    case ROM_CMD_MAP:
        if (s < 0) {
            s = free_slot();
            if (s < 0) { status = ST_FAILED; break; }
            memset(slot_mem[s], 0xFF, ROM_IMAGE_SIZE);
            slot_canvas[s] = false;
            rom_map[edit_rom] = (int16_t)s;
        }
        break;
    case ROM_CMD_UNMAP:
        if (s >= 0) { rom_map[edit_rom] = -1; slot_canvas[s] = false; }
        break;
    case ROM_CMD_FILL:
        if (s >= 0) memset(slot_mem[s], 0xFF, ROM_IMAGE_SIZE);
        else status = ST_FAILED;
        break;
    case ROM_CMD_RESTORE: {
        const rom_builtin_t *b = builtin_for(edit_rom);
        if (b && s >= 0) load_builtin(s, b);
        else status = ST_FAILED;
        break;
    }
    default:
        status = ST_FAILED;
        break;
    }
    if (edit_rom == selected) refresh_bus();
}

void UB_FAST(rom_write)(uint8_t p, uint8_t data) {
    switch (p) {
    case ROM_P_SELECT:  edit_rom = data; break;
    case ROM_P_ADDR_LO: edit_off = (uint16_t)((edit_off & 0x3F00) | data); break;
    case ROM_P_ADDR_HI: edit_off = (uint16_t)(((data & 0x3F) << 8) | (edit_off & 0xFF)); break;
    case ROM_P_DATA: {
        int s = rom_map[edit_rom];
        if (s >= 0) { slot_mem[s][edit_off] = data; slot_canvas[s] = false; }   // a ROM loaded into it now
        edit_off = (edit_off + 1) & 0x3FFF;
        break;
    }
    case ROM_P_CMD:     command(data); break;
    default:            return;
    }
    publish();
}

void UB_FAST(rom_after_read)(uint8_t p) {
    if (p == ROM_P_DATA) {
        edit_off = (edit_off + 1) & 0x3FFF;
        int s = rom_map[edit_rom];
        bus_set_read(PORT(ROM_P_DATA), s >= 0 ? slot_mem[s][edit_off] : 0xFF);
    }
}
