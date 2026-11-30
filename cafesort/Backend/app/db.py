from __future__ import annotations

import os
import sqlite3
from contextlib import contextmanager
from pathlib import Path
from typing import Iterator

SCHEMA = """
CREATE TABLE IF NOT EXISTS events (
    event_id TEXT PRIMARY KEY,
    boot_id TEXT NOT NULL,
    seq INTEGER NOT NULL,
    frame_id INTEGER NOT NULL,
    ts_ms INTEGER NOT NULL,
    ts_mono_ns INTEGER NOT NULL,
    class_name TEXT NOT NULL,
    score REAL NOT NULL,
    weight_g REAL,
    result TEXT NOT NULL,
    gate TEXT NOT NULL,
    fault TEXT,
    frame_path TEXT,
    synthetic INTEGER NOT NULL DEFAULT 0,
    payload_json TEXT NOT NULL,
    received_at INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_events_received_at
    ON events(received_at DESC);
CREATE INDEX IF NOT EXISTS idx_events_class_name
    ON events(class_name);
CREATE INDEX IF NOT EXISTS idx_events_result
    ON events(result);
CREATE INDEX IF NOT EXISTS idx_events_boot_seq
    ON events(boot_id, seq);

CREATE TABLE IF NOT EXISTS telemetry (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    boot_id TEXT NOT NULL,
    ts_ms INTEGER NOT NULL,
    synthetic INTEGER NOT NULL DEFAULT 0,
    payload_json TEXT NOT NULL,
    received_at INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_telemetry_received_at
    ON telemetry(received_at DESC);
"""


def default_db_path() -> Path:
    override = os.environ.get("CAFESORT_DB")
    if override:
        return Path(override).expanduser().resolve()
    return Path(__file__).resolve().parents[1] / "data" / "cafesort.db"


def init_db(db_path: Path) -> None:
    db_path = Path(db_path)
    db_path.parent.mkdir(parents=True, exist_ok=True)
    with open_db(db_path) as conn:
        conn.executescript(SCHEMA)
        columns = {row[1] for row in conn.execute("PRAGMA table_info(events)")}
        if "frame_path" not in columns:
            conn.execute("ALTER TABLE events ADD COLUMN frame_path TEXT")


@contextmanager
def open_db(db_path: Path) -> Iterator[sqlite3.Connection]:
    conn = sqlite3.connect(str(db_path), timeout=5.0)
    conn.row_factory = sqlite3.Row
    try:
        conn.execute("PRAGMA journal_mode=WAL")
        conn.execute("PRAGMA busy_timeout=5000")
        yield conn
        conn.commit()
    finally:
        conn.close()
