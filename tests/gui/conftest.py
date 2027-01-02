import os
import signal
import subprocess
import tempfile

import pytest

from support.editor import PATH


@pytest.fixture(autouse=True)
def _scratch_in_tmp_path(tmp_path, monkeypatch):
    """The scripts made their scratch folders with tempfile.mkdtemp(); keep them under the test's tmp_path."""
    monkeypatch.setattr(tempfile, 'tempdir', str(tmp_path))


@pytest.fixture(autouse=True, scope='session')
def _no_xdg_open():
    """The environments the checks build from os.environ get support.editor's PATH too (its do-nothing xdg-open first)."""
    with pytest.MonkeyPatch.context() as mp:
        mp.setenv('PATH', PATH)
        yield


@pytest.fixture(autouse=True)
def _crash_fails_the_test(request, monkeypatch):
    """A test fails at once when the editor or the cli it runs dies of a signal, whatever the test itself looks at.

    Programs started with Popen are left alone: those are the ones a test kills. On Windows a crash is a large
    positive exit code, which this does not see."""
    ours = {os.path.abspath(p) for p in map(request.config.getoption, ('--editor', '--cli')) if p}
    run = subprocess.run

    def checked(*args, **kw):
        r = run(*args, **kw)
        if r.returncode < 0 and isinstance(r.args, (list, tuple)) and os.path.abspath(r.args[0]) in ours:
            out = ''.join(t if isinstance(t, str) else t.decode(errors='replace') for t in (r.stdout, r.stderr) if t)
            pytest.fail('%s died of %s, its last lines:\n%s\n%s' % (
                os.path.basename(r.args[0]), signal.Signals(-r.returncode).name, '\n'.join(out.splitlines()[-15:]),
                ' '.join(map(str, r.args))), pytrace=False)
        return r

    monkeypatch.setattr(subprocess, 'run', checked)
