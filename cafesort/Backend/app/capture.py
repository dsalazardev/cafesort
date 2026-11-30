from __future__ import annotations

import asyncio
import os
import queue
import re
import shutil
import socket
import struct
import subprocess
import threading
import time
from collections import deque
from dataclasses import dataclass
from pathlib import Path
from typing import Any, AsyncIterator

import cv2
import numpy as np

OUT_WIDTH = 640
OUT_HEIGHT = 480
CROP_SIZE = 640
RING_SIZE = 30
TARGET_FPS = 15
JPEG_QUALITY = 80
LETTERBOX_VALUE = 114
THUMB_SIZE = 320
FRAME_VERSION = 1
FRAME_POST_LENGTH = 17
BAND_MARGIN_MIN_PX = 20


def _env_int(name: str, default: int) -> int:
    try:
        return int(os.environ.get(name, str(default)))
    except ValueError:
        return default


def _env_float(name: str, default: float) -> float:
    try:
        return float(os.environ.get(name, str(default)))
    except ValueError:
        return default


def _env_bool(name: str, default: bool = False) -> bool:
    raw = os.environ.get(name)
    if raw is None:
        return default
    return raw.strip().lower() in {"1", "true", "yes", "on"}


def _now_ms() -> int:
    return int(time.time() * 1000)


def _safe_name(event_id: str) -> str:
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", event_id)[:120] or "event"


def _clamp(value: int, low: int, high: int) -> int:
    return max(low, min(high, value))


def _fourcc_text(value: int) -> str:
    if not value:
        return "----"
    chars = [chr((value >> (8 * i)) & 0xFF) for i in range(4)]
    return "".join(chars).strip() or "----"


def _mode_for_size(width: int, height: int) -> str:
    if width >= 3840 and height >= 2160:
        return "4k"
    if width >= 1920 and height >= 1080:
        return "1080p_fallback"
    if width >= 640 and height >= 480:
        return "640x480_fallback"
    return "unavailable"


def _letterbox(frame: np.ndarray, width: int = OUT_WIDTH, height: int = OUT_HEIGHT) -> np.ndarray:
    source_h, source_w = frame.shape[:2]
    if source_h <= 0 or source_w <= 0:
        raise ValueError("frame vacío")
    scale = min(width / source_w, height / source_h)
    new_w = max(1, int(round(source_w * scale)))
    new_h = max(1, int(round(source_h * scale)))
    resized = cv2.resize(frame, (new_w, new_h), interpolation=cv2.INTER_AREA)
    canvas = np.full((height, width, 3), LETTERBOX_VALUE, dtype=np.uint8)
    x = (width - new_w) // 2
    y = (height - new_h) // 2
    canvas[y : y + new_h, x : x + new_w] = resized
    return canvas


def _encode_jpeg(image: np.ndarray) -> bytes | None:
    ok, encoded = cv2.imencode(
        ".jpg", image, [int(cv2.IMWRITE_JPEG_QUALITY), JPEG_QUALITY]
    )
    if not ok:
        return None
    return bytes(encoded)


@dataclass(frozen=True)
class CapturedFrame:
    frame_id: int
    ts_ms: int
    mono_ns: int
    jpeg_full: bytes
    jpeg_crop: bytes | None
    roi: dict[str, Any]


class TcpFrameSender:
    """Envía el recorte por TCP 5000 sin bloquear la captura."""

    def __init__(self, host: str, port: int) -> None:
        self.host = host
        self.port = port
        self._queue: queue.Queue[CapturedFrame | None] = queue.Queue(maxsize=1)
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self.sent = 0
        self.errors = 0
        self.last_error: str | None = None

    def start(self) -> None:
        if self._thread and self._thread.is_alive():
            return
        self._stop.clear()
        self._thread = threading.Thread(target=self._run, name="tcp-sender", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        try:
            self._queue.put_nowait(None)
        except queue.Full:
            pass
        if self._thread:
            self._thread.join(timeout=2.0)

    def enqueue(self, frame: CapturedFrame) -> None:
        if self._stop.is_set() or frame.jpeg_crop is None:
            return
        try:
            self._queue.put_nowait(frame)
        except queue.Full:
            try:
                self._queue.get_nowait()
            except queue.Empty:
                pass
            try:
                self._queue.put_nowait(frame)
            except queue.Full:
                pass

    def _run(self) -> None:
        sock: socket.socket | None = None
        try:
            while not self._stop.is_set():
                try:
                    frame = self._queue.get(timeout=0.5)
                except queue.Empty:
                    continue
                if frame is None:
                    break
                if sock is None:
                    try:
                        sock = socket.create_connection(
                            (self.host, self.port), timeout=0.5
                        )
                    except OSError as exc:
                        self.errors += 1
                        self.last_error = str(exc)
                        self._stop.wait(0.5)
                        continue
                try:
                    assert frame.jpeg_crop is not None
                    header = struct.pack(
                        ">IBQQ",
                        FRAME_POST_LENGTH + len(frame.jpeg_crop),
                        FRAME_VERSION,
                        frame.frame_id,
                        frame.ts_ms,
                    )
                    sock.sendall(header)
                    sock.sendall(frame.jpeg_crop)
                    self.sent += 1
                    self.last_error = None
                except OSError as exc:
                    self.errors += 1
                    self.last_error = str(exc)
                    try:
                        sock.close()
                    except OSError:
                        pass
                    sock = None
                    self._stop.wait(0.5)
        finally:
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass


class CaptureService:
    def __init__(
        self,
        source: str | int | None = None,
        capture_index: int | None = None,
        tcp_host: str | None = None,
        tcp_port: int | None = None,
        tcp_enabled: bool | None = None,
        frames_dir: Path | None = None,
    ) -> None:
        env_source = os.environ.get("CAFESORT_CAPTURE_SOURCE")
        if source is None:
            source = env_source if env_source else None
        if isinstance(source, int):
            capture_index = source
            source = None
        self._source = source
        self._capture_index = (
            capture_index
            if capture_index is not None
            else _env_int("CAFESORT_CAMERA_INDEX", 2)
        )
        env_frames_dir = os.environ.get("CAFESORT_FRAMES_DIR")
        self._frames_dir = Path(
            frames_dir
            or (env_frames_dir if env_frames_dir else None)
            or (Path(__file__).resolve().parents[1] / "data" / "frames")
        )
        self._frames_dir.mkdir(parents=True, exist_ok=True)

        self._requested_w = _env_int("CAFESORT_CAPTURE_W", 3840)
        self._requested_h = _env_int("CAFESORT_CAPTURE_H", 2160)
        self._requested_fps = _env_float("CAFESORT_CAPTURE_FPS", 15.0)
        self._roi_side = _env_int("CAFESORT_ROI_SIDE_PX", CROP_SIZE)
        self._roi_center_cm = _env_float("CAFESORT_ROI_CENTER_CM", 15.0)
        self._roi_y0_cm = _env_float("CAFESORT_ROI_Y0_CM", 8.0)
        self._roi_y1_cm = _env_float("CAFESORT_ROI_Y1_CM", 22.0)
        self._belt_cm = _env_float("CAFESORT_BELT_CM", 48.0)
        self._roi_x_center_norm = _env_float("CAFESORT_ROI_X_CENTER_NORM", 0.486)
        self._roi_x_center_px = _env_float("CAFESORT_ROI_X_CENTER", 0.0)
        self._feed_edge = os.environ.get("CAFESORT_ROI_FEED_EDGE", "bottom").lower()
        self._feed_edge_confirmed = _env_bool("CAFESORT_ROI_FEED_EDGE_CONFIRMED", False)
        self._px_per_cm = _env_float("CAFESORT_PX_PER_CM", 0.0)
        self._fov_cm = _env_float("CAFESORT_CAMERA_FOV_CM", 0.0)
        self._distance_cm = _env_float("CAFESORT_CAMERA_DISTANCE_CM", 0.0)
        self._bean_px_typical = _env_float("CAFESORT_BEAN_PX_TYPICAL", 0.0)
        self._domain_test = os.environ.get("CAFESORT_DOMAIN_TEST", "pending").lower()
        if self._domain_test not in {"pending", "passed", "failed"}:
            self._domain_test = "pending"
        self._macro_f1 = _env_float("CAFESORT_MACRO_F1", 0.0)

        self._ring: deque[CapturedFrame] = deque(maxlen=RING_SIZE)
        self._lock = threading.Lock()
        self._stop = threading.Event()
        self._thread: threading.Thread | None = None
        self._capture: cv2.VideoCapture | None = None
        self._ffmpeg_process: subprocess.Popen[bytes] | None = None
        self._still: np.ndarray | None = None
        self._available = False
        self._last_error: str | None = None
        self._frame_counter = 0
        self._read_counter = 0
        self._frame_missing = 0
        self._fps_started = time.monotonic()
        self._camera_info: tuple[int, int, int] | None = None
        self._candidates: list[dict[str, Any]] = []
        self._enumerated = False
        self._mode = "unavailable"
        self._source_w = 0
        self._source_h = 0
        self._fourcc = "----"
        self._fps_capture = 15.0
        self._fps_processed = 15.0
        self._process_every = 1
        self._usb_port = "unknown"
        self._crop_available = False
        self._roi: dict[str, Any] = {}
        self._calibration = "unmeasured"
        self._band_edges_px: dict[str, int] | None = None
        self._band_margins_px: dict[str, int] | None = None
        self._window_inside = False
        self._apt_geometry = False
        self._apt_performance = "pending"
        self._reasons: list[str] = []

        if tcp_enabled is None:
            tcp_enabled = os.environ.get("CAFESORT_TCP_ENABLED", "1") != "0"
        self._sender: TcpFrameSender | None = None
        if tcp_enabled:
            host = tcp_host or os.environ.get("CAFESORT_LUCKFOX_HOST", "192.168.137.2")
            port = tcp_port if tcp_port is not None else _env_int("CAFESORT_LUCKFOX_PORT", 5000)
            self._sender = TcpFrameSender(host, port)

    @property
    def available(self) -> bool:
        return self._available

    @property
    def frames_dir(self) -> Path:
        return self._frames_dir

    @property
    def crop_available(self) -> bool:
        return self._crop_available

    def start(self) -> None:
        if self._thread and self._thread.is_alive():
            return
        self._stop.clear()
        if self._sender is not None:
            self._sender.start()
        self._thread = threading.Thread(target=self._run, name="capture", daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._thread and self._thread.is_alive():
            self._thread.join(timeout=5.0)
        if self._capture is not None:
            self._capture.release()
            self._capture = None
        if self._ffmpeg_process is not None:
            self._ffmpeg_process.terminate()
            try:
                self._ffmpeg_process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self._ffmpeg_process.kill()
            self._ffmpeg_process = None
        if self._sender is not None:
            self._sender.stop()

    def latest_jpeg(self, crop: bool = False) -> bytes | None:
        with self._lock:
            if not self._ring:
                return None
            frame = self._ring[-1]
            if crop:
                return frame.jpeg_crop
            return frame.jpeg_full

    def latest_frame_id(self) -> int | None:
        with self._lock:
            if not self._ring:
                return None
            return self._ring[-1].frame_id

    def lookup(self, frame_id: int) -> bytes | None:
        with self._lock:
            for frame in self._ring:
                if frame.frame_id == frame_id:
                    if frame.jpeg_crop is None:
                        break
                    return frame.jpeg_crop
            self._frame_missing += 1
            return None

    def status(self) -> dict[str, Any]:
        with self._lock:
            width, height = self._source_w, self._source_h
            return {
                "available": self._available,
                "capture_index": self._camera_info[2] if self._camera_info else self._capture_index,
                "width": width,
                "height": height,
                "frames": self._frame_counter,
                "ring_frames": len(self._ring),
                "latest_frame_id": self._ring[-1].frame_id if self._ring else None,
                "frame_missing": self._frame_missing,
                "fov_cm": self._fov_cm,
                "distance_cm": self._distance_cm,
                "bean_px_typical": self._bean_px_typical,
                "last_error": self._last_error,
                "source": str(self._source) if self._source is not None else f"camera:{self._capture_index}",
                "candidates": list(self._candidates),
                "tcp_sent": self._sender.sent if self._sender else 0,
                "tcp_errors": self._sender.errors if self._sender else 0,
                "mode": self._mode,
                "apt": self._apt_geometry and self._apt_performance == "passed",
                "apt_geometry": self._apt_geometry,
                "apt_performance": self._apt_performance,
                "macro_f1": self._macro_f1,
                "domain_test": self._domain_test,
                "calibration": self._calibration,
                "fps_capture": self._fps_capture,
                "fps_processed": self._fps_processed,
                "roi_x_center_norm": self._roi_x_center_norm,
                "crop_cm": self._roi.get("crop_cm"),
                "crop_available": self._crop_available,
                "band_margins_px": self._band_margins_px,
            }

    def roi_status(self) -> dict[str, Any]:
        with self._lock:
            payload: dict[str, Any] = {
                "available": self._available,
                "mode": self._mode,
                "apt": self._apt_geometry and self._apt_performance == "passed",
                "apt_geometry": self._apt_geometry,
                "apt_performance": self._apt_performance,
                "macro_f1": self._macro_f1,
                "domain_test": self._domain_test,
                "calibration": self._calibration,
                "px_per_cm": round(self._roi.get("px_per_cm", 0.0), 3),
                "roi_x_center_norm": self._roi_x_center_norm,
                "source_w": self._source_w,
                "source_h": self._source_h,
                "crop_cm": self._roi.get("crop_cm"),
                "window_cm": [self._roi_y0_cm, self._roi_y1_cm],
                "band_edges_px": self._band_edges_px,
                "band_margins_px": self._band_margins_px,
                "bean_px_typical": self._bean_px_typical,
                "fps_capture": self._fps_capture,
                "fps_processed": self._fps_processed,
                "fourcc": self._fourcc,
                "usb_port": self._usb_port,
                "reasons": list(self._reasons),
            }
            for key in ("x", "y", "w", "h"):
                payload[key] = self._roi.get(key, 0)
            return payload

    def _enumerate_cameras(self) -> list[dict[str, Any]]:
        candidates: list[dict[str, Any]] = []
        for index in range(0, 5):
            if self._stop.is_set():
                break
            cap = cv2.VideoCapture(index, cv2.CAP_DSHOW)
            if not cap.isOpened():
                cap.release()
                continue
            ret, frame = cap.read()
            if ret and frame is not None:
                candidates.append(
                    {
                        "index": index,
                        "width": int(frame.shape[1]),
                        "height": int(frame.shape[0]),
                        "mean": round(float(frame.mean()), 1),
                    }
                )
            cap.release()
        return candidates

    def _probe_usb_port(self) -> str:
        if os.name != "nt" or not shutil.which("powershell"):
            return "unknown"
        command = (
            "$d = Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | "
            "Where-Object { $_.FriendlyName -eq 'Logitech BRIO' -and $_.Class -eq 'USB' } | "
            "Select-Object -First 1; "
            "if ($d) { (Get-PnpDeviceProperty -InstanceId $d.InstanceId "
            "-KeyName 'DEVPKEY_Device_LocationInfo' -ErrorAction SilentlyContinue).Data }"
        )
        try:
            result = subprocess.run(
                ["powershell", "-NoProfile", "-Command", command],
                capture_output=True,
                text=True,
                timeout=3,
                check=False,
            )
        except (OSError, subprocess.SubprocessError):
            return "unknown"
        value = (result.stdout or "").strip().splitlines()
        return value[0].strip() if value and value[0].strip() else "unknown"

    def _open_camera_attempt(
        self, width: int, height: int, fps: float
    ) -> tuple[cv2.VideoCapture | None, np.ndarray | None, int, int]:
        cap = cv2.VideoCapture(self._capture_index, cv2.CAP_DSHOW)
        if not cap.isOpened():
            cap.release()
            return None, None, 0, 0
        cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"MJPG"))
        cap.set(cv2.CAP_PROP_FRAME_WIDTH, width)
        cap.set(cv2.CAP_PROP_FRAME_HEIGHT, height)
        cap.set(cv2.CAP_PROP_FPS, fps)
        frame: np.ndarray | None = None
        for _ in range(20):
            ret, candidate = cap.read()
            if not ret or candidate is None:
                continue
            frame = candidate
            if float(candidate.mean()) >= 5.0:
                break
        if frame is None or float(frame.mean()) < 5.0:
            cap.release()
            return None, None, 0, 0
        actual_w = int(frame.shape[1])
        actual_h = int(frame.shape[0])
        return cap, frame, actual_w, actual_h

    def _activate_capture(
        self,
        cap: cv2.VideoCapture,
        frame: np.ndarray,
        width: int,
        height: int,
        mode: str,
    ) -> None:
        self._capture = cap
        self._source_w = width
        self._source_h = height
        self._fourcc = _fourcc_text(int(cap.get(cv2.CAP_PROP_FOURCC)))
        requested_fps = float(cap.get(cv2.CAP_PROP_FPS) or self._requested_fps)
        self._fps_capture = requested_fps if requested_fps > 0 else 15.0
        self._process_every = 2 if self._fps_capture >= 25.0 else 1
        self._fps_processed = self._fps_capture / self._process_every
        if mode == "4k" and self._fps_processed < 10.0:
            mode = "4k_low_fps"
        elif mode == "4k" and self._process_every == 2:
            mode = "4k_30_processed_15"
        self._mode = mode
        self._camera_info = (width, height, self._capture_index)
        self._fps_started = time.monotonic()
        self._recompute_roi()
        self._update_band_margins(frame)
        self._available = True

    def _open_ffmpeg(
        self, width: int, height: int, fps: float
    ) -> tuple[subprocess.Popen[bytes] | None, np.ndarray | None]:
        executable = shutil.which("ffmpeg")
        if not executable:
            return None, None
        frame_bytes = width * height * 3
        command = [
            executable,
            "-hide_banner",
            "-loglevel",
            "error",
            "-f",
            "dshow",
            "-video_size",
            f"{width}x{height}",
            "-framerate",
            str(int(round(fps))),
            "-i",
            "video=Logitech BRIO",
            "-f",
            "rawvideo",
            "-pix_fmt",
            "bgr24",
            "-",
        ]
        process = subprocess.Popen(
            command,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            bufsize=frame_bytes * 2,
        )
        assert process.stdout is not None
        data = process.stdout.read(frame_bytes)
        if len(data) < frame_bytes:
            process.terminate()
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
            return None, None
        frame = np.frombuffer(data, dtype=np.uint8).reshape(height, width, 3).copy()
        if float(frame.mean()) < 5.0:
            process.terminate()
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
            return None, None
        return process, frame

    def _activate_ffmpeg(
        self,
        process: subprocess.Popen[bytes],
        frame: np.ndarray,
        width: int,
        height: int,
        fps: float,
    ) -> None:
        self._ffmpeg_process = process
        self._capture = None
        self._source_w = width
        self._source_h = height
        self._mode = _mode_for_size(width, height)
        self._fourcc = "FFMPEG"
        self._fps_capture = fps
        self._process_every = 1
        self._fps_processed = fps
        self._fps_started = time.monotonic()
        self._camera_info = (width, height, self._capture_index)
        self._recompute_roi()
        self._update_band_margins(frame)
        self._available = True

    def _open_camera(self) -> bool:
        if not self._enumerated:
            self._candidates = self._enumerate_cameras()
            self._enumerated = True
        self._usb_port = self._probe_usb_port()

        for width, height, fps in (
            (self._requested_w, self._requested_h, self._requested_fps),
            (1920, 1080, 15.0),
        ):
            process, frame = self._open_ffmpeg(width, height, fps)
            if process is not None and frame is not None:
                self._activate_ffmpeg(process, frame, width, height, fps)
                return True

        attempts = [
            (self._requested_w, self._requested_h, self._requested_fps),
            (1920, 1080, 30.0),
            (640, 480, 30.0),
        ]
        best: tuple[cv2.VideoCapture, np.ndarray, int, int, str] | None = None
        best_rank = 0
        ranks = {"4k": 3, "1080p_fallback": 2, "640x480_fallback": 1}
        for width, height, fps in attempts:
            cap, frame, actual_w, actual_h = self._open_camera_attempt(
                width, height, fps
            )
            if cap is None or frame is None:
                continue
            mode = _mode_for_size(actual_w, actual_h)
            rank = ranks.get(mode, 0)
            if rank == 0:
                cap.release()
                continue
            if rank > best_rank:
                if best is not None:
                    best[0].release()
                best = (cap, frame, actual_w, actual_h, mode)
                best_rank = rank
            else:
                cap.release()
            if best_rank == 3:
                break
        if best is None:
            self._last_error = f"cámara {self._capture_index} no abre o no entrega frame"
            return False
        cap, frame, actual_w, actual_h, mode = best
        self._activate_capture(cap, frame, actual_w, actual_h, mode)
        return True

    def _open_source(self) -> bool:
        if self._source is not None:
            source = str(self._source)
            suffix = Path(source).suffix.lower()
            if suffix in {".jpg", ".jpeg", ".png", ".bmp"}:
                try:
                    raw = np.fromfile(source, dtype=np.uint8)
                    image = cv2.imdecode(raw, cv2.IMREAD_COLOR)
                except OSError:
                    image = None
                if image is None:
                    self._last_error = f"no se pudo leer la imagen {source}"
                    return False
                self._still = image
                self._source_w, self._source_h = image.shape[1], image.shape[0]
                self._mode = (
                    "4k"
                    if self._source_w >= 3840 and self._source_h >= 2160
                    else "source"
                )
                self._fourcc = "JPEG"
                self._fps_capture = TARGET_FPS
                self._fps_processed = TARGET_FPS
                self._process_every = 1
                self._fps_started = time.monotonic()
                self._camera_info = (self._source_w, self._source_h, -1)
                self._recompute_roi()
                self._update_band_margins(image)
                self._available = True
                return True
            cap = cv2.VideoCapture(source)
            if not cap.isOpened():
                self._last_error = f"no se pudo abrir el vídeo {source}"
                cap.release()
                return False
            self._capture = cap
            self._source_w = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH))
            self._source_h = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
            self._mode = "source"
            self._fourcc = "MJPG"
            self._fps_capture = float(cap.get(cv2.CAP_PROP_FPS) or TARGET_FPS)
            self._fps_processed = self._fps_capture
            self._process_every = 1
            self._fps_started = time.monotonic()
            self._camera_info = (self._source_w, self._source_h, -1)
            self._recompute_roi()
            self._available = True
            return True

        return self._open_camera()

    def _recompute_roi(self) -> None:
        self._reasons = []
        self._band_edges_px = None
        self._band_margins_px = None
        side = min(self._roi_side, self._source_w, self._source_h)
        if side < CROP_SIZE:
            self._crop_available = False
            self._roi = {}
            self._calibration = "unmeasured"
            self._apt_geometry = False
            self._reasons.append("crop_unavailable")
            self._update_performance_state()
            return
        side = CROP_SIZE
        if self._px_per_cm > 0:
            px_per_cm = self._px_per_cm
            self._calibration = "measured"
        elif self._fov_cm > 0:
            px_per_cm = self._source_h / self._fov_cm
            self._calibration = "derived"
            self._reasons.append("px_per_cm_derived")
        else:
            px_per_cm = self._source_h / 77.0
            self._calibration = "provisional"
            self._reasons.append("px_per_cm_provisional")

        center_px = int(round(self._roi_center_cm * px_per_cm))
        if self._roi_x_center_px > 0:
            x_center = int(round(self._roi_x_center_px))
        else:
            x_center = int(round(self._roi_x_center_norm * self._source_w))
        x = _clamp(x_center - side // 2, 0, self._source_w - side)
        if self._feed_edge == "top":
            y = _clamp(center_px - side // 2, 0, self._source_h - side)
            crop_cm = [round(y / px_per_cm, 1), round((y + side) / px_per_cm, 1)]
            window_y0 = self._roi_y0_cm * px_per_cm
            window_y1 = self._roi_y1_cm * px_per_cm
        else:
            y = _clamp(
                self._source_h - center_px - side // 2,
                0,
                self._source_h - side,
            )
            crop_cm = [
                round((self._source_h - y - side) / px_per_cm, 1),
                round((self._source_h - y) / px_per_cm, 1),
            ]
            window_y0 = self._source_h - self._roi_y1_cm * px_per_cm
            window_y1 = self._source_h - self._roi_y0_cm * px_per_cm

        self._crop_available = True
        self._roi = {
            "x": x,
            "y": y,
            "w": side,
            "h": side,
            "px_per_cm": px_per_cm,
            "crop_cm": crop_cm,
        }
        window_inside = y <= window_y0 and y + side >= window_y1 and 0 <= x <= self._source_w - side
        self._window_inside = bool(window_inside)
        if not window_inside:
            self._reasons.append("window_outside_crop")
        if self._calibration != "measured":
            self._reasons.append("calibration_not_measured")
        if not self._feed_edge_confirmed:
            self._reasons.append("feed_edge_unconfirmed")
        if self._bean_px_typical < 40.0:
            self._reasons.append("bean_px_below_40")
        if self._fps_processed < 10.0 or self._mode == "4k_low_fps":
            self._reasons.append("fps_below_10")
        if self._mode not in {"4k", "4k_30_processed_15"}:
            self._reasons.append(f"mode_{self._mode}")
        self._apt_geometry = (
            self._mode in {"4k", "4k_30_processed_15"}
            and self._calibration == "measured"
            and self._feed_edge_confirmed
            and self._bean_px_typical >= 40.0
            and window_inside
            and self._fps_processed >= 10.0
            and self._band_margins_px is not None
            and all(
                value >= BAND_MARGIN_MIN_PX
                for value in self._band_margins_px.values()
            )
        )
        self._update_performance_state()

    def _update_performance_state(self) -> None:
        if self._domain_test == "passed" and self._macro_f1 >= 0.60:
            self._apt_performance = "passed"
        elif self._domain_test == "failed" or (
            self._domain_test == "passed" and self._macro_f1 < 0.60
        ):
            self._apt_performance = "failed"
        else:
            self._apt_performance = "pending"

    def _detect_band(self, frame: np.ndarray) -> tuple[dict[str, int] | None, dict[str, int] | None]:
        hsv = cv2.cvtColor(frame, cv2.COLOR_BGR2HSV)
        mask = cv2.inRange(
            hsv,
            np.array([35, 80, 80], dtype=np.uint8),
            np.array([95, 255, 255], dtype=np.uint8),
        )
        mask = cv2.morphologyEx(mask, cv2.MORPH_OPEN, np.ones((5, 5), np.uint8))
        contours, _ = cv2.findContours(mask, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)
        if not contours:
            return None, None
        contour = max(contours, key=cv2.contourArea)
        if cv2.contourArea(contour) < 2_000:
            return None, None
        x, _y, w, _h = cv2.boundingRect(contour)
        margin_left = int(x)
        margin_right = int(frame.shape[1] - (x + w))
        return (
            {"left": int(x), "right": int(x + w)},
            {"left": margin_left, "right": margin_right},
        )

    def _update_band_margins(self, frame: np.ndarray) -> None:
        if not self._crop_available:
            return
        x = int(self._roi["x"])
        y = int(self._roi["y"])
        side = int(self._roi["w"])
        crop = frame[y : y + side, x : x + side]
        if crop.shape[0] != side or crop.shape[1] != side:
            return
        edges, margins = self._detect_band(crop)
        self._band_edges_px = edges
        self._band_margins_px = margins
        if margins is None:
            self._apt_geometry = False
            if "band_not_detected" not in self._reasons:
                self._reasons.append("band_not_detected")
        elif any(value < BAND_MARGIN_MIN_PX for value in margins.values()):
            self._apt_geometry = False
            if "band_margin_below_20" not in self._reasons:
                self._reasons.append("band_margin_below_20")
        else:
            self._reasons = [r for r in self._reasons if r not in {"band_not_detected", "band_margin_below_20"}]
            self._apt_geometry = (
                self._mode in {"4k", "4k_30_processed_15"}
                and self._calibration == "measured"
                and self._feed_edge_confirmed
                and self._bean_px_typical >= 40.0
                and self._fps_processed >= 10.0
                and self._window_inside
                and self._roi.get("crop_cm") is not None
            )

    def _run(self) -> None:
        while not self._stop.is_set():
            if (
                self._capture is None
                and self._still is None
                and self._ffmpeg_process is None
            ):
                if not self._open_source():
                    self._available = False
                    self._stop.wait(2.0)
                    continue

            started = time.monotonic()
            if self._still is not None:
                frame = self._still.copy()
            elif self._ffmpeg_process is not None:
                assert self._ffmpeg_process.stdout is not None
                frame_bytes = self._source_w * self._source_h * 3
                data = self._ffmpeg_process.stdout.read(frame_bytes)
                if len(data) < frame_bytes:
                    self._ffmpeg_process.terminate()
                    try:
                        self._ffmpeg_process.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        self._ffmpeg_process.kill()
                    self._ffmpeg_process = None
                    self._available = False
                    self._last_error = "ffmpeg sin frames"
                    self._stop.wait(2.0)
                    continue
                frame = np.frombuffer(data, dtype=np.uint8).reshape(
                    self._source_h, self._source_w, 3
                ).copy()
            else:
                assert self._capture is not None
                ret, frame = self._capture.read()
                if (not ret or frame is None) and self._source is not None:
                    self._capture.set(cv2.CAP_PROP_POS_FRAMES, 0)
                    ret, frame = self._capture.read()
                if not ret or frame is None:
                    self._capture.release()
                    self._capture = None
                    self._available = False
                    self._last_error = "fuente sin frames"
                    self._stop.wait(2.0)
                    continue

            self._read_counter += 1
            if self._process_every > 1 and self._read_counter % self._process_every != 0:
                elapsed = time.monotonic() - started
                self._stop.wait(max(0.0, (1.0 / max(self._fps_capture, 1.0)) - elapsed))
                continue

            try:
                full = _letterbox(frame)
                jpeg_full = _encode_jpeg(full)
                jpeg_crop: bytes | None = None
                if self._crop_available and self._roi:
                    x = int(self._roi["x"])
                    y = int(self._roi["y"])
                    side = int(self._roi["w"])
                    crop = frame[y : y + side, x : x + side]
                    if crop.shape[0] == side and crop.shape[1] == side:
                        jpeg_crop = _encode_jpeg(crop)
                        if self._frame_counter % 15 == 0:
                            self._update_band_margins(frame)
            except cv2.error as exc:
                self._last_error = f"encode: {exc}"
                self._stop.wait(0.5)
                continue
            if jpeg_full is None:
                self._last_error = "imencode falló"
                continue

            with self._lock:
                self._frame_counter += 1
                captured = CapturedFrame(
                    frame_id=self._frame_counter,
                    ts_ms=_now_ms(),
                    mono_ns=time.monotonic_ns(),
                    jpeg_full=jpeg_full,
                    jpeg_crop=jpeg_crop,
                    roi=dict(self._roi),
                )
                self._ring.append(captured)
            self._available = True
            self._last_error = None
            elapsed_total = time.monotonic() - self._fps_started
            if elapsed_total > 0.5:
                self._fps_processed = self._frame_counter / elapsed_total
            if self._sender is not None:
                self._sender.enqueue(captured)

            elapsed = time.monotonic() - started
            self._stop.wait(max(0.0, (1.0 / max(self._fps_capture, 1.0)) - elapsed))

        if self._capture is not None:
            self._capture.release()
            self._capture = None

    async def mjpeg_stream(self, request: Any, crop: bool = False) -> AsyncIterator[bytes]:
        while not await request.is_disconnected():
            if not self._available:
                break
            jpeg = self.latest_jpeg(crop=crop)
            if jpeg is not None:
                yield (
                    b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                    + str(len(jpeg)).encode("ascii")
                    + b"\r\n\r\n"
                    + jpeg
                    + b"\r\n"
                )
            await asyncio.sleep(1.0 / TARGET_FPS)

    def make_thumbnail(
        self,
        event_id: str,
        frame_id: int,
        class_name: str,
        score: float,
        result: str,
        bbox: list[float],
    ) -> str | None:
        jpeg = self.lookup(frame_id)
        if jpeg is None:
            return None
        image = cv2.imdecode(np.frombuffer(jpeg, dtype=np.uint8), cv2.IMREAD_COLOR)
        if image is None:
            return None
        thumb = cv2.resize(image, (THUMB_SIZE, THUMB_SIZE), interpolation=cv2.INTER_AREA)
        x1, y1, x2, y2 = [int(round(float(v) * 0.5)) for v in bbox]
        x1 = max(0, min(THUMB_SIZE - 1, x1))
        y1 = max(0, min(THUMB_SIZE - 1, y1))
        x2 = max(0, min(THUMB_SIZE - 1, x2))
        y2 = max(0, min(THUMB_SIZE - 1, y2))
        color = (
            (0, 220, 0)
            if result == "maduro"
            else (0, 0, 255)
            if result == "rechazo"
            else (0, 200, 255)
        )
        cv2.rectangle(thumb, (x1, y1), (x2, y2), color, 2)
        label = f"{class_name} {score:.2f} {result}"
        cv2.putText(
            thumb,
            label,
            (8, 22),
            cv2.FONT_HERSHEY_SIMPLEX,
            0.55,
            (255, 255, 255),
            2,
            cv2.LINE_AA,
        )
        path = self._frames_dir / f"{_safe_name(event_id)}.jpg"
        encoded = _encode_jpeg(thumb)
        if encoded is None:
            return None
        try:
            path.write_bytes(encoded)
        except OSError:
            return None
        return str(path)

    def prune_thumbnails(self, max_files: int = 1000) -> list[str]:
        files = sorted(
            self._frames_dir.glob("*.jpg"), key=lambda path: path.stat().st_mtime
        )
        removed: list[str] = []
        for path in files[: max(0, len(files) - max_files)]:
            removed.append(str(path))
            try:
                path.unlink()
            except OSError:
                pass
        return removed
