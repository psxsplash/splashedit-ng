# Room visibility and Lua event tracks (TrackType 25 and 26). The courtyard
# with two Rooms (Room West is room 0, Room East room 1) and named timeline
# events, exported and read back the way psxsplash's splashpack.cpp reads it:
# no target name, no index byte, each key's room/visible/force or id/arg
# written as Step, and the event names as a generated Lua file loaded before
# the scene script. The values differ per field, so a swapped field shows.
import json, os, struct, subprocess
from support.splashpack import field


def node(name, pos, comp):
    return {'name': name, 'active': True,
            'transform': {'position': pos, 'rotation': [0.0, 0.0, 0.0, 1.0], 'scale': [1.0, 1.0, 1.0]},
            'components': [comp], 'children': []}


def tracks(d, animation):
    n = field(d, 'animationCount' if animation else 'cutsceneCount')
    table = field(d, 'animationTableOffset' if animation else 'cutsceneTableOffset')
    out = []
    for i in range(n):
        doff, = struct.unpack_from('<I', d, table + i * 12)
        ntr, = struct.unpack_from('<B', d, doff + 2)
        troff, = struct.unpack_from('<I', d, doff + 4)
        for t in range(ntr):
            typ, nk, tnl, idx, tnoff, kfoff = struct.unpack_from('<BBBBII', d, troff + t * 12)
            keys = [struct.unpack_from('<Hhhh', d, kfoff + k * 8) for k in range(nk)]
            out.append(dict(type=typ, index=idx, namelen=tnl, nameoff=tnoff,
                            keys=[(k[0] & 0x1FFF, k[0] >> 13, k[1:]) for k in keys]))
    return out


def headerSize(version):
    """psxsplash splashpackversion.hh splashpackHeaderSize (the export writes the lowest version a scene needs)."""
    for v, size in ((33, 176), (32, 172), (30, 168), (29, 164), (28, 160), (25, 156), (24, 148), (22, 144), (21, 128)):
        if version >= v:
            return size
    return 120


def luaFiles(d):
    """The Lua files' texts in load order: {u32 offset, u32 length} each, right after the header."""
    at = headerSize(field(d, 'version'))
    out = []
    for i in range(field(d, 'luaFileCount')):
        off, n = struct.unpack_from('<II', d, at + i * 8)
        out.append(d[off:off + n])
    return out


def key(f, v, interp='linear'):
    return {'frame': f, 'value': v, 'interp': interp}


EVENTS = [{'name': 'Door', 'id': 3}, {'name': 'Alarm', 'id': 1}]


def eventScene(s):
    s['timelineEvents'] = json.loads(json.dumps(EVENTS))
    s['settings']['script'] = 'tl.lua'
    # Keys out of order on purpose: the pack sorts them; a linear curve is written as Step.
    s['cutscenes'] = [{'name': 'Doors', 'durationFrames': 60, 'audioEvents': [], 'tracks': [
        {'type': 'roomVisible', 'target': '', 'keyframes': [key(30, [0, 1, 0]), key(10, [1, 0, 1], 'step')]},
        {'type': 'luaEvent', 'target': '', 'keyframes': [key(12, [3, -7, 0]), key(40, [1, 250, 0])]}]}]
    s['animations'] = [{'name': 'Ping', 'durationFrames': 20, 'tracks': [
        {'type': 'luaEvent', 'target': '', 'keyframes': [key(5, [1, 9, 0], 'step')]},
        {'type': 'roomVisible', 'target': '', 'keyframes': [key(2, [1, 1, 1], 'step')]}]}]


def test_timelineevents(cli, tmp_path, check, courtyard_copy):
    tmp = str(tmp_path)
    court = courtyard_copy(os.path.join(tmp, 'courtyard'))
    with open(os.path.join(court, 'tl.lua'), 'w') as f:
        f.write('-- scene script\nfunction onTimelineEvent(id, arg) end\n')
    base = json.load(open(os.path.join(court, 'courtyard.scene')))
    base['objects'] += [
        node('Room West', [-4.0, 2.5, 1.5], {'type': 'room', 'size': [8.0, 6.0, 12.0], 'offset': [0.0, 0.0, 0.0]}),
        node('Room East', [4.0, 2.5, 1.5], {'type': 'room', 'size': [8.0, 6.0, 12.0], 'offset': [0.0, 0.0, 0.0]}),
        node('Doorway', [0.0, 1.5, 1.5],
             {'type': 'portal', 'roomA': 'Room West', 'roomB': 'Room East', 'width': 2.0, 'height': 3.0}),
    ]

    def export(edit=lambda s: None):
        s = json.loads(json.dumps(base))
        eventScene(s)
        edit(s)
        path = os.path.join(court, 'tl.scene')
        json.dump(s, open(path, 'w'))
        out = os.path.join(tmp, 'tl.splashpack')
        if os.path.exists(out):
            os.remove(out)
        r = subprocess.run([cli, 'export', path, '-o', out], capture_output=True, text=True)
        return r, (open(out, 'rb').read() if r.returncode == 0 else b'')

    r, d = export()
    check('export', r.returncode == 0, r.stderr)
    if r.returncode != 0:
        check.stop()
    cs = tracks(d, False)
    check('cutscene tracks: 25 then 26', [t['type'] for t in cs] == [25, 26], cs)
    check('no target name, no index byte', all(t['namelen'] == 0 and t['nameoff'] == 0 and t['index'] == 0 for t in cs), cs)
    check('room keys sorted, Step, (room, visible, force)',
          cs[0]['keys'] == [(10, 1, (1, 0, 1)), (30, 1, (0, 1, 0))], cs[0]['keys'])
    check('Lua event keys sorted, Step, (id, arg, 0)',
          cs[1]['keys'] == [(12, 1, (3, -7, 0)), (40, 1, (1, 250, 0))], cs[1]['keys'])
    an = tracks(d, True)
    check('animation tracks: 26 then 25', [t['type'] for t in an] == [26, 25], an)
    check('animation keys', an[0]['keys'] == [(5, 1, (1, 9, 0))] and an[1]['keys'] == [(2, 1, (1, 1, 1))], an)

    lua = luaFiles(d)
    gen = [i for i, t in enumerate(lua) if b'_G.TimelineEvents' in t]
    scene = [i for i, t in enumerate(lua) if b'-- scene script' in t]
    check('one generated constants file', len(gen) == 1, lua)
    check('constants: names = ids, in list order',
          gen and b'_G.TimelineEvents = {\n    Door = 3,\n    Alarm = 1,\n}\n' in lua[gen[0]], lua)
    check('constants load before the scene script', gen and scene and gen[0] < scene[0], (gen, scene))

    # No named events: no generated file.
    r, d = export(lambda s: (s.update(timelineEvents=[]), s['cutscenes'][0]['tracks'].pop(1), s['animations'][0]['tracks'].pop(0)))
    check('no events, no constants file', r.returncode == 0 and b'TimelineEvents' not in d, r.stderr)

    # Errors replace keys the engine would ignore or a script could not name.
    def setKey(seq, track, k, v):
        def edit(s):
            s[seq][0]['tracks'][track]['keyframes'][k]['value'] = v
        return edit
    r, _ = export(setKey('cutscenes', 0, 0, [2, 0, 0]))
    check('room 2 of rooms 0..1 refused', r.returncode != 0 and "names room 2, the scene's rooms are 0..1" in r.stderr, r.stderr)
    r, _ = export(setKey('cutscenes', 0, 0, [-1, 0, 0]))
    check('room -1 refused', r.returncode != 0 and 'names room -1' in r.stderr, r.stderr)
    r, _ = export(setKey('cutscenes', 1, 0, [2, 0, 0]))
    check('unknown event id refused', r.returncode != 0 and "fires event id 2, which is not one of the scene's timeline events" in r.stderr, r.stderr)
    r, _ = export(setKey('animations', 0, 0, [1, 40000, 0]))
    check('arg out of int16 refused', r.returncode != 0 and 'has arg 40000, outside -32768..32767' in r.stderr, r.stderr)
    r, _ = export(lambda s: s['timelineEvents'].append({'name': 'Big', 'id': 32768}))
    check('event id out of int16 refused', r.returncode != 0 and "timeline event 'Big': id 32768 is outside -32768..32767" in r.stderr, r.stderr)
    r, _ = export(lambda s: s['timelineEvents'].append({'name': 'not a name', 'id': 7}))
    check('event name not a Lua identifier refused', r.returncode != 0 and "timeline event 'not a name': the name must be a Lua identifier" in r.stderr, r.stderr)
    r, _ = export(lambda s: s['timelineEvents'].append({'name': 'Door', 'id': 8}))
    check('duplicate event name refused', r.returncode != 0 and "two timeline events are named 'Door'" in r.stderr, r.stderr)

    # Without rooms every room key is refused.
    def noRooms(s):
        s['objects'] = [o for o in s['objects'] if o['name'] not in ('Room West', 'Room East', 'Doorway')]
    r, _ = export(noRooms)
    check('no rooms: room key refused', r.returncode != 0 and 'but the scene has no rooms' in r.stderr, r.stderr)
