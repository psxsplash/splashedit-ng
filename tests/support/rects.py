"""Rectangles of controls, as the editor reports them."""


def inside_panel(rects, name):
    r, p = rects.get(name), rects.get('obj.panel')
    return r is not None and p is not None and p[0] <= r[0] and r[2] <= p[2] and p[1] <= r[1] and r[3] <= p[3]


def inside_window(r, size):
    return r[0] >= 0 and r[1] >= 0 and r[2] <= size[0] and r[3] <= size[1]


def centre_xy(r, button=None):
    s = '%d,%d' % ((r[0] + r[2]) // 2, (r[1] + r[3]) // 2)
    return s if button is None else s + ',%d' % button


def centre_pair(r):
    return ((r[0] + r[2]) // 2, (r[1] + r[3]) // 2)
