"""make_jumptable.py - lists the Ultraboost ROM's entry points for assembly programs.

Reads the names and jumps in ultraboost_rom.asm, checks them against the built ROM (names, their order,
every slot a JP), and takes each command's syntax from firmware/help/help.txt and the coprocessor's
commands from firmware/src/copro.h. Writes:
  cpc/JUMPTABLE.md        to read
  cpc/asm/ub_jump.inc     to include (J_NAME equ &xxxx, and ub_find / ub_call)

  python -I tools/make_jumptable.py       (make_disk.py's folder; run it after building the ROM)
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
CPC = os.path.dirname(HERE)
ROOT = os.path.dirname(CPC)
TABLE = 0xC006


def read(*p):
    return open(os.path.join(ROOT, *p), encoding="utf-8").read()


def rom_entries():
    rom = open(os.path.join(ROOT, "firmware", "roms", "05_ultraboost.rom"), "rb").read()
    p = (rom[4] | rom[5] << 8) - 0xC000
    names, cur = [], ""
    while rom[p]:
        cur += chr(rom[p] & 0x7F)
        if rom[p] & 0x80:
            names.append(cur)
            cur = ""
        p += 1
    for i, n in enumerate(names):
        if rom[TABLE - 0xC000 + 3 * i] != 0xC3:
            raise SystemExit("the ROM's slot for %s is not a JP" % n)
    return names


def help_syntax():
    out, name = {}, None
    for line in read("firmware", "help", "help.txt").split("\n"):
        if line.startswith("@"):
            name = line[1:].strip()
        elif name and line.startswith("|") and name not in out:
            out[name] = line.strip()
    return out


def main():
    names = rom_entries()
    src = read("cpc", "ultraboost_rom.asm")
    want = re.findall(r'^\s+str "([^"]+)"', src, re.M)
    if names != want[:len(names)]:
        raise SystemExit("the ROM and its source differ: build the ROM first")
    syn = help_syntax()
    cmds = re.findall(r"^#define CMD_(\w+)\s+(0x[0-9A-Fa-f]+)[ \t]*(?://[ \t]*(.*))?$", read("firmware", "src", "copro.h"), re.M)

    inc = [";; ub_jump.inc - the Ultraboost ROM's entry points (made by tools/make_jumptable.py: don't edit)",
           ";;",
           ";; call ub_find once (carry: the ROM is there). Then, for each command:",
           ";;     ld ix,params    ; a word each, the LAST parameter first (as BASIC leaves them)",
           ";;     ld a,count",
           ";;     ld hl,J_GLINE",
           ";;     call ub_call",
           ";; AF BC DE HL IX IY are changed. Not from an interrupt.", ""]
    inc += ["J_%-12s equ &%04X" % (re.sub(r"\W", "_", n), TABLE + 3 * i) for i, n in enumerate(names)]
    inc += ["", ";; ub_find: the ROM's number (it can be moved) -> carry: found",
            "ub_find:ld hl,ub_name", "        call &BCD4              ; KL FIND COMMAND -> carry, HL = its address, C = the ROM", "        ret nc",
            "        ld a,c", "        ld (ub_rom),a", "        ret",
            ";; ub_call: HL = a J_ address, A = how many parameters, IX -> them",
            "ub_call:push af", "        ld a,(ub_rom)", "        ld c,a", "        pop af",
            "        jp &001B                ; KL FAR PCHL: HL in ROM C (the Kernel gives it its IY)",
            "ub_name:db \"U\",\"B\"+&80", "ub_rom: db 5", ""]
    open(os.path.join(CPC, "asm", "ub_jump.inc"), "w", encoding="ascii", newline="\n").write("\n".join(inc))

    md = ["# Calling the Ultraboost from assembly", "",
          "Made by `tools/make_jumptable.py` from the ROM: run it again after changing the ROM, don't edit this.", "",
          "There are two ways in. The **jump table** runs the same routines as the RSX commands. The",
          "**coprocessor's ports** skip the ROM and the firmware: faster, for games.", "",
          "## The jump table", "",
          "Each entry is a `JP` in the card's upper ROM, 3 bytes apart from &C006, in the order of the ROM's names. The",
          "ROM is number 5 unless its file was renamed, so look it up once. `asm/ub_jump.inc` has every address and two",
          "routines that do the work:", "", "```",
          "        call ub_find            ; once: carry = the ROM is there",
          "        jr nc,no_card",
          "        ld ix,line              ; the parameters, a word each, the LAST one first",
          "        ld a,5                  ; how many",
          "        ld hl,J_GLINE           ; |GLINE,x1,y1,x2,y2,colour",
          "        call ub_call",
          "        ...",
          "line:   dw &E0, 200, 250, 0, 0  ; colour, y2, x2, y1, x1",
          "        include \"ub_jump.inc\"", "```", "",
          "- A string or an `@variable` is the address of what BASIC would pass: a string's descriptor (length, then its",
          "  address), an integer variable's 2 bytes, a real's 5.",
          "- Where a command gives a result (`@r`, `@v%`), the ROM checks it is a simple BASIC variable by the two bytes in",
          "  front of it. Give yours the same: `db \"R\"+&80,1` then `res_i: dw 0` for an integer, `db \"R\"+&80,4` then",
          "  `res_r: ds 5` for a real; pass `res_i` or `res_r`. The coprocessor's ports give results without any of that.",
          "- AF, BC, DE, HL, IX and IY are changed. The parameters must be below &C000. Don't call from an interrupt.",
          "- The addresses can move when a new version of the ROM adds commands: assemble again with its `ub_jump.inc`, or",
          "  look names up with KL FIND COMMAND (&BCD4), which always works (`rsx` in `asm/ub.inc`).", "",
          "| Address | Name | As an RSX |", "| --- | --- | --- |"]
    for i, n in enumerate(names):
        md.append("| &%04X | `J_%s` | `%s` |" % (TABLE + 3 * i, re.sub(r"\W", "_", n), syn.get(n, "|" + n).replace("|", "\\|")))
    md += ["", "## The coprocessor's ports", "",
           "`OUT &FF40` the command, its operands to `&FF41` (little endian), results from `&FF42`; `&FF43` is the status: b0",
           "busy, b1 ready, b2 overflow, b3 divided by 0, b6 results waiting, b7 queue full. `asm/ub.inc` has `cmd`, `op`,",
           "`op16`, `idle` and `res8`. Operands as `firmware/src/copro.h` gives them (a number in brackets: that many bytes).", "",
           "| Command | Name | Operands -> results |", "| --- | --- | --- |"]
    for n, v, c in sorted(cmds, key=lambda t: int(t[1], 16)):
        md.append("| &%02X | %s | %s |" % (int(v, 16), n, (c or "").strip().replace("|", "\\|")))
    open(os.path.join(CPC, "JUMPTABLE.md"), "w", encoding="utf-8", newline="\n").write("\n".join(md) + "\n")
    print("%d jumps (&%04X-&%04X), %d without help text: %s; %d coprocessor commands" % (
        len(names), TABLE, TABLE + 3 * len(names) - 1, sum(n not in syn for n in names), [n for n in names if n not in syn], len(cmds)))


if __name__ == "__main__":
    main()
