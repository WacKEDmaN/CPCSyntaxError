// CPCSyntaxError: the Ultraboost card (RP2350B), an upper ROM + I/O board. A PREVIEW: the
// card is not built yet; this lets programs be written for it now.
//
// The card's device code is the FIRMWARE's own (src/ultraboost, a copy of the firmware's
// firmware/src: rom.c, devices.c, copro.c, cpcvid.c, v9990_port.cpp and v9990_core.cpp),
// built here with a host version of its bus and HAL (ultraboost.cpp). So what runs here is
// what runs on the card; only the PIO + DMA bus engine and the two-core timing are replaced:
//   - the card sees I/O cycles with A15 = A14 = 1 only (io_strobe), and decodes the ROM
//     select on A13 = 0 as the CPC does;
//   - an I/O read of &FF40-&FF7F returns io_read_table[port], what the firmware staged
//     before the read; then the device's "after read" handler runs (the card's event order);
//   - an upper ROM read returns the selected slot's byte while a card ROM is selected
//     (ROMDIS), else the machine's own ROM answers;
//   - core 0's work (coprocessor commands) runs right after each event, and core 1's poll
//     before each read, as if the card's two cores were instant.
//
// THE CARD'S V9990 IS ITS OWN: the firmware's core (namespace ub), made when the card is
// fitted, as the card's firmware makes it. It is NOT the GFX9000: the GFX9000 is a separate
// device (cpcse::V9990, v9990.cpp). Both use &FF60-&FF6F, as the real boards do, so fit one
// or the other. The card's picture goes to its own HDMI output (hdmiPicture).
//
// The firmware keeps its state in C globals, so there is one card, and a rewind of the
// timeline does not restore the card.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ub { class V9990; }   // the card's V9990 (src/ultraboost/v9990_core.h)

namespace cpcse {

class UltraboostCard {
public:
    UltraboostCard();
    ~UltraboostCard();                              // lets go of the firmware's globals if they are this card's
    bool enabled = false;
    // The machine's clock, in 4 MHz T-states: the card's V9990 runs on it.
    void attach(std::function<long long()> clock);
    void setEnabled(bool on);
    // NN_name.rom files (NN = ROM number), as in the firmware's roms/ folder. Takes effect
    // at the next setEnabled(true). Returns the number of images found.
    int setRomFolder(const std::string& folder);
    std::string romFolder;
    static void setWaveRom(std::vector<uint8_t> rom);   // the OPL4's YRW801 (2 MB), as flashed on the card; before setEnabled(true)
    std::string storeFile;                          // the card's flash store between runs ("" = none)
    void reset();                                   // the CPC's /RESET

    bool handlesReadPort(int port) const;           // &FF40-&FF7F while fitted
    int readPort(int port);
    void otherRead(int port, int value);            // a read of someone else's port (io_rec records those too)
    void writePort(int port, int value);            // every I/O write the CPC makes
    void memoryWrite(int address, int value);       // every memory write (the CPC's screen copy)
    void intEdge();                                 // the Gate Array raised /INT
    void ppiRead(int value);                        // a read of the PPI's port B
    // The card's V9990 to the CPC's time (cycles, 4 MHz T-states), and its /INT staged.
    void advance(long long cycles);
    // The card on the CPC's bus as its master (/BUSRQ): what the machine does for it, the Z80 stopped.
    struct BusMaster {
        std::function<void(bool on)> hold;          // the Z80 stopped, and let go
        std::function<void(int us)> run;            // the rest of the machine goes on that long
        std::function<void(int address, int value)> write;
        std::function<int(int address)> read;
        std::function<void(int port, int value)> out;
    } busMaster;
    std::function<long long()> microsClock;         // the hardware's microseconds (the event times)
    // What the card's HDMI output shows (|SCREEN), as 0x00RRGGBB dots; cpc: the CPC's screen
    // whatever is selected. The card's copy of the CPC's 64K (cpcvid.h).
    void hdmiPicture(std::vector<uint32_t>& px, int& w, int& h, bool cpc) const;
    const uint8_t* cpcCopy() const;
    std::string videoStats() const;                 // the CPC screen model's lock and counts
    // The HDMI output's sound (the firmware's sound.c: the CPC's PSG and PlayCity copied from the writes it
    // sees, and its own chip for the start-up jingle), 48 kHz stereo, up to now; withCpc / withPlayCity:
    // those chips in the mix (left out where the machine plays them itself)
    void hdmiSound(std::vector<int16_t>& out, bool withCpc, bool withPlayCity, double opl4Level = 1.0);
    bool hdmiShowsCpc() const;                      // |SCREEN,1: the HDMI output shows the CPC's screen
    bool hdmiShowsSplash() const;                   // the start-up screen (splash.c), until the CPC uses the card
    bool v9990Displaying() const;                   // the card's V9990 is displaying, R#8 DISP on
    long long frames = 0;                           // tick()s so far (a new HDMI picture each)
    int readUpperRom(int address) const;            // -1: no card ROM selected
    bool intAsserted() const;
    void tick();                                    // once a frame: the card's core 0 work
    bool cardRomSelected() const;                   // ROMDIS is driven for upper ROM reads

    struct Image { int number; std::string name; std::vector<uint8_t> data; };
    void debugReport(struct DebugReport& r);   // the debugger's view (debug_report.h)
    std::vector<Image> images;                      // from romFolder
private:
    void powerUp();
    std::function<long long()> ownClock;            // this card's machine's clock (attach)
    ub::V9990* chip = nullptr;                      // the card's own V9990 (made at the first power-up)
};

} // namespace cpcse
