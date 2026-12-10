"""Disc image and engine stand-in files the CLI checks build or read."""
import struct


def engine(path, marker):
    body = b'PS-X EXE' + bytes(2040) + b'code' * 300 + marker + b'\0' + bytes(100)
    open(path, 'wb').write(body)
    return body


def edc(data):
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ (0xD8018001 if c & 1 else 0)
    return c


def iso_files(path):
    """name -> bytes for every file on a raw Mode 2 Form 1 disc image (test_exportflip.py's reader)."""
    raw = open(path, 'rb').read()
    sec = [raw[i * 2352 + 24:i * 2352 + 24 + 2048] for i in range(len(raw) // 2352)]

    def read(lba, size):
        return b''.join(sec[lba:lba + (size + 2047) // 2048])[:size]

    def walk(lba, size, prefix):
        data, i, out = read(lba, size), 0, {}
        while i < len(data):
            n = data[i]
            if n == 0:
                i = (i // 2048 + 1) * 2048
                continue
            ext, sz = struct.unpack_from('<I', data, i + 2)[0], struct.unpack_from('<I', data, i + 10)[0]
            name = data[i + 33:i + 33 + data[i + 32]]
            if name not in (b'\0', b'\1'):
                full = prefix + name.decode()
                if data[i + 25] & 2:
                    out.update(walk(ext, sz, full + '/'))
                else:
                    out[full] = read(ext, sz)
            i += n
        return out

    root = sec[16][156:156 + 34]
    return walk(struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0], '')
