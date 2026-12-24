# TriggerBoxes: a script that names a Trigger box by its object gets a generated
# table of indexes, loaded before every other script. A scene whose scripts do
# not use it carries no table.
import json, os, struct, subprocess
from support.splashpack import field


def trigger(name, x):
    return {'name': name, 'active': True,
            'transform': {'position': [x, 1.0, 0.0], 'rotation': [0.0, 0.0, 0.0, 1.0], 'scale': [1.0, 1.0, 1.0]},
            'components': [{'type': 'trigger', 'size': [1.0, 2.0, 1.0], 'lua': 'box.lua'}], 'children': []}


def luaFiles(d):
    """The Lua files in load order. The courtyard needs no feature past v27: a 156-byte header."""
    assert 25 <= field(d, 'version') <= 27, field(d, 'version')
    out = []
    for i in range(field(d, 'luaFileCount')):
        off, n = struct.unpack_from('<II', d, 156 + i * 8)
        out.append(d[off:off + n].decode())
    return out


def test_triggernames(cli, tmp_path, check, courtyard_copy):
    tmp = str(tmp_path)
    court = courtyard_copy(os.path.join(tmp, 'courtyard'))
    base = json.load(open(os.path.join(court, 'courtyard.scene')))
    base['objects'] += [trigger('Door', -4.0), trigger('Back yard', 4.0)]

    def export(script, box='function onTriggerEnter(index) end\n', extra=()):
        with open(os.path.join(court, 'box.lua'), 'w') as f:
            f.write(box)
        s = json.loads(json.dumps(base))
        s['objects'] += list(extra)
        name = 'main.blocks' if isinstance(script, dict) else 'main.lua'
        with open(os.path.join(court, name), 'w') as f:
            f.write(json.dumps(script) if isinstance(script, dict) else script)
        s['settings']['script'] = name
        path = os.path.join(court, 't.scene')
        json.dump(s, open(path, 'w'))
        out = os.path.join(tmp, 't.splashpack')
        r = subprocess.run([cli, 'export', path, '-o', out], capture_output=True, text=True)
        return r, (luaFiles(open(out, 'rb').read()) if r.returncode == 0 else [])

    table = '_G.TriggerBoxes = {\n    Door = 0,\n    ["Back yard"] = 1,\n}\n'
    r, lua = export('function onSceneCreationEnd() Trigger.SetEnabled(TriggerBoxes.Door, false) end\n')
    check('export', r.returncode == 0, r.stderr)
    check('the table is the first script', lua and table in lua[0], lua[:1])
    check('one table', sum('_G.TriggerBoxes = ' in t for t in lua) == 1, lua)
    check('no warning for a known name', 'TriggerBoxes' not in r.stdout + r.stderr, r.stdout + r.stderr)

    r, lua = export('-- main\n', box='function onTriggerEnter(i) if i == TriggerBoxes["Back yard"] then end end\n')
    check("a trigger's own script gets it too", lua and table in lua[0], lua[:1])

    r, lua = export('-- no names here\n')
    check('unused: no table', r.returncode == 0 and not any('TriggerBoxes' in t for t in lua), lua)

    r, lua = export('function onSceneCreationEnd() Trigger.SetEnabled(TriggerBoxes.Dor, false) end\n')
    check('an unknown name warns with its line', r.returncode == 0 and "main.lua line 1: TriggerBoxes.Dor: the scene has no Trigger box on an "
          "object named 'Dor'" in r.stdout + r.stderr, r.stdout + r.stderr)

    r, lua = export('function onSceneCreationEnd() Trigger.SetEnabled(TriggerBoxes.Door, false) end\n', extra=[trigger('Door', 0.0)])
    check('two of one name: the first, and a warning', lua and table in lua[0] and "2 Trigger boxes are on objects named 'Door'" in
          r.stdout + r.stderr, r.stdout + r.stderr)
