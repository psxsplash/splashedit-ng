# Room visibility and Lua event tracks in the Timeline, driven through the GUI
# on a copy of the courtyard with two Rooms (Room West is room 0, Room East 1)
# and two named events (Door id 3, Alarm id 1): Add track offers both types in
# a cutscene and in an animation; a room key's ROOM dropdown lists the rooms
# by index and name and VISIBLE / FORCE toggle; a Lua event key's EVENT
# dropdown lists the named events, its ARG field sets the arg, and a name typed
# in the dropdown adds a new event with the next id and picks it. Each run
# saves with Ctrl+S and the check reads the saved scene. Controls are clicked
# by name, so no pixel positions live here.
import json, os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import click, typed, W
from support.timeline import key


def node(name, pos, comp):
    return {'name': name, 'active': True,
            'transform': {'position': pos, 'rotation': [0.0, 0.0, 0.0, 1.0], 'scale': [1.0, 1.0, 1.0]},
            'components': [comp], 'children': []}


def test_timelineevents(editor, check):
    courtyard = os.path.join(here, '..', 'examples', 'courtyard')

    def fixture(cutTracks, animTracks):
        project = os.path.join(tempfile.mkdtemp(), 'tl')
        shutil.copytree(courtyard, project)
        scene = os.path.join(project, 'courtyard.scene')
        s = json.load(open(scene, encoding='utf-8'))
        s['objects'] += [
            node('Room West', [-4.0, 2.5, 1.5], {'type': 'room', 'size': [8.0, 6.0, 12.0], 'offset': [0.0, 0.0, 0.0]}),
            node('Room East', [4.0, 2.5, 1.5], {'type': 'room', 'size': [8.0, 6.0, 12.0], 'offset': [0.0, 0.0, 0.0]}),
            node('Doorway', [0.0, 1.5, 1.5],
                 {'type': 'portal', 'roomA': 'Room West', 'roomB': 'Room East', 'width': 2.0, 'height': 3.0}),
        ]
        s['timelineEvents'] = [{'name': 'Door', 'id': 3}, {'name': 'Alarm', 'id': 1}]
        s['cutscenes'] = [{'name': 'doors', 'durationFrames': 60, 'audioEvents': [], 'tracks': cutTracks}]
        s['animations'] = [{'name': 'ping', 'durationFrames': 30, 'tracks': animTracks}]
        json.dump(s, open(scene, 'w', encoding='utf-8'), indent=1)
        return project, scene

    def run(seq, args, cutTracks=(), animTracks=()):
        project, scene = fixture(list(cutTracks), list(animTracks))
        cmd = [editor, '--size', '1600x960', '--project', project, '--scene', scene, '--timeline', seq] + W(10) + args + \
            ['--key', 'ctrl+s'] + W(10) + ['--screenshot', os.path.join(project, 'shot.png')]
        r = launch(cmd, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(seq + ': every control the script names was drawn', not missing, missing)
        controls = set()
        for l in lines:
            m = re.match(r'control (\S.*) at -?\d+,-?\d+ -?\d+,-?\d+$', l)
            if m: controls.add(m.group(1))
        return json.load(open(scene, encoding='utf-8')), controls

    # Add track offers both, in a cutscene and an animation; neither asks for a target.
    for seq, kind in (('doors', 'cutscenes'), ('ping', 'animations')):
        saved, _ = run(seq, click('addtrack') + click('timeline.addtrack/Room Visibility') +
                       click('addtrack') + click('timeline.addtrack/Lua Event'))
        tracks = saved[kind][0]['tracks']
        check(seq + ': Add track adds a room track and a Lua event track',
              [(t['type'], t['target']) for t in tracks] == [('roomVisible', ''), ('luaEvent', '')], tracks)

    # A room key: the dropdown lists the rooms by index and name; Room East, then visible and force on.
    ROOM = [{'type': 'roomVisible', 'target': '', 'keyframes': [key(10, [0, 0, 0], 'step')]}]
    saved, c = run('doors', click('timeline.key.0.0') + click('timeline.kpick') + click('timeline.kpick/Room East') +
                   click('timeline.kvisible') + click('timeline.kforce'), ROOM)
    k = saved['cutscenes'][0]['tracks'][0]['keyframes'][0]
    check('ROOM picks Room East (1), VISIBLE and FORCE turn on', k['value'] == [1, 1, 1] and k['frame'] == 10, k)
    check('the key row has no curve picker for a room key', not any(n.startswith('kinterp/') for n in c),
          sorted(n for n in c if n.startswith('kinterp')))
    _, c = run('doors', click('timeline.key.0.0') + click('timeline.kpick'), ROOM)
    check('the open dropdown offers both rooms', {'timeline.kpick/Room West', 'timeline.kpick/Room East'} <= c,
          sorted(n for n in c if n.startswith('timeline.kpick')))
    saved, _ = run('doors', click('timeline.key.0.0') + click('timeline.kvisible'),
                   [{'type': 'roomVisible', 'target': '', 'keyframes': [key(10, [1, 1, 1], 'step')]}])
    k = saved['cutscenes'][0]['tracks'][0]['keyframes'][0]
    check('VISIBLE alone turns off, room and force stay', k['value'] == [1, 0, 1], k)

    # A Lua event key in the animation: Alarm (id 1), arg 42.
    LUA = [{'type': 'luaEvent', 'target': '', 'keyframes': [key(4, [3, 0, 0], 'step')]}]
    saved, c = run('ping', click('timeline.key.0.0') + click('timeline.kpick') + click('timeline.kpick/Alarm') +
                   typed('timeline.karg', '42'), animTracks=LUA)
    k = saved['animations'][0]['tracks'][0]['keyframes'][0]
    check('EVENT picks Alarm (id 1), ARG 42', k['value'][:2] == [1, 42] and k['frame'] == 4, k)
    check('picking leaves the events as they were', saved['timelineEvents'] == [{'name': 'Door', 'id': 3}, {'name': 'Alarm', 'id': 1}],
          saved.get('timelineEvents'))
    _, c = run('ping', click('timeline.key.0.0') + click('timeline.kpick'), animTracks=LUA)
    check('the open dropdown offers the named events and a new name', {'timeline.kpick/Door', 'timeline.kpick/Alarm',
          'timeline.kpick.new'} <= c, sorted(n for n in c if n.startswith('timeline.kpick')))

    # A new name typed in the dropdown: added with the next id (4) and picked.
    saved, _ = run('ping', click('timeline.key.0.0') + click('timeline.kpick') + click('timeline.kpick.new') +
                   ['--text', 'Bell', '--key', 'enter'] + W(4), animTracks=LUA)
    k = saved['animations'][0]['tracks'][0]['keyframes'][0]
    check('a typed name becomes event Bell, id 4', saved.get('timelineEvents', [])[-1:] == [{'name': 'Bell', 'id': 4}],
          saved.get('timelineEvents'))
    check('and the key fires it', k['value'][0] == 4, k)

    # The pencil renames an event, the trash removes one no key fires.
    saved, _ = run('ping', click('timeline.key.0.0') + click('timeline.kpick') + click('timeline.kpick.rename/Door') +
                   ['--key', 'ctrl+a', '--text', 'Gate', '--key', 'enter'] + W(4), animTracks=LUA)
    check('Door is renamed, id and key kept', saved['timelineEvents'][0] == {'name': 'Gate', 'id': 3} and
          saved['animations'][0]['tracks'][0]['keyframes'][0]['value'][0] == 3, saved['timelineEvents'])
    saved, _ = run('ping', click('timeline.key.0.0') + click('timeline.kpick') + click('timeline.kpick.remove/Alarm') +
                   click('timeline.kpick.remove/Door'), animTracks=LUA)
    check('Alarm goes, Door stays: a key fires it', saved['timelineEvents'] == [{'name': 'Door', 'id': 3}], saved.get('timelineEvents'))
