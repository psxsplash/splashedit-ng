# Export tests/ui/ui.scene, read its UI table back the way psxsplash's
# uisystem.cpp does, resolve each element with UISystem::resolveLayout and
# check where it lands on a 320x240 screen. Also checks the font sheets in the
# .vram file and that bad UI input fails the export.
import json, os, struct, subprocess
from support import TESTS as here
from support.splashpack import cstr, field


def resolve(e, resw=320, resh=240):  # UISystem::resolveLayout
    ax, ay = (e['amin'][0] * resw) >> 8, (e['amin'][1] * resh) >> 8
    x, y, w, h = ax + e['x'], ay + e['y'], e['w'], e['h']
    if e['amax'][0] != e['amin'][0]: w = ((e['amax'][0] * resw) >> 8) - ax + e['w']
    if e['amax'][1] != e['amin'][1]: h = ((e['amax'][1] * resh) >> 8) - ay + e['h']
    if x < 0: w += x; x = 0
    if y < 0: h += y; y = 0
    w, h = max(w, 1), max(h, 1)
    return x, y, min(w, resw - x), min(h, resh - y)


def read_fonts(d):
    nf = field(d, 'uiFontCount')
    p = field(d, 'uiTableOffset')
    out = []
    for i in range(nf):
        gw, gh, vx, vy, th, off, size = struct.unpack_from('<BBHHHII', d, p + 112 * i)
        out.append(dict(gw=gw, gh=gh, vx=vx, vy=vy, th=th, size=size))
    return out


def test_ui(cli, tmp_path, check):
    tmp = str(tmp_path)

    def export(scene, out):
        return subprocess.run([cli, 'export', scene, '-o', out], capture_output=True, text=True)
    scene = os.path.join(here, 'ui', 'ui.scene')
    out = os.path.join(tmp, 'ui.splashpack')
    r = export(scene, out)
    check('export', r.returncode == 0, r.stderr)
    d = open(out, 'rb').read()
    ncanvas, nfont = struct.unpack_from('<HB', d, 92)
    table = field(d, 'uiTableOffset')
    check('header counts', (ncanvas, nfont) == (1, 2), (ncanvas, nfont))
    fonts = []
    p = table
    for i in range(nfont):
        gw, gh, vx, vy, th, off, size = struct.unpack_from('<BBHHHII', d, p)
        fonts.append(dict(gw=gw, gh=gh, vx=vx, vy=vy, th=th, size=size, adv=d[p + 16:p + 112]))
        p += 112
    elements = {}
    for ci in range(ncanvas):
        dofs, nlen, sort, count, flags, nofs = struct.unpack_from('<IBBBBI', d, p + ci * 12)
        check('canvas name', cstr(d, nofs) == 'hud', cstr(d, nofs))
        for ei in range(count):
            q = dofs + ei * 48
            typ, eflags, enl, _, enof, x, y, w, h = struct.unpack_from('<BBBBIhhhh', d, q)
            amin, amax = list(d[q + 16:q + 18]), list(d[q + 18:q + 20])
            td = d[q + 24:q + 40]
            text = cstr(d, struct.unpack_from('<I', d, q + 40)[0])
            # Flags: bit 0 visible, bits 1-3 the blend (psxsplash src/ui/uiblend.hh).
            elements[cstr(d, enof)] = dict(type=typ, x=x, y=y, w=w, h=h, amin=amin, amax=amax, td=td, text=text,
                                           color=tuple(d[q + 20:q + 23]), visible=eflags & 1, blend=(eflags >> 1) & 7)
    check('elements visible and opaque', all(e['visible'] == 1 and e['blend'] == 0 for e in elements.values()),
          {k: (e['visible'], e['blend']) for k, e in elements.items()})
    expect = {'bar': (0, 220, 320, 20), 'corner': (312, 0, 8, 8), 'crate': (248, 80, 64, 64),
              'title': (8, 8, 300, 20), 'hp': (8, 80, 120, 10)}
    for name, rect in expect.items():
        got = resolve(elements[name]) if name in elements else None
        check('rect ' + name, got == rect, got)
    line = elements.get('diag')
    check('line endpoints past 255', line and struct.unpack_from('<hhhh', line['td']) == (8, 100, 311, 200),
          line and struct.unpack_from('<hhhh', line['td']))
    for name, idx in (('title', 1), ('body', 2), ('sys', 0)):
        check('font index ' + name, elements[name]['td'][0] == idx, elements[name]['td'][0])
    check('text', elements['title']['text'] == 'SplashEdit NG: UI', elements['title']['text'])
    check('progress', tuple(elements['hp']['td'][:4]) == (76, 26, 26, 60), tuple(elements['hp']['td'][:4]))
    # Font sheets: inside the x=960 column, one texture page each, not
    # overlapping each other, psxsplash's screen effect dither masks (rows 456-463)
    # or the system font (960, 464, 48 rows). A greyLevels font's 16-entry palette
    # follows its sheet and takes the row below it.
    def font_sheets(tag, pack, fonts, grey):
        spans = [(f['vy'], f['vy'] + f['th'] + (1 if g else 0)) for f, g in zip(fonts, grey)]
        check(tag + 'fonts in column 960', all(f['vx'] == 960 for f in fonts))
        check(tag + 'fonts inside a page', all(f['vy'] // 256 == (f['vy'] + f['th'] - 1) // 256 for f in fonts), spans)
        check(tag + 'fonts clear of each other, the dither masks and the system font',
              all(b <= 456 for a, b in spans) and all(s[1] <= t[0] or t[1] <= s[0] for i, s in enumerate(spans)
                                                       for t in spans[i + 1:]), spans)
        v = open(pack[:-len('splashpack')] + 'vram', 'rb').read()
        na, nc, nf = struct.unpack_from('<HHB', v, 2)
        q = 8
        for i in range(na):
            w, h = struct.unpack_from('<HH', v, q + 4)
            q = (q + 8 + w * h * 2 + 3) & ~3
        for i in range(nc):
            n = struct.unpack_from('<H', v, q + 4)[0]
            q = (q + 8 + n * 2 + 3) & ~3
        check(tag + 'vram font count', nf == len(fonts), nf)
        for i in range(nf):
            gw, gh, vx, vy, th, size = struct.unpack_from('<BBHHHI', v, q)
            px = v[q + 12:q + 12 + size]
            check(tag + 'vram font %d matches descriptor' % i, (gw, gh, vx, vy, th, size) ==
                  (fonts[i]['gw'], fonts[i]['gh'], fonts[i]['vx'], fonts[i]['vy'], fonts[i]['th'], fonts[i]['size']))
            # psxsplash writes the font CLUT over the first 8 texels of row 0
            # (psxsplash#56), part of the space. A grey font's palette (0
            # transparent, 1 white, then greys) goes below the sheet instead, and
            # so does that of a font with cells under 8 texels.
            check(tag + 'vram font %d row 0 blank' % i, size == 128 * th + (32 if grey[i] or gw < 8 else 0) and not any(px[:128]))
            check(tag + 'vram font %d has ink' % i, any(px[:128 * th]))
            if grey[i]:
                pal = struct.unpack_from('<16H', px, 128 * th)
                check(tag + 'vram font %d grey palette' % i, pal[:3] == (0, 0x7FFF, 29 * 0x421) and pal[15] == 2 * 0x421, pal)
                check(tag + 'vram font %d grey ink' % i, len({b & 15 for b in px[:128 * th]} | {b >> 4 for b in px[:128 * th]}) > 2)
            q = (q + 12 + size + 3) & ~3
    font_sheets('', out, fonts, [False, False])
    # Bad input fails the export instead of loading wrong.
    base = json.load(open(scene))
    def bad(name, edit):
        s = json.loads(json.dumps(base))
        edit(s)
        for f in s['fonts']:
            f['source'] = os.path.join(here, 'ui', f['source'])
        for e in s['canvases'][0]['elements']:
            if 'texture' in e: e['texture'] = os.path.join(here, 'ui', e['texture'])
        path = os.path.join(tmp, 'bad.scene')
        json.dump(s, open(path, 'w'))
        r = export(path, os.path.join(tmp, 'bad.splashpack'))
        check('rejects ' + name, r.returncode != 0, r.stdout + r.stderr)
        return r
    s = json.loads(json.dumps(base))
    s['canvases'][0]['elements'].append({'type': 'sprite', 'name': 'future'})
    for f in s['fonts']: f['source'] = os.path.join(here, 'ui', f['source'])
    for e in s['canvases'][0]['elements']:
        if 'texture' in e: e['texture'] = os.path.join(here, 'ui', e['texture'])
    json.dump(s, open(os.path.join(tmp, 'future.scene'), 'w'))
    r = export(os.path.join(tmp, 'future.scene'), os.path.join(tmp, 'future.splashpack'))
    fd = open(os.path.join(tmp, 'future.splashpack'), 'rb').read() if r.returncode == 0 else b''
    check('unknown element type skipped', r.returncode == 0 and 'future' in r.stderr + r.stdout
          and fd[field(fd, 'uiTableOffset') + 2 * 112 + 6] == 8, r.stdout + r.stderr)
    # Blend: codes 1-4 in bits 1-3 of every element's flags but system-font text,
    # which is always 0 there, whatever the scene says.
    s = json.loads(json.dumps(base))
    modes = {'bar': 'subtract', 'hp': 'addQuarter', 'diag': 'add', 'corner': 'half', 'crate': 'half', 'title': 'add', 'sys': 'half'}
    for e in s['canvases'][0]['elements']:
        if e['name'] in modes: e['blend'] = modes[e['name']]
        if e['name'] == 'diag': e['visible'] = False
    for f in s['fonts']: f['source'] = os.path.join(here, 'ui', f['source'])
    for e in s['canvases'][0]['elements']:
        if 'texture' in e: e['texture'] = os.path.join(here, 'ui', e['texture'])
    json.dump(s, open(os.path.join(tmp, 'blend.scene'), 'w'))
    r = export(os.path.join(tmp, 'blend.scene'), os.path.join(tmp, 'blend.splashpack'))
    check('blend export', r.returncode == 0, r.stderr)
    bd = open(os.path.join(tmp, 'blend.splashpack'), 'rb').read() if r.returncode == 0 else b''
    bflags = {}
    if bd:
        bt = field(bd, 'uiTableOffset') + field(bd, 'uiFontCount') * 112
        bdofs, _, _, bcount = struct.unpack_from('<IBBB', bd, bt)
        for ei in range(bcount):
            bq = bdofs + ei * 48
            bflags[cstr(bd, struct.unpack_from('<I', bd, bq + 4)[0])] = bd[bq + 1]
    want = {'bar': 0x07, 'hp': 0x09, 'diag': 0x04, 'corner': 0x03, 'crate': 0x03, 'title': 0x05, 'body': 0x01, 'sys': 0x01}
    check('blend flags', all(bflags.get(k) == v for k, v in want.items()), bflags)
    bad('unknown blend', lambda s: s['canvases'][0]['elements'][0].update(blend='multiply'))
    # The body font with greyLevels: its record carries the palette, the title's does not.
    s = json.loads(json.dumps(base))
    s['fonts'][1]['greyLevels'] = True
    for f in s['fonts']: f['source'] = os.path.join(here, 'ui', f['source'])
    for e in s['canvases'][0]['elements']:
        if 'texture' in e: e['texture'] = os.path.join(here, 'ui', e['texture'])
    json.dump(s, open(os.path.join(tmp, 'grey.scene'), 'w'))
    gout = os.path.join(tmp, 'grey.splashpack')
    r = export(os.path.join(tmp, 'grey.scene'), gout)
    check('grey export', r.returncode == 0, r.stdout + r.stderr)
    if r.returncode == 0:
        font_sheets('grey: ', gout, read_fonts(open(gout, 'rb').read()), [False, True])
    bad('unknown font', lambda s: s['canvases'][0]['elements'][2].update(font='nope'))
    bad('four fonts', lambda s: s['fonts'].extend([dict(s['fonts'][1], name='c'), dict(s['fonts'][1], name='d')]))
    bad('duplicate font name', lambda s: s['fonts'].append(dict(s['fonts'][1])))
    bad('25 canvases', lambda s: s['canvases'].extend([dict(name='c%d' % i, elements=[]) for i in range(24)]))
