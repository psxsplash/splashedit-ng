"""8-bit RGB and RGBA PNG reading and writing without third-party modules."""
import struct
import zlib

MAGIC = b'\x89PNG\r\n\x1a\n'


def _chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)


def _encode(w, h, ctype, raw, level=-1):
    """A PNG from its scanlines `raw` (a filter byte 0 before each row)."""
    return (MAGIC + _chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, ctype, 0, 0, 0)) +
            _chunk(b'IDAT', zlib.compress(raw, level)) + _chunk(b'IEND', b''))


def png_bytes(rows):
    """An 8-bit RGBA PNG from rows (top row first) of (r, g, b, a) tuples."""
    h, w = len(rows), len(rows[0])
    raw = b''.join(b'\0' + bytes(c for px in row for c in px) for row in rows)
    return _encode(w, h, 6, raw)


def write_png(path, rows):
    open(path, 'wb').write(png_bytes(rows))
    return path


def write_png_rgba(path, w, h, rgba):
    """An 8-bit RGBA PNG from `rgba`, w * h * 4 bytes, top row first."""
    raw = b''.join(b'\0' + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))
    with open(path, 'wb') as f:
        f.write(_encode(w, h, 6, raw))


def write_png_px(path, w, h, px):
    """8-bit RGBA PNG; px(x, y) -> (r, g, b, a), y = 0 the top row."""
    raw = b''.join(b'\0' + bytes(c for x in range(w) for c in px(x, y)) for y in range(h))
    open(path, 'wb').write(_encode(w, h, 6, raw))


def write_png_rgb_px(path, w, h, px):
    """An 8-bit RGB PNG; px(x, y) -> (r, g, b) 0..255, y = 0 at the top."""
    raw = b''.join(b'\x00' + bytes(c for x in range(w) for c in px(x, y)) for y in range(h))
    open(path, 'wb').write(_encode(w, h, 2, raw, 6))


def _parse(path):
    """(width, height, bit depth, colour type, concatenated IDAT) of a PNG file."""
    data = open(path, 'rb').read()
    pos, idat, w = 8, b'', 0
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, ctype = struct.unpack('>IIBB', body[:10])
        elif kind == b'IDAT':
            idat += body
        pos += 12 + n
    return w, h, depth, ctype, idat


def _lines(idat, w, h, bpp):
    """The unfiltered scanlines (bytearrays) of the IDAT data."""
    raw, stride, lines, prev = zlib.decompress(idat), w * bpp, [], bytearray(w * bpp)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b, c = prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        lines.append(line)
        prev = line
    return lines


def read_png(path):
    """(width, height, rows of (r, g, b, a)) of an 8-bit RGBA PNG, row 0 = top."""
    w, h, depth, ctype, idat = _parse(path)
    assert depth == 8 and ctype == 6, 'fixture PNGs are 8-bit RGBA'
    return w, h, [[tuple(line[x * 4:x * 4 + 4]) for x in range(w)] for line in _lines(idat, w, h, 4)]


def read_png_rgb(path):
    """(width, height, rows of RGB bytes) of an 8-bit RGBA or RGB PNG."""
    w, h, depth, ctype, idat = _parse(path)
    bpp = 4 if ctype == 6 else 3
    return w, h, [bytes(line[i] for i in range(w * bpp) if i % bpp < 3) for line in _lines(idat, w, h, bpp)]


def read_png_planes(path):
    """8-bit RGB or RGBA PNG: width, height, bytes per pixel, rows."""
    w, h, depth, ctype, idat = _parse(path)
    assert depth == 8 and ctype in (2, 6), (depth, ctype)
    bpp = 3 if ctype == 2 else 4
    return w, h, bpp, [bytes(line) for line in _lines(idat, w, h, bpp)]


def read_png_rows(path):
    """RGB rows of an 8-bit RGB or RGBA PNG: a (r, g, b) tuple per pixel."""
    w, h, depth, ctype, idat = _parse(path)
    bpp = 4 if ctype == 6 else 3
    return [[tuple(line[x * bpp:x * bpp + 3]) for x in range(w)] for line in _lines(idat, w, h, bpp)]


def read_png_flat(path):
    """(width, rows of bytes, bytes per pixel) of an 8-bit RGB or RGBA PNG."""
    w, h, depth, ctype, idat = _parse(path)
    bpp = {2: 3, 6: 4}[ctype]
    return w, _lines(idat, w, h, bpp), bpp


def read_png_rgba(path):
    """(width, height, RGBA bytes) of an 8-bit RGBA PNG."""
    w, h, depth, ctype, idat = _parse(path)
    assert depth == 8 and ctype == 6, path
    return w, h, b''.join(bytes(line) for line in _lines(idat, w, h, 4))


def read_png_top(path, rows=None):
    """RGB rows of an 8-bit RGB/RGBA PNG (no interlace), the first `rows` only."""
    data = open(path, 'rb').read()
    assert data[:8] == MAGIC
    interlace = data[28]
    w, h, depth, ctype, idat = _parse(path)
    assert depth == 8 and ctype in (2, 6) and not interlace, (depth, ctype, interlace)
    bpp = 3 if ctype == 2 else 4
    out = []
    for line in _lines(idat, w, min(h, rows or h), bpp):
        out.append(bytes(line) if bpp == 3 else bytes(b for i, b in enumerate(line) if i % 4 != 3))
    return w, out
