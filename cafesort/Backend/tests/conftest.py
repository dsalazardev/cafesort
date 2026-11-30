import os
import tempfile
from pathlib import Path

import pytest

# Ensure importing app.main does not create/touch the real data/cafesort.db.
_BOOTSTRAP_DB = Path(tempfile.mkdtemp(prefix="cafesort-pytest-bootstrap-")) / "bootstrap.db"
os.environ.setdefault("CAFESORT_DB", str(_BOOTSTRAP_DB))


@pytest.fixture(autouse=True)
def _isolated_db(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("CAFESORT_DB", str(tmp_path / "test.db"))
