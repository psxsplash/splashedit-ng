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
