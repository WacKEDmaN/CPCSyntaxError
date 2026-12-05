"""Makes the program's logo (the About window) from assets/logo.png (run it again when it changes).

  python tools/make_logo_png.py

Writes src/gui/logo_png.h: the logo, 1194 pixels wide, as PNG bytes; gui_shell.cpp decodes it
(png_decode.h). The logo has glows and gradients, so a PNG is far smaller than pixel runs (the
old logo.inc). Needs Pillow.
"""
import io
import os

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WIDTH = 1194


def main():
    image = Image.open(os.path.join(ROOT, 'assets', 'logo.png')).convert('RGBA')
    height = round(image.size[1] * WIDTH / image.size[0])
    out = io.BytesIO()
    image.resize((WIDTH, height), Image.LANCZOS).save(out, 'PNG', optimize=True)
    png = out.getvalue()
    lines = ['// CPCSyntaxError: the logo (the About window), %d x %d, as PNG bytes, made from' % (WIDTH, height),
             '// assets/logo.png by tools/make_logo_png.py. Do not edit it: run the tool again.',
             '#pragma once',
             '#include <cstddef>',
             '#include <cstdint>',
             'namespace cpcse {',
             'inline constexpr int LOGO_WIDTH = %d, LOGO_HEIGHT = %d;' % (WIDTH, height),
             'inline constexpr size_t LOGO_PNG_SIZE = %d;' % len(png),
             'inline const uint8_t LOGO_PNG[] = {']
    for i in range(0, len(png), 24):
        lines.append('    ' + ','.join('0x%02x' % b for b in png[i:i + 24]) + ',')
    lines += ['};', '}  // namespace cpcse', '']
    with open(os.path.join(ROOT, 'src', 'gui', 'logo_png.h'), 'w', newline='\n') as f:
        f.write('\n'.join(lines))
    print('logo_png.h: %d x %d, %d bytes' % (WIDTH, height, len(png)))


if __name__ == '__main__':
    main()
