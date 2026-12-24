"""Helpers the timeline GUI checks share: pixel positions and keyframe dicts."""
from .png import read_png_top


def fx(frame):
    return round(532 + frame * (1224 - 532 - 28) / 150)


def key(frame, value, interp=None):
    k = {'frame': frame, 'value': value}
    if interp:
        k['interp'] = interp
    return k


def key_plain(frame, value):
    return {'frame': frame, 'value': value}


def lane(i):
    return 700 + 40 * i


def differing(a, b, box):
    """Pixels inside `box` (x0, y0, x1, y1) whose RGB differs by more than 24 in sum."""
    x0, y0, x1, y1 = box
    _, ra = read_png_top(a, y1)
    _, rb = read_png_top(b, y1)
    n = 0
    for y in range(y0, y1):
        la, lb = ra[y], rb[y]
        for x in range(x0, x1):
            i = 3 * x
            if abs(la[i] - lb[i]) + abs(la[i + 1] - lb[i + 1]) + abs(la[i + 2] - lb[i + 2]) > 24:
                n += 1
    return n
