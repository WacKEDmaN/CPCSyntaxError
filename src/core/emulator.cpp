// CPCSyntaxError — CPC and GX4000 machine core.
#include "emulator.h"
#include "memory.h"
#include "asic.h"
#include "z80.h"
#include "gate_array.h"
#include "crtc.h"
#include "keyboard.h"
#include "ay.h"
#include "dac.h"
#include "tape.h"
#include "ppi.h"
#include "gamepad.h"
#include "fdc.h"
#include "m4.h"
#include "v9990.h"
#include "ultraboost.h"
#include "opl4.h"
#include "playcity.h"
#include "rs232.h"
#include "speech.h"
#include "host_midi.h"
#include "symbiface_mouse.h"
#include "sf2_rtc.h"
#include "sf3.h"
#include "symbiface_ide.h"
#include "ch376.h"
#include "albireo_serial.h"
#include "hd20.h"
#include "multiface.h"
#include "dandanator.h"
#include "monitor_model.h"
#include "monitor_renderer.h"
#include "lightgun.h"
#include "video.h"
#include "dsk_edit.h"

namespace cpcse {

static std::vector<int> arrToVec(const std::array<uint8_t, 17>& a) { return std::vector<int>(a.begin(), a.end()); }
static std::vector<int> arrToVec16(const std::array<uint16_t, 32>& a) { std::vector<int> v; v.reserve(32); for (uint16_t x : a) v.push_back(x); return v; }
static std::vector<int> arrToVec(const std::array<uint8_t, 16>& a) { return std::vector<int>(a.begin(), a.end()); }
static Bytes sliceAsicRam(const Bytes& ram, int a, int b) { return Bytes(ram.begin() + a, ram.begin() + b); }

GX4000::GX4000() {
    memory = new GXMemory(64); plusHardware = true; hasFdc = false;
    memory->setTimingProvider([this](int offset, bool, int) { advanceHardwareToInstructionOffset(offset); });
    asic = new PlusAsic(memory);
    gateArray = new GateArray(memory, asic, true);
    m4 = new M4Board(this);
    v9990 = new V9990();
    ultraboost = new UltraboostCard();
    ultraboost->attach([this] { return machineCycles + hardwareCyclesAdvanced; });   // (its own V9990: not the GFX9000)
    ultraboost->microsClock = [this] { return ubMicros; };
    ultraboostBus();
    memory->busWriteHook = [this](int address, int value) { if (ultraboost->enabled) ultraboost->memoryWrite(address, value); };
    opl4 = new Opl4Card();
    playcity = new PlayCity();
    serial = new AmstradSerial();
    speech = new SpeechSynth();
    speech->midiOut = [](int byte) { HostMidi::send(byte); };   // LambdaSpeak 3 at 31250 baud
    symbifaceMouse = new SymbifaceMouse();
    sf2Rtc = new Symbiface2Rtc();
    sf3 = new Symbiface3();
    ide = new SymbifaceIde();
    albireo[0] = new Ch376(0xfe80);
    albireo[1] = new Ch376(0xfe40);
    albireoSerial = new AlbireoSerial();
    hd20 = new Hd20();
    multiface = new Multiface2();
    dandanator = new Dandanator();
    dandanator->clock = &machineCycles;
    memory->setUpperRomReadHandler([this](int address, int rom) {
        // The Ultraboost drives ROMDIS for its own ROM numbers (it decodes &DFxx itself)
        const int card = ultraboost->readUpperRom(address);
        if (card >= 0) return card;
        return m4 ? m4->readMemory(address, rom) : -1;
    });
    classicMonitorCharacter = 0; classicMonitorLine = 0; classicMonitorFrame = 0;
    classicMonitorLineCharacters = 64; classicMonitorHsyncLimit = 64 * 16; classicMonitorHsyncCount = 0;
    classicMonitorHsyncMatch = 0;
    gateArrayHsyncPending = 0;
    monitorRenderer = new CtmMonitor();
    // ACCC §16.2.2: the GATE ARRAY divides CK16 down for the CRTC. The monitor is on
    // the fast side of that divider, so it is clocked from here -- on a Plus as on a
    // CPC: the ASIC is that machine's GATE ARRAY, and its C-SYNC goes to a monitor too.
    // the Gate Array's /INT as the Ultraboost sees it: an edge only if the line was high (not
    // still held from one the Z80 hasn't taken, nor by the card)
    gateArray->onIntRaise = [this]() {
        static int dbg = std::getenv("CPCSE_UB_DBG") ? std::atoi(std::getenv("CPCSE_UB_DBG")) : 0;
        if (dbg > 0) { dbg--; std::printf("[dbg] GA INT at us=%lld C0=%d C4=%d C9=%d R2=%d\n", ubMicros, crtc->horizontal, crtc->vertical, crtc->raster, crtc->registers[2]); }
        if (ultraboost->enabled && cpu && cpu->pendingInterrupt == -1 && !ultraboost->intAsserted()) ultraboost->intEdge();
    };
    gateArray->pixelSink = [](void* machine) { static_cast<GX4000*>(machine)->advanceClassicMonitorCharacter(); };
    gateArray->pixelSinkContext = this;
    gateArray->pixelRunSink = [](void* machine, int n) { static_cast<GX4000*>(machine)->advanceClassicMonitorRun(n); };
    gateArray->onTraceRaise = [this](const char* why, bool raised, int r52) {
        std::fprintf(stderr, "f%-6d %-8s %-8s C0=%2d C4=%3d C9=%d  R52=%2d\n",
                     crtc ? crtc->frame : -1, raised ? "RAISE" : "(no int)", why,
                     crtc ? crtc->horizontal : -1, crtc ? crtc->vertical : -1,
                     crtc ? crtc->raster : -1, r52);
    };
    classicDisplayOriginY = 40 + 2;   // V26 delay (ACCC §16.1)
    spritePatternSnapshot.clear(); spritePatternRevision = -1;

    Crtc6845Options o;
    o.onHsync = [this]() {
        // The mode latch used to be taken here, at the end of the HSYNC-CRTC. ACCC
        // §9.3.3's chronogram puts it at the end of HSYNC-GA instead (6 µsec, +1 for
        // the ASIC's lag), which is what GateArray::onCharacter now does on both
        // machines — so there is no second, later latch.
        // ACCC §27.6 (p.288): the interrupt's deadline is one µsec later on CRTC 3 and
        // 4 than on 0, 1 and 2, because the ASIC passes the end of HSYNC on late. Only
        // the GATE ARRAY's own reaction (R52, and so the interrupt) is deferred here;
        // the monitor's line timing carries that delay separately in the renderer.
        // ACCC §9.3.4.1: an R3.JIT ends the HSYNC early and decides the pending graphic
        // mode update with it -- cancelled below the 3rd µsec, taken from the 3rd.
        // crtc->hsyncCounter is the 1-based microsecond it stopped on.
        if (crtc->hsyncEndedJit) gateArray->onHsyncStoppedByJit(crtc->hsyncCounter);
        if (crtc->hsyncEndedByBlockWrite) gateArray->onHsyncCutShort(crtc->hsyncCounter);
        int hsyncDelay = crtc->behaviour->hsyncDisplayDelayCharacters();
        // onCharacter() runs later in this SAME character, so the countdown has to be
        // one longer than the lag for the Gate Array to see the HSYNC end a whole
        // microsecond late. ACCC §27.6 measures that microsecond directly: the interrupt
        // lands 16/10/3/18 usec after C0vs=R2 on CRTC 3 and 4 where CRTC 0, 1 and 2 give
        // 15/9/2/17. With the countdown set to the lag itself it fired here and the
        // ASIC's extra usec disappeared.
        // ...but the C-HSYNC the monitor sees ends on the pin, now: the ASIC delays the
        // WHOLE HSYNC (§15.1 p.146, "over a length R3 usec"), and only the end was being
        // delayed here, which stretched every pulse by a usec (GateArray::cHsyncFallArmed).
        if (hsyncDelay > 0) { gateArray->armCHsyncFall(hsyncDelay); gateArrayHsyncPending = hsyncDelay + 1; }
        else gateArray->onHsync();
        crtc->gateArrayBlanking = gateArray->blanking();   // ACCC §16.2.1
        // ACCC §16.1: C-SYNC reaches the monitor when V26 reaches 2, two HSYNCs
        // after the CRTC raised VSYNC.
        if (gateArray->consumeMonitorSyncStart()) {
            dbgVsyncCount++;
            // The legacy monitor is NOT told about this: it separates the vertical
            // sync out of the C-SYNC stream itself, with an integrator, exactly as
            // the CTM's LA7800 does. Only the beam renderer still takes the event.
            // ACCC §16.6: how high the beam retraces depends on where in the line the
            // C-VSYNC arrived, so the position travels with the event.
            monitorSyncCharacter = crtc->horizontal;
            monitorSyncLineLength = crtc->registers[0];
            if (onBeamVsync) onBeamVsync();
        }
    };
    o.onHsyncStart = [this]() {
        int rasterLine = ((crtc->vertical & 0x3f) << 3) | (crtc->raster & 7);
        int hsyncWidth = (crtc->registers[3] & 0x0f) ? (crtc->registers[3] & 0x0f) : 16;
        // ACCC §9.3.1: the graphic-mode latch belongs to the GATE ARRAY/ASIC and is
        // driven by HSYNC-GA on every machine ("for all CPCs without exception,
        // CRTC's 0 to 4"), so it is armed here for the Plus as well as the classic.
        // ACCC §15.3.4: on a C3l overflow CRTC 1 puts an INVISIBLE END out first and only
        // then the restart. Without the end, resetting H06 merely stretches the pulse the
        // GATE ARRAY is already sending and no second monitor sync ever leaves the chip.
        if (crtc->hsyncRestartFromOverflow) gateArray->endCHsync();
        gateArray->onHsyncStart(crtc->effectiveHsyncWidth(),
            crtc->behaviour->hsyncDisplayDelayCharacters(),
            crtc->hsyncArmedBetweenCharacters,
            crtc->behaviour->hsyncFallPhase16(crtc->effectiveHsyncWidth()));   // ACCC §14.4 p.134, per chip
        // The monitor is NOT wired to the CRTC. Its horizontal reference is the GATE
        // ARRAY's C-HSYNC, which that chip times itself from H06 (ACCC §16.2.3), so
        // the retrace is raised from onCharacter below when SIG_GA_HSYNC rises --
        // not here, where only the CRTC's pin has moved.
        if (plusHardware != false) asic->onHsyncStart(ay, rasterLine, hsyncWidth);
    };
    // ACCC §14.5.3: the CRTC 3/4 HSYNC end that onHsync deferred by the ASIC's lag did not
    // happen in the chip, so neither the C-HSYNC fall nor the R52 step reaches the ASIC.
    o.onHsyncEndRevoked = [this]() {
        gateArrayHsyncPending = 0;
        gateArray->revokeCHsyncFall();
    };
    o.onHsyncCancelled = [this]() {
        gateArray->cancelHsyncStart();
        crtc->gateArrayBlanking = gateArray->blanking();
    };
    // The Plus PRI on an HSYNC that runs past R0: the new line starts with the HSYNC still on
    // (PlusAsic::onHsyncStart has the measurements). crtc->hsync is the state after the
    // last character of the old line, so it is true when the HSYNC goes on into C0=0.
    o.onScanline = [this](int) {
        if (plusHardware && crtc->hsync) asic->onLineStartInHsync(((crtc->vertical & 0x3f) << 3) | (crtc->raster & 7));
    };
    o.onCharacterStart = [this]() {
        captureRasterCharacter();
        if (onBeamCharacter && plusHardware == false) onBeamCharacter();
    };
    o.onCharacter = [this]() {
        ubMicros++;                                   // (the Ultraboost's event clock)
        if (gateArrayHsyncPending > 0 && --gateArrayHsyncPending == 0) {
            gateArray->onHsync();                         // ACCC §27.6.5 (ASIC lag)
            crtc->gateArrayBlanking = gateArray->blanking();
        }
        gateArray->onCrtcVsyncPin(crtc->vsync);          // ACCC §16.2.3 / p.164 (CRTC 3/4)
        gateArray->onCharacter();
        // The 16 Pixel-M2 just clocked the monitor; what the machine mirrors of it is read
        // at character boundaries only, so it is copied once per character, not per pixel.
        syncClassicMonitorTiming();
        // ACCC §16.2.3: SIG_GA_HSYNC rises H06 characters after the CRTC's HSYNC did.
        // The legacy monitor reads the C-SYNC pin itself in advanceClassicMonitorCharacter
        // below; the beam renderer still wants the edge as an event.
        gateArray->consumeCHsyncStart();              // the legacy monitor reads the level
        // ACCC §14.3/§14.4: the sweep starts where C-HSYNC ENDS, which is why a pulse
        // that stops early moves the picture right. Homing the beam on the pulse's
        // START meant correcting for a width the monitor cannot know yet -- one line
        // stale, and measurably worse (module A CRTC 0 2536.2 -> 2558.4).
        if (plusHardware == false && gateArray->consumeCHsyncEnd()) {
            if (onBeamHsync) onBeamHsync();
        }
        if (plusHardware != false) asic->onCharacter();
        ay->advanceTStates(4); dac->advanceTStates(4); ppi->advanceTStates(4); fdc->advanceCycles(1); tape->advanceCycles(1);
        if (playcity->enabled) { playcity->advanceMicrosecond(); playcity->cursorPin(crtc->cursorOutput()); }
        speech->advanceMicrosecond();
        sf3->advanceMicrosecond();
        if (serial->enabled) serial->advanceMicrosecond();
        if (albireoSerial->enabled) albireoSerial->advanceMicrosecond(crtc->cursorOutput(), albireo[0]->enabled && albireo[0]->intPending);
        if (analyser.enabled) recordAnalyser();
        if (busProbe.enabled) sampleExpansionBus();
    };
    o.onVsyncStart = [this]() {
        gateArray->onVsyncStart(crtc->hsync,
            crtc->behaviour->cVsyncNeedsCrtcVsync());       // ACCC §16.2.3: the pin gates it on CRTC 3/4
        // ACCC §16.2.1 (p.160): "The GATE ARRAY reacts as soon as it receives the VSYNC
        // signal from the CRTC", so the black opens on this character, not at the next
        // HSYNC end. The mirror was only refreshed from the HSYNC callbacks, so a VSYNC an
        // R7 write starts part-way through a line drew its black from the next line on.
        // MEASURED on SHAKER DT/A1-A3 (CRTC 1): the real CPC's band top steps down at the
        // R7 write position; ours was flat.
        crtc->gateArrayBlanking = gateArray->blanking();
        // ACCC §16.1: the monitor is not driven from the CRTC's VSYNC directly — the
        // GATE ARRAY's V26 counter delays the composite C-SYNC by two HSYNCs. The
        // monitor is therefore synced from onHsync above, not from here.
    };
    // Neither the CRTC's C4 wrap nor its C0 wrap is a picture or a line: the monitor
    // decides both from the C-SYNC it is sent (advanceClassicMonitorCharacter), on the
    // Plus as on the CPC. The Plus used to file one record per CRTC line and close its
    // picture at the CRTC frame after a VSYNC, which an R0 rupture (sixteen CRTC lines
    // in one monitor line, SHAKER A3) or a suppressed VSYNC (Alcon 2020) tore apart.
    o.onSelect = [this](int value) { if (plusHardware) asic->advanceUnlock(value); };
    o.onLightgunBeam = [this](int, int) {
        // asked first, and the mode read in place: a copy of the string each call was a
        // string built and freed for every character
        if (!crtc->lightgunEnabled) return;
        if (crtc->lightgunType == "lightpen" || crtc->lightgunType == "trojan") {
            // ON THE CRTC's LPEN PIN: a light pen on the expansion port (pin 47, ACCC 22; the
            // dk'tronics kind, which has nothing on the joystick port) is on the glass while the
            // mouse button is down, and the Trojan Light Phazer sees while its trigger is. The
            // beam strobes the CRTC EACH time it passes, and the chip then latches its own MA
            // (UM6845R data sheet, LPEN). Operation Wolf needs that: the trigger makes it show
            // a white page and poll R16 until the address is in that page (&2263), frames after
            // the trigger went down. One strobe a pull left it the address from before.
            if (!crtc->lightgunTriggered) return;
            const Beam at = lightgunBeamCanvasPosition();
            if (lightPenBeamAtAim(at.x, at.y, crtc->lightgunX, crtc->lightgunY)) crtc->strobeLightPen();
            return;
        }
        static const std::string none;
        const std::string& mode = keyboard ? keyboard->lightgunMode : none;
        if (mode != "gunstick" && mode != "westphaser") return;
        Beam beam = lightgunBeamCanvasPosition();
        double aimX = crtc->lightgunX, aimY = crtc->lightgunY;
        bool aimValid = std::isfinite(aimX) && std::isfinite(aimY)
            && aimX >= 0 && aimX < crtc->lightgunViewWidth
            && aimY >= 0 && aimY < crtc->lightgunViewHeight;
        if (!aimValid) { keyboard->setLightgunBeamHit(false); westphaserPulse = 0; return; }
        if (mode == "westphaser") {
            if (beam.y < crtc->lightgunViewHeight && westphaserBeamHit(beam.x, beam.y, aimX, aimY)) westphaserPulse = WESTPHASER_PULSE_USEC;
            keyboard->setLightgunBeamHit(westphaserPulse > 0);
            if (westphaserPulse > 0) westphaserPulse -= 1;
        } else {
            updateGunstickSensor(beam, aimX, aimY);
        }
    };
    o.getHorizontalScroll = [this]() { return asic->verticalScroll; };
    o.getSplit = [this]() -> std::optional<CrtcSplit> { return asic->rasterSplitLine ? std::optional<CrtcSplit>(CrtcSplit{ asic->rasterSplitLine, asic->splitAddress }) : std::nullopt; };
    crtc = new CRTC6845(o);

    asic->onSoftScrollChange = [this]() { crtc->vlc = crtc->videoRaster(asic->verticalScroll); };
    // CPCSE_TRACE_ASIC=<n>: the first n writes to &6800-&6807 (PRI, SPLT, SSA, SSCR, IVR) with the
    // CRTC counters they land on, from frame CPCSE_TRACE_ASIC_FROM on. To stderr.
    if (const char* want = std::getenv("CPCSE_TRACE_ASIC")) {
        static long budget = 0;
        static long from = 0;
        budget = std::atol(want);
        from = std::getenv("CPCSE_TRACE_ASIC_FROM") ? std::atol(std::getenv("CPCSE_TRACE_ASIC_FROM")) : 0;
        asic->traceAsicPalette = std::getenv("CPCSE_TRACE_ASIC_PAL") != nullptr;
        asic->onRegisterWrite = [this](int address, int value) {
            if (budget <= 0 || crtc->frame < from) return;
            budget -= 1;
            std::fprintf(stderr, "f%-6d &%04X <- %02X  C0=%2d C4=%3d C9=%d  pc=%04X\n", crtc->frame,
                         0x4000 + address, value & 0xff, crtc->horizontal, crtc->vertical, crtc->raster, cpu->pc & 0xffff);
        };
    }
    keyboard = new KeyboardMatrix();
    keyboard->onLightgunRead = [this](const std::string& mode) {
        if (mode == "gunstick") refreshGunstickRenderedSample();
    };
    ay = new AY38912(keyboard);
    ay->plusStereo = plusHardware;
    dac = new CpcDac();
    tape = new CPCTapeDrive(ay);
    ppi = new PPI8255(ay, [this]() { return crtc->vsyncPinActive(); }, tape);
    dac->onPrinterStrobe = [this](int) { ppi->onPrinterStrobe(dac->mode == "matrix" ? 0 : 4000); };
    gamepad = new GamepadController(keyboard);
    fdc = new UPD765A();
    cpuIoAccessed = false;

    Z80Ports ports;
    ports.write = [this](int port, int value, int timingOffset, const std::string& kind) {
        advanceHardwareToInstructionOffset(cpcIoEffectOffset(timingOffset, kind, port));
        cpuIoAccessed = true;
        // ACCC §13.3 note 3: OUTI/OUTD reach the CRTC differently from OUT(C),r8.
        crtc->lastWriteBlockIo = kind == "block-out";
        writePort(port, value);
    };
    // /WAIT on the expansion bus: the GFX9000's V9990 holds an access while it is busy
    // (its pin description, p.5), and lets it go when it is done. The Gate Array lets the
    // Z80 go only on its microsecond, so the hold is whole microseconds.
    ports.ioWait = [this](int port, int timingOffset, bool write) -> int {
        if (!v9990->handlesPort(port)) return 0;   // (the GFX9000's /WAIT; the Ultraboost has none)
        const double us = v9990->ioWait(port, write, machineCycles + timingOffset);
        return us > 0 ? (int)std::ceil(us - 1e-9) * 4 : 0;
    };
    ports.read = [this](int port, int timingOffset, const std::string& kind) {
        advanceHardwareToInstructionOffset(cpcIoEffectOffset(timingOffset, kind, port));
        cpuIoAccessed = true;
        int value = readPort(port);
        // ACCC §4.4 (p.25): "the CRTCs are not connected to the Z80A's RD and WR
        // pins, so there is no detection of the I/O direction. Consequently, if a
        // read instruction is used on a write register of the CRTC, then a data is
        // sent to the CRTC ... with the IN A,(n) instruction, it is possible to send
        // the contents of A to the An port, just as it can be done with the OUT
        // (n),A instruction." The compendium's own example is
        //     LD A,%00011001 : IN A,(#FF)   ; sends #19 to the selected CRTC register
        // Port bits 9-8 pick the CRTC function; 0 and 1 are its write ports. For
        // IN A,(n) the byte on the bus is A, which is the port's high byte.
        if ((port & 0x4000) == 0 && (((unsigned)port >> 8) & 3) <= 1 && kind == "in-n") {
            crtc->lastWriteBlockIo = false;
            crtc->write(port, ((unsigned)port >> 8) & 0xff);
        }
        return value;
    };
    ports.im0Address = [](int) { return 0x0038; };
    ports.acknowledge = [this]() { acknowledgeInterrupt(); };
    // ACCC §8 DISPLAY, Z80A & GATE ARRAY (p.44-45): a Z80A write into video RAM is
    // seen by the GATE ARRAY from the microsecond the write actually lands in, not
    // from the start of the instruction. §8.1's LD (HL),reg8 spanning C0vs 00-01 shows
    // the old byte at video pointers 0 and 1 and the new one at 2 and 3 — the two
    // bytes read in the same microsecond as the write. "The RAM reading by the GATE
    // ARRAY/ASIC for data modified by the Z80A is the same for all CPC's."
    // So the display hardware is advanced to the write's own microsecond before the
    // byte changes; rounding DOWN, because the character of that microsecond has not
    // been read out yet when the write occurs.
    memory->setTimingProvider([this](int offset, bool write, int) {
        if (write) advanceHardwareToInstructionOffset(offset & ~3);
    });
    cpu = new Z80(memory, ports);
    // The tape's fast loading asks who reads a block: the firmware's reader runs in the OS
    // ROM (&0000-&3FFF, the lower ROM in); a loader of the program's own runs in RAM.
    tape->firmwareListening = [this]() { return memory->lowerEnabled && (cpu->pc & 0xffff) < 0x4000 && memory->dandanatorZone(cpu->pc & 0xffff) < 0; };
    multiface->attach(memory, cpu);
    cpu->onLowM1 = [this](int address) { if (multiface->enabled) multiface->opcodeFetch(address); };
    // The GATE ARRAY stretches every M-cycle out to a whole microsecond, so a bus
    // access starts on a microsecond boundary and never inside one.
    cpu->alignBusToMicroseconds = true;
    gateArray->attachCpu(cpu);
    gateArray->onInterruptReset = [this]() {
        cpu->pendingInterrupt = -1;
        gateArray->interruptCounter = 0;
        // ACCC §27 (p.284): "If the request to reset R52 counter to 0 is made via the
        // RMR function of the Gate Array and this request takes place on the last
        // µsecond of the HSYNC (C0=R2+R3-1), then the reset to 0 has priority over
        // incrementation. If the request comes 1 µsecond before the end of the HSYNC
        // (C0=R2+R3-2), then R52 is zeroed, then incremented on R2+R3-1." The second
        // case needs nothing: the increment at the HSYNC end simply follows.
        int hsyncEnd = crtc->registers[2] + crtc->effectiveHsyncWidth();
        if (crtc->hsync && crtc->horizontal == ((hsyncEnd - 1) & 0xff))
            gateArray->suppressNextR52Increment = true;
        asic->clearGateArrayInterrupt();
    };
    asic->onAsicInterrupt = [this](int vector) { cpu->requestInterrupt(vector); };
    asic->hasPendingInterrupt = [this]() { return cpu->pendingInterrupt != -1; };
    asic->clearPendingInterrupt = [this]() { cpu->pendingInterrupt = -1; };
    crtc->getRasterFrame = [this]() -> const std::vector<std::shared_ptr<RasterLine>>& { return rasterFrame; };
    crtc->getPreviousRasterFrame = [this]() -> const std::vector<std::shared_ptr<RasterLine>>& { return previousRasterFrame; };
    crtc->getFrameRegisters = [this]() { return videoFrameRegisters; };
    crtc->usesPhysicalRasterFrame = []() { return true; };   // the monitor's frame, on every machine
    crtc->getPhysicalFrameOriginY = [this]() { return classicDisplayOriginY; };
    videoFrameRegisters = crtc->registers; videoCaptureRegisters = crtc->registers;
    classicFrameOvershoot = 0;
}

GX4000::~GX4000() {
    delete cpu; delete fdc; delete gamepad; delete ppi; delete tape; delete dac; delete ay; delete keyboard;
    delete crtc; delete monitorRenderer; delete sf3; delete ide; delete albireo[0]; delete albireo[1]; delete albireoSerial; delete hd20; delete multiface; delete dandanator; delete sf2Rtc; delete symbifaceMouse; delete v9990; delete ultraboost; delete opl4; delete playcity; delete serial; delete speech;
    delete m4; delete gateArray; delete asic; delete memory;
}

void GX4000::fitDandanator(bool on) {
    dandanator->enabled = on && dandanator->flash;
    memory->dandanator = dandanator->enabled ? dandanator : nullptr;
    cpu->m1Watcher = dandanator->enabled ? dandanator : nullptr;
}

void GX4000::applyGunstickProbeBrightness(bool bright) {
    if (keyboard) keyboard->setLightgunBeamHit(bright);
}
void GX4000::refreshGunstickRenderedSample() {
    if (!keyboard || keyboard->lightgunMode != "gunstick" || !crtc || !crtc->lightgunEnabled
        || (!lightgunRasterSampler && !lightgunPixelSampler)) return;
    double aimX = crtc->lightgunX, aimY = crtc->lightgunY;
    if (!std::isfinite(aimX) || !std::isfinite(aimY)
        || aimX < 0 || aimX >= crtc->lightgunViewWidth
        || aimY < 0 || aimY >= crtc->lightgunViewHeight) {
        keyboard->setLightgunBeamHit(false);
        return;
    }
    int sampleX = (int)std::floor(aimX);
    if (lightgunRasterSampler) {
        std::optional<int> first = lightgunRasterSampler(sampleX, (int)aimY);
        std::optional<int> second = lightgunRasterSampler(sampleX ^ 1, (int)aimY);
        if (first.has_value() || second.has_value()) {
            applyGunstickProbeBrightness((first.value_or(0) != 0) || (second.value_or(0) != 0));
            return;
        }
    }
    applyGunstickProbeBrightness(isLightgunPixelBright(sampleX, aimY)
        || isLightgunPixelBright(sampleX ^ 1, aimY));
}
void GX4000::updateGunstickSensor(Beam beam, double aimX, double aimY) {
    if (!gunstickBeamAtAim(beam.x, beam.y, aimX, aimY)) return;
    int sampleX = (int)std::floor(aimX);
    bool bright = isLightgunPixelBright(sampleX, aimY) || isLightgunPixelBright(sampleX ^ 1, aimY);
    applyGunstickProbeBrightness(bright);
}
void GX4000::completeRasterFrame() {
    dbgFrameCount++;
    { int disp = 0; for (auto& l : rasterCapture) if (l && l->vDisplay) { for (uint8_t b : l->displayEnabled) if (b) { disp++; break; } } if (disp == 0) dbgBlankFrames++; }
    // The frame before last is let go here: its records that nothing else holds are kept
    // for captureRasterState to fill again, with their buffers (a line is a dozen of them).
    for (auto& l : previousRasterFrame)
        if (l && l.use_count() == 1 && rasterPool.size() < 1024) rasterPool.push_back(std::move(l));
    previousRasterFrame = rasterFrame;
    rasterFrame = rasterCapture; rasterCapture.clear();
    if (crtc->lightgunEnabled) {
        const int locked = monitorRenderer->lockedFieldLines();
        lightgunFrameLines = (int)rasterFrame.size();
        lightgunOriginY = monitorRenderer->vHold != 0 && monitorRenderer->endedFrameFreeRun
            ? 280 - (locked > 0 ? locked : 0)
            : physicalFrameOriginFromVsync(rasterFrame, classicDisplayOriginY, locked);
    }
    videoFrameRegisters = videoCaptureRegisters;
    videoCaptureRegisters = crtc->registers;
}
// ---- a re-lock moves the LINE BOUNDARY, so characters move across it ------------------
//
// A monitor line's record holds what the GATE ARRAY put out during ONE SWEEP, filed by
// the sweep's character counter. When CtmMonitor re-locks onto a sync that arrived far
// from where the free-running sweep expected it, the real sweep would have flown back AT
// that sync -- so the boundary between this record and the one above it was in the wrong
// place, and the characters between the two positions were filed on the wrong side.
//
// Moving the record sideways (monitorLineOffset) places everything it holds, but it cannot
// bring back a character that went into the NEIGHBOURING record. Pinball Dreams showed it:
// on the frames where its rupture line is 20 characters long the free-running flyback falls
// one character after the table line starts, so that line's C0=0 was filed as the last slot
// of the line above -- drawn at x=815, off the screen -- and the table's first line lost its
// first character. These move the characters across and keep the ink they were shown in.
static RasterSegment relockStateAt(const RasterLine& line, int slot) {
    const RasterSegment* last = nullptr;
    for (const auto& seg : line.segments) if (seg.character <= slot) last = &seg;
    RasterSegment out;
    if (last) out = *last;
    else {
        out.mode = line.mode; out.locked = line.locked;
        out.gaPalette = line.gaPalette; out.palette = line.palette;
        out.horizontalScroll = line.horizontalScroll; out.verticalScroll = line.verticalScroll;
        out.extendBorder = line.extendBorder;
        out.spriteAttributes = line.spriteAttributes; out.spriteMagnification = line.spriteMagnification;
    }
    out.modeBefore = out.mode; out.modeSwitchPixel = -1;   // a boundary, not a mid-byte split
    return out;
}
static bool relockSameState(const RasterSegment& a, const RasterSegment& b) {
    return a.mode == b.mode && a.locked == b.locked && a.gaPalette == b.gaPalette && a.palette == b.palette;
}
static void relockMoveSlot(const RasterLine& from, int fs, RasterLine& to, int ts) {
    to.videoBytes[ts * 2] = from.videoBytes[fs * 2]; to.videoBytes[ts * 2 + 1] = from.videoBytes[fs * 2 + 1];
    to.displayEnabled[ts] = from.displayEnabled[fs]; to.horizontalCounters[ts] = from.horizontalCounters[fs];
    to.hsyncBlackFrom[ts] = from.hsyncBlackFrom[fs]; to.hsyncBlackTo[ts] = from.hsyncBlackTo[fs];
}
static void relockClearSlot(RasterLine& line, int slot) {
    line.videoBytes[slot * 2] = line.videoBytes[slot * 2 + 1] = 0;
    line.displayEnabled[slot] = 0; line.horizontalCounters[slot] = 0;
    line.hsyncBlackFrom[slot] = 16; line.hsyncBlackTo[slot] = 16;
}
// chars > 0: the sweep should have started `chars` characters EARLIER (the sync came
// early), so the last `chars` characters of `prev` belong at the front of `cur`.
// chars < 0: it should have started later, so the first -chars of `cur` belong to `prev`.
static void relockRefile(RasterLine& prev, RasterLine& cur, int chars) {
    const int SLOTS = (int)cur.displayEnabled.size();
    if (chars > 0) {
        const int pc = prev.capturedCharacters;
        const int n = std::min(chars, pc);
        const RasterSegment curBase = relockStateAt(cur, -1);
        const RasterSegment carried = relockStateAt(prev, pc - n);
        for (int slot = SLOTS - 1; slot >= chars; slot -= 1) relockMoveSlot(cur, slot - chars, cur, slot);
        for (int slot = 0; slot < chars; slot += 1) relockClearSlot(cur, slot);
        for (int k = 0; k < n; k += 1) {
            relockMoveSlot(prev, pc - n + k, cur, chars - n + k);
            relockClearSlot(prev, pc - n + k);
        }
        std::vector<RasterSegment> front, kept;
        for (const auto& seg : prev.segments) {
            if (seg.character > pc - n) { RasterSegment m = seg; m.character = seg.character - (pc - n) + (chars - n); front.push_back(m); }
            else kept.push_back(seg);
        }
        prev.segments = kept;
        std::vector<RasterSegment> merged;
        if (!relockSameState(carried, curBase)) { RasterSegment c = carried; c.character = chars - n; merged.push_back(c); }
        for (auto& seg : front) merged.push_back(seg);
        const RasterSegment endOfMoved = merged.empty() ? curBase : merged.back();
        if (!relockSameState(endOfMoved, curBase)) { RasterSegment b = curBase; b.character = chars; merged.push_back(b); }
        for (auto seg : cur.segments) { seg.character += chars; merged.push_back(seg); }
        cur.segments = merged;
        prev.capturedCharacters = pc - n;
        cur.capturedCharacters = std::min(SLOTS, cur.capturedCharacters + chars);
    } else if (chars < 0) {
        const int pc = prev.capturedCharacters;
        const int m = std::min({ -chars, cur.capturedCharacters, SLOTS - pc });
        if (m <= 0) return;
        const RasterSegment prevEnd = relockStateAt(prev, pc);
        const RasterSegment curBase = relockStateAt(cur, -1);
        const RasterSegment curAfter = relockStateAt(cur, m);
        for (int k = 0; k < m; k += 1) relockMoveSlot(cur, k, prev, pc + k);
        for (int slot = 0; slot + m < SLOTS; slot += 1) relockMoveSlot(cur, slot + m, cur, slot);
        for (int slot = SLOTS - m; slot < SLOTS; slot += 1) relockClearSlot(cur, slot);
        if (!relockSameState(prevEnd, curBase)) { RasterSegment b = curBase; b.character = pc; prev.segments.push_back(b); }
        std::vector<RasterSegment> rest;
        for (const auto& seg : cur.segments) {
            if (seg.character < m) { RasterSegment moved = seg; moved.character = pc + seg.character; prev.segments.push_back(moved); }
            else { RasterSegment shifted = seg; shifted.character -= m; rest.push_back(shifted); }
        }
        if (!relockSameState(curAfter, curBase)) {
            RasterSegment first = curAfter; first.character = 0;
            if (rest.empty() || rest.front().character != 0) rest.insert(rest.begin(), first);
        }
        cur.segments = rest;
        prev.capturedCharacters = pc + m;
        cur.capturedCharacters -= m;
    }
    if (!cur.horizontalCounters.empty()) cur.horizontalCounterAtMonitorLine = cur.horizontalCounters[0];
}

// n Pixel-M2 of a C-SYNC that the GATE ARRAY keeps as it is: one step when the monitor only
// counts in them (CtmMonitor::quietRun; then nothing below has anything to do either: no
// decision, no re-lock, no line end), else one pixel at a time.
// The raster timing overlay: the write, on the record of the line the monitor is sweeping,
// at the character it is on. Read only (a line not yet begun has no record: not noted).
void GX4000::noteIo(int port, int value, int kind) {
    const int at = crtc->scanlineInFrame;
    if (at < 0 || at >= (int)rasterCapture.size() || !rasterCapture[(size_t)at]) return;
    RasterLine::IoMark m;
    m.slot = (uint8_t)((classicMonitorCharacter + lineSlotShift) & 0xff);
    m.value = (uint8_t)value;
    m.port = (uint16_t)port;
    if (kind >= 0) m.kind = (uint8_t)kind;
    else if ((port & 0x4000) == 0) m.kind = (port & 0x0100) ? RasterLine::IO_CRTC_DATA : RasterLine::IO_CRTC_SELECT;   // &BCxx / &BDxx
    else if ((port & 0xc000) == 0x4000) {                                                                                  // &7Fxx
        const int fn = (value >> 6) & 3;
        m.kind = fn == 0 ? RasterLine::IO_GA_PEN : fn == 1 ? RasterLine::IO_GA_INK : fn == 2 ? RasterLine::IO_GA_MODE : RasterLine::IO_GA_RAM;
    } else if ((port & 0x0800) == 0) m.kind = RasterLine::IO_PPI;                                                          // &F4xx-&F7xx
    else m.kind = RasterLine::IO_OTHER;
    rasterCapture[(size_t)at]->ioMarks.push_back(m);
}

// The logic analyser's sample for this character: read only, so the machine runs the same
// with it as without it.
void GX4000::recordAnalyser() {
    LaSample s;
    s.flags = (uint16_t)((crtc->hsync ? LaSample::HSYNC : 0) | (crtc->vsyncPinActive() ? LaSample::VSYNC : 0)
        | (gateArray->csyncActive() ? LaSample::CSYNC : 0) | (crtc->displayOutputBytes() ? LaSample::DISPEN : 0)
        | (cpu->pendingInterrupt != -1 ? LaSample::INT : 0) | (cpu->halted ? LaSample::HALT : 0)
        | (tape->motorOn ? LaSample::MOTOR : 0) | (tape->getPortBBit() ? LaSample::TAPE : 0)
        | (fdc->interruptPending() ? LaSample::FDCINT : 0));
    s.pc = (uint16_t)(cpu->instructionStartPc & 0xffff);
    s.ma = (uint16_t)(crtc->maRow & 0x3fff);
    s.c0 = (uint8_t)crtc->horizontal; s.c4 = (uint8_t)crtc->vertical; s.c9 = (uint8_t)crtc->raster;
    s.r52 = (uint8_t)gateArray->interruptCounter;
    s.mode = (uint8_t)(gateArray->mode & 3);
    // each channel as AY38912::level mixes it, as a 0..15 level
    for (int c = 0; c < 3; c++) {
        const int mixer = ay->registers[7];
        const bool tone = (mixer & (1 << c)) || ay->toneState[(size_t)c];
        const bool noise = (mixer & (8 << c)) || ay->noiseState;
        const int volume = ay->registers[(size_t)(8 + c)];
        s.ay[c] = (uint8_t)(tone && noise ? (volume & 0x10 ? ay->envelopeVolume : volume & 0x0f) : 0);
    }
    if (analyser.push(s)) debuggerPaused = true;    // the trigger: stopped, as at a breakpoint
}

// THE EXPANSION CONNECTOR (expansion_bus.h)
//
// Who decodes an I/O address. The machine's own chips by ACCC §5.1's partial decoding (the
// same tests writePort and readPortUntraced make), then every board by its own decoder. Two
// boards that decode the same address in the same direction both answer on a real bus: the
// window shows that as a clash. The Multiface II also LISTENS to the Gate Array, CRTC and
// PPI writes; that is not decoding, so it is not counted there.
uint32_t GX4000::busDecoders(int port, bool write) {
    uint32_t m = 0;
    auto set = [&](BusDevice d) { m |= 1u << (int)d; };
    port &= 0xffff;
    const int high = port >> 8;
    if (write && (port & 0xc000) == 0x4000) set(BusDevice::GateArray);
    if ((port & 0x4000) == 0 && (write ? (port & 0x0300) <= 0x0100 : (port & 0x0300) >= 0x0200)) set(BusDevice::Crtc);
    if (write && (port & 0x2000) == 0) set(BusDevice::RomSelect);
    if ((port & 0x0800) == 0) set(BusDevice::Ppi);
    if (hasFdc != false && write && (port & 0x0580) == 0x0000) set(BusDevice::FdcMotor);
    if (hasFdc != false && (port & 0x0580) == 0x0100) set(BusDevice::Fdc);
    if (write && (port & 0x1000) == 0) set(BusDevice::Printer);
    if (m4->enabled && (high == 0xfe || (write && high == 0xfc))) set(BusDevice::M4);
    if (multiface->enabled && write && (port == 0xfee8 || port == 0xfeea)) set(BusDevice::Multiface);
    if (serial->handlesPort(port)) set(BusDevice::Rs232);
    if (opl4->handlesPort(port)) set(BusDevice::Opl4);
    if (playcity->handlesPort(port) || (write && port == 0xf8ff && playcity->enabled)) set(BusDevice::PlayCity);
    if (speech->handlesPort(port)) set(BusDevice::Speech);
    if (write ? symbifaceMouse->handlesWritePort(port) : symbifaceMouse->handlesPort(port)) set(BusDevice::Sf2Mouse);
    if (write ? sf2Rtc->handlesWritePort(port) : sf2Rtc->handlesPort(port)) set(BusDevice::Sf2Rtc);
    if (write ? sf3->handlesWritePort(port) : sf3->handlesPort(port)) set(BusDevice::Sf3);
    if (ide->handlesPort(port)) set(BusDevice::Ide);
    if (albireo[0]->handlesPort(port)) set(BusDevice::Albireo1);
    if (albireo[1]->handlesPort(port)) set(BusDevice::Albireo2);
    if (albireoSerial->handlesPort(port)) set(BusDevice::AlbireoUart);
    if (hd20->handlesPort(port)) set(BusDevice::Hd20);
    if (!write && mouseIf.handlesPort(port)) set(BusDevice::MouseInterface);
    if (v9990->handlesPort(port)) set(BusDevice::Gfx9000);
    if (dac->mode == "amdrum" && high == 0xff) set(BusDevice::AmdrumDac);
    if (ultraboost->enabled && ((port & 0xffc0) == 0xff40 || (port & 0xfffc) == 0xffc4 || (write && (port & 0xe000) == 0xc000))) set(BusDevice::Ultraboost);
    return m;
}

// One I/O cycle: the pins it drives, the devices it reaches, the log.
void GX4000::noteBusIo(int port, int value, bool write) {
    ExpansionBusProbe& p = busProbe;
    const uint32_t dec = busDecoders(port, write);
    const uint64_t us = (uint64_t)(machineCycles + hardwareCyclesAdvanced) / 4;
    p.lastPort = port & 0xffff; p.lastValue = value & 0xff; p.lastWrite = write; p.lastDecoders = dec;
    p.lastPc = cpu ? cpu->instructionStartPc & 0xffff : 0;
    p.strobe(pin::IORQ);
    p.strobe(write ? pin::WR : pin::RD);
    for (int d = 0; d < BUS_DEVICE_COUNT; d++) {
        if (!(dec >> d & 1)) continue;
        ExpansionBusProbe::DeviceStats& s = p.devices[(size_t)d];
        if (write) { s.writes += 1; s.totalWrites += 1; } else { s.reads += 1; s.totalReads += 1; }
        s.lastPort = p.lastPort; s.lastValue = p.lastValue; s.lastWrite = write; s.lastAtUs = us;
    }
    // the boards' space is &F8xx-&FFxx (no CPC chip decodes there)
    const bool boardSpace = (port & 0xffff) >= 0xf800;
    if (!p.logExpansionOnly || boardSpace || (dec & BOARD_MASK)) {
        ExpansionBusProbe::Access& a = p.log[(size_t)(p.logCount % ExpansionBusProbe::LOG_SIZE)];
        a.atUs = us; a.decoders = dec; a.port = (uint16_t)p.lastPort; a.pc = (uint16_t)p.lastPc;
        a.value = (uint8_t)p.lastValue; a.write = write;
        p.logCount += 1;
    }
    if (p.breakOn & dec) debuggerPaused = true;
}

// The pins, once a microsecond (the end of a CRTC character, as the analyser samples).
void GX4000::sampleExpansionBus() {
    ExpansionBusProbe& p = busProbe;
    p.samples += 1;
    bool sound = false;
    for (int c = 0; c < 3 && !sound; c++) {
        const int mixer = ay->registers[7];
        const bool tone = (mixer & (1 << c)) || ay->toneState[(size_t)c];
        const bool noise = (mixer & (8 << c)) || ay->noiseState;
        const int volume = ay->registers[(size_t)(8 + c)];
        sound = tone && noise && (volume & 0x10 ? ay->envelopeVolume : volume & 0x0f) > 0;
    }
    p.set(pin::SOUND, sound);
    p.set(pin::GND1, false); p.set(pin::GND2, false); p.set(pin::VCC, true); p.set(pin::CLOCK, true);
    for (int b = 0; b < 16; b++) p.set(pin::A0 - b, p.lastPort >= 0 && (p.lastPort >> b & 1));
    for (int b = 0; b < 8; b++) p.set(pin::D0 - b, p.lastPort >= 0 && (p.lastValue >> b & 1));
    // The Z80 fetches every microsecond it runs (a HALT fetches NOPs): /MREQ, /M1, /RFSH, /RD.
    p.set(pin::MREQ, true); p.set(pin::M1, true); p.set(pin::RFSH, true); p.set(pin::RD, true);
    if (cpu->memoryWrites != p.seenMemoryWrites) { p.seenMemoryWrites = cpu->memoryWrites; p.strobe(pin::WR); }
    p.set(pin::WR, false);
    if (cpu->lastWasInterrupt) p.strobe(pin::IORQ);              // the acknowledge is an M1 + IORQ cycle
    p.set(pin::IORQ, false);
    p.set(pin::HALT, cpu->halted);
    p.set(pin::INT, cpu->pendingInterrupt != -1);
    if (cpu->nmiRequests != p.seenNmi) { p.seenNmi = cpu->nmiRequests; p.strobe(pin::NMI); }
    p.set(pin::NMI, cpu->pendingNmi);
    p.set(pin::BUSRQ, false); p.set(pin::BUSAK, false);
    p.set(pin::READY, cpu->alignmentWaits > 0);
    if (resetCount != p.seenReset) { p.seenReset = resetCount; p.strobe(pin::RESET); p.strobe(pin::BUSRESET); }
    p.set(pin::RESET, false); p.set(pin::BUSRESET, false);
    const int pc = cpu->instructionStartPc & 0xffff;
    const bool lowRom = memory->lowerEnabled && pc < 0x4000, highRom = memory->upperEnabled && pc >= 0xc000;
    p.set(pin::ROMEN, lowRom || highRom);
    bool romdis = false;
    if (memory->cartridgeOnClassic && plusHardware == false) romdis = lowRom || highRom;   // the board serves the cartridge
    else if (highRom && plusHardware != false) romdis = !memory->useCartridgeUpper;     // a board answered, not a cartridge page
    else if (highRom) {
        const int slot = memory->upperRom & 0xff;
        const bool builtIn = slot < 8 && (builtInUpperRoms >> slot & 1);
        romdis = !builtIn && slot < (int)memory->upperRoms.size() && !memory->upperRoms[(size_t)slot].empty();
    }
    if (multiface->enabled && multiface->pagedIn && pc < 0x2000) romdis = true;          // its ROM over the lower ROM
    const bool dandanatorHere = memory->dandanatorZone(pc) >= 0;                          // it drives both
    p.set(pin::ROMDIS, romdis || dandanatorHere);
    p.set(pin::RAMRD, true);                                     // the screen is read every microsecond
    p.set(pin::RAMDIS, (multiface->enabled && multiface->pagedIn) || dandanatorHere); // its RAM at &2000-&3FFF while paged in
    p.set(pin::CURSOR, crtc->cursorOutput());
    if (crtc->lpenStrobes != p.seenLpen) { p.seenLpen = crtc->lpenStrobes; p.strobe(pin::LPEN); }
    p.set(pin::LPEN, false);
    p.set(pin::EXP, ppi->strictPlusBus);                         // port B bit 5 reads 0 (§ PPI: &5E on a Plus)
}

void GX4000::advanceClassicMonitorRun(int n) {
    if (monitorRenderer->quietRun(gateArray->csyncActive(), n)) return;
    for (int i = 0; i < n; i++) advanceClassicMonitorCharacter();
}

void GX4000::advanceClassicMonitorCharacter() {
    // The monitor's one input: the GATE ARRAY's composite C-SYNC on pin 4 of the DIN6.
    // It used to be handed R0, R3, R4 and R12 instead, none of which a CRT can see.
    // Raised once per Pixel-M2 from the GATE ARRAY's own clock, because the C-SYNC
    // edges it has to see do not land on character boundaries.
    bool lineComplete = monitorRenderer->clockPixel(gateArray->csyncActive());
    // The monitor re-locked part-way into the line it is sweeping (see lineSnap16): the
    // line already filed under this monitor line was placed from the old phase, so it
    // moves by the snap. Pinball Dreams' first table line, after the scoreboard's short
    // R0=45 line puts ONE sync three characters early, was drawn three characters left.
    if (monitorRenderer->decisionSeq != seenDecisionSeq) {
        seenDecisionSeq = monitorRenderer->decisionSeq;
        const int at = crtc->scanlineInFrame;
        if (at >= 0 && at < (int)rasterCapture.size() && rasterCapture[at]) {
            RasterLine& l = *rasterCapture[at];
            l.monitorDecisionBranch = monitorRenderer->decisionBranch;
            l.monitorDecisionPhase = monitorRenderer->decisionPhase;
            l.monitorDecisionMove = monitorRenderer->decisionMove;
            l.monitorDecisionTips = monitorRenderer->decisionTips;
            l.monitorDecisionPull = monitorRenderer->decisionPull;
            l.monitorDecisionWidth = monitorRenderer->decisionWidth;
            l.monitorDecisionSlow = monitorRenderer->decisionSlow;
        }
    }
    if (lineComplete) { appliedLineSnap16 = 0; lineSlotShift = 0; }
    else if (monitorRenderer->lineSnap16 != appliedLineSnap16) {
        const int delta = monitorRenderer->lineSnap16 - appliedLineSnap16;
        const int at = crtc->scanlineInFrame;
        const bool have = at >= 0 && at < (int)rasterCapture.size() && rasterCapture[at];
        const bool havePrev = have && at >= 1 && rasterCapture[at - 1];
        if (havePrev) {
            // Whole characters cross the boundary; only the sub-character remainder is an
            // offset. The rest of this sweep line files `chars` further along, so what is
            // still to come lands after what was moved in front of it.
            const int chars = delta / 16;
            relockRefile(*rasterCapture[at - 1], *rasterCapture[at], chars);
            rasterCapture[at]->monitorLineOffset += delta - chars * 16;
            lineSlotShift += chars;
        } else if (have) rasterCapture[at]->monitorLineOffset += delta;
        static const bool traceSnap = std::getenv("CPCSE_TRACE_SNAP") != nullptr;
        if (traceSnap)
            std::fprintf(stderr, "SNAP line %d delta %+d (record %s, capture size %zu, C0 %d)\n",
                         at, delta, have ? "amended" : "NOT YET CREATED",
                         rasterCapture.size(), crtc->horizontal);
        appliedLineSnap16 = monitorRenderer->lineSnap16;
    }
    if (!lineComplete) return;
    classicMonitorLine += 1;
    bool monitorEdge = monitorRenderer->consumeVerticalFrameEdge();
    // CPCSE_TRACE_ROLL=1 logs every frame the monitor has to CUT ITSELF, because no
    // vertical sync arrived within 380 lines. That is precisely a rolling picture, and
    // it is the event "vsync/frame = 0.815" is counting -- so this says which CRTC state
    // produced it, which counting VSYNCs after the fact never can.
    if (!monitorEdge && classicMonitorLine >= 380) {
        static long budget = -2;
        static long from = 0;
        if (budget == -2) {
            const char* want = std::getenv("CPCSE_TRACE_ROLL");
            budget = want ? (std::getenv("CPCSE_TRACE_ROLL_MAX")
                             ? std::atol(std::getenv("CPCSE_TRACE_ROLL_MAX")) : 200) : -1;
            const char* f = std::getenv("CPCSE_TRACE_ROLL_FROM");
            from = f ? std::atol(f) : 0;
        }
        if (budget > 0 && crtc->frame >= from) {
            std::fprintf(stderr, "f%-6d MONITOR TIMED OUT at 380 lines  C0=%2d C4=%3d C9=%d "
                                 "R4=%3d R7=%3d R9=%2d R5=%2d\n",
                         crtc->frame, crtc->horizontal, crtc->vertical, crtc->raster,
                         crtc->registers[4] & 0x7f, crtc->registers[7] & 0x7f,
                         crtc->registers[9] & 0x1f, crtc->registers[5] & 0x1f);
            budget -= 1;
        }
    }
    // CPCSE_TRACE_ROLL=1 also reports the frame that actually rolls: a displayed frame in
    // which the CRTC never raised VSYNC at all. The monitor then free-runs to its own
    // MONITOR_VSYNC_MAX and cuts a 353-line frame, which is the roll on screen. Counting
    // VSYNCs after the fact says how often; this says with what registers.
    if (monitorEdge || classicMonitorLine >= 380) {
        static long rollBudget = -2, rollFrom = 0, lastStarts = -1;
        if (rollBudget == -2) {
            const char* want = std::getenv("CPCSE_TRACE_ROLL");
            rollBudget = want ? (std::getenv("CPCSE_TRACE_ROLL_MAX")
                                 ? std::atol(std::getenv("CPCSE_TRACE_ROLL_MAX")) : 200) : -1;
            const char* f = std::getenv("CPCSE_TRACE_ROLL_FROM");
            rollFrom = f ? std::atol(f) : 0;
        }
        if (rollBudget > 0 && lastStarts == crtc->dbgCrtcVsyncStarts
            && classicMonitorFrame >= rollFrom) {
            std::fprintf(stderr, "displayed frame %d ROLLED (no CRTC VSYNC)  crtcFrame=%d "
                                 "lines=%d C0=%2d C4=%3d C9=%d R4=%3d R7=%3d R9=%2d R5=%2d\n",
                         classicMonitorFrame, crtc->frame, classicMonitorLine,
                         crtc->horizontal, crtc->vertical, crtc->raster,
                         crtc->registers[4] & 0x7f, crtc->registers[7] & 0x7f,
                         crtc->registers[9] & 0x1f, crtc->registers[5] & 0x1f);
            rollBudget -= 1;
        }
        lastStarts = crtc->dbgCrtcVsyncStarts;
        // Where the capture's line 0 is set, against the CRTC -- for a picture that sits
        // at the wrong height although the C-SYNC it was built from is ordinary.
        if (traceMonitorEdgeBudget > 0) {
            std::fprintf(stderr, "MONITOR EDGE frame %d after %d lines  crtc f%d C0=%2d C4=%3d C9=%2d "
                                 "vsync=%d edge=%d  sinceVsync=%d limit=%d\n",
                         classicMonitorFrame, classicMonitorLine, crtc->frame, crtc->horizontal,
                         crtc->vertical, crtc->raster, crtc->vsync ? 1 : 0, monitorEdge ? 1 : 0,
                         monitorRenderer->vsyncCount / 2, monitorRenderer->vsyncLimit / 2);
            traceMonitorEdgeBudget -= 1;
        }
        classicMonitorLine = 0;
        if ((int)rasterCapture.size() > 380) rasterCapture.resize(380);
        completeRasterFrame();
        if (onBeamFrame) onBeamFrame();
        crtc->scanlineInFrame = 0;
        classicMonitorFrame += 1;
    } else {
        crtc->scanlineInFrame = classicMonitorLine;
    }
}
void GX4000::syncClassicMonitorTiming() {
    classicMonitorCharacter = monitorRenderer->character;
    classicMonitorHsyncLimit = monitorRenderer->hsyncLimit;
    classicMonitorHsyncCount = monitorRenderer->hsyncCount;
    classicMonitorHsyncMatch = monitorRenderer->hsyncMatch;
    classicMonitorLineOffset = monitorRenderer->lineOffset;
    classicDisplayOriginY = 40 + 2 + monitorRenderer->verticalOffset;   // +2: V26 delay (§16.1)
    classicMonitorLineCharacters = (unsigned)classicMonitorHsyncLimit >> 4;
}
int GX4000::rasterByteAddress(int ma, int raster) {
    int doubled = (ma & 0x3fff) << 1;
    return ((doubled & 0x07fe) | ((doubled & 0x6000) << 1)) + (raster & 7) * 0x800;
}
int GX4000::rasterByteAddress(int ma) { return rasterByteAddress(ma, crtc->vlc); }
const Bytes& GX4000::snapshotSpritePatterns() {
    if (spritePatternRevision != asic->spriteDataRevision) {
        spritePatternSnapshot = Bytes(memory->asicRam.begin(), memory->asicRam.begin() + 0x1000);
        spritePatternRevision = asic->spriteDataRevision;
    }
    return spritePatternSnapshot;
}
GX4000::Beam GX4000::lightgunDisplayOrigin() {
    const std::array<uint8_t, 18>& r = crtc->registers;
    int x = (0x32 - r[2]) * 16;
    int syncWidth = r[3] & 0x0f;
    if (syncWidth < 6) x += syncWidth * 8;
    x += (r[0] - 0x3f) * 16;
    int skew = (unsigned)r[8] >> 4 & 3;
    if (skew < 3) x += skew * 16;
    int y = (r[4] - r[7] - 3) * 8;
    if (y & 0x100) y |= ~0x1ff;
    return { (double)x, (double)y };
}
// ACCC 15.1 (p.146): THE HORIZONTAL CALIBRATION BELONGS TO THE PAIRING. The ASIC's
// C-HSYNC leaves the GATE ARRAY a microsecond late ("delaying the display of the HSYNC by
// 1 usec"), and the set Amstrad shipped with those machines -- the CM14, and the CTM it
// calibrated for the CRTC 4 -- has a back porch a microsecond longer to absorb it, "so
// that the frame is centered on screen". Together they cancel, which is why every
// reference photograph of a Plus is centred. Apart, the chapter's shift appears: a CRTC 3
// or 4 on a plain CTM sits a character left, a CRTC 0 / 1 / 2 on a CM14 a character right.
//
// With no set chosen the machine has the one it came with, so the default is centred on
// every chip and this is invisible until someone mixes them.
int GX4000::monitorCalibration16() const {
    const MonitorModel* set = monitorSet;
    if (!set && monitorRenderer) set = monitorRenderer->model;
    if (!set) set = monitorModelShippedWith(plusHardware != false, crtc ? crtc->type : 0);
    return set->calibrationMicroseconds * 16;
}
// Plug a set in. Nothing else in the machine may hold this: the monitor is a chip and the
// set is what that chip IS, so it goes there and everybody reads it from there.
void GX4000::setMonitorModel(const MonitorModel* model) {
    monitorSet = model;              // nullptr: none chosen, the machine's own at every reset
    if (monitorRenderer) monitorRenderer->model = model ? model : shippedMonitorModel();
}
// ...and the one that came in the box, which is the only pairing 15.1 says is centred.
const MonitorModel* GX4000::shippedMonitorModel() const {
    return monitorModelShippedWith(plusHardware != false, crtc ? crtc->type : 0);
}
GX4000::Beam GX4000::lightgunBeamCanvasPosition() {
    // In the picture's own pixels, as CpcVideo places a captured line (classicPhysicalLineOrigin,
    // physicalFrameOriginFromVsync). The beam is at the character the GATE ARRAY puts out now,
    // one behind the MA the CRTC has now, so a strobe latches the character under it + 3 (the
    // CRTC's own 2 and this one): Operation Wolf takes exactly 3 off what it reads (&22C1).
    int line = classicMonitorLine + lightgunOriginY;
    if (lightgunFrameLines > 0) line = ((line % lightgunFrameLines) + lightgunFrameLines) % lightgunFrameLines;
    return { (double)(classicMonitorCharacter * 16 + classicMonitorLineOffset + monitorRenderer->lineSnap16
                      + (monitorRenderer->pixel & 15) - crtc->behaviour->cHsyncRiseAdvance16()
                      + monitorCalibration16() - MONITOR_CROP_LEFT),
             (double)(line * 2) };
}
bool GX4000::isLightgunPixelBright(double x, double y, bool liveBeam) {
    if (!liveBeam && lightgunPixelSampler) {
        std::optional<int> sampled = lightgunPixelSampler((int)x, (int)y);
        if (sampled.has_value()) return sampled.value() != 0;
    }
    x = std::floor(x); y = std::floor(y);
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    Beam origin = lightgunDisplayOrigin();
    x = std::floor(x - origin.x);
    y = std::floor(y / 2 - origin.y);
    int rasterHeight = crtc->rasterHeight();
    int activeWidth = crtc->registers[1] * 16;
    int activeHeight = crtc->registers[6] * rasterHeight;
    if (x < 0 || x >= activeWidth || y < 0 || y >= activeHeight) {
        int border = asic->color(16), br = (unsigned)border >> 16 & 255, bg = (unsigned)border >> 8 & 255, bb = border & 255;
        return br + bg + bb >= 384;
    }
    int characterRow = (int)std::floor(y / rasterHeight), raster = (int)y % rasterHeight;
    int character = (int)std::floor(x / 16), pixel = (int)x % 16;
    int ma = crtc->screenAddress() + characterRow * crtc->registers[1] + character;
    int address = rasterByteAddress(ma, raster);
    int left = memory->readVideo(address), right = memory->readVideo(address + 1);
    // ACCC §9.1: the GATE ARRAY's own decode of the byte, not a second copy of it.
    int pen = gateArray->pixelPen(gateArray->mode, pixel < 8 ? left : right, pixel % 8);
    int rgb = asic->color(pen), r = (unsigned)rgb >> 16 & 255, g = (unsigned)rgb >> 8 & 255, b = rgb & 255;
    return r + g + b >= 384;
}
void GX4000::captureRasterState() {
    int rasterHeight = crtc->rasterHeight();
    int displayLine = crtc->scanlineInFrame;
    int lineBase = rasterByteAddress(crtc->rowAddress, crtc->vlc);
    int linePage = lineBase & ~0x07ff;
    int previous2 = linePage | ((lineBase - 2) & 0x07ff);
    int previous1 = linePage | ((lineBase - 1) & 0x07ff);
    const Bytes& spritePatterns = snapshotSpritePatterns();
    bool existing = displayLine >= 0 && displayLine < (int)rasterCapture.size() && rasterCapture[displayLine];
    if (displayLine >= 0 && displayLine < 512 && !existing) {
        std::shared_ptr<RasterLine> line;
        if (rasterPool.empty()) line = std::make_shared<RasterLine>();
        else {
            // a record of an old frame, made a new one: every field as a new RasterLine has
            // it (anything not named here simply comes from `fresh`), only the buffers kept
            line = std::move(rasterPool.back());
            rasterPool.pop_back();
            RasterLine& l = *line;
            RasterLine fresh;
            auto keep = [](auto& to, auto& from) { to.swap(from); to.clear(); };
            keep(fresh.gaPalette, l.gaPalette); keep(fresh.palette, l.palette);
            keep(fresh.spriteAttributes, l.spriteAttributes); keep(fresh.spriteMagnification, l.spriteMagnification);
            keep(fresh.spritePatterns, l.spritePatterns); keep(fresh.videoBytes, l.videoBytes);
            keep(fresh.displayEnabled, l.displayEnabled); keep(fresh.horizontalCounters, l.horizontalCounters);
            keep(fresh.hsyncBlackFrom, l.hsyncBlackFrom); keep(fresh.hsyncBlackTo, l.hsyncBlackTo);
            keep(fresh.videoLookbehind, l.videoLookbehind); keep(fresh.segments, l.segments); keep(fresh.ioMarks, l.ioMarks);
            l = std::move(fresh);
        }
        line->mode = gateArray->mode; line->locked = asic->locked;
        line->gaPalette.assign(gateArray->gaPalette.begin(), gateArray->gaPalette.end());
        line->palette.assign(asic->palette.begin(), asic->palette.end());
        line->screenAddress = crtc->screenAddress();
        line->lineAddress = crtc->rowAddress; line->videoRaster = crtc->vlc;
        line->verticalCounter = crtc->vertical; line->rasterCounter = crtc->raster; line->verticalAdjust = crtc->verticalAdjust;
        line->displayedLine = -1; line->displayedLineAdjust = false;
        line->crtcType = crtc->type; line->interlaceVideo = crtc->oldInterlaceVideo();
        line->displaySkewBits = crtc->behaviour->displaySkew(*crtc);
        line->interlaceField = crtc->interlaceField;
        line->crtcFrame = crtc->frame; line->horizontalCounterAtMonitorLine = crtc->horizontal;
        line->monitorLineOffset = classicMonitorLineOffset + monitorRenderer->lineSnap16;
        line->cHsyncRiseAdvance16 = crtc->behaviour->cHsyncRiseAdvance16();
        line->sweepPhase16 = monitorRenderer->pixel & 15;
        line->monitorCalibration16 = monitorCalibration16();
        line->hsyncAtMonitorLine = crtc->hsync;
        line->vsync = crtc->vsyncPinActive();
        line->gateArrayBlank = crtc->gateArrayBlanking;   // ACCC §16.2.1's 26 black lines
        line->charactersPerLine = crtc->registers[1]; line->crtcRegisters = crtc->registers; line->vDisplay = crtc->vDisplay;
        line->displayStartCharacter = 0;   // DISPTMG skew now shows as DISPEN border gaps, not a data offset
        line->rasterHeight = rasterHeight; line->horizontalScroll = asic->horizontalScroll; line->verticalScroll = asic->verticalScroll; line->extendBorder = asic->softScrollControl;
        line->splitLine = asic->rasterSplitLine; line->splitAddress = asic->splitAddress;
        line->spriteAttributes.assign(memory->asicRam.begin() + 0x2000, memory->asicRam.begin() + 0x2080);
        line->spriteMagnification.assign(asic->spriteMagnification.begin(), asic->spriteMagnification.end());
        line->spritePatterns.assign(spritePatterns.begin(), spritePatterns.end());
        line->videoBytes.assign(0x200, 0); line->displayEnabled.assign(0x100, 0);
        line->horizontalCounters.assign(0x100, 0);
        line->hsyncBlackFrom.assign(0x100, 16); line->hsyncBlackTo.assign(0x100, 16);
        line->videoLookbehind.assign({ (uint8_t)memory->readVideo(previous2), (uint8_t)memory->readVideo(previous1) });
        line->videoRevision = asic->videoRevision; line->spriteRevision = asic->spriteRevision;
        line->spriteDataRevision = asic->spriteDataRevision;
        if (displayLine >= (int)rasterCapture.size()) rasterCapture.resize(displayLine + 1);
        rasterCapture[displayLine] = line;
    }
}
void GX4000::captureRasterCharacter() {
    // Before any early return: the HSYNC pipe must see every character or it desynchs
    // from the beam renderer's, which shifts unconditionally.
    classicHsyncPipe = (classicHsyncPipe << 1) | (crtc->hsync ? 1u : 0u);
    int rasterHeight = crtc->rasterHeight(); (void)rasterHeight;
    int displayLine = crtc->scanlineInFrame;
    if (displayLine < 0 || displayLine >= 512) return;
    // a plain pointer: rasterCapture holds the record, and a shared_ptr copy here cost two
    // atomic counts a character
    RasterLine* line = displayLine < (int)rasterCapture.size() ? rasterCapture[displayLine].get() : nullptr;
    if (!line) { captureRasterState(); line = displayLine < (int)rasterCapture.size() ? rasterCapture[displayLine].get() : nullptr; }
    if (!line) return;
    int character = classicMonitorCharacter & 0xff;
    // ...moved along by any re-lock taken earlier in this sweep line (relockRefile).
    if (lineSlotShift != 0) {
        character = classicMonitorCharacter + lineSlotShift;
        if (character < 0 || character > 0xff) return;
    }
    int address = rasterByteAddress(crtc->maRow, crtc->vlc);
    line->videoBytes[character * 2] = (uint8_t)memory->readVideo(address);
    line->videoBytes[character * 2 + 1] = (uint8_t)memory->readVideo(address + 1);
    line->horizontalCounters[character] = (uint8_t)(crtc->horizontal & 0xff);
    line->displayEnabled[character] = (uint8_t)crtc->displayOutputBytes();
    if (line->displayedLine < 0 && crtc->horizontal == 0) {
        line->displayedLine = ((crtc->vertical & 0x3f) << 3) | (crtc->raster & 7);
        line->displayedLineAdjust = crtc->verticalAdjust != 0;
    }
    // The same question the beam renderer asks in plotBeamCharacter, asked at the same
    // moment -- onCharacterStart calls this and then that, so the pin has the same value
    // for both. The pipe models §9.3.1's per-chip HSYNC display delay.
    {
        int delay = crtc->behaviour->hsyncDisplayDelayCharacters() & 7;
        bool now = (classicHsyncPipe >> delay) & 1, before = (classicHsyncPipe >> (delay + 1)) & 1;
        int from = 16, to = 16;
        gaHsyncBlackWindow(crtc->behaviour, now, before,
                           crtc->r2WrittenThisCharacter, crtc->hsyncEndedJit,
                           (gateArray->model ? gateArray->model : gateArrayModel40010())
                               ->hsyncBlackEndLag(), crtc->hsyncCutFirstMicrosecond, from, to);
        // §15.1's lead: the black belongs on the character before the one the CRTC
        // raised HSYNC on. Stored where it is drawn, so the renderer stays a renderer.
        // ACCC §16.2.1: while V26 runs the GATE ARRAY's output is black, on whatever
        // monitor line the beam is drawing, and from the character it starts on. The
        // record's own gateArrayBlank flag only covers lines that open blanked; a VSYNC
        // that starts part-way through a monitor line (a line whose HSYNC never came, so
        // the beam runs on into the next CRTC lines) blacks only the rest of it. MEASURED
        // on SHAKER DT/B1 (R2 moved off the line, then R0=1 lines under a VSYNC): the real
        // CPC and AmSpiriT 2.0 show one solid black line there; ours showed only the
        // dashes of those lines' R3=1 HSYNCs.
        // ACCC §16.2.1 (p.161): the first blanked character opens at the chip's own
        // Pixel-M2 (6th on CRTC 1, 5th on 0 and 2, 2nd on 4), and on its R7.JIT position
        // when R7 was written on this character (CRTC 0's lands a whole microsecond later,
        // so its excess is carried into the next character). The same numbers the beam
        // renderer uses in plotBeamCharacter.
        if (crtc->gateArrayBlanking) {
            int open = 0;
            if (!classicBlankLast) {
                open = crtc->r7WrittenThisCharacter
                    ? crtc->behaviour->vsyncBlackStartPixelJit(crtc->lastWriteBlockIo)
                    : crtc->behaviour->vsyncBlackStartPixel();
                if (open > 16) { classicBlankCarry = open - 16; open = 16; }
            } else { open = classicBlankCarry; classicBlankCarry = 0; }
            if (open < 16) { from = std::min(from, open); to = 16; }
        }
        // ...and the record's own flag means blanked from end to end: a record the
        // blanking leaves part-way (V26 counts HSYNC ends, and R0=1 lines make one every
        // 2 µsec) keeps only these per-character windows. DT/B1 again: the record after
        // the solid line was painted black whole, a second line neither reference has.
        else { line->gateArrayBlank = false; classicBlankCarry = 0; }
        // a record that opens with the black must still be fully blanked: only a black
        // that opens part-way (start pixel above 0) leaves the record's flag off
        if (crtc->gateArrayBlanking && !classicBlankLast && from > 0) line->gateArrayBlank = false;
        classicBlankLast = crtc->gateArrayBlanking;
        int at = (character - crtc->behaviour->hsyncBlackCharacterLead()) & 0xff;
        line->hsyncBlackFrom[at] = (uint8_t)from;
        line->hsyncBlackTo[at] = (uint8_t)to;
        if (character + 1 > line->capturedCharacters) line->capturedCharacters = character + 1;
    }
    if (line->videoRevision != asic->videoRevision
        || line->spriteRevision != asic->spriteRevision
        || line->spriteDataRevision != asic->spriteDataRevision) {
        line->videoRevision = asic->videoRevision;
        line->spriteRevision = asic->spriteRevision;
        line->spriteDataRevision = asic->spriteDataRevision;
        RasterSegment seg;
        seg.character = character; seg.mode = gateArray->mode; seg.locked = asic->locked;
        // ACCC §9.3.4's split byte, consumed here exactly as the beam renderer consumes
        // it, so the legacy path can decode the character a mid-line mode change lands in
        // with both modes instead of only the new one.
        seg.modeBefore = gateArray->modeBefore; seg.modeSwitchPixel = gateArray->modeSwitchPixel;
        // ACCC §9.3.4.2 (p.56, the R3.JIT rows) and §9.3.4.1: an HSYNC stopped early by an
        // R3 write takes the mode where its colourless zone ends; one Pixel-M2 is still
        // "displayed in the previous graphics mode", and the new mode follows, with no
        // strip of the old one between. That end is drawn on the character before the
        // one it was captured on (§15.1's lead, hsyncBlackFrom/To above), so the switch
        // goes there too, at the Pixel-M2 after the black's end: the chip's
        // modeSwitchPixelInByte for an OUTI's R3.NJIT, its R3.JIT black end + 1 (in the
        // second byte) for a JIT. MEASURED on SHAKER BI/C, D, G, H against AmSpiriT 2.0
        // on CRTC 0, 1 and 2: ours kept the old mode one whole character (16 Pixel-M2)
        // past the black, then switched.
        if (gateArray->modeLatchBackSwitch >= 0) {
            const int switchPixel = gateArray->modeLatchBackSwitch;
            gateArray->modeLatchBackSwitch = -1;
            const int back = (character - crtc->behaviour->hsyncBlackCharacterLead()) & 0xff;
            const int previous = line->segments.empty() ? -1 : line->segments.back().character;
            if (back > previous) { seg.character = back; seg.modeSwitchPixel = switchPixel; }
        }
        // Only one renderer consumes the split. The beam path clears it in
        // plotBeamCharacter, so taking it here as well would leave that path with
        // nothing to split on.
        if (!onBeamCharacter) gateArray->modeSwitchPixel = -1;
        seg.gaPalette = arrToVec(gateArray->gaPalette); seg.palette = arrToVec16(asic->palette);
        seg.horizontalScroll = asic->horizontalScroll; seg.verticalScroll = asic->verticalScroll; seg.extendBorder = asic->softScrollControl;
        seg.spriteAttributes = sliceAsicRam(memory->asicRam, 0x2000, 0x2080);
        seg.spriteMagnification = arrToVec(asic->spriteMagnification);
        seg.spritePatterns = snapshotSpritePatterns();
        line->segments.push_back(seg);
    }
}
void GX4000::loadCartridge(const Cartridge& cart, LoadCartridgeOptions options) {
    memory->clearSnapshotRoms(); snapshotDebugMetadata.reset();
    int selectedRam = options.ramKiB >= 0 ? options.ramKiB : (options.ram128 ? 128 : 64);
    plusComputer = options.plusComputer;
    ramExpansion = selectedRam > 64;
    ramKiB = selectedRam;
    plusHardware = true; gateArray->setPlusHardware(true); crtc->setType(3); ppi->setPlusMode(true);
    // ACCC §9 (p.44): "ASIC 40489 (CRTC 3) is used on CPC + and GX 4000" -- the GATE ARRAY
    // is that ASIC. This boot path never said so and the chip stayed the 40010 it defaults
    // to, which is invisible until a model difference is drawn: §9.2.1's mode-2 advance,
    // which "ASIC 40489 of the CPC+ is not affected by", moved every Plus picture a pixel.
    gateArray->model = gateArrayModel40489();
    crtc->hostOwnsScanlineIndex = true;    // the monitor owns the capture index, as on a CPC
    // ACCC §9.3.4: the Pixel-M2 at which the GA switches graphic mode is a property
    // of the CRTC it is paired with, so it travels with the chip profile.
    gateArray->modeSwitchPixelInByte = crtc->behaviour->modeSwitchPixelInByte();
    gateArray->jitModeSwitchPixel = crtc->behaviour->hsyncBlackEndPixelJit() + 1;
    memory->setRamSize(selectedRam);
    const int ownRam = options.internalRamKiB >= 0 ? options.internalRamKiB : (plusComputer && selectedRam >= 128 ? 128 : 64);
    memory->internalPages = ownRam >= 128 ? 1 : 0;
    // The 6128 Plus has no cassette deck: nothing drives PPI port B bit 7, and it reads 1.
    // SHAKER AI on the real 6128 Plus prints #DE/#DF where a classic 6128 (and our deck,
    // idle) gives #5E/#5F. The 464 Plus has its deck and keeps the deck's level.
    ppi->cassetteIdleHigh = plusComputer && ownRam >= 128;
    m4->romOff = false; m4->resetLine = false;   // a power cycle: |M4ROMOFF lasts until one
    memory->classicExpansion = options.classicExpansion;
    memory->cartridgeOnClassic = false;
    // a cartridge machine has no classic BASIC or AMSDOS upper ROMs (a classic boot's would
    // otherwise answer over the cartridge); the host fits the expansion ROMs again after this
    for (auto& r : memory->upperRoms) r.clear();
    memory->loadCartridge(cart.banks, cart.blockBanks); cartridge = std::make_shared<Cartridge>(cart); reset();
}
void GX4000::loadCartridge(const Cartridge& cart) { loadCartridge(cart, LoadCartridgeOptions{}); }

void GX4000::applyCroMapping(CroMapping mapping, const std::shared_ptr<Cartridge>& systemCart) {
    const bool onboard = !mapping.cartridge.banks.empty();
    cartridge = onboard ? std::make_shared<Cartridge>(std::move(mapping.cartridge)) : systemCart;
    const bool wasCartridge = memory->cartridgeOnClassic;
    memory->cartridgeOnClassic = onboard && !plusHardware;
    if (cartridge) memory->loadCartridge(cartridge->banks, cartridge->blockBanks);
    else memory->loadCartridge({});
    if (memory->cartridgeOnClassic && !wasCartridge) memory->selectUpperCartridgeFromPort(memory->upperRom);
    if (!memory->cartridgeOnClassic && wasCartridge) memory->setUpperRomSelect(memory->plusSelectedRom);
    memory->croRoms = std::move(mapping.roms);
}
// A cartridge on a CLASSIC CPC, as a board on its expansion port (the M4's |CTR, a ROM board
// with a cartridge image) presents it: the machine stays as it is (its CRTC, Gate Array, RAM,
// ROMs and expansions), and the cartridge is mapped as a Plus maps it, page 0 as the lower ROM
// and &DFxx = &80+n selecting page n. There is no ASIC, so a game that unlocks it (Sonic)
// fails as on the real CPC; one that does not (Alcon) runs.
void GX4000::loadCartridgeOnClassic(const Cartridge& cart) {
    memory->cartridgeOnClassic = true;
    memory->loadCartridge(cart.banks, cart.blockBanks);
    cartridge = std::make_shared<Cartridge>(cart);
    reset();
}
void GX4000::loadClassicFirmware(const LoadClassicOptions& options) {
    memory->clearSnapshotRoms(); snapshotDebugMetadata.reset();
    int selectedRam = options.ramKiB >= 0 ? options.ramKiB : (options.ram128 ? 128 : 64);
    plusComputer = false; plusHardware = false; gateArray->setPlusHardware(false); ramExpansion = selectedRam > 64; ramKiB = selectedRam; model = options.model;
    crtc->setType(options.crtcType); ppi->setPlusMode(false); ppi->cassetteIdleHigh = false;
    m4->romOff = false; m4->resetLine = false;   // a power cycle: |M4ROMOFF lasts until one
    // ACCC §9 (p.44): on a classic CPC the GATE ARRAY is its own chip and which of the
    // three is fitted is a property of the machine -- the 40010 is what most 6128's
    // carry, so it is the default. The 40226 and the 40489 are not separate chips at
    // all: that silicon IS the CRTC 4 and the CRTC 3, so there the CRTC type picks it.
    gateArray->model = options.crtcType == 3 ? gateArrayModel40489()
                     : options.crtcType == 4 ? gateArrayModel40226()
                     : gateArrayModel40010();
    gateArray->modeSwitchPixelInByte = crtc->behaviour->modeSwitchPixelInByte();   // ACCC §9.3.4
    gateArray->jitModeSwitchPixel = crtc->behaviour->hsyncBlackEndPixelJit() + 1;
    crtc->hostOwnsScanlineIndex = true;   // the monitor owns the capture index
    memory->setRamSize(selectedRam);
    memory->loadCartridge({}); memory->cartridgeOnClassic = false; memory->setLowerRom(options.lowerRom);
    for (auto& r : memory->upperRoms) r.clear();
    memory->setUpperRom(0, options.basicRom);
    if (!options.amsdosRom.empty()) memory->setUpperRom(7, options.amsdosRom);
    cartridge = nullptr; reset();
    memory->useCartridgeUpper = false; memory->setUpperRomSelect(0);
}
void GX4000::setDacType(const std::string& type) { dac->setMode(type); }
// CPCSE_TRACE_IO=<n>: the first n I/O accesses away from the CPC's own chips (Gate Array,
// CRTC, PPI, FDC: what a program does with the expansions), from CPCSE_TRACE_IO_FROM
// T-states on. To stderr: "IO OUT ffc4 <- 05 @t" / "IO IN  fbee -> 80 @t".
static bool traceIoPort(int port) {
    static const long limit = std::getenv("CPCSE_TRACE_IO") ? std::atol(std::getenv("CPCSE_TRACE_IO")) : 0;
    static long count = 0;
    if (count >= limit) return false;
    const int high = (unsigned)port >> 8 & 0xff;
    if (high == 0x7f || (high >= 0xbc && high <= 0xbf) || (high >= 0xf4 && high <= 0xf7) || (port & 0xffff) == 0xfb7e || (port & 0xffff) == 0xfb7f) return false;
    count++;
    return true;
}
static long long traceIoFrom() {
    static const long long from = std::getenv("CPCSE_TRACE_IO_FROM") ? std::atoll(std::getenv("CPCSE_TRACE_IO_FROM")) : 0;
    return from;
}

void GX4000::writePort(int port, int value) {
    if (ioOverlay) noteIo(port, value);
    if (busProbe.enabled) noteBusIo(port, value, true);
    if (machineCycles >= traceIoFrom() && traceIoPort(port))
        std::fprintf(stderr, "IO OUT %04x <- %02x @%lld pc %04x\n", port & 0xffff, value & 0xff, machineCycles + hardwareCyclesAdvanced, cpu->instructionStartPc & 0xffff);
    { static int dbg = std::getenv("CPCSE_UB_DBGIO") ? std::atoi(std::getenv("CPCSE_UB_DBGIO")) : 0;
      if (dbg > 0 && (port & 0xc000) == 0x4000 && ((value & 0xc0) == 0x40 || (value & 0xc0) == 0x80)) { dbg--; std::printf("[dbg] GA ink at us=%lld C0=%d C4=%d C9=%d|", ubMicros, crtc->horizontal, crtc->vertical, crtc->raster); } }
    int high = (unsigned)port >> 8 & 0xff;
    if (multiface->enabled && multiface->ioWrite(port, value)) return;   // it also notes GA/CRTC/PPI writes
    ultraboost->writePort(port, value);   // it sees every write, and takes none from the others
    // The GFX9000 is a separate device (the card has its own V9990): a fitted GFX9000 takes its writes.
    if (v9990->writePort(port, value, machineCycles + hardwareCyclesAdvanced)) return;
    if (opl4->handlesPort(port)) { opl4->writePort(port, value, machineCycles + hardwareCyclesAdvanced); return; }
    // &F8FF is the expansion bus's peripheral reset: every board on it hears it.
    if ((port & 0xffff) == 0xf8ff && playcity->enabled) playcity->reset();
    if (playcity->handlesPort(port)) { playcity->writePort(port, value); return; }
    if (serial->handlesPort(port)) { serial->writePort(port, value); return; }
    if (speech->handlesPort(port)) { speech->writePort(port, value); return; }
    if (symbifaceMouse->handlesWritePort(port)) { symbifaceMouse->writePort(port, value); return; }
    if (sf2Rtc->handlesWritePort(port)) { sf2Rtc->writePort(port, value); return; }
    if (sf3->handlesWritePort(port)) { sf3->writePort(port, value); return; }
    if (ide->handlesPort(port)) { ide->writePort(port, value); return; }
    for (Ch376* a : albireo) if (a->handlesPort(port)) { a->writePort(port, value, machineCycles + hardwareCyclesAdvanced); return; }
    if (albireoSerial->handlesPort(port)) { albireoSerial->writePort(port, value); return; }
    if (hd20->handlesPort(port)) { hd20->writePort(port, value); return; }
    // M4: DATAPORT &FExx takes the command, ACKPORT &FCxx starts it (M4ROM.s)
    if (m4->enabled && high == 0xfe) { m4->dataPortWrite(value); return; }
    if (m4->enabled && high == 0xfc) { m4->ack(cpu); return; }
    if ((port & 0xc000) == 0x4000) {
        // CPCSE_TRACE_GA=<budget>: every GATE ARRAY write with the CRTC position it landed
        // on -- pen selects, ink writes and RMR. An ink that shows in the wrong zone is
        // either the wrong value or the right value at the wrong character, and only the
        // sequence with C0 on it tells them apart.
        static long gaBudget = -2;
        if (gaBudget == -2) {
            const char* want = std::getenv("CPCSE_TRACE_GA");
            gaBudget = want ? std::atol(want) : -1;
        }
        if (traceGateArrayBudget > 0) { gaBudget = traceGateArrayBudget; traceGateArrayBudget = 0; }
        if (gaBudget > 0) {
            const char* what = (value & 0x80) ? ((value & 0x40) ? "RAM" : "RMR")
                                              : ((value & 0x40) ? "INK" : "PEN");
            std::fprintf(stderr, "GA %s %02X  C0=%2d C4=%3d C9=%d  pc=%04X  pens", what, value & 0xff,
                         crtc->horizontal, crtc->vertical, crtc->raster, cpu ? cpu->pc & 0xffff : 0);
            for (int p = 0; p < 17; p += 1) std::fprintf(stderr, " %02X", gateArray->gaPalette[p] & 0x1f);
            std::fprintf(stderr, "  mode=%d\n", gateArray->mode);
            gaBudget -= 1;
        }
        gateArray->write(port, value);
    }
    if ((port & 0x2000) == 0) {
        if (plusHardware != false || memory->cartridgeOnClassic) memory->selectUpperCartridgeFromPort(value);
        else memory->setUpperRomSelect(value);
    }
    if ((port & 0x4000) == 0 && (port & 0x0300) <= 0x0100) {
        // The PC of the instruction doing this I/O, for CPCSE_TRACE_REG. A register
        // trace says WHEN a write landed; only the program counter says WHAT CODE sent
        // it, which is the difference between guessing at a game's intent and reading it.
        crtc->tracePc = cpu ? cpu->pc : -1;
        crtc->write(port, value);
    }
    if ((port & 0x0800) == 0) ppi->write(port, value);
    // ACCC §5.1 (p.32): the CPC decodes I/O addresses only PARTIALLY — "a device is
    // affected by an Input/Output operation as soon as a few precise bits of the
    // address bus are set to 0 and/or 1", and its table gives the FDC exactly three:
    // FDC Motor is b10=0, b8=0, b7=0; FDC Status/Data is b10=0, b8=1, b7=0 with b0
    // choosing between them. Matching the full &FA7E/&FB7F addresses instead made us
    // miss the shortened forms the chapter is about ("it is therefore possible to send
    // the same value to different devices simultaneously").
    if (hasFdc != false && (port & 0x0580) == 0x0000) fdc->setMotor(value);
    if (hasFdc != false && (port & 0x0580) == 0x0100) fdc->write(port, value);
    // ACCC §20.5 (p.245): "bit 3 of R12 on CRTC 3 also corresponds to the 8th bit of the
    // data sent to the printer port" -- the Arnold V specification's "Eight-bit printer
    // support" (§2.12), where the ASIC drives the printer's D7 from "bit 3 in register 12
    // of the 6845". Everywhere else the port has seven data bits and a strobe.
    dac->printerHighBit = crtc->type == 3 ? (crtc->registers[12] >> 3 & 1) : 0;
    dac->writePort(port, value);
}
int GX4000::readPort(int port) {
    if (machineCycles >= traceIoFrom() && traceIoPort(port)) {
        const int v = readPortUntraced(port);
        std::fprintf(stderr, "IO IN  %04x -> %02x @%lld pc %04x\n", port & 0xffff, v & 0xff, machineCycles + hardwareCyclesAdvanced, cpu->instructionStartPc & 0xffff);
        if (busProbe.enabled) noteBusIo(port, v, false);
        return v;
    }
    const int v = readPortUntraced(port);
    if (busProbe.enabled) noteBusIo(port, v, false);
    return v;
}

int GX4000::readPortUntraced(int port) {
    if (ultraboost->enabled && !ultraboost->handlesReadPort(port)) {
        const int v = readPortOthers(port);
        ultraboost->otherRead(port, v);
        return v;
    }
    return readPortOthers(port);
}

int GX4000::readPortOthers(int port) {
    int value = 0xff;
    int high = (unsigned)port >> 8 & 0xff;
    if (ultraboost->handlesReadPort(port)) return ultraboost->readPort(port);
    if (v9990->handlesPort(port)) return v9990->readPort(port, machineCycles + hardwareCyclesAdvanced);
    if (opl4->handlesPort(port)) return opl4->readPort(port, machineCycles + hardwareCyclesAdvanced);
    if (playcity->handlesPort(port)) return playcity->readPort(port);
    if (serial->handlesPort(port)) return serial->readPort(port);
    if (speech->handlesPort(port)) return speech->readPort(port);
    if (symbifaceMouse->handlesPort(port)) return symbifaceMouse->readPort(port);
    if (sf2Rtc->handlesPort(port)) return sf2Rtc->readPort(port);
    if (sf3->handlesPort(port)) return sf3->readPort(port);
    if (ide->handlesPort(port)) return ide->readPort(port);
    for (Ch376* a : albireo) if (a->handlesPort(port)) return a->readPort(port, machineCycles + hardwareCyclesAdvanced);
    if (albireoSerial->handlesPort(port)) return albireoSerial->readPort(port);
    if (hd20->handlesPort(port)) return hd20->readPort(port);
    if (mouseIf.handlesPort(port)) return mouseIf.readPort(port);
    if (m4->enabled && high == 0xfe) return m4->dataPortRead();
    bool crtcSelected = (port & 0x4000) == 0;
    int crtcPort = (unsigned)port >> 8 & 3;
    int plusMachineId = plusComputer && ((ramKiB > 0 ? ramKiB : (int)(memory->ram.size() / 1024)) > 64) ? 0x79 : 0x78;
    if (crtcSelected && (crtcPort == 3 || crtcPort == 2)) {
        value &= crtc->read(port);
    } else if (plusHardware != false && (crtcSelected || (port & 0xc000) == 0x4000)) {
        value = plusMachineId;
        writePort(port, plusMachineId);
    }
    if (hasFdc != false && (port & 0x0580) == 0x0100) value &= fdc->read(port);   // ACCC §5.1
    if ((port & 0x0800) == 0) {
        const int ppiValue = ppi->read(port);
        value &= ppiValue;
        // the Ultraboost sees the PPI's port B (its VSYNC) as the bus carries it (io_strobe: A15 = A14 = 1)
        if ((port & 0x0300) == 0x0100 && (port & 0xc000) == 0xc000 && ultraboost->enabled) ultraboost->ppiRead(ppiValue);
        if (crtc && crtc->traceR0xWindow > 0 && (port & 0x0300) == 0x0100) {   // PPI port B
            crtc->traceR0xWindow -= 1;
            std::fprintf(stderr, "R0X PPI.B -> %02X  C0=%d C4=%d C9=%d R0=%d vsync=%d\n", value & 0xff, crtc->horizontal,
                         crtc->vertical, crtc->raster, crtc->registers[0], crtc->vsync ? 1 : 0);
        }
    }
    value &= dac->readPort(port);
    return value;
}
int GX4000::cpcIoEffectOffset(int offset, const std::string& kind, int port) {
    // ACCC §4.4.3 ACCESS DELAYS (p.25). The I/O effect does not land at some
    // correction from the Z80's own bus cycle -- it lands on a specific MICROSECOND
    // of the instruction, and the table is per instruction and per CRTC:
    //
    //   INSTRUCTION   DURATION   CRTC 0,1,2   CRTC 3,4
    //   OUT (C),r8      4 usec     3rd usec     4th usec
    //   OUT (C),0       4 usec     3rd usec     4th usec
    //   OUT (n),A       3 usec     3rd usec     3rd usec
    //   OUTI / OUTD     5 usec     5th usec     5th usec
    //   IN r8,(C)       4 usec     4th usec     4th usec
    //   INI / IND       5 usec     4th usec     4th usec
    //   IN A,(n)        3 usec     3rd usec     3rd usec
    //
    // Two things follow that the previous per-kind corrections got wrong. CRTC 0, 1
    // and 2 are IDENTICAL -- there is no one-character write latch on the UM6845R.
    // And the ASIC's shift is specific to OUT (C),r8 / OUT (C),0: "the CRTC misses
    // the I/O on the 3rd usec and retrieves it on the 4th ... This shift does NOT
    // occur if OUTI/OUTD are used", so it is not a blanket latch either.
    //
    // Microsecond N is T-state offset (N-1)*4 from the start of the instruction.
    (void)offset;
    // §4.4.3's table is the CRTC's. The ASIC's shift is described as "the CRTC misses
    // the I/O on the 3rd usec and retrieves it on the 4th", and it is the CRTC that
    // misses it -- §9.3.1 (p.52) states the other device's number separately and
    // without an exception: "The update of the internal register containing the mode is
    // effective on the 3rd usecond of the Z80A instruction of I/O OUT (C),R8 TO THE
    // GATE ARRAY." §9.3.3's chart is the proof. With R2=46 and the same instruction
    // walked one microsecond at a time, one MORE starting position still changes the
    // mode on CRTC 3 and 4 than on CRTC 0, 1 and 2 -- which is the ASIC's 1 usec HSYNC
    // delay, alone. Had the GATE ARRAY write moved late as well, the two would have
    // cancelled and the charts would be identical.
    //
    // (A partially decoded port can in principle reach the CRTC and the PPI at once;
    // this then moves both. The compendium does not time that case, and the CRTC is
    // the device its table is about.)
    if (kind == "out-c") {
        bool toCrtc = (port & 0x4000) == 0 && (port & 0x0300) <= 0x0100;
        return crtc && toCrtc ? crtc->behaviour->outCWriteOffset() : 8;
    }
    if (kind == "out-n")    return 8;               // 3rd usec
    if (kind == "block-out") return 16;             // OUTI/OUTD, 5th usec
    if (kind == "in-c")     return 12;              // 4th usec
    if (kind == "block-in") return 12;              // INI/IND, 4th usec
    if (kind == "in-n")     return 8;               // 3rd usec
    return std::max(0, offset);
}
void GX4000::advanceHardwareToInstructionOffset(int offset) {
    if (!timingInstructionActive) return;
    int target = std::max(hardwareCyclesAdvanced, (std::max(0, offset) + 3) & ~3);
    int delta = target - hardwareCyclesAdvanced;
    if (delta > 0) crtc->tick(delta);
    hardwareCyclesAdvanced = target;
}
int GX4000::cpcInstructionCycles(int z80Cycles, bool ioAccessed) {
    int cycles = (z80Cycles + 3) & ~3;
    if (ioAccessed && (z80Cycles & 3) == 0) cycles += 4;
    // ACCC §27.4 (p.286): "The Z80A RST #38 instruction lasts 4 µsec when called by
    // code. When an interrupt occurs, the call in #38 lasts 5 µsec." The difference is
    // the interrupt-acknowledge cycle. §27.5 (p.287), IM 2: "the call to the pointer
    // located in the table lasts 7 µsec"; its 19 T-states round to 5, one more than the
    // acknowledge alone gives: each of its M-cycles (acknowledge, two stack writes, two
    // vector reads) takes whole microseconds. SHAKER BR/D prints 07 on the real CPC.
    //
    // The ASIC's own DMA interrupts (the INT instruction of a sound list) are the exception
    // on the Plus: their IM 2 call is 6 usec. MEASURED, no document gives it: SHAKER BR/D
    // (a raster interrupt) reads 07 on the real 6128 Plus too (CRTC 3 and 4 photos), while
    // Sonic the Hedgehog (2025), which drives its special stage from a DMA INT on every
    // row, works on the real machine and breaks with 7 (its row splits land a usec late
    // and the stage hangs). With 6 for DMA it runs as in v0.12.0.
    if (cpu->lastWasInterrupt) return cycles + (cpu->im == 2 && !lastAckWasAsicDma ? 8 : 4);
    int opcode = cpu->lastOpcode;
    int extended = cpu->lastEdOpcode;
    if (opcode != -1) {
        if (opcode == 0x22 || opcode == 0x2a || opcode == 0xe3) cycles += 4;
        else if (opcode == 0x36 && cpu->lastIndex) cycles += 4;
        // ACCC §26 (p.282-283): the DD CB / FD CB group is a microsecond longer on
        // the CPC than the plain wait-state rounding gives. The table has
        // BIT x,(IX/IY+d) at 6 usec (23 T rounds to 5) and every
        // RLC/RRC/RL/RR/SLA/SRA/SLL/SRL/RES/SET (IX/IY+d) at 7 (rounds to 6) —
        // §29 confirms it from the other side: "an instruction like set n,(ix+n')
        // officially lasts 23 cycles-T without being stretched. On CPC the alignment
        // caused by the Gate Array lengthens this instruction to 27 or 28 cycles-T."
        else if (opcode == 0xcb && cpu->lastIndex) cycles += 4;
        else if ((opcode & 0xcf) == 0xc5) cycles += 4;
        else if ((opcode & 0xc7) == 0xc7) cycles += 4;
        else if ((opcode & 0xc7) == 0xc0 && cpu->lastBranchTaken == 1) cycles += 4;
        else if (opcode == 0x10 && cpu->lastBranchTaken == 0) cycles += 4;
        if (opcode == 0xed && extended != -1) {
            if ((extended & 0xcf) == 0x43 || (extended & 0xcf) == 0x4b) cycles += 4;
            else if (extended == 0xa0 || extended == 0xa8) cycles += 4;
            else if ((extended == 0xb0 || extended == 0xb8) && cpu->lastBranchTaken != 1) cycles += 4;
        }
    }
    return cycles;
}
int GX4000::cpcInstructionCycles(int z80Cycles) { return cpcInstructionCycles(z80Cycles, cpuIoAccessed); }
// CAS READ (&BCA1) in the OS ROMs: entry A = the sync byte, HL = where to, DE = how many
// bytes; exit carry set when the record was read, the interrupts on (the routine's EI).
// The 464's is at &2836; the 664's, the 6128's and the Plus's at &29A6 (their jumpblocks
// LOW JUMP there: &A836 and &A9A6). Each is known by its first bytes: CALL setup; PUSH AF;
// LD HL,store; JR read.
bool GX4000::casReadTrap() {
    static const uint8_t os464[] = { 0xcd, 0x73, 0x28, 0xf5, 0x21, 0xb8, 0x28, 0x18, 0x19 };
    static const uint8_t os6128[] = { 0xcd, 0xe3, 0x29, 0xf5, 0x21, 0x28, 0x2a, 0x18, 0x19 };
    const int pc = cpu->pc & 0xffff;
    const uint8_t* sign = pc == 0x2836 ? os464 : pc == 0x29a6 ? os6128 : nullptr;
    if (!sign || !memory->lowerEnabled || cpu->halted) return false;
    for (int i = 0; i < 9; i++) if ((memory->readMapped(pc + i) & 0xff) != sign[i]) return false;
    const int length = cpu->d << 8 | cpu->e, to = cpu->h << 8 | cpu->l;
    std::vector<uint8_t> bytes;
    if (!tape->instantRead(cpu->a, length, bytes)) return false;
    static const bool trace = std::getenv("CPCSE_TRACE_INSTANT") != nullptr;
    if (trace) std::fprintf(stderr, "INSTANT at %.2f s: sync %02X, %d bytes to &%04X, return &%04X, motor %d\n", machineCycles / 4000000.0,
                            cpu->a & 0xff, length, to, (memory->readMapped(cpu->sp) & 0xff) | (memory->readMapped((cpu->sp + 1) & 0xffff) & 0xff) << 8, tape->motorOn ? 1 : 0);
    for (size_t i = 0; i < bytes.size(); i++) memory->write((to + (int)i) & 0xffff, bytes[i]);
    // as the routine leaves it: carry set (read), IX past the bytes, the interrupts on; then its RET
    cpu->f |= 0x01;
    cpu->ix = (to + length) & 0xffff;
    cpu->iff1 = cpu->iff2 = true;
    cpu->pc = (memory->read(cpu->sp) & 0xff) | (memory->read((cpu->sp + 1) & 0xffff) & 0xff) << 8;
    cpu->sp = (cpu->sp + 2) & 0xffff;
    return true;
}
// The firmware stops the motor after each record it reads and starts it again for the next;
// a start from off waits 2 seconds (BC = 200 times 10 ms, ESC tested) for the tape to come up
// to speed. With instant loading no tape has to: that wait, and only when the motor routine
// calls it (464: &2A72 from &2A6B; 664/6128/Plus: &2BE2 from &2BDB) with PLAY down and no
// recording, ends at once, as its end leaves it: A = 0, BC = 0, Z and carry set.
bool GX4000::motorStartWaitTrap() {
    static const uint8_t os464[] = { 0xc5, 0xe5, 0xcd, 0x89, 0x2a };
    static const uint8_t os6128[] = { 0xc5, 0xe5, 0xcd, 0xf9, 0x2b };
    const int pc = cpu->pc & 0xffff;
    const uint8_t* sign = pc == 0x2a72 ? os464 : pc == 0x2be2 ? os6128 : nullptr;
    if (!sign || !memory->lowerEnabled || cpu->halted || !tape->playing || tape->recording || !tape->loaded) return false;
    for (int i = 0; i < 5; i++) if ((memory->readMapped(pc + i) & 0xff) != sign[i]) return false;
    const int back = (memory->readMapped(cpu->sp) & 0xff) | (memory->readMapped((cpu->sp + 1) & 0xffff) & 0xff) << 8;
    if (back != (pc == 0x2a72 ? 0x2a6e : 0x2bde)) return false;
    cpu->a = 0; cpu->b = 0; cpu->c = 0;
    cpu->f = (cpu->f & ~0xc5) | 0x41;            // Z and carry set, S and P/V clear (OR C of 0)
    cpu->pc = back;
    cpu->sp = (cpu->sp + 2) & 0xffff;
    return true;
}

// AMSDOS's READ SECTOR (&C666 in AMSDOS 0.5 and the Plus's AMSDOS, and in ParaDOS 1.2: the
// RSX &84, the CP/M BIOS jump at &C03C, and AMSDOS's own directory and file reads all call it).
// Entry HL = where to, E = drive, D = track, C = sector ID. It turns the motor on (waiting for
// the disc to come up to speed), seeks, and sends READ DATA (&66) for C=D, H=0, R=C, N=2;
// its exit restores BC, DE, HL and gives A = 0 and carry set. Here, when the disc has that
// sector once, as a plain sector (its ID as asked, 512 bytes, no status bits, one copy), its
// bytes go to HL at once and the routine returns as it would. Anything else (no disc, a
// protection's sector, drive bit 2: a second side) goes to the real controller.
void GX4000::amsdosReadSectorTrap() {
    static const uint8_t sign[] = { 0xcd, 0x00, 0xc9, 0x3e, 0x66, 0x06, 0x10, 0x22, 0x62, 0xbe };
    for (int i = 0; i < (int)sizeof(sign); i++)
        if (i != 1 && (memory->readMapped(0xc666 + i) & 0xff) != sign[i]) return;
    if (cpu->halted || !fdc || !hasFdc || cpu->e > 1) return;
    const int track = cpu->d, id = cpu->c, drive = fdc->driveOf(cpu->e);
    if (track > fdc->lastTrack(drive)) return;
    const std::shared_ptr<Track> on = fdc->trackAt(drive, 0, track);
    if (!on) return;
    const Sector* found = nullptr;
    for (const Sector& s : on->sectors) {
        if (s.r != id) continue;
        if (found) return;                               // the same ID twice: the controller decides
        found = &s;
    }
    if (!found || found->c != track || found->h != 0 || found->n != 2 || found->st1 || found->st2 ||
        found->data.size() != 1 || found->data[0].size() < 512) return;
    const int to = cpu->h << 8 | cpu->l;
    for (int i = 0; i < 512; i++) memory->write((to + i) & 0xffff, found->data[0][(size_t)i]);
    discInstantSectors++;
    static const bool trace = std::getenv("CPCSE_TRACE_INSTANT") != nullptr;
    if (trace && std::getenv("CPCSE_TRACE_SECTORS"))
        std::fprintf(stderr, "INSTANT SECTOR at %.3f s: drive %d track %d sector &%02X to &%04X\n", machineCycles / 4000000.0, cpu->e, track, id, to);
    cpu->a = 0;
    cpu->f |= 0x01;
    cpu->pc = (memory->readMapped(cpu->sp) & 0xff) | (memory->readMapped((cpu->sp + 1) & 0xffff) & 0xff) << 8;
    cpu->sp = (cpu->sp + 2) & 0xffff;
}

// Instant disc loading: see emulator.h (discInstant).
void GX4000::amsdosTrap() {
    const int pc = cpu->pc & 0xffff;
    auto word = [&](int a) { return (memory->readMapped(a & 0xffff) & 0xff) | (memory->readMapped((a + 1) & 0xffff) & 0xff) << 8; };
    // CAS IN OPEN returns: the header AMSDOS read, and the file's length
    if (amsdosOpen.returnPc >= 0 && pc == amsdosOpen.returnPc && (cpu->sp & 0xffff) == ((amsdosOpen.sp + 2) & 0xffff)) {
        amsdosOpen.returnPc = -1;
        amsdosOpen.open = (cpu->f & 0x01) != 0;
        if (amsdosOpen.open) {
            const int at = cpu->h << 8 | cpu->l;
            amsdosOpen.header.assign(128, 0);
            for (int i = 0; i < 128; i++) amsdosOpen.header[(size_t)i] = (uint8_t)memory->readMapped((at + i) & 0xffff);
            amsdosOpen.length = cpu->b << 8 | cpu->c;
        }
        return;
    }
    if (pc == 0xc666) { amsdosReadSectorTrap(); return; }
    // AMSDOS's motor start: OUT &FA7E,1, then a ticker event (block &BE67, its count at
    // &BE69) toggles &BE5F after the motor-on time (&BE44, about a second), and the loop
    // LD A,(&BE5F) / OR A / JR Z,loop waits for it (&C9A0 in AMSDOS 0.5 and ParaDOS 1.2,
    // &CA02 in the Plus's). Instant: the count is cut to 1, so the event comes on the next
    // tick (1/50 s). The firmware's own event does the rest, as it would.
    if (pc == 0xc9a0 || pc == 0xca02) {
        static const uint8_t loop[] = { 0x3a, 0x5f, 0xbe, 0xb7, 0x28, 0xfa };
        for (int i = 0; i < (int)sizeof(loop); i++) if ((memory->readMapped(pc + i) & 0xff) != loop[i]) return;
        if ((memory->readMapped(0xbe5f) & 0xff) != 0) return;
        if (word(0xbe69) > 1) { memory->write(0xbe69, 1); memory->write(0xbe6a, 0); }
        return;
    }
    // AMSDOS's seek wait (&C7C7 in AMSDOS 0.5 and ParaDOS 1.2, &C7F3 in the Plus's): A steps
    // of the step time (&BE4A ms), then the head settle time (&BE49 ms), counted in a 1 ms
    // loop; then SENSE INTERRUPT STATUS. Instant: the count is skipped (the controller's
    // seek is there at once: UPD765A::quickSpinUp) and it goes on at the SENSE.
    if (pc == 0xc7c7 || pc == 0xc7f3) {
        static const uint8_t wait[] = { 0xf5, 0x3a, 0x4a, 0xbe, 0xcd, 0x00, 0x00, 0xf1, 0x3d, 0x20, 0xf5,
                                        0x3a, 0x49, 0xbe, 0xcd, 0x00, 0x00, 0x3e, 0x08, 0xcd };
        for (int i = 0; i < (int)sizeof(wait); i++)
            if (i != 5 && i != 6 && i != 15 && i != 16 && (memory->readMapped(pc + i) & 0xff) != wait[i]) return;
        if (!fdc || !fdc->quickSpinUp) return;
        cpu->pc = (pc + 0x11) & 0xffff;                // LD A,&08 (SENSE INTERRUPT STATUS)
        return;
    }
    if (pc != 0xbc77 && pc != 0xbc7a && pc != 0xbc7d && pc != 0xbc83) return;
    if ((memory->readMapped(pc) & 0xff) != 0xdf || cpu->halted) return;   // not AMSDOS's entry
    if (pc == 0xbc77) {                                  // OPEN: watch for its return
        amsdosOpen = AmsdosOpen{};
        amsdosOpen.returnPc = word(cpu->sp);
        amsdosOpen.sp = cpu->sp & 0xffff;
        return;
    }
    if (pc != 0xbc83) { amsdosOpen = AmsdosOpen{}; return; }   // CLOSE or ABANDON
    if (!amsdosOpen.open) return;
    const AmsdosOpen opened = amsdosOpen;
    amsdosOpen = AmsdosOpen{};
    const auto want = parseAmsdosHeader(opened.header);
    if (!want || !fdc) return;                           // no header: AMSDOS reads it itself
    // The file with this header on the discs in drives A and B. Two with the same header but
    // other bytes: AMSDOS reads it itself (it knows which drive it opened).
    Bytes data;
    std::string name;
    int found = 0;
    for (int d = 0; d < 2; d++) {
        const std::shared_ptr<Disk> disk = fdc->drives[(size_t)d];
        if (!disk) continue;
        if (fdc->driveKind[(size_t)d] == DRIVE_NONE || fdc->driveSide[(size_t)d] == 1) return;   // (this reads side 0 only)
        const auto g = dskDetect(*disk);
        if (!g) continue;
        DskFs fs(disk, *g);
        for (const DskFsFile& f : fs.files()) {
            if (!f.header) continue;
            const AmsdosHeader& h = *f.header;
            if (h.user != want->user || h.filename != want->filename || h.ext != want->ext || h.type != want->type ||
                h.loadAddress != want->loadAddress || h.execAddress != want->execAddress || h.logicalLength != want->logicalLength ||
                h.fullLength != want->fullLength) continue;
            Bytes bytes = fs.read(f, true);
            if (found && bytes != data) return;
            data = std::move(bytes);
            name = f.displayName();
            found++;
        }
    }
    if (!found || (int)data.size() < opened.length) return;
    const int to = cpu->h << 8 | cpu->l;
    for (int i = 0; i < opened.length; i++) memory->write((to + i) & 0xffff, data[(size_t)i]);
    static const bool trace = std::getenv("CPCSE_TRACE_INSTANT") != nullptr;
    if (trace) std::fprintf(stderr, "INSTANT DISC at %.2f s: %s, %d bytes to &%04X, entry &%04X\n", machineCycles / 4000000.0,
                            name.c_str(), opened.length, to, want->execAddress);
    discInstantFiles++;
    discInstantLast = name;
    // as AMSDOS returns: HL = the entry address, carry set and Z clear (read); then the RET
    cpu->h = (want->execAddress >> 8) & 0xff;
    cpu->l = want->execAddress & 0xff;
    cpu->f = (cpu->f | 0x01) & ~0x40;
    cpu->pc = word(cpu->sp);
    cpu->sp = (cpu->sp + 2) & 0xffff;
}

// The Ultraboost as the bus's master (/BUSRQ, /BUSAK), between two instructions: the Z80 stopped, the
// video, sound, disc and the Gate Array's interrupts going on. A referee keeps count of the rules in
// firmware/src/cpcbus.c: CPCSE_UB_BUSLOG=1 prints it at the end.
namespace {
struct BusReferee {
    long long holds = 0, us = 0, longest = 0, shortestGap = -1, writes = 0, reads = 0, outs = 0;
    long long lostInts = 0, inDisc = 0, inTape = 0, notPutBack = 0, badPort = 0, outside = 0, driveOn = 0, discWait = 0;
    void print() const {
        std::printf("[bus] holds=%lld us=%lld longest=%lld shortest_gap=%lld writes=%lld reads=%lld outs=%lld | "
                    "lost_ints=%lld in_disc=%lld in_tape=%lld not_put_back=%lld bad_port=%lld outside=%lld drive_on=%lld disc_wait=%lld\n",
                    holds, us, longest, shortestGap, writes, reads, outs, lostInts, inDisc, inTape, notPutBack, badPort, outside, driveOn, discWait);
        std::fflush(stdout);
    }
};
BusReferee busReferee;
}
void GX4000::ultraboostBus() {
    static const bool log = std::getenv("CPCSE_UB_BUSLOG") != nullptr;
    static const bool atEnd = log && std::atexit([] { busReferee.print(); }) == 0;
    (void)atEnd;
    struct Held { bool on = false; long long from = 0, last = -1; int ram = 0, pending = -1; bool lower = false, upper = false; };
    auto h = std::make_shared<Held>();
    UltraboostCard::BusMaster& b = ultraboost->busMaster;
    b.hold = [this, h](bool on) {
        BusReferee& r = busReferee;
        if (on) {
            r.holds++;
            if (fdc->motor) r.driveOn++;       // (allowed: between two transfers)
            const long long gap = machineCycles / 4 - h->last;
            if (h->last >= 0 && gap >= 0 && (r.shortestGap < 0 || gap < r.shortestGap)) r.shortestGap = gap;
            *h = { true, machineCycles / 4, h->last, memory->ramConfig, cpu->pendingInterrupt, memory->lowerEnabled, memory->upperEnabled };
        } else {
            const long long us = machineCycles / 4 - h->from;
            r.us += us; r.longest = std::max(r.longest, us);
            if (h->ram != memory->ramConfig || h->lower != memory->lowerEnabled || h->upper != memory->upperEnabled) r.notPutBack++;
            h->on = false; h->last = machineCycles / 4;
        }
    };
    b.run = [this, h](int us) {
        for (int i = 0; i < us; i++) {
            const int before = gateArray->interruptCounter;
            const bool waiting = cpu->pendingInterrupt != -1;
            crtc->tick(4);
            machineCycles += 4; busHeldCycles += 4;
            if (waiting && before == 51 && gateArray->interruptCounter == 0) busReferee.lostInts++;   // (a second one, the first not taken)
            if (fdc->phase == 2 || fdc->phase == 3) busReferee.inDisc++;
            if (fdc->phase == 5) busReferee.discWait++;      // (no harm: a command with no bytes yet to come)
            if (tape->motorOn) busReferee.inTape++;
        }
    };
    b.write = [this, h](int address, int value) { busReferee.writes++; if (!h->on) busReferee.outside++; memory->write(address, value); };
    b.read = [this, h](int address) { busReferee.reads++; if (!h->on) busReferee.outside++; return memory->read(address) & 0xff; };
    b.out = [this, h](int port, int value) {
        busReferee.outs++;
        if (!h->on) busReferee.outside++;
        if ((port & 0xc000) != 0x4000) busReferee.badPort++;      // (the Gate Array alone)
        writePort(port, value);
    };
}

int GX4000::stepInstruction() {
    // the timeline: inputs logged for this point of a replay, then the count
    if (instructions >= inputDueAt && onInputDue) onInputDue();
    instructions += 1;
    // instant tape loading: the firmware's CAS READ done at once, then on at its caller
    if (tape->instantLoad) {
        if (cpu->pc == 0x2836 || cpu->pc == 0x29a6) casReadTrap();
        else if (cpu->pc == 0x2a72 || cpu->pc == 0x2be2) motorStartWaitTrap();
    }
    if (discInstant) amsdosTrap();
    // The M4 pulled the CPC's RESET line (|M4ROMOFF): the whole machine resets here.
    if (m4->resetLine) { m4->resetLine = false; reset(); }
    // |CTR: the M4's flashed cartridge image takes the cartridge's place. On a classic CPC the
    // board maps it as a Plus would (bank 0 lower, &80+n upper); games that need the ASIC
    // still fail there, as on the real board (the user: Alcon runs, Sonic does not).
    if (m4->ctrBoot) {
        m4->ctrBoot = false;
        if ((plusComputer || !plusHardware) && !m4->cartFlash.empty()) {
            Cartridge flashed; flashed.format = "m4"; flashed.banks = m4->cartFlash; flashed.bankCount = (int)flashed.banks.size();
            memory->unmountCroSwitch();
            if (memory->croRoms && !memory->croRoms->mf2.empty()) multiface->setEnabled(false);
            memory->croRoms.reset();
            memory->picoGx = nullptr;
            if (!plusHardware) loadCartridgeOnClassic(flashed);
            else {
                memory->cartridgeOnClassic = false;
                memory->loadCartridge(flashed.banks);
                cartridge = std::make_shared<Cartridge>(flashed);
                // M4 CTR resets the Plus without losing the launcher's RAM.
                const auto saved = memory->ram;
                reset();
                std::copy(saved.begin(), saved.end(), memory->ram.begin());
            }
        }
    }
    cpuIoAccessed = false;
    timingInstructionActive = true;
    hardwareCyclesAdvanced = 0;
    // The M4 holds the Z80 while it fetches from the internet (|HTTPGET, |HTTPMEM), and
    // LambdaSpeak 3 while it speaks in blocking mode (its READY line): the
    // rest of the machine runs on, a microsecond at a time, until the answer is in.
    if (m4->holdsCpu() || speech->holdsCpu()) {
        advanceHardwareToInstructionOffset(4);
        machineCycles += 4;
        timingInstructionActive = false;
        lastInstructionSlackT = 0;
        m4->netTick();
        if (v9990->enabled) v9990->advanceTo(machineCycles);
        if (opl4->enabled) opl4->tick(machineCycles);
        return 4;
    }
    // ACCC §27.7.2 (p.290): "If the CRTC activates the end of HSYNC during the LAST CYCLE
    // T of an instruction (0.25 usec), the delay is very short to allow the Gate Array to
    // activate the INT signal early so that the Z80A consider it. If the end of HSYNC
    // arrives too late, then the Z80A is not warned in time, and the interruption does not
    // take place. According to the CRTC, the Z80A can therefore generate ADDITIONAL
    // INSTRUCTION before generating its interruption."
    //
    // The GATE ARRAY can only raise on a character boundary (§16.2.3), and an instruction
    // is a whole number of characters, so there is exactly ONE boundary inside each 4-cycle
    // group: a raise seen only while the LAST group runs is a raise on the instruction's
    // own end boundary, which is the case the chapter calls too late. A raise on any
    // earlier boundary gives the Z80A at least a microsecond of warning and is taken
    // normally. So the quarter-microsecond deadline is decidable at this granularity.
    const bool interruptBeforeInstruction = cpu->pendingInterrupt != -1;
    const long long instructionStart = machineCycles;
    // ACCC §27.3.1: when an armed interrupt is taken, "bit 5 of counter R52 is reset to 0
    // at the 'real' end of this instruction" -- the instruction the interrupt follows.
    // The GATE ARRAY sees that end as the start of the Z80A's interrupt acknowledge cycle,
    // which begins on the Z80A's own last T-state. Z80::interrupt() calls the acknowledge
    // back only AFTER pushing PC, by which time the hardware has run most of the response
    // and R52 has had time to step past 31 -- which cleared bit 5 on SHAKER BR/B lines the
    // real CPC prints as not cleared ("FROM LAST INTER:#14F6 >> NEXT INTER:#0D04
    // (Exp:#0504)").
    //
    // So the clear is done here, first, in the microsecond the acknowledge is seen in.
    // Two SHAKER screens on a real CPC place it, each printing its own verdicts:
    //
    //   BR/B  EI + NOP / CP (HL) / EX (SP),HL -- idle tails of 0, 1 and 3 T-states --
    //         clears from #14F8, #14F7 and #14F4.
    //   BR/A  each instruction timed to end on the same microsecond, just after R52's
    //         #1F -> #20 step: #C4 (acknowledged BEFORE the step) for DEC HL and DEC IY
    //         (2 idle T-states), LD A,I and LD A,R (3); #CC (after it) for everything
    //         with 0 or 1 -- SBC HL,HL, RES 0,(HL), LD (IY+d),B, NEG...
    //
    // i.e. an instruction that ends with 2 or more idle T-states in its last microsecond
    // is acknowledged IN that microsecond, and one that ends with 0 or 1 in the next.
    // Nothing else sorts the two lists: 'ends in internal cycles' puts SBC HL,HL (7 of
    // them, #CC) with DEC HL (#C4).
    //
    // ...and the same moment is where the response starts. When the acknowledge falls in
    // the instruction's own last microsecond, that microsecond IS the response's first,
    // and the pair is one microsecond shorter than the two durations added. BR/B's
    // EI/EX (SP),HL column measures it: every line one microsecond longer
    // to the next interrupt on the real CPC (#0504, #0503, #0D02) than an unshared
    // 5-microsecond response gave (#0503, #0502, #0D01). After a NOP or a HALT there is
    // no idle tail, which is why §27.4's 5 microseconds hold as measured.
    r52AcknowledgedThisStep = false;
    bool responseSharesMicrosecond = false;
    // ...on the 6128 Plus as well: the same Z80A on the same 1 usec bus, and the same SHAKER
    // BR/A on the real Plus prints #C4 for DEC HL, LD A,I, LD A,R and CPI exactly as the CPC
    // does (ours printed #CC: the rule was classic-only). There R52 is acknowledged only for
    // the ASIC's raster (GATE ARRAY) interrupt, as in the acknowledge callback.
    if (!cpu->pendingNmi && cpu->pendingInterrupt != -1
        && cpu->iff1 && cpu->eiDelay == 0) {
        static const bool traceSlack = std::getenv("CPCSE_TRACE_ACK") != nullptr;
        if (traceSlack)
            std::fprintf(stderr, "ACK after slack %dT  C0=%d R52=%d\n", lastInstructionSlackT,
                         crtc->horizontal, gateArray->interruptCounter);
        if (lastInstructionSlackT <= 1) advanceHardwareToInstructionOffset(4);
        else responseSharesMicrosecond = true;
        if (plusHardware == false || asic->rasterInterruptPending) {
            gateArray->acknowledgeInterrupt();
            r52AcknowledgedThisStep = true;
        }
    }
    const int profilePc = cpu->pc & 0xffff, profileSp = cpu->sp & 0xffff;
    const int profileOpcode = profiler ? memory->readMapped(profilePc) : 0;
    {   // CPCSE_PC_LOG=file: the PC every 64 instructions, with the time in us (the Ultraboost's
        // clock: its command recorder's times), for finding where a program spends a stall
        static std::FILE* pcLog = nullptr;
        static int pcLogOn = -1;
        static unsigned pcLogN = 0;
        if (pcLogOn < 0) { const char* e = std::getenv("CPCSE_PC_LOG"); pcLog = e && *e ? std::fopen(e, "wb") : nullptr; pcLogOn = pcLog != nullptr; }
        if (pcLogOn && (++pcLogN & 63) == 0) {
            const unsigned long long us = (unsigned long long)(machineCycles + hardwareCyclesAdvanced) / 4;
            const unsigned char b[6] = { (unsigned char)us, (unsigned char)(us >> 8), (unsigned char)(us >> 16), (unsigned char)(us >> 24),
                                         (unsigned char)profilePc, (unsigned char)(profilePc >> 8) };
            std::fwrite(b, 1, 6, pcLog);
        }
    }
    int z80Cycles = cpu->step();
    int cycles = cpcInstructionCycles(z80Cycles);
    if (responseSharesMicrosecond && cpu->lastWasInterrupt) cycles -= 4;
    // Walk the instruction one character at a time so the microsecond the INT arrives in
    // is known, rather than only that it arrived somewhere inside.
    int raiseMicrosecond = -1;
    for (int group = 4; group <= cycles; group += 4) {
        advanceHardwareToInstructionOffset(group);
        if (raiseMicrosecond < 0 && !interruptBeforeInstruction && cpu->pendingInterrupt != -1)
            raiseMicrosecond = group / 4;
    }
    advanceHardwareToInstructionOffset(cycles);
    cycles = std::max(cycles, hardwareCyclesAdvanced);
    if (raiseMicrosecond > 0 && interruptPhaseTrace)
        std::fprintf(stderr, "INT us=%lld instr=%dus arrived in us %d of %d  C4=%d C9=%d C0=%d R0=%d\n",
                     instructionStart / 4, cycles / 4, raiseMicrosecond, cycles / 4,
                     crtc->vertical, crtc->raster, crtc->horizontal, crtc->registers[0]);
    // ...and the exemption the same section ends on: "The timing logic of the Gate Array
    // to align the cycles of the Z80A instructions allows for the avoidance of the
    // consequences of these discordant HSYNC ends FOR CERTAIN INSTRUCTIONS WHOSE FIRST
    // CYCLES OF THE GATE ARRAY ARE NOT ON THE LAST CYCLE T of the instruction of Z80A.
    // This is the case with NOP instruction (and by extension of its official supplier,
    // HALT instruction)."
    //
    // The chapter names NOP and HALT as "the case", not as the list, and the criterion it
    // states is about the GATE ARRAY's cycles, not about which opcode it is. The GATE
    // ARRAY only drives WAIT to align a BUS cycle -- an opcode fetch, a memory read or
    // write, an I/O access (§27.7.2's own reminder, and §4.4.2). So an instruction that
    // ENDS on a bus cycle has the Gate Array's cycles sitting on its last cycle T and the
    // late edge is still seen; one that ends in internal cycles runs its last cycle T
    // free of the motif, and the character boundary falls exactly there.
    //
    // The Z80A knows which it did: lastBusAccessEnd is where its last real bus cycle
    // finished, and the instruction is longer than that only when internal cycles follow.
    // SHAKER's DI tests exactly this distinction on a real 6128 and agrees -- DEC DE ends
    // with the two internal T-states of its 6-T M1 and takes the hit (#59), while
    // CP (IX+n) ends on a memory read (#C2) and SET n,(IX+n') on a memory write (#40),
    // and both are immune, as is NOP, whose only M-cycle is its fetch.
    // ...and the edge only catches the last cycle T if it sits early enough in the
    // microsecond: the idle T-states the instruction leaves before the boundary, against
    // the chip's own lateness (interruptMissMinIdleT, §14.4).
    const int idleRealEnd = z80Cycles + cpu->alignmentWaits;
    const int idleRounded = (idleRealEnd + 3) & ~3;
    const int idleT = (cpu->lastWasInterrupt || cycles != idleRounded) ? 0 : idleRounded - idleRealEnd;
    const bool immuneToLateEdge = cpu->lastBusAccessEnd >= z80Cycles
        || (crtc->behaviour && idleT < crtc->behaviour->interruptMissMinIdleT());
    if (raiseMicrosecond > 0 && raiseMicrosecond == cycles / 4 && !immuneToLateEdge
        && crtc->behaviour && crtc->behaviour->hsyncEndMissesInterruptSample()) {
        interruptHeldOver = cpu->pendingInterrupt;
        cpu->pendingInterrupt = -1;
        interruptsHeldOver += 1;
    } else if (interruptHeldOver != -1) {
        // The additional instruction has now run; the Z80A takes the interrupt at ITS end.
        if (cpu->pendingInterrupt == -1) cpu->pendingInterrupt = interruptHeldOver;
        interruptHeldOver = -1;
    }
    // What this instruction left idle at the end of its last microsecond, for the next
    // step's acknowledge (above). The Z80A's own last T-state is its T-states plus the
    // alignment waits; the CPC length is that rounded up to a microsecond, and only that
    // rounding is idle. Where the length is a microsecond MORE than the rounding (an I/O
    // cycle the GATE ARRAY stretches), the last T-state is at the end and nothing is idle.
    {
        const int realEnd = z80Cycles + cpu->alignmentWaits;
        const int rounded = (realEnd + 3) & ~3;
        lastInstructionSlackT = (cpu->lastWasInterrupt || cycles != rounded) ? 0 : rounded - realEnd;
    }
    machineCycles += cycles;
    timingInstructionActive = false;
    if (profiler) profiler->step(profilePc, profileSp, profileOpcode, cpu->pc & 0xffff, cpu->sp & 0xffff, cycles, cpu->lastWasInterrupt);
    if (m4->networkActive()) m4->netTick();
    // The GFX9000 runs its own raster; its /INT is a level on the CPC's /INT, held while a
    // flag it enables is set, so the Z80A is asked again after each acknowledge until the
    // program clears the flag (V9990 manual p.76, p.82).
    if (v9990->enabled) {
        v9990->advanceTo(machineCycles);
        if (v9990->intAsserted() && cpu->pendingInterrupt == -1 && interruptHeldOver == -1) cpu->requestInterrupt(0xff);
    }
    // The Ultraboost's own V9990 runs on the same clock; its /INT is a level too.
    if (ultraboost->enabled) {
        busHeldCycles = 0;
        ultraboost->advance(machineCycles);
        if (busHeldCycles) { cycles += (int)busHeldCycles; lastInstructionSlackT = 0; }
        if (ultraboost->intAsserted() && cpu->pendingInterrupt == -1 && interruptHeldOver == -1) cpu->requestInterrupt(0xff);
    }
    // The OPL4's IRQ (its timers) is a level on /INT too.
    if (opl4->enabled) {
        opl4->tick(machineCycles);
        if (opl4->intAsserted() && cpu->pendingInterrupt == -1 && interruptHeldOver == -1) cpu->requestInterrupt(0xff);
    }
    // The Albireo 1.1: its UART's INT to /INT (MCR OUT1) and to /NMI (OUT2), a level on
    // /INT and an edge on /NMI; the far end's DTR to the reset with S3 (albireo_serial.h).
    if (albireoSerial->enabled) {
        if (albireoSerial->takeReset()) { reset(); return cycles; }
        if (albireoSerial->takeNmi()) cpu->requestNmi();
        if (albireoSerial->cpuInt() && cpu->pendingInterrupt == -1 && interruptHeldOver == -1) cpu->requestInterrupt(0xff);
    }
    // The PlayCity's CTC: channel 1's ZC/TO is wired to /NMI, and channels 0-3 put
    // their own IM2 vector on the bus (vector base | channel << 1).
    if (playcity->enabled) {
        if (playcity->takeNmi()) {
            cpu->requestNmi();
            if (machineCycles >= traceIoFrom() && traceIoPort(0x0066)) std::fprintf(stderr, "IO NMI (PlayCity CTC 1) @%lld\n", machineCycles);
        }
        if (cpu->pendingInterrupt == -1 && interruptHeldOver == -1) {
            const int vector = playcity->takeInterruptVector();
            if (vector >= 0) cpu->requestInterrupt(vector);
        }
    }
    if (watchpointPending.has_value()) {
        std::any hit = watchpointPending;
        watchpointPending.reset();
        debuggerPaused = true;
        stepTarget = -1;
        if (onWatchpoint) onWatchpoint(hit);
    }
    return cycles;
}
bool GX4000::debuggerBreakpointHit() {
    // asked before every instruction: nothing to look up when there is nothing to stop at
    if (stepTarget < 0 && breakpointSkipOnce < 0 && (!breakpoints || breakpoints->empty())) return false;
    int pc = cpu->pc & 0xffff;
    bool stepTargetHit = stepTarget == pc;
    bool hasBreakpoint = breakpoints && breakpoints->count(pc);
    if (breakpointSkipOnce == pc) {
        breakpointSkipOnce = -1;
        return stepTargetHit;
    }
    if (!hasBreakpoint) return stepTargetHit;
    bool breakpoint = breakpointPredicate ? breakpointPredicate(pc) : true;
    return breakpoint || stepTargetHit;
}
int GX4000::runFrame() {
    if (debuggerPaused) return 0;
    if (ultraboost->enabled) ultraboost->tick();   // the card's core 0: long jobs, a slice a frame
    // One call is one MONITOR picture, on every machine: a rupture display restarts the
    // CRTC several times per picture (Alcon 2020's R4=9 sub-frames), and one CRTC frame
    // per call ran such a game at a third of its speed with a picture every third call.
    int targetFrame = classicMonitorFrame + 1;
    videoCaptureRegisters = crtc->registers;
    int elapsed = 0;
    while (classicMonitorFrame < targetFrame && elapsed < 200000) {
        if (debuggerBreakpointHit()) {
            debuggerPaused = true;
            stepTarget = -1;
            if (onBreakpoint) onBreakpoint();
            break;
        }
        elapsed += stepInstruction();
        if (debuggerPaused) break;
    }
    if (ide->enabled) ide->poll(machineCycles);   // the disc's write-back once idle
    for (Ch376* a : albireo) if (a->enabled) a->poll(machineCycles);
    return elapsed;
}
void GX4000::reset() {
    resetCount += 1;                    // the expansion connector's /RESET (expansion_bus.h)
    if (ultraboost) ultraboost->reset();
    breakpointSkipOnce = -1; watchpointPending.reset();
    amsdosOpen = AmsdosOpen{}; discInstantFiles = 0; discInstantSectors = 0; discInstantLast.clear();
    timingInstructionActive = false; hardwareCyclesAdvanced = 0; classicFrameOvershoot = 0;
    interruptHeldOver = -1; interruptsHeldOver = 0;
    classicMonitorCharacter = 0; classicMonitorLine = 0; classicMonitorFrame = 0;
    monitorRenderer->reset(); syncClassicMonitorTiming(); classicDisplayOriginY = 40;
    // A set stays plugged in across a reset; with none chosen the machine has the one it
    // came with, which is ACCC 15.1's centred pairing (monitor_model.h).
    // Taken at EVERY reset, not only the first: a reset follows each machine build, and a
    // CRTC 4 machine built after the default CRTC 1 one used to keep that one's plain CTM
    // (every SHAKER CRTC 4 run until 2026-09-26 was a character out because of it).
    monitorRenderer->model = monitorSet ? monitorSet : shippedMonitorModel();
    memory->reset(); asic->reset(); gateArray->reset(); rasterCapture.clear(); rasterFrame.clear(); previousRasterFrame.clear();
    spritePatternSnapshot.clear(); spritePatternRevision = -1; crtc->reset();
    videoFrameRegisters = crtc->registers; videoCaptureRegisters = crtc->registers;
    ay->plusStereo = plusHardware;
    keyboard->reset(); ay->reset(); ppi->reset(); fdc->reset(); dac->reset(); tape->reset(); m4->reset(); v9990->reset(); opl4->reset(); playcity->reset(); serial->reset(); speech->reset(); symbifaceMouse->reset(); sf2Rtc->reset(); sf3->reset(); ide->reset(); if (!albireoSerial->enabled || albireoSerial->s2) albireo[0]->reset(); albireo[1]->reset(); albireoSerial->reset(); hd20->reset(); multiface->reset(); dandanator->reset(dandanatorButtons); dandanatorButtons = 0; cpu->reset();
    cpu->sp = 0xbfff;
}
void GX4000::acknowledgeInterrupt() {
    // CPCSE_TRACE_INT=1 logs where every interrupt the Z80 ACCEPTS lands, in CRTC terms.
    // A game like Pinball Dreams syncs its rupture with EI/HALT/DI and writes a CRTC
    // register the instant the interrupt releases it (ACCC §27.3.1), so the interrupt's
    // line IS the write's line -- and a register trace alone cannot show that the CRTC
    // was innocent and the interrupt arrived somewhere else.
    {
        static long budget = -2, from = 0;
        if (budget == -2) {
            const char* want = std::getenv("CPCSE_TRACE_INT");
            budget = want ? (std::getenv("CPCSE_TRACE_INT_MAX")
                             ? std::atol(std::getenv("CPCSE_TRACE_INT_MAX")) : 200) : -1;
            const char* f = std::getenv("CPCSE_TRACE_INT_FROM");
            from = f ? std::atol(f) : 0;
        }
        if (budget > 0 && crtc && crtc->frame >= from) {
            std::fprintf(stderr, "f%-6d INT  C0=%2d C4=%3d C9=%d  R52=%2d  pc=%04X\n",
                         crtc->frame, crtc->horizontal, crtc->vertical, crtc->raster,
                         gateArray ? gateArray->interruptCounter : -1, cpu ? cpu->pc & 0xffff : -1);
            budget -= 1;
        }
    }
    lastAckWasAsicDma = false;
    if (plusHardware == false) {
        asic->clearGateArrayInterrupt();
        // stepInstruction has normally done this already, at the INTA's microsecond.
        if (!r52AcknowledgedThisStep) gateArray->acknowledgeInterrupt();
        return;
    }
    bool rasterOrGateArray = asic->rasterInterruptPending;
    lastAckWasAsicDma = !rasterOrGateArray;       // the vector came from a DMA channel (cpcInstructionCycles)
    asic->acknowledgeInterrupt();
    if (rasterOrGateArray && !r52AcknowledgedThisStep) gateArray->acknowledgeInterrupt();
}

} // namespace cpcse
