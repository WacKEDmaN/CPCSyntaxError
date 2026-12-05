// CPCSyntaxError — the SSA-1 and dk'tronics speech synthesisers. See the header.
#include "speech.h"
#include "debug_report.h"

namespace cpcse {

SpeechSynth::SpeechSynth() { reset(); }

void SpeechSynth::setKind(Kind k) {
    if (k == kind) return;
    kind = k;
    // The SSA-1's SP0256 has its own 3.12 MHz resonator; the dk'tronics runs off the
    // expansion bus's 4 MHz. Either way one sample per 312 of its clocks.
    chipRate = (kind == Kind::DkTronics ? 4000000.0 : 3120000.0) / 312.0;
    reset();
}

bool SpeechSynth::loadRom(const Bytes& al2) {
    if (al2.size() != 0x800) return false;
    std::copy(al2.begin(), al2.end(), chip.rom.begin() + 0x1000);
    hasRom = true;
    reset();
    return true;
}

void SpeechSynth::reset() {
    chip.reset();
    chipPhase = 0.0; outPhase = 0.0;
    previous = current = last = 0.0f;
    queue.clear(); readIndex = 0;
    serialMode = false; escape = 0; pendingResult = -1; directMode = true;
    txBuffer.clear(); rxBuffer.clear(); rxCursor = 0;
    mp3.reset();
    ls3Reset();
}

bool SpeechSynth::handlesPort(int port) const {
    port &= 0xffff;
    if (kind == Kind::Ssa1) return port == 0xfbee || port == 0xfaee;
    if (kind == Kind::DkTronics) return port == 0xfbfe;
    // LambdaSpeak 3's Amdrum mode: "Decoding of IO addresses &FFxx will only be active when the
    // Amdrum mode is enabled" (its README).
    if (kind == Kind::LambdaSpeak3) return port == 0xfbee || port == 0xfbfe || (ls3Mode == LS3_AMDRUM && (port & 0xff00) == 0xff00);
    return false;
}

// What is on the other end of the UART: the MP3 module at its 9600 baud, or MIDI when the CPC
// set baud mode 6, "31250 BAUDs as required for MIDI" (the README).
void SpeechSynth::uartOut(int value) {
    if (serialBaud == 6 && midiOut) midiOut(value & 0xff);
    else mp3.receive(value);
}

void SpeechSynth::tx(int value) {
    if (directMode) uartOut(value);
    else if (txBuffer.size() < 524) txBuffer.push_back(value);    // 256 + 268, the manual's maximum
}

void SpeechSynth::serialWrite(int value) {
    // MIDI full duplex (&FF,50): "255 is a command prefix", 255 255 sends a 255, 255 20 leaves.
    if (midiDuplex) {
        if (midiEscape) {
            midiEscape = 0;
            if (value == 255) uartOut(255);
            else if (value == 20) midiDuplex = false;
            return;
        }
        if (value == 255) { midiEscape = 1; return; }
        uartOut(value);
        return;
    }
    if (escape == 2) { escape = 0; tx(value); return; }
    if (escape == 6) { escape = 0; serialBaud = value; return; }      // &FF,30,n: the baud mode
    if (escape == 3) { escape = 0; return; }                          // width / parity / stop
    if (escape == 4) { escape = 5; rxCursor = (size_t)value; return; }
    if (escape == 5) { escape = 0; rxCursor |= (size_t)value << 8; return; }
    if (escape == 1) {
        escape = 0;
        const size_t avail = rxBuffer.size();
        switch (value) {
            case 0xff: tx(0xff); break;
            case 1: escape = 2; break;
            case 2: for (int b : txBuffer) uartOut(b); txBuffer.clear(); break;
            case 3: pendingResult = (int)(avail & 0xff); break;
            case 4: pendingResult = (int)((avail >> 8) & 0xff); break;
            case 5: pendingResult = avail >= 524 ? 1 : 0; break;
            case 6: rxBuffer.clear(); rxCursor = 0; break;
            case 7: pendingResult = rxCursor < avail ? 1 : 0; break;
            case 8: pendingResult = rxCursor < avail ? rxBuffer[rxCursor] : 0; break;
            case 9: pendingResult = rxCursor < avail ? rxBuffer[rxCursor++] : 0; break;
            case 11: escape = 4; break;
            case 12: rxCursor = 0; break;
            case 13: rxCursor = avail ? avail - 1 : 0; break;
            case 14: pendingResult = directMode ? 1 : 0; break;
            case 16: directMode = true; break;
            case 17: directMode = false; break;
            case 20: serialMode = false; txBuffer.clear(); break;      // quit and reset serial mode
            case 30: escape = 6; break;
            case 31: case 32: case 33: escape = 3; break;
            case 50: midiDuplex = true; midiEscape = 0; break;
            default: break;
        }
        return;
    }
    if (value == 0xff) { escape = 1; return; }
    tx(value);
}

void SpeechSynth::writePort(int port, int value) {
    value &= 0xff;
    if (kind == Kind::LambdaSpeak3) {                              // speech_ls3.cpp
        if (ls3Mode == LS3_AMDRUM) { ls3Amdrum(value); return; }
        (void)port;
        ls3Write(value);
        return;
    }
    if (!hasRom) return;
    chip.ald_w((uint8_t)(kind == Kind::DkTronics ? (value & 0x3f) : (value & 0xff)));
}

int SpeechSynth::readPort(int) {
    int value = 0xff;
    if (kind == Kind::LambdaSpeak3) return ls3Read();
    if (kind == Kind::Ssa1) {
        if (!chip.sby_r()) value &= ~0x80;
        if (chip.lrq_r()) value &= ~0x40;
    } else if (kind == Kind::DkTronics) {
        if (chip.lrq_r()) value &= ~0x80;
    }
    return value;
}

void SpeechSynth::advanceMicrosecond() {
    if (kind == Kind::None) return;
    // The chip, at its own rate.
    chipPhase += chipRate / 1e6;
    while (chipPhase >= 1.0) {
        chipPhase -= 1.0;
        int16_t s = 0;
        chip.render(&s, 1);
        previous = current;
        current = (float)s / 8192.0f;     // MAME's HIGH_QUALITY output is 14 bits
    }
    // LambdaSpeak 3's own work (its Epson speech), its MP3 module, and what that says back
    // over the UART.
    if (kind == Kind::LambdaSpeak3) {
        ls3Advance();
        mp3.advanceMicrosecond(outputRate);
        while (!mp3.transmit.empty()) {
            if (rxBuffer.size() < 768) rxBuffer.push_back(mp3.transmit.front());
            mp3.transmit.pop_front();
        }
    }
    // ...and the host's, interpolating between the chip's last two samples.
    outPhase += outputRate / 1e6;
    while (outPhase >= 1.0) {
        outPhase -= 1.0;
        const float t = (float)chipPhase;
        last = previous + (current - previous) * t + ttsSample * 0.8f + pcmSample * 0.8f;
        queue.push_back(last);
    }
    if (readIndex > 4096) { queue.erase(queue.begin(), queue.begin() + (long)readIndex); readIndex = 0; }
    if (queue.size() - readIndex > (size_t)(outputRate / 4)) readIndex = queue.size() - (size_t)(outputRate / 4);
}

// The debugger's view: the board, its ports, the LambdaSpeak's mode and settings, the queue,
// the EEPROM and its pointers.
void SpeechSynth::debugReport(DebugReport& r) {
    static const char* modes[] = { "SSA-1", "Epson", "DECtalk", "dk'tronics", "Amdrum", "SSA-1 (SP0256)", "dk'tronics (SP0256)",
                                   "EEPROM upload", "EEPROM play", "serial" };
    r.group("Board");
    r.text("kind", kind == Kind::Ssa1 ? "Amstrad SSA-1" : kind == Kind::DkTronics ? "dk'tronics" : kind == Kind::LambdaSpeak3 ? "LambdaSpeak 3" : "none");
    r.flag("SP0256-AL2 ROM", hasRom);
    r.row("steps queued", "%d (the front one %lld usec in)", (int)steps.size(), stepUs);
    r.flag("Z80 held", holdsCpu());
    r.row("allophones waiting", "%d", (int)allophones.size());
    r.row("byte for the next read", "%d", pendingResult);
    if (!speechError.empty()) r.text("host speech", speechError);
    r.group("Ports");
    if (kind == Kind::Ssa1) { r.text("&FBEE out", "an allophone"); r.text("&FBEE in", "status (b7 LRQ, b6 SBY)"); r.text("&FAEE", "the same"); }
    if (kind == Kind::DkTronics) { r.text("&FBFE out", "an allophone"); r.text("&FBFE in", "status (b7 SBY)"); }
    if (kind == Kind::LambdaSpeak3) {
        r.text("&FBEE", "the SSA-1 port: commands and text");
        r.text("&FBFE", "the dk'tronics port");
        if (ls3Mode == LS3_AMDRUM) r.text("&FFxx out", "the Amdrum's DAC");
    }
    if (kind == Kind::LambdaSpeak3) {
        r.group("LambdaSpeak 3");
        r.text("mode", ls3Mode >= 0 && ls3Mode < 10 ? modes[ls3Mode] : "?");
        r.row("voice / rate / volume", "%d / %d / %d", ls3Voice, ls3Rate, ls3Volume);
        r.row("language", "%d", ls3Language);
        r.flag("blocking", ls3Blocking);
        r.flag("spoken confirmations", ls3Confirm);
        r.row("command bytes to come", "%d", ls3Pending);
        r.row("serial baud", "%d", serialBaud ? serialBaud : 9600);
        r.flag("serial (UART) mode", serialMode);
        r.row("text waiting for its CR", "%d characters", (int)textBuffer.size());
        r.text("text", textBuffer);
        r.row("UART in / out", "%d / %d bytes", (int)rxBuffer.size(), (int)txBuffer.size());
        r.group("EEPROM");
        r.text("file", eepromPath.empty() ? "(none)" : eepromPath);
        r.row("stage", "%d", eeStage);
        r.row("address / end", "&%05X / &%05X", (unsigned)eeAddress, (unsigned)eeEnd);
        r.row("play", "channel %d, &%05X-&%05X, %d channels", playChannel, playStart, playEnd, playChannels);
        for (int i = 0; i < 4; i++) {
            const PcmChannel& c = pcmChannels[(size_t)i];
            char n[24];
            std::snprintf(n, sizeof n, "PCM channel %d", i);
            r.row(n, "&%05X to &%05X, speed %d, value %d", (unsigned)c.address, (unsigned)c.end, c.speed, c.value);
        }
        r.ram("EEPROM (128K)", eeprom.data(), eeprom.size(), 0, (int)eeAddress);
    }
}

} // namespace cpcse
