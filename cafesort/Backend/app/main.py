from __future__ import annotations

import json
import os
import time
from contextlib import asynccontextmanager
from pathlib import Path
from typing import Any, Literal

from fastapi import FastAPI, HTTPException, Query, Request
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import (
    FileResponse,
    JSONResponse,
    Response,
    StreamingResponse,
)

from .capture import CaptureService
from .db import default_db_path, init_db, open_db
from .models import EventIn, TelemetryIn

VERSION = "0.1.0"
MAX_PAYLOAD_BYTES = 64 * 1024


def now_ms() -> int:
    return int(time.time() * 1000)


def default_dist_dir() -> Path:
    return Path(__file__).resolve().parents[2] / "Frontend" / "dist"


def _json(payload: dict[str, Any]) -> str:
    return json.dumps(payload, ensure_ascii=False, separators=(",", ":"))


def create_app(
    db_path: Path | None = None,
    dist_dir: Path | None = None,
    capture_service: CaptureService | None = None,
    capture_enabled: bool | None = None,
    thumbnail_limit: int | None = None,
) -> FastAPI:
    resolved_db = Path(db_path) if db_path is not None else default_db_path()
    resolved_dist = Path(dist_dir) if dist_dir is not None else default_dist_dir()
    init_db(resolved_db)
    if thumbnail_limit is None:
        try:
            thumbnail_limit = int(os.environ.get("CAFESORT_THUMBNAIL_LIMIT", "1000"))
        except ValueError:
            thumbnail_limit = 1000
    thumbnail_limit = max(1, thumbnail_limit)

    if capture_service is None:
        if capture_enabled is None:
            capture_enabled = os.environ.get("CAFESORT_CAPTURE_ENABLED", "1") != "0"
        if capture_enabled:
            capture_service = CaptureService()

    @asynccontextmanager
    async def lifespan(app: FastAPI):
        if capture_service is not None:
            capture_service.start()
        try:
            yield
        finally:
            if capture_service is not None:
                capture_service.stop()

    app = FastAPI(title="CafeSort Backend", version=VERSION, lifespan=lifespan)
    app.state.db_path = resolved_db
    app.state.dist_dir = resolved_dist
    app.state.capture = capture_service

    app.add_middleware(
        CORSMiddleware,
        allow_origins=[
            "http://localhost:4321",
            "http://127.0.0.1:4321",
        ],
        allow_credentials=False,
        allow_methods=["GET", "POST", "OPTIONS"],
        allow_headers=["*"],
    )

    @app.middleware("http")
    async def limit_payload(request: Request, call_next):
        if request.method in {"POST", "PUT", "PATCH"}:
            raw_length = request.headers.get("content-length")
            if raw_length and raw_length.isdigit():
                if int(raw_length) > MAX_PAYLOAD_BYTES:
                    return JSONResponse(
                        status_code=413,
                        content={"detail": "payload too large"},
                    )
        return await call_next(request)

    @app.post("/api/v1/events")
    def post_event(event: EventIn, request: Request) -> JSONResponse:
        payload = event.model_dump(mode="json")
        received_at = now_ms()
        with open_db(request.app.state.db_path) as conn:
            cursor = conn.execute(
                """
                INSERT OR IGNORE INTO events (
                    event_id, boot_id, seq, frame_id, ts_ms, ts_mono_ns,
                    class_name, score, weight_g, result, gate, fault,
                    synthetic, payload_json, received_at
                ) VALUES (
                    :event_id, :boot_id, :seq, :frame_id, :ts_ms, :ts_mono_ns,
                    :class_name, :score, :weight_g, :result, :gate, :fault,
                    :synthetic, :payload_json, :received_at
                )
                """,
                {
                    "event_id": event.event_id,
                    "boot_id": event.boot_id,
                    "seq": event.seq,
                    "frame_id": event.frame_id,
                    "ts_ms": event.ts_ms,
                    "ts_mono_ns": event.ts_mono_ns,
                    "class_name": event.class_name,
                    "score": event.score,
                    "weight_g": event.weight_g,
                    "result": event.result,
                    "gate": event.gate,
                    "fault": event.fault,
                    "synthetic": 1 if event.synthetic else 0,
                    "payload_json": _json(payload),
                    "received_at": received_at,
                },
            )
            created = cursor.rowcount == 1
            if created:
                capture = request.app.state.capture
                if capture is not None:
                    thumbnail = capture.make_thumbnail(
                        event.event_id,
                        event.frame_id,
                        event.class_name,
                        event.score,
                        event.result,
                        event.bbox,
                    )
                    if thumbnail:
                        conn.execute(
                            "UPDATE events SET frame_path = ? WHERE event_id = ?",
                            (thumbnail, event.event_id),
                        )
                        for removed in capture.prune_thumbnails(thumbnail_limit):
                            conn.execute(
                                "UPDATE events SET frame_path = NULL WHERE frame_path = ?",
                                (removed,),
                            )
        return JSONResponse(
            status_code=201 if created else 200,
            content={
                "status": "created" if created else "duplicate",
                "event_id": event.event_id,
            },
        )

    @app.post("/api/v1/telemetry", status_code=201)
    def post_telemetry(snapshot: TelemetryIn, request: Request) -> dict[str, str]:
        payload = snapshot.model_dump(mode="json")
        with open_db(request.app.state.db_path) as conn:
            conn.execute(
                """
                INSERT INTO telemetry (boot_id, ts_ms, synthetic, payload_json,
                                       received_at)
                VALUES (?, ?, ?, ?, ?)
                """,
                (
                    snapshot.boot_id,
                    snapshot.ts_ms,
                    1 if snapshot.synthetic else 0,
                    _json(payload),
                    now_ms(),
                ),
            )
        return {"status": "created"}

    @app.get("/api/v1/events")
    def list_events(
        request: Request,
        limit: int = Query(default=50, ge=1, le=200),
        offset: int = Query(default=0, ge=0),
        class_: str | None = Query(default=None, alias="class"),
        result: str | None = Query(default=None),
        since: int | None = Query(default=None, ge=0),
    ) -> dict[str, Any]:
        clauses: list[str] = []
        params: list[Any] = []
        if class_:
            clauses.append("class_name = ?")
            params.append(class_)
        if result:
            clauses.append("result = ?")
            params.append(result)
        if since is not None:
            clauses.append("received_at >= ?")
            params.append(since)
        where = f" WHERE {' AND '.join(clauses)}" if clauses else ""

        with open_db(request.app.state.db_path) as conn:
            total = conn.execute(
                f"SELECT COUNT(*) FROM events{where}", params
            ).fetchone()[0]
            rows = conn.execute(
                f"""
                SELECT payload_json, received_at, frame_path
                FROM events{where}
                ORDER BY received_at DESC, seq DESC
                LIMIT ? OFFSET ?
                """,
                params + [limit, offset],
            ).fetchall()

        items: list[dict[str, Any]] = []
        for row in rows:
            item = json.loads(row["payload_json"])
            item["received_at"] = row["received_at"]
            item["frame_path"] = row["frame_path"]
            items.append(item)
        return {
            "items": items,
            "total": total,
            "limit": limit,
            "offset": offset,
        }

    @app.get("/api/v1/telemetry/latest")
    def latest_telemetry(request: Request) -> dict[str, Any]:
        with open_db(request.app.state.db_path) as conn:
            row = conn.execute(
                """
                SELECT payload_json, received_at
                FROM telemetry
                ORDER BY received_at DESC, id DESC
                LIMIT 1
                """
            ).fetchone()
        if row is None:
            raise HTTPException(status_code=404, detail="telemetry not found")
        item = json.loads(row["payload_json"])
        item["received_at"] = row["received_at"]
        return item

    @app.get("/api/v1/stats")
    def stats(
        request: Request,
        window: Literal["1h", "24h", "all"] = "1h",
    ) -> dict[str, Any]:
        if window == "1h":
            cutoff = now_ms() - 60 * 60 * 1000
            hours = 1.0
        elif window == "24h":
            cutoff = now_ms() - 24 * 60 * 60 * 1000
            hours = 24.0
        else:
            cutoff = None
            hours = None

        where = ""
        params: list[Any] = []
        if cutoff is not None:
            where = " WHERE received_at >= ?"
            params.append(cutoff)

        by_class = {name: 0 for name in ("maduro", "pinton", "verde", "negro")}
        by_result = {name: 0 for name in ("maduro", "rechazo", "paso")}
        faults: dict[str, int] = {}

        with open_db(request.app.state.db_path) as conn:
            total = conn.execute(
                f"SELECT COUNT(*) FROM events{where}", params
            ).fetchone()[0]
            synthetic = conn.execute(
                f"SELECT COUNT(*) FROM events{where}"
                + (" AND" if where else " WHERE")
                + " synthetic = 1",
                params,
            ).fetchone()[0]
            for row in conn.execute(
                f"SELECT class_name, COUNT(*) AS n FROM events{where} "
                "GROUP BY class_name",
                params,
            ):
                by_class[row["class_name"]] = row["n"]
            for row in conn.execute(
                f"SELECT result, COUNT(*) AS n FROM events{where} "
                "GROUP BY result",
                params,
            ):
                by_result[row["result"]] = row["n"]
            for row in conn.execute(
                f"SELECT fault, COUNT(*) AS n FROM events{where}"
                + (" AND" if where else " WHERE")
                + " fault IS NOT NULL GROUP BY fault",
                params,
            ):
                faults[row["fault"]] = row["n"]
            latest = conn.execute(
                f"SELECT MAX(received_at) AS last_received, "
                f"MAX(ts_ms) AS last_ts FROM events{where}",
                params,
            ).fetchone()
            if hours is None and total > 0:
                span = conn.execute(
                    "SELECT MIN(received_at) AS first_received, "
                    "MAX(received_at) AS last_received FROM events"
                ).fetchone()
                span_ms = (span["last_received"] or 0) - (span["first_received"] or 0)
                hours = span_ms / 3_600_000 if span_ms > 0 else 0.0

        throughput = total / hours if hours and hours > 0 else 0.0
        return {
            "window": window,
            "total": total,
            "synthetic": synthetic,
            "by_class": by_class,
            "by_result": by_result,
            "faults": faults,
            "throughput_per_hour": throughput,
            "latest_received_at": latest["last_received"],
            "latest_ts_ms": latest["last_ts"],
        }

    @app.get("/api/v1/health")
    def health(request: Request) -> JSONResponse:
        try:
            with open_db(request.app.state.db_path) as conn:
                conn.execute("SELECT 1").fetchone()
                last_event = conn.execute(
                    "SELECT MAX(received_at) FROM events"
                ).fetchone()[0]
                last_telemetry = conn.execute(
                    "SELECT MAX(received_at) FROM telemetry"
                ).fetchone()[0]
        except Exception:
            return JSONResponse(
                status_code=503,
                content={"status": "error", "db": "unavailable"},
            )

        current = now_ms()
        return JSONResponse(
            content={
                "status": "ok",
                "db": "ok",
                "version": VERSION,
                "last_event_age_s": (
                    round((current - last_event) / 1000, 1)
                    if last_event is not None
                    else None
                ),
                "last_telemetry_age_s": (
                    round((current - last_telemetry) / 1000, 1)
                    if last_telemetry is not None
                    else None
                ),
            }
        )

    @app.get("/api/v1/camera/status")
    def camera_status(request: Request) -> dict[str, Any]:
        capture = request.app.state.capture
        if capture is None:
            return {
                "available": False,
                "capture_index": None,
                "width": 0,
                "height": 0,
                "frames": 0,
                "ring_frames": 0,
                "latest_frame_id": None,
                "frame_missing": 0,
                "fov_cm": 0.0,
                "distance_cm": 0.0,
                "bean_px_typical": 0.0,
                "last_error": "captura desactivada",
                "candidates": [],
                "mode": "unavailable",
                "apt": False,
                "apt_geometry": False,
                "apt_performance": "pending",
                "macro_f1": 0.0,
                "domain_test": "pending",
                "calibration": "unmeasured",
                "fps_capture": 0.0,
                "fps_processed": 0.0,
                "latency_ms": 0.0,
                "source": "disabled",
                "source_value": "",
                "roi_x_center_norm": 0.0,
                "crop_cm": None,
                "crop_available": False,
                "band_margins_px": None,
            }
        return capture.status()

    @app.get("/api/v1/capture/roi")
    def capture_roi(request: Request) -> dict[str, Any]:
        capture = request.app.state.capture
        if capture is None:
            return {
                "available": False,
                "mode": "unavailable",
                "apt": False,
                "apt_geometry": False,
                "apt_performance": "pending",
                "macro_f1": 0.0,
                "domain_test": "pending",
                "calibration": "unmeasured",
                "x": 0,
                "y": 0,
                "w": 0,
                "h": 0,
                "px_per_cm": 0.0,
                "roi_x_center_norm": 0.0,
                "source_w": 0,
                "source_h": 0,
                "crop_cm": None,
                "window_cm": [8.0, 22.0],
                "band_edges_px": None,
                "band_margins_px": None,
                "bean_px_typical": 0.0,
                "fps_capture": 0.0,
                "fps_processed": 0.0,
                "latency_ms": 0.0,
                "fourcc": "----",
                "usb_port": "unknown",
                "source": "disabled",
                "source_value": "",
                "reasons": ["capture_disabled"],
            }
        return capture.roi_status()

    @app.get("/api/v1/capture/raw.jpg")
    def capture_raw(request: Request) -> Response:
        capture = request.app.state.capture
        jpeg = capture.latest_raw_jpeg() if capture is not None else None
        if jpeg is None:
            raise HTTPException(status_code=503, detail="camera unavailable")
        return Response(
            content=jpeg,
            media_type="image/jpeg",
            headers={"Cache-Control": "no-store"},
        )

    @app.get("/video")
    def video(
        request: Request,
        crop: bool = Query(default=False),
    ) -> StreamingResponse:
        capture = request.app.state.capture
        if capture is None or not capture.available or capture.latest_jpeg(crop=crop) is None:
            raise HTTPException(status_code=503, detail="camera unavailable")
        return StreamingResponse(
            capture.mjpeg_stream(request, crop=crop),
            media_type="multipart/x-mixed-replace; boundary=frame",
        )

    @app.get("/api/v1/events/{event_id}/frame.jpg")
    def event_frame(event_id: str, request: Request) -> FileResponse:
        with open_db(request.app.state.db_path) as conn:
            row = conn.execute(
                "SELECT frame_path FROM events WHERE event_id = ?", (event_id,)
            ).fetchone()
        if row is None or not row["frame_path"]:
            raise HTTPException(status_code=404, detail="frame not found")
        path = Path(row["frame_path"])
        if not path.is_file():
            raise HTTPException(status_code=404, detail="frame not found")
        return FileResponse(path, media_type="image/jpeg")

    @app.get("/{full_path:path}", include_in_schema=False)
    def spa(full_path: str, request: Request):
        if full_path.startswith("api/"):
            raise HTTPException(status_code=404, detail="not found")
        dist = request.app.state.dist_dir
        index = dist / "index.html"
        if not index.is_file():
            raise HTTPException(status_code=404, detail="frontend build not found")
        candidate = (dist / full_path).resolve()
        try:
            candidate.relative_to(dist.resolve())
        except ValueError:
            raise HTTPException(status_code=404, detail="not found")
        if candidate.is_file():
            return FileResponse(candidate)
        if candidate.is_dir():
            directory_index = candidate / "index.html"
            if directory_index.is_file():
                return FileResponse(directory_index)
        if full_path.startswith("_astro/") or "." in Path(full_path).name:
            raise HTTPException(status_code=404, detail="not found")
        return FileResponse(index)

    return app


app = create_app()
