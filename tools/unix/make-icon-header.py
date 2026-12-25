#!/usr/bin/env python3
"""Make unix/xpovicon_argb.h, the program icon that the Unix preview windows give to the desktop.

Usage, from the top directory of the source tree:

    python3 tools/unix/make-icon-header.py

It reads the colour icons unix/icons/povray_16.png, povray_32.png, povray_48.png and
povray_64.png and writes them as one array in the layout of the _NET_WM_ICON window
property: for each size its width, its height, and then its pixels in rows from the top,
each as 0xAARRGGBB with the alpha not multiplied in. Run it again whenever one of those
icons changes, and commit the header with them. The header is not made during a build,
so that a build needs neither Python nor an image library for it.

Only the Python standard library is used. The icons must be 8-bit RGBA and not interlaced.
"""

import os
import struct
import sys
import zlib

SIZES = (16, 32, 48, 64)
SOURCE = 'unix/icons/povray_%d.png'
HEADER = 'unix/xpovicon_argb.h'


def read_png(path):
    """Width, height and the pixels of an 8-bit RGBA PNG as a list of (r, g, b, a)."""
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        sys.exit('%s is not a PNG file' % path)
    pos, idat, width, height = 8, b'', 0, 0
    while pos < len(data):
        length, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b'IHDR':
            width, height, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', body)
            if (depth, colour, interlace) != (8, 6, 0):
                sys.exit('%s: only 8-bit RGBA without interlacing is read here' % path)
        elif kind == b'IDAT':
            idat += body
    raw = zlib.decompress(idat)
    stride = width * 4
    rows, previous = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind, line = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride):
            left = line[i - 4] if i >= 4 else 0
            up = previous[i]
            upleft = previous[i - 4] if i >= 4 else 0
            if kind == 1:
                line[i] = (line[i] + left) & 255
            elif kind == 2:
                line[i] = (line[i] + up) & 255
            elif kind == 3:
                line[i] = (line[i] + (left + up) // 2) & 255
            elif kind == 4:
                p = left + up - upleft
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - upleft)
                line[i] = (line[i] + (left if pa <= pb and pa <= pc else up if pb <= pc else upleft)) & 255
            elif kind != 0:
                sys.exit('%s: unknown filter %d in row %d' % (path, kind, y))
        rows.append(line)
        previous = line
    pixels = []
    for line in rows:
        for x in range(width):
            pixels.append(tuple(line[x * 4:x * 4 + 4]))
    return width, height, pixels


def main():
    if not os.path.isfile(SOURCE % SIZES[0]):
        sys.exit('run this from the top directory of the source tree')
    values, said = [], []
    for size in SIZES:
        width, height, pixels = read_png(SOURCE % size)
        if (width, height) != (size, size):
            sys.exit('%s is %dx%d, not %dx%d' % (SOURCE % size, width, height, size, size))
        values += [width, height] + [(a << 24) | (r << 16) | (g << 8) | b for r, g, b, a in pixels]
        said.append('%dx%d' % (width, height))
    lines = [
        '// Made by tools/unix/make-icon-header.py from unix/icons/povray_16.png, povray_32.png,',
        '// povray_48.png and povray_64.png. Do not edit: change the icons and run that again.',
        '//',
        '// The program icon in the layout of the _NET_WM_ICON window property: for each size',
        '// (%s) its width, its height, and then its pixels in rows from the top,' % ', '.join(said),
        '// each 0xAARRGGBB with the alpha not multiplied in.',
        '',
        'static const unsigned int xpovicon_argb[] = {',
    ]
    for i in range(0, len(values), 8):
        lines.append('    ' + ' '.join('0x%08x,' % v for v in values[i:i + 8]))
    lines += ['};', '']
    with open(HEADER, 'w', newline='\n') as f:
        f.write('\n'.join(lines))
    print('%s: %d sizes, %d values' % (HEADER, len(SIZES), len(values)))


if __name__ == '__main__':
    main()
