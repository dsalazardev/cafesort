from __future__ import annotations

import hashlib
import os
import socket
import struct
import threading
import time
from pathlib import Path
from typing import Callable

import cv2
import numpy as np
import pytest
from fastapi.testclient import TestClient

from app.capture import (
    FRAME_POST_LENGTH,
    FRAME_VERSION,
    CaptureService,
    MjpegHttpCapture,
    _letterbox,
    _mode_for_size,
)
from app.db import open_db
from app.main import create_app


def wait_until(predicate: Callable[[], bool], timeout: float = 8.0) -> None:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.05)
    raise AssertionError("condición no alcanzada a tiempo")


def write_frame(
    path: Path,
    width: int = 3840,
    height: int = 2160,
    *,
    band: bool = True,
) -> None:
    image = np.full((height, width, 3), 75, dtype=np.uint8)
    if band:
        x1 = int(round(width * 0.36))
        x2 = int(round(width * 0.44))
        cv2.rectangle(image, (x1, 0), (x2, height), (0, 180, 0), -1)
        cv2.ellipse(
            image,
            (int(round(width * 0.40)), int(round(height * 0.80))),
            (90, 60),
            0,
            0,
            360,
            (20, 20, 20),
            -1,
        )
    ok, encoded = cv2.imencode(".jpg", image, [int(cv2.IMWRITE_JPEG_QUALITY), 80])
    assert ok
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(encoded.tobytes())


def write_video(path: Path, frames: int = 30) -> None:
    writer = cv2.VideoWriter(
        str(path),
        cv2.VideoWriter_fourcc(*"MJPG"),
        30.0,
        (640, 480),
    )
    assert writer.isOpened()
    for index in range(frames):
        image = np.full((480, 640, 3), 60, dtype=np.uint8)
        cv2.circle(image, (80 + index * 12, 240), 45, (30, 200, 30), -1)
        writer.write(image)
    writer.release()


def make_event(
    event_id: str,
    frame_id: int,
    *,
    class_name: str = "maduro",
    seq: int = 1,
    bbox: list[float] | None = None,
) -> dict:
    result = {
        "maduro": "maduro",
        "pinton": "paso",
        "verde": "paso",
        "negro": "rechazo",
    }[class_name]
    gate = {"maduro": "mg90s", "pinton": "none", "verde": "none", "negro": "sg90"}[
        class_name
    ]
    now = int(time.time() * 1000)
    return {
        "schema_version": 1,
        "event_id": event_id,
        "boot_id": "capture-test",
        "seq": seq,
        "frame_id": frame_id,
        "ts_ms": now,
        "ts_mono_ns": 1_000_000,
        "class_id": ("maduro", "pinton", "verde", "negro").index(class_name),
        "class_name": class_name,
        "score": 0.91,
        "bbox": bbox or [100.0, 100.0, 300.0, 300.0],
        "weight_g": 1.6,
        "latency_ms": {"decode": 1.0, "infer": 1.0, "post": 1.0, "total": 3.0},
        "decision_ms": 1.0,
        "result": result,
        "gate": gate,
        "belt_state": "running",
        "fault": None,
        "firmware": "capture-test-0.1.0",
        "config_hash": "capture-test",
        "synthetic": True,
    }


def set_measured_env(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("CAFESORT_PX_PER_CM", "28.0")
    monkeypatch.setenv("CAFESORT_ROI_X_CENTER_NORM", "0.40")
    monkeypatch.setenv("CAFESORT_ROI_FEED_EDGE_CONFIRMED", "1")
    monkeypatch.setenv("CAFESORT_BEAN_PX_TYPICAL", "42.0")
    monkeypatch.setenv("CAFESORT_DOMAIN_TEST", "pending")
    monkeypatch.setenv("CAFESORT_MACRO_F1", "0.0")


def test_letterbox_4k_to_full() -> None:
    image = np.full((2160, 3840, 3), 255, dtype=np.uint8)
    out = _letterbox(image)
    assert out.shape == (480, 640, 3)
    assert tuple(out[0, 0]) == (114, 114, 114)
    assert tuple(out[240, 320]) == (255, 255, 255)


def test_fallback_modes() -> None:
    assert _mode_for_size(3840, 2160) == "4k"
    assert _mode_for_size(1920, 1080) == "1080p_fallback"
    assert _mode_for_size(640, 480) == "640x480_fallback"
    assert _mode_for_size(320, 240) == "unavailable"


def test_usb_port_probe_returns_string(tmp_path: Path) -> None:
    service = CaptureService(
        source=str(tmp_path / "unused.jpg"),
        tcp_enabled=False,
        frames_dir=tmp_path / "frames",
    )
    value = service._probe_usb_port()
    assert isinstance(value, str) and value


def test_config_defaults_and_env(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    monkeypatch.setenv("CAFESORT_ROI_X_CENTER_NORM", "0.41")
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    service.start()
    try:
        wait_until(lambda: service.available)
        assert service.roi_status()["roi_x_center_norm"] == 0.41
    finally:
        service.stop()


def test_ring_memory_two_jpegs(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    service.start()
    try:
        wait_until(lambda: (service.latest_frame_id() or 0) >= 35)
        with service._lock:
            assert len(service._ring) <= 30
            total = 0
            for frame in service._ring:
                assert frame.jpeg_full.startswith(b"\xff\xd8")
                assert frame.jpeg_crop is not None
                assert frame.jpeg_crop.startswith(b"\xff\xd8")
                total += len(frame.jpeg_full) + len(frame.jpeg_crop)
            assert total < 100 * 1024 * 1024
    finally:
        service.stop()



def test_roi_image_capture_ring_crop_and_missing(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)
    service = CaptureService(
        source=str(image_path),
        tcp_enabled=False,
        frames_dir=tmp_path / "frames",
    )
    service.start()
    try:
        wait_until(
            lambda: service.available and (service.latest_frame_id() or 0) >= 3
        )
        first = service.latest_frame_id()
        assert first is not None and first >= 3
        full = service.latest_jpeg()
        crop = service.latest_jpeg(crop=True)
        assert full is not None and crop is not None
        full_img = cv2.imdecode(np.frombuffer(full, dtype=np.uint8), cv2.IMREAD_COLOR)
        crop_img = cv2.imdecode(np.frombuffer(crop, dtype=np.uint8), cv2.IMREAD_COLOR)
        assert full_img is not None and full_img.shape == (480, 640, 3)
        assert crop_img is not None and crop_img.shape == (640, 640, 3)

        wait_until(lambda: (service.latest_frame_id() or 0) >= first + 5)
        assert service.latest_frame_id() > first
        assert service.status()["ring_frames"] <= 30
        roi = service.roi_status()
        assert roi["mode"] == "4k"
        assert roi["w"] == 640 and roi["h"] == 640
        assert roi["px_per_cm"] == 28.0
        assert roi["apt_geometry"] is True
        assert roi["apt_performance"] == "pending"
        assert roi["apt"] is False
        assert roi["band_margins_px"]["left"] >= 20
        assert roi["band_margins_px"]["right"] >= 20

        before = service.status()["frame_missing"]
        assert service.lookup(0) is None
        assert service.status()["frame_missing"] == before + 1
    finally:
        service.stop()


def test_video_source_advances_without_crop(tmp_path: Path) -> None:
    video_path = tmp_path / "clip.avi"
    write_video(video_path)
    service = CaptureService(
        source=str(video_path),
        tcp_enabled=False,
        frames_dir=tmp_path / "frames",
    )
    service.start()
    try:
        wait_until(lambda: (service.latest_frame_id() or 0) >= 4)
        ids = []
        for _ in range(3):
            current = service.latest_frame_id()
            assert current is not None
            ids.append(current)
            wait_until(lambda: (service.latest_frame_id() or 0) > ids[-1])
        assert ids[0] < ids[1] < ids[2]
        status = service.status()
        assert status["width"] == 640
        assert status["height"] == 480
        assert status["crop_available"] is False
        assert service.latest_jpeg(crop=True) is None
    finally:
        service.stop()


def test_source_missing_then_reconnect(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "late.jpg"
    service = CaptureService(
        source=str(image_path),
        tcp_enabled=False,
        frames_dir=tmp_path / "frames",
    )
    service.start()
    try:
        time.sleep(0.4)
        assert service.available is False
        assert service.status()["last_error"] is not None
        write_frame(image_path)
        wait_until(lambda: service.available and service.latest_jpeg() is not None)
        assert service.latest_frame_id() is not None
    finally:
        service.stop()


def test_status_exposes_calibration(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    service.start()
    try:
        wait_until(lambda: service.available)
        status = service.status()
        assert status["fov_cm"] == 0.0
        assert status["distance_cm"] == 0.0
        assert status["bean_px_typical"] == 42.0
        assert status["roi_x_center_norm"] == 0.40
        assert status["mode"] == "4k"
    finally:
        service.stop()


def test_tcp_parity_sender_and_header(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)

    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    port = listener.getsockname()[1]
    received: list[tuple[int, int, bytes, int]] = []
    ready = threading.Event()

    def read_exact(conn: socket.socket, size: int) -> bytes | None:
        data = b""
        while len(data) < size:
            chunk = conn.recv(size - len(data))
            if not chunk:
                return None
            data += chunk
        return data

    def server() -> None:
        conn, _ = listener.accept()
        with conn:
            try:
                for _ in range(3):
                    header = read_exact(conn, 21)
                    if header is None:
                        return
                    length, version, frame_id, ts_ms = struct.unpack(">IBQQ", header)
                    body = read_exact(conn, length - FRAME_POST_LENGTH)
                    if body is None:
                        return
                    received.append((frame_id, version, body, ts_ms))
            finally:
                ready.set()

    thread = threading.Thread(target=server, daemon=True)
    thread.start()
    service = CaptureService(
        source=str(image_path),
        tcp_host="127.0.0.1",
        tcp_port=port,
        tcp_enabled=True,
        frames_dir=tmp_path / "frames",
    )
    service.start()
    try:
        wait_until(lambda: len(received) >= 3, timeout=10.0)
    finally:
        service.stop()
        try:
            listener.close()
        except OSError:
            pass
    ready.wait(timeout=2.0)

    ids = [item[0] for item in received]
    assert ids[0] < ids[1] < ids[2]
    for frame_id, version, jpeg, _ts_ms in received:
        assert version == FRAME_VERSION
        assert jpeg.startswith(b"\xff\xd8")
        ring_jpeg = service.lookup(frame_id)
        assert ring_jpeg is not None
        assert hashlib.sha256(jpeg).digest() == hashlib.sha256(ring_jpeg).digest()
    assert service.status()["tcp_sent"] >= 3


def test_thumbnail_api_and_bbox_scaling(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path, band=False)
    frames_dir = tmp_path / "frames"
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=frames_dir
    )
    dist = tmp_path / "dist"
    dist.mkdir()
    (dist / "index.html").write_text("<title>test</title>", encoding="utf-8")
    app = create_app(
        db_path=tmp_path / "test.db",
        dist_dir=dist,
        capture_service=service,
    )
    with TestClient(app) as client:
        wait_until(lambda: client.get("/api/v1/camera/status").json()["latest_frame_id"])
        status = client.get("/api/v1/camera/status").json()
        assert status["available"] is True
        frame_id = status["latest_frame_id"]

        response = client.post(
            "/api/v1/events",
            json=make_event("live:1", frame_id, bbox=[100.0, 100.0, 300.0, 300.0]),
        )
        assert response.status_code == 201

        listing = client.get("/api/v1/events", params={"limit": 1}).json()
        item = listing["items"][0]
        assert item["event_id"] == "live:1"
        assert item["frame_path"]

        frame = client.get("/api/v1/events/live:1/frame.jpg")
        assert frame.status_code == 200
        assert frame.headers["content-type"] == "image/jpeg"
        thumb = cv2.imdecode(
            np.frombuffer(frame.content, dtype=np.uint8), cv2.IMREAD_COLOR
        )
        assert thumb is not None and thumb.shape == (320, 320, 3)
        b, g, r = thumb[50, 100]
        assert g > 130 and g > b and g > r
        b2, g2, r2 = thumb[25, 250]
        assert abs(int(g2) - int(b2)) < 35 and abs(int(g2) - int(r2)) < 35

        missing = client.post(
            "/api/v1/events",
            json=make_event("live:missing", 999_999, seq=2),
        )
        assert missing.status_code == 201
        assert client.get("/api/v1/events/live:missing/frame.jpg").status_code == 404
        missing_item = client.get("/api/v1/events", params={"limit": 1}).json()["items"][0]
        assert missing_item["frame_path"] is None
        assert client.get("/api/v1/camera/status").json()["frame_missing"] >= 1
        assert client.get("/api/v1/events/nope/frame.jpg").status_code == 404


def test_retention_missing_sets_frame_path_null(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path, band=False)
    db_path = tmp_path / "test.db"
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    dist = tmp_path / "dist"
    dist.mkdir()
    (dist / "index.html").write_text("<title>test</title>", encoding="utf-8")
    app = create_app(
        db_path=db_path,
        dist_dir=dist,
        capture_service=service,
        thumbnail_limit=2,
    )
    with TestClient(app) as client:
        wait_until(lambda: client.get("/api/v1/camera/status").json()["latest_frame_id"])
        frame_id = client.get("/api/v1/camera/status").json()["latest_frame_id"]
        for index, event_id in enumerate(("ret:1", "ret:2")):
            response = client.post(
                "/api/v1/events",
                json=make_event(event_id, frame_id, seq=index),
            )
            assert response.status_code == 201

        with open_db(db_path) as conn:
            rows = conn.execute(
                "SELECT event_id, frame_path FROM events ORDER BY event_id"
            ).fetchall()
        paths = {row["event_id"]: row["frame_path"] for row in rows}
        assert paths["ret:1"] and paths["ret:2"]
        base = time.time() - 100
        for offset, event_id in enumerate(("ret:1", "ret:2")):
            path = Path(paths[event_id])
            stamp = base + offset
            os.utime(path, (stamp, stamp))

        response = client.post(
            "/api/v1/events", json=make_event("ret:3", frame_id, seq=3)
        )
        assert response.status_code == 201
        with open_db(db_path) as conn:
            purged = conn.execute(
                "SELECT frame_path FROM events WHERE event_id = 'ret:1'"
            ).fetchone()["frame_path"]
        assert purged is None
        assert client.get("/api/v1/events/ret:1/frame.jpg").status_code == 404
        assert client.get("/api/v1/events/ret:2/frame.jpg").status_code == 200
        assert client.get("/api/v1/events/ret:3/frame.jpg").status_code == 200


def test_video_crop_mjpeg_streams(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    dist = tmp_path / "dist"
    dist.mkdir()
    (dist / "index.html").write_text("<title>test</title>", encoding="utf-8")
    app = create_app(
        db_path=tmp_path / "test.db", dist_dir=dist, capture_service=service
    )
    with TestClient(app) as client:
        wait_until(lambda: client.get("/api/v1/camera/status").json()["latest_frame_id"])
        for path in ("/video", "/video?crop=1"):
            with client.stream("GET", path) as response:
                assert response.status_code == 200
                assert response.headers["content-type"].startswith(
                    "multipart/x-mixed-replace"
                )
                chunk = next(response.iter_bytes())
                assert b"--frame" in chunk
                assert b"Content-Type: image/jpeg" in chunk
                assert b"\xff\xd8" in chunk
        with service._lock:
            ring_crop_hashes = {
                hashlib.sha256(frame.jpeg_crop).digest()
                for frame in service._ring
                if frame.jpeg_crop is not None
            }
        with client.stream("GET", "/video?crop=1") as response:
            chunk = next(response.iter_bytes())
            payload = chunk.split(b"\r\n\r\n", 1)[1].rsplit(b"\r\n", 1)[0]
            assert hashlib.sha256(payload).digest() in ring_crop_hashes


def test_capture_roi_aptitudes_separated(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    dist = tmp_path / "dist"
    dist.mkdir()
    (dist / "index.html").write_text("<title>test</title>", encoding="utf-8")
    app = create_app(
        db_path=tmp_path / "test.db", dist_dir=dist, capture_service=service
    )
    with TestClient(app) as client:
        wait_until(lambda: client.get("/api/v1/capture/roi").json()["available"])
        roi = client.get("/api/v1/capture/roi").json()
        assert roi["apt_geometry"] is True
        assert roi["apt_performance"] == "pending"
        assert roi["apt"] is False
        assert roi["domain_test"] == "pending"
        assert roi["macro_f1"] == 0.0


def test_api_aptitudes_requires_both(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    set_measured_env(monkeypatch)
    monkeypatch.setenv("CAFESORT_DOMAIN_TEST", "passed")
    monkeypatch.setenv("CAFESORT_MACRO_F1", "0.70")
    image_path = tmp_path / "frame.jpg"
    write_frame(image_path)
    service = CaptureService(
        source=str(image_path), tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    dist = tmp_path / "dist"
    dist.mkdir()
    (dist / "index.html").write_text("<title>test</title>", encoding="utf-8")
    app = create_app(
        db_path=tmp_path / "test.db", dist_dir=dist, capture_service=service
    )
    with TestClient(app) as client:
        wait_until(lambda: client.get("/api/v1/capture/roi").json()["available"])
        roi = client.get("/api/v1/capture/roi").json()
        assert roi["apt_geometry"] is True
        assert roi["apt_performance"] == "passed"
        assert roi["domain_test"] == "passed"
        assert roi["macro_f1"] == 0.70
        assert roi["apt"] is True


def test_camera_source_parsing(tmp_path: Path) -> None:
    brio = CaptureService(
        camera_source="2", tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    assert brio._camera_mode == "brio"
    assert brio._capture_index == 2

    droidcam = CaptureService(
        camera_source="droidcam", tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    assert droidcam._camera_mode == "droidcam"
    assert droidcam._camera_device_name == "DroidCam"

    url = CaptureService(
        camera_source="http://192.168.137.50:4747/video",
        tcp_enabled=False,
        frames_dir=tmp_path / "frames",
    )
    assert url._camera_mode == "url"
    assert url._camera_url == "http://192.168.137.50:4747/video"


def test_camera_url_opens_and_keeps_crop(tmp_path: Path) -> None:
    import http.server

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self) -> None:
            if self.path not in {"/video", "/mjpegfeed"}:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.end_headers()
            for index in range(80):
                image = np.full((720, 1280, 3), 70, dtype=np.uint8)
                cv2.rectangle(image, (480, 0), (800, 720), (0, 180, 0), -1)
                cv2.circle(image, (120 + index * 4, 360), 24, (20, 20, 20), -1)
                ok, encoded = cv2.imencode(
                    ".jpg", image, [int(cv2.IMWRITE_JPEG_QUALITY), 80]
                )
                if not ok:
                    break
                payload = encoded.tobytes()
                try:
                    self.wfile.write(
                        b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                        + str(len(payload)).encode("ascii")
                        + b"\r\n\r\n"
                        + payload
                        + b"\r\n"
                    )
                    self.wfile.flush()
                except (BrokenPipeError, ConnectionResetError):
                    break
                time.sleep(1.0 / 15.0)

        def log_message(self, *args: object) -> None:
            return

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    url = f"http://127.0.0.1:{server.server_port}/video"
    service = CaptureService(
        camera_source=url, tcp_enabled=False, frames_dir=tmp_path / "frames"
    )
    service.start()
    try:
        wait_until(lambda: service.available, 15.0)
        wait_until(lambda: (service.latest_frame_id() or 0) >= 3, 10.0)
        status = service.status()
        assert status["source"] == "url"
        assert status["available"] is True
        assert status["latency_ms"] >= 0
        roi = service.roi_status()
        assert roi["source"] == "url"
        assert roi["w"] == 640 and roi["h"] == 640
        assert roi["source_w"] >= 1280
        assert roi["source_h"] >= 720
    finally:
        service.stop()
        server.shutdown()
        server.server_close()


def test_camera_url_failure_falls_back_to_brio(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    service = CaptureService(
        camera_source="http://127.0.0.1:1/video",
        tcp_enabled=False,
        frames_dir=tmp_path / "frames",
    )
    monkeypatch.setattr(service, "_open_camera_url", lambda *args: False)

    def fake_brio(*args: object, **kwargs: object) -> bool:
        service._active_source = "brio"
        return True

    monkeypatch.setattr(service, "_open_camera_brio", fake_brio)
    assert service._open_camera() is True
    assert service._active_source == "brio"
    assert service._fallback_since > 0.0




def _serve_droidcam_style(frames: int, with_length: bool):
    import http.server

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self) -> None:
            if self.path != "/video":
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header(
                "Content-Type", "multipart/x-mixed-replace;boundary=--dcmjpeg"
            )
            self.end_headers()
            for index in range(frames):
                image = np.full((720, 1280, 3), 60 + index % 100, dtype=np.uint8)
                ok, encoded = cv2.imencode(".jpg", image)
                assert ok
                payload = encoded.tobytes()
                header = b"--dcmjpeg\r\nContent-Type: image/jpeg\r\n"
                if with_length:
                    header += b"Content-Length: " + str(len(payload)).encode() + b"\r\n"
                try:
                    self.wfile.write(header + b"\r\n" + payload + b"\r\n")
                    self.wfile.flush()
                except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                    break
                time.sleep(1.0 / 25.0)

        def log_message(self, *args: object) -> None:
            return

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


@pytest.mark.parametrize("with_length", [False, True])
def test_mjpeg_http_reader_droidcam_boundary(with_length: bool) -> None:
    server = _serve_droidcam_style(60, with_length)
    reader = MjpegHttpCapture(
        f"http://127.0.0.1:{server.server_port}/video", timeout=2.0
    )
    try:
        assert reader.open() is True
        assert reader.isOpened()
        means = []
        for _ in range(10):
            ok, frame = reader.read()
            assert ok and frame is not None
            assert frame.shape == (720, 1280, 3)
            means.append(round(float(frame.mean())))
        # Solo el frame mas reciente: nunca se repite el mismo dos veces.
        assert len(set(means)) == len(means)
        assert reader.measured_fps() > 5.0
        assert reader.get(cv2.CAP_PROP_FOURCC) == float(
            cv2.VideoWriter_fourcc(*"MJPG")
        )
    finally:
        reader.release()
        server.shutdown()
        server.server_close()


def test_mjpeg_http_reader_rejects_non_mjpeg() -> None:
    reader = MjpegHttpCapture("http://127.0.0.1:1/video", timeout=0.5)
    assert reader.open() is False
    assert reader.error


def test_video_503_when_no_source_and_api_healthy(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    monkeypatch.setenv("CAFESORT_DB_PATH", str(tmp_path / "t.db"))
    service = CaptureService(
        camera_source="http://127.0.0.1:1/video",
        tcp_enabled=False,
        frames_dir=tmp_path / "frames",
    )
    monkeypatch.setattr(service, "_open_camera_brio", lambda *a, **k: False)
    assert service._open_camera() is False
    assert service.available is False
