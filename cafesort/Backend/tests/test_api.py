from __future__ import annotations

import time
from pathlib import Path
from typing import Any

import pytest
from fastapi.testclient import TestClient

from app.main import create_app

CLASS_RESULT = {
    "maduro": "maduro",
    "pinton": "paso",
    "verde": "paso",
    "negro": "rechazo",
}
CLASS_GATE = {
    "maduro": "mg90s",
    "pinton": "none",
    "verde": "none",
    "negro": "sg90",
}


def make_event(
    event_id: str = "boot:1",
    class_name: str = "maduro",
    *,
    seq: int = 1,
    frame_id: int = 1,
    synthetic: bool = False,
    **overrides: Any,
) -> dict[str, Any]:
    now = int(time.time() * 1000)
    payload: dict[str, Any] = {
        "schema_version": 1,
        "event_id": event_id,
        "boot_id": "boot",
        "seq": seq,
        "frame_id": frame_id,
        "ts_ms": now,
        "ts_mono_ns": 1_000_000,
        "class_id": ("maduro", "pinton", "verde", "negro").index(class_name),
        "class_name": class_name,
        "score": 0.9,
        "bbox": [10.0, 20.0, 30.0, 40.0],
        "weight_g": 1.6,
        "latency_ms": {"decode": 120.0, "infer": 99.0, "post": 28.0, "total": 247.0},
        "decision_ms": 12.0,
        "result": CLASS_RESULT[class_name],
        "gate": CLASS_GATE[class_name],
        "belt_state": "running",
        "fault": None,
        "firmware": "test-0.1.0",
        "config_hash": "test",
        "synthetic": synthetic,
    }
    payload.update(overrides)
    return payload


def make_telemetry(boot_id: str = "boot", synthetic: bool = False) -> dict[str, Any]:
    return {
        "schema_version": 1,
        "boot_id": boot_id,
        "ts_ms": int(time.time() * 1000),
        "uptime_s": 100.0,
        "firmware": "test-0.1.0",
        "rss_kb": 5500,
        "temp_c": 22.1,
        "humidity": 60.0,
        "queue_depth": 0,
        "counters": {"received": 10, "processed": 10},
        "state": "IDLE",
        "last_error": None,
        "synthetic": synthetic,
    }


@pytest.fixture()
def client(tmp_path: Path):
    dist = tmp_path / "dist"
    dist.mkdir()
    (dist / "index.html").write_text("<!doctype html><title>console</title>", encoding="utf-8")
    app = create_app(db_path=tmp_path / "test.db", dist_dir=dist)
    with TestClient(app) as test_client:
        yield test_client


def test_health(client: TestClient) -> None:
    real_db = Path(__file__).resolve().parents[1] / "data" / "cafesort.db"
    before = real_db.stat().st_mtime_ns if real_db.exists() else None

    response = client.get("/api/v1/health")
    assert response.status_code == 200
    body = response.json()
    assert body["status"] == "ok"
    assert body["db"] == "ok"
    assert body["last_event_age_s"] is None

    after = real_db.stat().st_mtime_ns if real_db.exists() else None
    assert after == before


def test_event_idempotent(client: TestClient) -> None:
    payload = make_event()
    first = client.post("/api/v1/events", json=payload)
    assert first.status_code == 201
    assert first.json()["status"] == "created"

    second = client.post("/api/v1/events", json=payload)
    assert second.status_code == 200
    assert second.json()["status"] == "duplicate"

    listing = client.get("/api/v1/events")
    assert listing.status_code == 200
    assert listing.json()["total"] == 1
    assert listing.json()["items"][0]["event_id"] == "boot:1"


@pytest.mark.parametrize(
    "override",
    [
        {"class_name": None},
        {"bbox": [1.0, 2.0, 3.0]},
        {"score": 1.1},
    ],
)
def test_invalid_event(client: TestClient, override: dict[str, Any]) -> None:
    payload = make_event()
    payload.update(override)
    response = client.post("/api/v1/events", json=payload)
    assert response.status_code == 422


def test_telemetry_latest(client: TestClient) -> None:
    empty = client.get("/api/v1/telemetry/latest")
    assert empty.status_code == 404

    response = client.post("/api/v1/telemetry", json=make_telemetry())
    assert response.status_code == 201

    latest = client.get("/api/v1/telemetry/latest")
    assert latest.status_code == 200
    assert latest.json()["boot_id"] == "boot"
    assert latest.json()["received_at"] > 0


def test_pagination_and_filters(client: TestClient) -> None:
    classes = ["maduro", "pinton", "verde", "negro", "maduro", "pinton"]
    for i, class_name in enumerate(classes):
        response = client.post(
            "/api/v1/events",
            json=make_event(
                event_id=f"boot:{i}",
                class_name=class_name,
                seq=i,
                frame_id=100 + i,
            ),
        )
        assert response.status_code == 201

    page = client.get("/api/v1/events", params={"limit": 2, "offset": 2})
    assert page.status_code == 200
    assert page.json()["total"] == 6
    assert len(page.json()["items"]) == 2

    maduro = client.get("/api/v1/events", params={"class": "maduro"})
    assert maduro.json()["total"] == 2

    paso = client.get("/api/v1/events", params={"result": "paso"})
    assert paso.json()["total"] == 3

    future = client.get(
        "/api/v1/events", params={"since": int(time.time() * 1000) + 60_000}
    )
    assert future.json()["total"] == 0


def test_stats(client: TestClient) -> None:
    for i, class_name in enumerate(("maduro", "pinton", "verde", "negro")):
        response = client.post(
            "/api/v1/events",
            json=make_event(
                event_id=f"boot:{i}",
                class_name=class_name,
                seq=i,
                frame_id=100 + i,
            ),
        )
        assert response.status_code == 201

    stats = client.get("/api/v1/stats", params={"window": "1h"})
    assert stats.status_code == 200
    body = stats.json()
    assert body["total"] == 4
    assert body["synthetic"] == 0
    assert body["by_class"] == {"maduro": 1, "pinton": 1, "verde": 1, "negro": 1}
    assert body["by_result"] == {"maduro": 1, "rechazo": 1, "paso": 2}
    assert body["throughput_per_hour"] == 4.0

    synthetic = client.post(
        "/api/v1/events",
        json=make_event(event_id="boot:99", class_name="maduro", seq=99, synthetic=True),
    )
    assert synthetic.status_code == 201
    body = client.get("/api/v1/stats", params={"window": "all"}).json()
    assert body["total"] == 5
    assert body["synthetic"] == 1


def test_cors(client: TestClient) -> None:
    for origin in ("http://localhost:4321", "http://127.0.0.1:4321"):
        allowed = client.get("/api/v1/health", headers={"Origin": origin})
        assert allowed.headers.get("access-control-allow-origin") == origin

        preflight = client.options(
            "/api/v1/events",
            headers={
                "Origin": origin,
                "Access-Control-Request-Method": "POST",
            },
        )
        assert preflight.status_code == 200
        assert preflight.headers.get("access-control-allow-origin") == origin

    denied = client.get("/api/v1/health", headers={"Origin": "http://example.com"})
    assert denied.headers.get("access-control-allow-origin") is None


def test_static_fallback(client: TestClient) -> None:
    root = client.get("/")
    assert root.status_code == 200
    assert "text/html" in root.headers["content-type"]

    spa = client.get("/events")
    assert spa.status_code == 200
    assert "text/html" in spa.headers["content-type"]

    api = client.get("/api/v1/health")
    assert api.status_code == 200
    assert api.headers["content-type"].startswith("application/json")

    missing_asset = client.get("/_astro/missing.js")
    assert missing_asset.status_code == 404


def test_payload_too_large(client: TestClient) -> None:
    response = client.post(
        "/api/v1/events",
        content=b"x" * (64 * 1024 + 1),
        headers={"content-type": "application/json"},
    )
    assert response.status_code == 413


def test_health_db_unavailable(client: TestClient, tmp_path: Path) -> None:
    client.app.state.db_path = tmp_path / "missing" / "db.sqlite"
    response = client.get("/api/v1/health")
    assert response.status_code == 503
    assert response.json()["db"] == "unavailable"


def test_capture_disabled(client: TestClient) -> None:
    status = client.get("/api/v1/camera/status")
    assert status.status_code == 200
    assert status.json()["available"] is False
    assert status.json()["latest_frame_id"] is None
    assert status.json()["apt_geometry"] is False
    assert status.json()["mode"] == "unavailable"
    assert client.get("/video").status_code == 503
    assert client.get("/video?crop=1").status_code == 503
    roi = client.get("/api/v1/capture/roi")
    assert roi.status_code == 200
    assert roi.json()["available"] is False
    assert roi.json()["apt"] is False
    assert roi.json()["x"] == 0

