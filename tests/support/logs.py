"""Picking lines and values out of the editor and CLI output."""
import os
import re


def last_prefix_or_none(lines, prefix):
    v = None
    for l in lines:
        if l.startswith(prefix): v = l
    return v


def last_prefix_or_empty(lines, prefix):
    got = [l for l in lines if l.startswith(prefix)]
    return got[-1] if got else ''


def last_match(pattern, out):
    found = re.findall(pattern, out, re.M)
    return found[-1] if found else None


def after(lines, want, start):
    """Index of the first `want` in `lines` at or after `start`, or -1."""
    for i in range(start, len(lines)):
        if lines[i] == want:
            return i
    return -1


def shown_last(lines, field):
    """What the multi inspector last reported for `field`."""
    v = None
    for l in lines:
        if l.startswith('inspector: ' + field + ' '): v = l[len('inspector: ' + field + ' '):]
    return v


def selections(lines):
    """The 'selection:' lines, in order, as (count, primary, [all])."""
    out = []
    for l in lines:
        m = re.match(r'selection: (\d+)(?: primary=(.*?))? all=(.*)$', l)
        if m: out.append((int(m.group(1)), m.group(2), [n for n in m.group(3).split(';') if n]))
    return out


def near_colour(p, c, tol=40):
    return all(abs(p[i] - c[i]) <= tol for i in range(3))


def near_vec(a, b, eps=1e-3):
    return a is not None and b is not None and len(a) == len(b) and all(abs(x - y) <= eps for x, y in zip(a, b))


def tagged(lines, prefix):
    return [l for l in lines if l.startswith(prefix)]


def controls(lines):
    return {l.split(' ')[1] for l in lines if l.startswith('control ')}


def previews(discs):
    return [l for l in discs if l.startswith('disc: licence preview ')]


def read_text(path):
    try:
        with open(path, 'rb') as f:
            return f.read().decode('utf-8')
    except OSError:
        return None


def read_if_exists(path):
    return open(path, encoding='utf-8').read() if os.path.exists(path) else None
