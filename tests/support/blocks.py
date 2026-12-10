"""Script flags the blocks editor checks share."""


def chip(c):
    return ['--click', '@blocks.category.' + c, '--wait', '5']


def drop(name, rect, x, y):
    """Drag control `name` (drawn at `rect`) so its top left lands on x, y."""
    return ['--drag', '@%s,0,0,%d,%d' % (name, x - rect[0], y - rect[1]), '--wait', '5']
