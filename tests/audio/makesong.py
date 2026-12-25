# Writes tune.xm, the song of testDiscSongs and test_discsonglist.py: two channels, one pattern of 16
# rows, one 64-sample looped triangle wave. usage: python3 makesong.py tune.xm
import struct
import sys

wave = [(i * 4 if i < 32 else (63 - i) * 4) - 64 for i in range(64)]
pcm = bytes((b - a) & 0xff for a, b in zip([0] + wave, wave))
rows = b''.join(bytes([0x83, 49 + r, 1]) + (bytes([0x83, 37, 1]) if r % 8 == 0 else b'\x80') if r % 2 == 0
                else b'\x80\x80' for r in range(16))
xm = b'Extended Module: ' + b'tune'.ljust(20, b'\0') + b'\x1a' + b'makesong.py'.ljust(20, b'\0')
xm += struct.pack('<HIHHHHHHHH', 0x0104, 276, 1, 0, 2, 1, 1, 1, 6, 125) + bytes(256)
xm += struct.pack('<IBHH', 9, 0, 16, len(rows)) + rows
xm += struct.pack('<I22sBH', 263, b'triangle', 0, 1) + struct.pack('<I', 40) + bytes(96 + 48 + 48 + 14 + 2 + 22)
xm += struct.pack('<IIIBbBBbB22s', len(pcm), 0, len(pcm), 64, 0, 1, 128, 0, 0, b'triangle') + pcm
open(sys.argv[1], 'wb').write(xm)
