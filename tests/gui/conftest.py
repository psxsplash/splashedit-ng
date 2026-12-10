import tempfile

import pytest


@pytest.fixture(autouse=True)
def _scratch_in_tmp_path(tmp_path, monkeypatch):
    """The scripts made their scratch folders with tempfile.mkdtemp(); keep them under the test's tmp_path."""
    monkeypatch.setattr(tempfile, 'tempdir', str(tmp_path))
