"""Reading a .splashpack the way the scripts did: fixed offsets, little endian.

FIELDS is the header layout from docs/splashpack-format.md (only the fields
the checks read). field(d, 'name') is struct.unpack_from at that offset.
"""
import struct

FIELDS = {
    'version': (2, '<H'),
    'luaFileCount': (4, '<H'),
    'gameObjectCount': (6, '<H'),
    'textureAtlasCount': (8, '<H'),
    'clutCount': (10, '<H'),
    'colliderCount': (12, '<H'),
    'interactableCount': (14, '<H'),
    'bvhNodeCount': (32, '<H'),
    'bvhTriangleRefCount': (34, '<H'),
    'triggerBoxCount': (38, '<H'),
    'navRegionCount': (44, '<H'),
    'navPortalCount': (46, '<H'),
    'fogMaskClut4': (58, '<H'),
    'nameTableOffset': (60, '<I'),
    'fogMaskClut8': (66, '<H'),
    'cutsceneCount': (84, '<H'),
    'cutsceneTableOffset': (88, '<I'),
    'uiCanvasCount': (92, '<H'),
    'uiFontCount': (94, '<B'),
    'uiTableOffset': (96, '<I'),
    'animationCount': (104, '<H'),
    'animationTableOffset': (108, '<I'),
    'skinnedMeshCount': (112, '<H'),
    'agentCount': (114, '<H'),
    'skinTableOffset': (116, '<I'),
    'memcardTableOffset': (120, '<I'),
    'spriteTableOffset': (128, '<I'),
    'spriteSheetCount': (132, '<H'),
    'lightTableOffset': (144, '<I'),
}


def field(d, name):
    off, fmt = FIELDS[name]
    return struct.unpack_from(fmt, d, off)[0]


def cstr(d, off):
    """The NUL-terminated string at off ('' for offset 0, the writer's 'none')."""
    return d[off:d.index(b'\0', off)].decode() if off else ''


def read_vram(v):
    """The .vram file uploaded into a 1024x512 word array, as scenemanager does."""
    mem = [[0] * 1024 for _ in range(512)]
    atlases, cluts = struct.unpack_from('<HH', v, 2)
    pos = 8
    for _ in range(atlases):
        x, y, w, h = struct.unpack_from('<4H', v, pos)
        pos += 8
        words = struct.unpack_from('<%dH' % (w * h), v, pos)
        for r in range(h):
            mem[y + r][x:x + w] = words[r * w:(r + 1) * w]
        pos += (w * h * 2 + 3) & ~3
    for _ in range(cluts):
        cx, cy, n, _z = struct.unpack_from('<4H', v, pos)
        pos += 8
        mem[cy][cx * 16:cx * 16 + n] = struct.unpack_from('<%dH' % n, v, pos)
        pos += (n * 2 + 3) & ~3
    return mem
