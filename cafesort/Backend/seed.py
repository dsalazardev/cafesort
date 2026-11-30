from __future__ import annotations

import argparse
import json
import time
from pathlib import Path
from typing import Any

from app.db import default_db_path, init_db, open_db
from app.models import EventIn, TelemetryIn

CLASSES = ("maduro", "pinton", "verde", "negro")
RESULT = {
    "maduro": "maduro",
    "pinton": "paso",
    "verde": "paso",
    "negro": "rechazo",
}
GATE = {
    "maduro": "mg90s",
    "pinton": "none",
    "verde": "none",
    "negro": "sg90",
}


def build_events(count: int) -> list[dict[str, Any]]:
    now = int(time.time() * 1000)
    events: list[dict[str, Any]] = []
    for i in range(count):
        class_name = CLASSES[i % len(CLASSES)]
        decode_ms = 120 + i % 20
        infer_ms = 95 + i % 10
        post_ms = 25 + i % 5
        payload = {
            "schema_version": 1,
            "event_id": f"seed:{i:04d}",
            "boot_id": "seed",
            "seq": i,
            "frame_id": 1000 + i,
            "ts_ms": now - (count - i) * 1500,
            "ts_mono_ns": (count - i) * 1_500_000_000,
            "class_id": CLASSES.index(class_name),
            "class_name": class_name,
            "score": round(0.75 + (i % 20) * 0.01, 2),
            "bbox": [100 + i % 50, 120, 300, 320],
            "weight_g": None if i % 5 == 0 else round(1.2 + 0.1 * (i % 7), 2),
            "latency_ms": {
                "decode": decode_ms,
                "infer": infer_ms,
                "post": post_ms,
                "total": decode_ms + infer_ms + post_ms,
            },
            "decision_ms": 10 + i % 5,
            "result": RESULT[class_name],
            "gate": GATE[class_name],
            "belt_state": "running",
            "fault": "stale_frame" if i % 17 == 0 else None,
            "firmware": "seed-0.1.0",
            "config_hash": "seed",
            "synthetic": True,
        }
        events.append(EventIn(**payload).model_dump(mode="json"))
    return events


def build_telemetry(count: int) -> list[dict[str, Any]]:
    now = int(time.time() * 1000)
    snapshots: list[dict[str, Any]] = []
    for i in range(count):
        payload = {
            "schema_version": 1,
            "boot_id": "seed",
            "ts_ms": now - i * 5000,
            "uptime_s": 100 + i * 5,
            "firmware": "seed-0.1.0",
            "rss_kb": 5500,
            "temp_c": 22.1,
            "humidity": 60.0,
            "queue_depth": 0,
            "counters": {
                "received": 50,
                "processed": 50,
                "dropped_old": 0,
                "stale_frame": 3,
                "gate_conflict": 0,
                "hx711_miss": 0,
            },
            "state": "IDLE",
            "last_error": None,
            "synthetic": True,
        }
        snapshots.append(TelemetryIn(**payload).model_dump(mode="json"))
    return snapshots


def main() -> int:
    parser = argparse.ArgumentParser(description="Seed CafeSort synthetic data")
    parser.add_argument("--db", type=Path, default=None)
    parser.add_argument("--reset", action="store_true")
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--count", type=int, default=50)
    parser.add_argument("--telemetry", type=int, default=10)
    args = parser.parse_args()

    if args.count <= 0 or args.telemetry <= 0:
        parser.error("count and telemetry must be positive")

    if args.reset and args.db is None and not args.force:
        parser.error("usa --db para una base de prueba o --force para la de desarrollo")

    db_path = Path(args.db if args.db is not None else default_db_path())
    db_path = db_path.expanduser().resolve()

    init_db(db_path)
    events = build_events(args.count)
    snapshots = build_telemetry(args.telemetry)
    now = int(time.time() * 1000)

    with open_db(db_path) as conn:
        if args.reset:
            conn.execute("DELETE FROM events")
            conn.execute("DELETE FROM telemetry")
        for i, payload in enumerate(events):
            conn.execute(
                """
                INSERT OR IGNORE INTO events (
                    event_id, boot_id, seq, frame_id, ts_ms, ts_mono_ns,
                    class_name, score, weight_g, result, gate, fault,
                    synthetic, payload_json, received_at
                ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                """,
                (
                    payload["event_id"],
                    payload["boot_id"],
                    payload["seq"],
                    payload["frame_id"],
                    payload["ts_ms"],
                    payload["ts_mono_ns"],
                    payload["class_name"],
                    payload["score"],
                    payload["weight_g"],
                    payload["result"],
                    payload["gate"],
                    payload["fault"],
                    1,
                    json.dumps(payload, ensure_ascii=False, separators=(",", ":")),
                    now - (len(events) - i) * 1500,
                ),
            )
        for i, payload in enumerate(snapshots):
            conn.execute(
                """
                INSERT INTO telemetry (boot_id, ts_ms, synthetic, payload_json,
                                       received_at)
                VALUES (?, ?, ?, ?, ?)
                """,
                (
                    payload["boot_id"],
                    payload["ts_ms"],
                    1,
                    json.dumps(payload, ensure_ascii=False, separators=(",", ":")),
                    now - i * 5000,
                ),
            )

    print(f"seeded events={len(events)} telemetry={len(snapshots)} db={db_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
