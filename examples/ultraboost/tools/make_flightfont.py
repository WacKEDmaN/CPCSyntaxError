"""COAST FLYER's own letters: 5 x 7 dots, 6 apart, thin and square as on a cockpit's panel; characters 32 to 95.
-> asm/flight_font.inc (the bytes for FONT_WRITE) and tools/gen/flight_font.png (to look at)

A glyph here: 7 rows, the 5 dots of each as a number (16 the left one). Four signs are the game's own:
[ an aircraft, \\ up, ] down, ^ a degree.
"""
import os

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
G = {
    " ": "00 00 00 00 00 00 00", "!": "04 04 04 04 04 00 04", '"': "0A 0A 0A 00 00 00 00", "#": "0A 0A 1F 0A 1F 0A 0A",
    "$": "04 0F 14 0E 05 1E 04", "%": "19 19 02 04 08 13 13", "&": "0C 12 14 08 15 12 0D", "'": "04 04 08 00 00 00 00",
    "(": "02 04 08 08 08 04 02", ")": "08 04 02 02 02 04 08", "*": "00 04 15 0E 15 04 00", "+": "00 04 04 1F 04 04 00",
    ",": "00 00 00 00 0C 04 08", "-": "00 00 00 1F 00 00 00", ".": "00 00 00 00 00 0C 0C", "/": "01 01 02 04 08 10 10",
    "0": "1F 11 11 11 11 11 1F", "1": "04 0C 04 04 04 04 0E", "2": "1F 01 01 1F 10 10 1F", "3": "1F 01 01 0F 01 01 1F",
    "4": "11 11 11 1F 01 01 01", "5": "1F 10 10 1F 01 01 1F", "6": "1F 10 10 1F 11 11 1F", "7": "1F 01 01 02 04 04 04",
    "8": "1F 11 11 1F 11 11 1F", "9": "1F 11 11 1F 01 01 1F", ":": "00 0C 0C 00 0C 0C 00", ";": "00 0C 0C 00 0C 04 08",
    "<": "02 04 08 10 08 04 02", "=": "00 00 1F 00 1F 00 00", ">": "08 04 02 01 02 04 08", "?": "0E 11 01 02 04 00 04",
    "@": "0E 11 17 15 17 10 0E", "A": "0E 11 11 1F 11 11 11", "B": "1E 11 11 1E 11 11 1E", "C": "0E 11 10 10 10 11 0E",
    "D": "1E 11 11 11 11 11 1E", "E": "1F 10 10 1E 10 10 1F", "F": "1F 10 10 1E 10 10 10", "G": "0E 11 10 17 11 11 0F",
    "H": "11 11 11 1F 11 11 11", "I": "0E 04 04 04 04 04 0E", "J": "07 02 02 02 02 12 0C", "K": "11 12 14 18 14 12 11",
    "L": "10 10 10 10 10 10 1F", "M": "11 1B 15 15 11 11 11", "N": "11 19 19 15 13 13 11", "O": "0E 11 11 11 11 11 0E",
    "P": "1E 11 11 1E 10 10 10", "Q": "0E 11 11 11 15 12 0D", "R": "1E 11 11 1E 14 12 11", "S": "0F 10 10 0E 01 01 1E",
    "T": "1F 04 04 04 04 04 04", "U": "11 11 11 11 11 11 0E", "V": "11 11 11 11 0A 0A 04", "W": "11 11 11 15 15 1B 11",
    "X": "11 11 0A 04 0A 11 11", "Y": "11 11 0A 04 04 04 04", "Z": "1F 01 02 04 08 10 1F", "[": "04 04 1F 1F 04 0E 00",
    "\\": "04 0E 15 04 04 04 04", "]": "04 04 04 04 15 0E 04", "^": "0C 12 12 0C 00 00 00", "_": "00 00 00 00 00 00 1F",
}


def main():
    from PIL import Image
    L = ["; made by tools/make_flightfont.py: characters 32 to 95, 8 bytes each"]
    im = Image.new("RGB", (16 * 6 + 4, 4 * 10 + 4), (30, 34, 24))
    for i in range(64):
        c = chr(32 + i)
        rows = [int(q, 16) for q in G[c].split()]
        assert len(rows) == 7 and max(rows) < 32, c
        L.append(" db " + ",".join(str(r << 3) for r in rows) + ",0")
        for y, r in enumerate(rows):
            for x in range(5):
                if r >> (4 - x) & 1:
                    im.putpixel((2 + i % 16 * 6 + x, 2 + i // 16 * 10 + y), (240, 230, 120))
    open(HERE + "/asm/flight_font.inc", "w").write("\n".join(L) + "\n")
    im.resize((im.width * 8, im.height * 8), 0).save(HERE + "/tools/gen/flight_font.png")


if __name__ == "__main__":
    main()
