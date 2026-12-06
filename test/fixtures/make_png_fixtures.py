"""Make the small PNG fixtures for test_png_tile.c (components/map/png_tile.c).

Python standard library only (zlib). Each image is 256x256 and uses every row
filter (None/Sub/Up/Average/Paeth, chosen by y % 5) so the decoder's
unfiltering is checked too. The pixel formulas must match test_png_tile.c.

    python test/fixtures/make_png_fixtures.py
"""
import os
import struct
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
W = H = 256

PAL4 = [(242, 239, 233), (170, 211, 223), (255, 255, 255), (232, 146, 162)]
PAL16 = [(i * 17, i * 17, 255 - i * 17) for i in range(16)]


def chunk(kind, data):
    body = kind + data
    return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def filter_rows(rows, bpp):
    out = bytearray()
    prev = bytes(len(rows[0]))
    for y, row in enumerate(rows):
        ft = y % 5
        out.append(ft)
        for i, v in enumerate(row):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            pred = [0, a, b, (a + b) >> 1, paeth(a, b, c)][ft]
            out.append((v - pred) & 0xFF)
        prev = row
    return bytes(out)


def write_png(name, width, height, bit_depth, color_type, rows, bpp, palette=None):
    data = b"\x89PNG\r\n\x1a\n"
    data += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, bit_depth, color_type, 0, 0, 0))
    if palette:
        data += chunk(b"PLTE", bytes(v for rgb in palette for v in rgb))
    z = zlib.compress(filter_rows(rows, bpp), 9)
    half = len(z) // 2   # two IDAT chunks: the decoder must join them
    data += chunk(b"IDAT", z[:half]) + chunk(b"IDAT", z[half:])
    data += chunk(b"IEND", b"")
    with open(os.path.join(HERE, name), "wb") as f:
        f.write(data)
    print("%-16s %6d bytes" % (name, len(data)))


def main():
    # 8-bit palette: 64px squares of 4 map-like colours
    rows = [bytes(((x >> 6) + (y >> 6)) & 3 for x in range(W)) for y in range(H)]
    write_png("tile_pal8.png", W, H, 8, 3, rows, 1, PAL4)

    # 4-bit palette: two pixels per byte, high nibble first
    rows = []
    for y in range(H):
        idx = [(x + y) & 15 for x in range(W)]
        rows.append(bytes((idx[i] << 4) | idx[i + 1] for i in range(0, W, 2)))
    write_png("tile_pal4.png", W, H, 4, 3, rows, 1, PAL16)

    # RGB
    rows = [bytes(v for x in range(W) for v in (x, y, (x * 2 + y) & 255)) for y in range(H)]
    write_png("tile_rgb.png", W, H, 8, 2, rows, 3)

    # RGBA (alpha is ignored by the decoder)
    rows = [bytes(v for x in range(W) for v in (y, x, 77, 200)) for y in range(H)]
    write_png("tile_rgba.png", W, H, 8, 6, rows, 4)

    # wrong size -> ESP_ERR_INVALID_ARG
    rows = [bytes(16 * 3) for _ in range(16)]
    write_png("tile_small.png", 16, 16, 8, 2, rows, 3)


if __name__ == "__main__":
    main()
