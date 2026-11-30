#!/usr/bin/env python3
"""Send JPEG frames to the CafeSort luckyfox TCP 5000 protocol.

No third-party dependencies. The wire format is:
    uint32_be length | uint8 version | uint64_be frame_id | uint64_be ts_ms | JPEG
where length = 17 + len(jpeg).
"""

import argparse
import socket
import struct
import sys
import time
from pathlib import Path

FRAME_VERSION = 1
FRAME_POST_LENGTH = 17


def build_frame(jpeg: bytes, frame_id: int, ts_ms: int) -> bytes:
    length = FRAME_POST_LENGTH + len(jpeg)
    header = struct.pack(">IBQQ", length, FRAME_VERSION, frame_id, ts_ms)
    if len(header) != 4 + FRAME_POST_LENGTH:
        raise RuntimeError("internal header size mismatch")
    return header + jpeg


def send_all(sock: socket.socket, data: bytes) -> None:
    view = memoryview(data)
    while view:
        sent = sock.send(view)
        if sent <= 0:
            raise ConnectionError("socket closed while sending")
        view = view[sent:]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.137.2")
    parser.add_argument("--port", type=int, default=5000)
    parser.add_argument("--image", required=True)
    parser.add_argument("--frames", type=int, default=1)
    parser.add_argument("--id-start", type=int, default=1)
    parser.add_argument("--delay-ms", type=float, default=0.0)
    parser.add_argument("--fps", type=float, default=0.0,
                        help="frame rate; 0 means no delay")
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--reconnect-after", type=int, default=0,
                        help="close and reconnect after N frames (0 = never)")
    parser.add_argument("--reconnect-delay-ms", type=float, default=200.0)
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    if args.frames <= 0:
        parser.error("--frames must be positive")
    if args.port <= 0 or args.port > 65535:
        parser.error("--port out of range")

    jpeg = Path(args.image).read_bytes()
    if not jpeg:
        print("empty JPEG", file=sys.stderr)
        return 2

    sock = None
    frame_id = args.id_start
    try:
        for index in range(args.frames):
            if sock is None:
                sock = socket.create_connection((args.host, args.port),
                                                timeout=args.timeout)
                sock.settimeout(args.timeout)
            ts_ms = int(time.time() * 1000)
            send_all(sock, build_frame(jpeg, frame_id, ts_ms))
            if not args.quiet:
                print(f"sent frame_id={frame_id} ts_ms={ts_ms} bytes={len(jpeg)}")
            frame_id += 1
            if args.fps > 0:
                time.sleep(1.0 / args.fps)
            elif args.delay_ms > 0:
                time.sleep(args.delay_ms / 1000.0)
            if args.reconnect_after and (index + 1) % args.reconnect_after == 0:
                sock.close()
                sock = None
                if args.reconnect_delay_ms > 0:
                    time.sleep(args.reconnect_delay_ms / 1000.0)
    except (OSError, ConnectionError) as exc:
        print(f"frame_gen: {exc}", file=sys.stderr)
        return 1
    finally:
        if sock is not None:
            sock.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
