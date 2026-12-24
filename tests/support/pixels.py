"""Reading pixels out of screenshots."""
from .png import read_png_rgb


def region(shot, x0, y0, x1, y1):
    w, h, bpp, rows = shot
    return [tuple(rows[y][x * bpp:x * bpp + 3]) for y in range(y0, y1) for x in range(x0, x1)]


def px(img, x, y):
    w, h, rows = img
    return tuple(rows[y][x * 3:x * 3 + 3])


def towards(pa, pb, c):
    """How well the change from `pb` to `pa` points at colour `c`: an
    overlay drawn at alpha t moves each pixel by t * (c - pb), so the cosine
    between the change and (c - pb) is near 1 for that overlay's colour."""
    d = [pa[i] - pb[i] for i in range(3)]
    e = [c[i] - pb[i] for i in range(3)]
    nd = sum(v * v for v in d) ** 0.5
    ne = sum(v * v for v in e) ** 0.5
    if nd < 24 or ne == 0: return 0
    return sum(d[i] * e[i] for i in range(3)) / (nd * ne)


def brightness(path, box):
    """Mean of R+G+B over the box (x0, y0, x1, y1) of a screenshot."""
    _, _, rows = read_png_rgb(path)
    x0, y0, x1, y1 = box
    s = n = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            s += sum(rows[y][3 * x:3 * x + 3])
            n += 1
    return s / max(n, 1)
