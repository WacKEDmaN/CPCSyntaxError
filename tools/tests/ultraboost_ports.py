"""Headless tests of the Ultraboost card preview (no window opens).

Each test types a BASIC program, runs it, dumps RAM and checks bytes the program POKEd.
The program gets the card ROM folder of the repository (roms/ultraboost).
Usage: python -I tools/tests/ultraboost_ports.py [cpcse.exe] [out folder]
       (defaults: build/cpcse.exe, ultraboost_test_out in the current folder)
"""
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
EXE = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "cpcse.exe" if os.name == "nt" else "cpcse"))
ROMS = os.path.join(ROOT, "roms", "ultraboost")   # (given to the program: it looks beside itself)
if not os.path.exists(os.path.join(ROMS, "05_ultraboost.rom")):
    raise SystemExit("no card ROM in " + ROMS)
OUT = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "ultraboost_test_out")
os.makedirs(OUT, exist_ok=True)


def bmp_pixels(path):
    """(width, height, [(r, g, b), ...]) of a 24- or 32-bit BMP, or None when there is no file."""
    if not os.path.exists(path):
        return None
    b = open(path, "rb").read()
    off, w, h, bpp = struct.unpack_from("<I", b, 10)[0], *struct.unpack_from("<iiHH", b, 18)[:2], struct.unpack_from("<H", b, 28)[0]
    step = bpp // 8
    row = (w * step + 3) & ~3
    px = []
    for y in range(abs(h)):
        base = off + y * row
        for x in range(w):
            blue, green, red = b[base + x * step:base + x * step + 3]
            px.append((red, green, blue))
    return w, abs(h), px


def run(name, program, frames, extra=()):
    typed = "\\n".join(program) + "\\nRUN\\n"
    shot = os.path.join(OUT, name + ".bmp")
    ram = os.path.join(OUT, name + ".ram")
    cmd = [EXE, "--shot", shot, "--model", "cpc6128", "--frames", str(frames),
           "--dumpram", ram, "--type", typed] + list(extra) + (["--ultraboost-roms", ROMS] if "--ultraboost" in extra else [])
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=300,
                       cwd=ROOT)
    if r.returncode != 0:
        print(r.stdout, r.stderr)
        raise SystemExit("%s: cpcse exit %d" % (name, r.returncode))
    return open(ram, "rb").read()


failures = 0


def check(label, got, want):
    global failures
    ok = got == want
    failures += 0 if ok else 1
    print("  %-34s %-6s got %s want %s" % (label, "ok" if ok else "FAIL", got, want))


# ---- 1: test/ID ports, ROM manager, pseudo ROM read back as a real upper ROM
# Machine code at &8000: KL ROM SELECT 12, LDIR 8 bytes &C000 -> &9020, KL ROM DESELECT.
MC = [0x0E, 0x0C, 0xCD, 0x0F, 0xB9, 0xC5, 0x21, 0x00, 0xC0, 0x11, 0x20, 0x90,
      0x01, 0x08, 0x00, 0xED, 0xB0, 0xC1, 0xCD, 0x18, 0xB9, 0xC9]
prog = [
    "10 MEMORY &7FFF",
    "20 OUT &FF5E,170:POKE &9000,INP(&FF5E):POKE &9001,INP(&FF5F)",
    "30 POKE &9002,INP(&FF57):POKE &9003,INP(&FF56)",
    "40 OUT &FF50,12:OUT &FF54,1:POKE &9004,INP(&FF55):POKE &9005,INP(&FF56)",
    "50 OUT &FF51,0:OUT &FF52,0:FOR I=0 TO 7:OUT &FF53,I*3+1:NEXT",
    "60 OUT &FF51,0:OUT &FF52,0:FOR I=0 TO 7:POKE &9010+I,INP(&FF53):NEXT",
    "70 FOR I=0 TO %d:READ B:POKE &8000+I,B:NEXT:CALL &8000" % (len(MC) - 1),
    "80 POKE &9030,INP(&FF55):PRINT \"DONE\"",
    "90 DATA " + ",".join(str(b) for b in MC),
]
print("test 1: ports, ROM manager, pseudo ROM as an upper ROM")
ram = run("t1_ports_rom", prog, 1500, ["--ultraboost-roms", os.path.join(OUT, "no_roms")])
check("&FF5E echo (170)", ram[0x9000], 170)
check("&FF5F card ID (&55)", ram[0x9001], 0x55)
check("&FF57 slots (2)", ram[0x9002], 2)
check("&FF56 free before MAP (2)", ram[0x9003], 2)
check("&FF55 after MAP (mapped)", ram[0x9004], 1)
check("&FF56 free after MAP (1)", ram[0x9005], 1)
check("&FF53 read back", list(ram[0x9010:0x9018]), [i * 3 + 1 for i in range(8)])
check("ROM 12 at &C000 via KL ROM SELECT", list(ram[0x9020:0x9028]), [i * 3 + 1 for i in range(8)])

# ---- 2: the same program with the card OFF: nothing answers
print("test 2: card not fitted")
ram = run("t2_no_card", prog, 1500)
check("&FF5F reads &FF", ram[0x9001], 0xFF)
check("ROM 12 is BASIC (no card ROM)", ram[0x9020] != 1, True)

# ---- 3: the built-in Ultraboost ROM (firmware/roms/06_ultraboost.rom) and its RSXs
print("test 3: Ultraboost ROM RSXs")
prog3 = [
    "10 MEMORY &3FFF:FOR I=0 TO 15:POKE &4000+I,I*7+3:NEXT",
    "20 |ROMLOAD,12,&4000",
    "30 FOR I=0 TO %d:READ B:POKE &8000+I,B:NEXT:CALL &8000" % (len(MC) - 1),
    "40 |UB:|ROMS",
    "50 |ROMLOAD,5,&4000:|ROMLOAD,13,&3000:|ROMLOAD,13",
    "60 |ROMOFF,12:|ROMS:OUT &FF50,12:POKE &9030,INP(&FF55)",
    "90 DATA " + ",".join(str(b) for b in MC),
]
ram = run("t3_rom_rsx", prog3, 2500, ["--ultraboost"])
check("ROM 12 loaded by |ROMLOAD", list(ram[0x9020:0x9028]), [i * 7 + 3 for i in range(8)])
check("ROM 12 unmapped by |ROMOFF", ram[0x9030] & 1, 0)

# ---- 4: coprocessor maths (ports &FF40 CMD, &FF41 DATA, &FF42 RESULT, &FF43 STATUS)
# Subroutine 1000 sends the word W as two operand bytes; 1100 reads N result bytes to A.
print("test 4: coprocessor maths")
prog4 = [
    "10 MEMORY &7FFF:A=&9000",
    "20 OUT &FF40,&10:W=1234:GOSUB 1000:W=5678:GOSUB 1000:N=4:GOSUB 1100",     # MUL16
    "30 OUT &FF40,&12:W=1000:GOSUB 1000:W=7:GOSUB 1000:N=4:GOSUB 1100",        # DIV16
    "40 OUT &FF40,&20:OUT &FF41,64:N=2:GOSUB 1100",                            # SIN 90 deg
    "50 OUT &FF40,&21:OUT &FF41,0:N=2:GOSUB 1100",                             # COS 0
    "60 OUT &FF40,&23:W=&8000:GOSUB 1000:W=2:GOSUB 1000:W=0:GOSUB 1000:W=4:GOSUB 1000:N=4:GOSUB 1100",  # 2.5*4.0
    "70 OUT &FF40,&13:W=&4240:GOSUB 1000:W=15:GOSUB 1000:N=2:GOSUB 1100",      # SQRT32 1000000
    "80 OUT &FF40,1:N=2:GOSUB 1100",                                            # VERSION
    "90 POKE A,INP(&FF43):A=A+1",                                               # STATUS: READY
    "100 OUT &FF40,&12:W=5:GOSUB 1000:W=0:GOSUB 1000:N=4:GOSUB 1100:POKE A,INP(&FF43):A=A+1",  # DIV0
    "110 OUT &FF40,&38:N=64:GOSUB 1100:POKE A,INP(&FF43):A=A+1",               # MAT_IDENTITY
    "120 PRINT \"DONE\":END",
    "1000 OUT &FF41,W AND 255:OUT &FF41,(W\\256) AND 255:RETURN",
    "1100 FOR I=1 TO N:POKE A,INP(&FF42):A=A+1:NEXT:RETURN",
]
ram = run("t4_copro_math", prog4, 1500, ["--ultraboost"])
r = list(ram[0x9000:0x9000 + 4 + 4 + 2 + 2 + 4 + 2 + 2 + 1 + 4 + 1 + 64 + 1])
check("MUL16 1234*5678", r[0:4], list((1234 * 5678).to_bytes(4, "little")))
check("DIV16 1000/7 = 142 r 6", r[4:8], [142, 0, 6, 0])
check("SIN 64 = 255", r[8:10], [255, 0])
check("COS 0 = 255", r[10:12], [255, 0])
check("FP_MUL 2.5*4.0 = 10.0", r[12:16], list((10 << 16).to_bytes(4, "little")))
check("SQRT32 1000000 = 1000", r[16:18], [0xE8, 0x03])
check("VERSION 2.14", r[18:20], [2, 14])
check("STATUS READY", r[20], 0x02)
check("DIV16 by 0: zeros", r[21:25], [0, 0, 0, 0])
check("STATUS READY+DIV0", r[25], 0x0A)
ident = []
for row in range(4):
    for col in range(4):
        ident += list(((1 << 16) if row == col else 0).to_bytes(4, "little"))
check("MAT_IDENTITY (64 bytes)", r[26:90], ident)
check("STATUS READY after 64 bytes", r[90], 0x02)

# ---- 5: coprocessor drawing into the V9990 (B1, 256x212, 8 bits a dot, BD8 colours)
print("test 5: coprocessor drawing on the card's own V9990 (see t5_copro_gfx_hdmi.bmp)")
prog5 = [
    "10 OUT &FF67,0:RESTORE 900:FOR I=1 TO 6:READ R,V:OUT &FF64,R:OUT &FF63,V:NEXT",
    "20 OUT &FF40,3:W=0:GOSUB 1000:GOSUB 1000:W=256:GOSUB 1000:W=212:GOSUB 1000",   # viewport
    "30 OUT &FF40,&52:W=3:GOSUB 1000",                                               # CLS blue
    "40 OUT &FF40,&40:RESTORE 910:FOR I=1 TO 7:READ W:GOSUB 1000:NEXT",              # TRI_FLAT green
    "50 OUT &FF40,&58:RESTORE 920:FOR I=1 TO 4:READ W:GOSUB 1000:NEXT",              # CIRCLE_FILL red
    "60 OUT &FF40,&53:RESTORE 930:FOR I=1 TO 5:READ W:GOSUB 1000:NEXT",              # LINE white
    "65 OUT &FF40,&15:OUT &FF41,0:OUT &FF41,0",                                      # SCREEN 0: HDMI shows the V9990
    "70 PRINT \"DONE\":END",
    "900 DATA 6,&82,7,0,8,&82,13,&40,15,0,16,0",
    "910 DATA 20,190,128,20,236,190,&E0",
    "920 DATA 128,120,40,&1C",
    "930 DATA 0,0,255,211,&FF",
    "1000 OUT &FF41,W AND 255:OUT &FF41,(W\\256) AND 255:RETURN",
]
hdmi5, gfx5 = os.path.join(OUT, "t5_copro_gfx_hdmi.bmp"), os.path.join(OUT, "t5_copro_gfx_gfx9000.bmp")
for stale in (hdmi5, gfx5):
    if os.path.exists(stale):
        os.replace(stale, stale + ".old")       # (a shot from an earlier run must not count)
r5 = run("t5_copro_gfx", prog5, 1500, ["--ultraboost", "--hdmi-shot", hdmi5])
# The card and the GFX9000 are separate devices: the card's HDMI shows the drawing on its own
# V9990 (the red disc, the green triangle). No GFX9000 is fitted (--v9990-shot would fit one).
pic = bmp_pixels(hdmi5)
red = sum(1 for r, g, b in pic[2] if r > 150 and g < 80 and b < 80) if pic else 0
green = sum(1 for r, g, b in pic[2] if g > 150 and r < 80 and b < 80) if pic else 0
check("card HDMI: red disc drawn", red > 1000, True)
check("card HDMI: green triangle drawn", green > 1000, True)
# The same program with a GFX9000 and no card: nothing answers the coprocessor (&FF40), so
# nothing is drawn on the GFX9000. The card's drawing is on the card's own V9990 only.
run("t5_gfx9000_only", prog5, 1500, ["--v9990-shot", gfx5])
gpic = bmp_pixels(gfx5)
gred = sum(1 for r, g, b in gpic[2] if r > 150 and g < 80 and b < 80) if gpic else -1
check("GFX9000, no card: no coprocessor drawing", gred, 0)

# ---- 6: the CPC canvas: draw into card ROM 13, then LDIR it onto the screen
print("test 6: CPC canvas (see out/t6_canvas.bmp)")
COPY = [0x0E, 0x0D, 0xCD, 0x0F, 0xB9, 0xC5, 0x21, 0x00, 0xC0, 0x11, 0x00, 0xC0,
        0x01, 0x00, 0x40, 0xED, 0xB0, 0xC1, 0xCD, 0x18, 0xB9, 0xC9]
prog6 = [
    "10 MEMORY &7FFF:FOR I=0 TO %d:READ B:POKE &8000+I,B:NEXT" % (len(COPY) - 1),
    "20 OUT &FF40,&0E:OUT &FF41,13:OUT &FF41,40",                                    # CANVAS ROM 13
    "30 OUT &FF40,&0C:OUT &FF41,1:RESTORE 910:FOR I=1 TO 4:READ W:GOSUB 1000:NEXT:OUT &FF41,3",  # RECT_FILL m1 ink 3
    "40 OUT &FF40,&0B:OUT &FF41,1:RESTORE 920:FOR I=1 TO 4:READ W:GOSUB 1000:NEXT:OUT &FF41,1",  # LINE m1 ink 1
    "50 MODE 1:CALL &8000",
    "60 GOTO 60",
    "900 DATA " + ",".join(str(b) for b in COPY),
    "910 DATA 40,40,100,60",
    "920 DATA 0,0,319,199",
    "1000 OUT &FF41,W AND 255:OUT &FF41,(W\\256) AND 255:RETURN",
]
ram = run("t6_canvas", prog6, 1500, ["--ultraboost"])
# mode 1, ink 3 = both bits set: the byte at row 40 (char row 5, raster 0), x 40 (column 10)
check("canvas byte in screen RAM", ram[0xC000 + 5 * 80 + 10], 0xFF)

# ---- 7: the same through the Ultraboost ROM's RSXs
print("test 7: coprocessor RSXs (see t7_rsx.bmp and t7_rsx_hdmi.bmp)")
prog7 = [
    "10 MEMORY &7FFF",
    "20 |GFX:|GCLS,3:|GTRI,20,190,128,20,236,190,&E0:|GDISC,128,120,40,&1C:|GLINE,0,0,255,211,&FF",
    "30 |GBOX,10,10,30,20,&1F:|GRECT,200,10,40,30,&FF:|GCIRCLE,220,160,20,&FC:|GPLOT,5,5,&FF",
    "40 R%=0:|CSIN,64,@R%:POKE &9000,R% AND 255:POKE &9001,(R%\\256) AND 255",
    "50 S%=0:|CSIN,192,@S%:POKE &9002,PEEK(@S%):POKE &9003,PEEK(@S%+1)",
    "60 MODE 1:|CANVAS,13:|CCLS:|CBOX,40,40,100,60,3:|CLINE,0,0,319,199,1:|CPLOT,300,10,2:|CSHOW",
    "70 GOTO 70",
]
ram = run("t7_rsx", prog7, 2500, ["--ultraboost", "--hdmi-shot", os.path.join(OUT, "t7_rsx_hdmi.bmp")])
check("|CSIN,64 = 255", list(ram[0x9000:0x9002]), [255, 0])
check("|CSIN,192 = -255", list(ram[0x9002:0x9004]), [0x01, 0xFF])
check("|CBOX on screen (byte at 40,40)", ram[0xC000 + 5 * 80 + 10], 0xFF)
check("|CPLOT 300,10 ink 2 on screen", ram[0xC000 + 4251] & 0x88, 0x08)   # mode 1: ink bit 1 -> byte bit 3

# ---- 8: |COPRO and |UB print
print("test 8: |COPRO (see out/t8_copro.bmp)")
run("t8_copro", ["10 MODE 1:|COPRO:|UB"], 600, ["--ultraboost"])

# ---- 9: maths RSX results in BASIC's own number formats, checked against BASIC itself
# P stores a variable's bytes at &9000+8*slot: PEEK(@v+i). Slots: see the checks.
print("test 9: maths results in CPC number formats (see out/t9_formats.bmp)")
prog9 = [
    "10 MEMORY &7FFF:DEFINT Z",
    "20 A!=0:|CDIV,7,2,@A!:B!=3.5:Z=0:GOSUB 900:Z=1:GOSUB 910",
    "30 C%=0:|CDIV,7,2,@C%:D%=7/2:Z=2:GOSUB 920:Z=3:GOSUB 930",
    "40 E%=-1:|CMUL,300,300,@E%:Z=4:GOSUB 940",
    "50 F!=0:|CMUL,300,300,@F!:G!=90000:Z=5:GOSUB 950:Z=6:GOSUB 960",
    "60 H!=0:|CMUL,-300,300,@H!:Y!=-90000:Z=7:GOSUB 970:Z=8:GOSUB 980",
    "70 J!=0:|CSIN,192,@J!:K!=-255:Z=9:GOSUB 990:Z=10:GOSUB 1000",
    "80 L%=0:|CATN,1,1,@L%:M%=0:|CSQR,10000,@M%:Z=11:GOSUB 1010:Z=12:GOSUB 1020",
    "90 N!=5:|CDIV,1,0,@N!:Z=13:GOSUB 1030",
    "100 DIM P%(3):P%(0)=260:|CSIN,64,@P%(1):Q$=\"x\":|CSIN,64,@Q$:Z=14:GOSUB 1040",
    "110 R!=0:|CDIV,-7,2,@R!:S!=-3.5:T%=0:|CDIV,-7,2,@T%:U%=-7/2:Z=15:GOSUB 1050:Z=16:GOSUB 1060:Z=17:GOSUB 1070:Z=18:GOSUB 1080",
    "120 V!=0:|CSQR,2,@V!:POKE &9100,-(ABS(V!-SQR(2))<0.0001)",
    "130 W=0:X=0:FOR I=1 TO 300:A%=INT(RND*65535)-32767:B%=INT(RND*65535)-32767",
    "140 R!=0:|CMUL,A%,B%,@R!:IF R!<>A%*B% THEN W=W+1",
    "150 IF B%<>0 THEN R!=0:|CDIV,A%,B%,@R!:IF ABS(R!-A%/B%)>1/65536+ABS(A%/B%)*1E-9 THEN X=X+1",
    "160 NEXT:POKE &9101,W:POKE &9102,X:POKE &9103,170:PRINT \"DONE\":END",
    "900 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@A!+I):NEXT:RETURN",
    "910 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@B!+I):NEXT:RETURN",
    "920 FOR I=0 TO 1:POKE &9000+8*Z+I,PEEK(@C%+I):NEXT:RETURN",
    "930 FOR I=0 TO 1:POKE &9000+8*Z+I,PEEK(@D%+I):NEXT:RETURN",
    "940 FOR I=0 TO 1:POKE &9000+8*Z+I,PEEK(@E%+I):NEXT:RETURN",
    "950 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@F!+I):NEXT:RETURN",
    "960 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@G!+I):NEXT:RETURN",
    "970 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@H!+I):NEXT:RETURN",
    "980 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@Y!+I):NEXT:RETURN",
    "990 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@J!+I):NEXT:RETURN",
    "1000 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@K!+I):NEXT:RETURN",
    "1010 FOR I=0 TO 1:POKE &9000+8*Z+I,PEEK(@L%+I):NEXT:RETURN",
    "1020 FOR I=0 TO 1:POKE &9000+8*Z+I,PEEK(@M%+I):NEXT:RETURN",
    "1030 POKE &9000+8*Z,N!:RETURN",
    "1040 POKE &9000+8*Z,P%(1):POKE &9001+8*Z,LEN(Q$):POKE &9002+8*Z,P%(2):RETURN",
    "1050 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@R!+I):NEXT:RETURN",
    "1060 FOR I=0 TO 4:POKE &9000+8*Z+I,PEEK(@S!+I):NEXT:RETURN",
    "1070 FOR I=0 TO 1:POKE &9000+8*Z+I,PEEK(@T%+I):NEXT:RETURN",
    "1080 FOR I=0 TO 1:POKE &9000+8*Z+I,PEEK(@U%+I):NEXT:RETURN",
]
ram = run("t9_formats", prog9, 9000, ["--ultraboost"])
slot = lambda z, n: list(ram[0x9000 + 8 * z:0x9000 + 8 * z + n])
check("|CDIV,7,2 real = BASIC 3.5", slot(0, 5), slot(1, 5))
check("|CDIV,7,2 int = BASIC 7/2 (4)", slot(2, 2), slot(3, 2))
check("|CDIV,7,2 int is 4", slot(2, 2), [4, 0])
check("|CMUL 300*300 int: Overflow, kept", slot(4, 2), [0xFF, 0xFF])
check("|CMUL 300*300 real = BASIC 90000", slot(5, 5), slot(6, 5))
check("|CMUL -300*300 real = BASIC", slot(7, 5), slot(8, 5))
check("|CSIN,192 real = BASIC -255", slot(9, 5), slot(10, 5))
check("|CATN,1,1 int = 32", slot(11, 2), [32, 0])
check("|CSQR,10000 int = 100", slot(12, 2), [100, 0])
check("|CDIV,1,0: not stored (5)", slot(13, 1), [5])
check("array element / string refused", slot(14, 3), [0, 1, 0])
check("|CDIV,-7,2 real = BASIC -3.5", slot(15, 5), slot(16, 5))
check("|CDIV,-7,2 int = BASIC -7/2", slot(17, 2), slot(18, 2))
check("|CSQR,2 real within 1E-4 of SQR(2)", ram[0x9100], 1)
check("test 9 ran to the end", ram[0x9103], 170)
check("300 random |CMUL into real = a*b", ram[0x9101], 0)
check("300 random |CDIV within 1/65536", ram[0x9102], 0)

# ---- 10: machine code through the ports: RAW clamps (no wrap), REAL is BASIC's format
print("test 10: raw clamp + OVF, real through the ports")
prog10 = [
    "10 MEMORY &7FFF:A=&9000:Z!=900000000",
    "20 OUT &FF40,&23:GOSUB 2000:N=4:GOSUB 1100:POKE A,INP(&FF43):A=A+1",          # FP_MUL raw
    "30 OUT &FF40,&0F:OUT &FF41,2:OUT &FF40,&23:GOSUB 2000:N=5:GOSUB 1100",        # FP_MUL real
    "40 OUT &FF40,&0F:OUT &FF41,0:FOR I=0 TO 4:POKE &9020+I,PEEK(@Z!+I):NEXT:POKE &9030,170:END",
    "1000 OUT &FF41,W AND 255:OUT &FF41,(W\\256) AND 255:RETURN",
    "1100 FOR I=1 TO N:POKE A,INP(&FF42):A=A+1:NEXT:RETURN",
    "2000 W=0:GOSUB 1000:W=30000:GOSUB 1000:W=0:GOSUB 1000:W=30000:GOSUB 1000:RETURN",   # 30000.0 * 30000.0
]
ram = run("t10_raw", prog10, 1200, ["--ultraboost"])
check("raw FP_MUL 30000*30000 clamps", list(ram[0x9000:0x9004]), [0xFF, 0xFF, 0xFF, 0x7F])
check("raw: STATUS READY+OVF", ram[0x9004], 0x06)
check("real FP_MUL = BASIC 900000000", list(ram[0x9005:0x900A]), list(ram[0x9020:0x9025]))
check("test 10 ran to the end", ram[0x9030], 170)

# ---- 11: the card's V9990 on its HDMI shows the colours a GFX9000 shows. The same program writes
# B1 dots straight into VRAM through &FF60-&FF6F: red &1C, green &E0, blue &03, white &FF (pure
# colours: exact on the card's 8-bit DVI dot too). Its HDMI starts on the V9990 (no |SCREEN).
print("test 11: the card's V9990 colours = a GFX9000's (see t11_hdmi.bmp, t11_gfx9000.bmp)")
prog11 = [
    "10 OUT &FF67,0:RESTORE 900:FOR I=1 TO 6:READ R,V:OUT &FF64,R:OUT &FF63,V:NEXT",
    "20 FOR R=0 TO 2:OUT &FF64,R:OUT &FF63,0:NEXT",
    "30 RESTORE 910:FOR S=1 TO 4:READ C:FOR N=1 TO 2048:OUT &FF60,C:NEXT:NEXT",
    "40 PRINT \"DONE\":END",
    "900 DATA 6,&82,7,0,8,&82,13,&40,15,0,16,0",
    "910 DATA &1C,&E0,&03,&FF",
]


def main_colours(path):
    pic = bmp_pixels(path)
    if not pic:
        return None
    counts = {}
    for c in pic[2]:
        counts[c] = counts.get(c, 0) + 1
    return {c for c, n in counts.items() if n > 2000 and c != (0, 0, 0)}


hdmi11, gfx11 = os.path.join(OUT, "t11_hdmi.bmp"), os.path.join(OUT, "t11_gfx9000.bmp")
for stale in (hdmi11, gfx11):
    if os.path.exists(stale):
        os.replace(stale, stale + ".old")
run("t11_card", prog11, 2500, ["--ultraboost", "--hdmi-shot", hdmi11])
run("t11_gfx_only", prog11, 2500, ["--v9990-shot", gfx11])
card, gfx = main_colours(hdmi11), main_colours(gfx11)
check("GFX9000: red, green, blue and white stripes", gfx, {(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)})
check("the card's HDMI: the same colours as the GFX9000", card, gfx)

print("FAILURES: %d" % failures)
sys.exit(1 if failures else 0)
