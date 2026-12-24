"""Editor script flag lists the GUI checks build (--click, --dblclick, --text ...)."""


def W(n):
    return ['--wait', str(n)]


def click(name):
    return ['--click', '@' + name, '--wait', '3']


def typed(name, text):
    return ['--dblclick', '@' + name] + W(3) + ['--key', 'ctrl+a', '--text', text, '--key', 'enter'] + W(3)


def typed_field(field, text):
    return click(field) + ['--text', text, '--wait', '3']


def inview(name):
    """Scrolls the inspector until the control is inside it (not for popup items, "a/b")."""
    return [] if '/' in name else ['--scroll-to', '@' + name]


def click_inview(name):
    return inview(name) + ['--click', '@' + name, '--wait', '3']


def typed_inview(name, text):
    """Double-click a number field, replace its text, Enter."""
    return inview(name) + ['--dblclick', '@' + name, '--wait', '3', '--key', 'ctrl+a', '--text', text, '--key', 'enter', '--wait',
                           '3']


def click_scrolled(name):
    return (['--scroll-to', '@' + name] + W(3) if '/' not in name else []) + ['--click', '@' + name] + W(4)


def typed_scrolled(name, text):
    return ['--scroll-to', '@' + name] + W(3) + ['--dblclick', '@' + name] + W(3) + ['--key', 'ctrl+a', '--text', text,
                                                                                     '--key', 'enter'] + W(3)
