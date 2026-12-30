#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Private storage for bounded, resumable FULLMAP diagnostic reports."""

import hashlib
import json
import os
import re
import shutil
import stat
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

UPLOAD_PATH = "/v1/fullmap/reports"
MAX_CHUNK = 6 * 1024
MAX_BYTES = 16 * 1024 * 1024
MAX_COMPLETE = 64
MAX_PARTIAL = 12
PARTIAL_TTL = 7 * 86400
HEX_ID = re.compile(r"[a-f0-9]{32}")
GZIP = b"\x1f\x8b\x08"


def sync_directory(directory):
    fd = os.open(directory, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def write_metadata(directory, metadata):
    temporary = directory / "report.tmp"
    fd = os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as file:
        json.dump(metadata, file, separators=(",", ":"))
        file.flush()
        os.fsync(file.fileno())
    temporary.replace(directory / "report.json")
    sync_directory(directory)


def identity(headers):
    vin = headers.get("X-Fullmap-Vin", "")
    upload_id = headers.get("X-Fullmap-Upload", "")
    sha = headers.get("X-Fullmap-Sha256", "")
    positions = re.fullmatch(r"bytes (\d{1,8})-(\d{1,8})/(\d{1,8})", headers.get("Content-Range", ""))
    length = headers.get("Content-Length", "")
    if (headers.get("Transfer-Encoding") or headers.get("Content-Type") != "application/octet-stream" or
            not re.fullmatch(r"\d{1,5}", length) or not positions or not HEX_ID.fullmatch(upload_id) or
            not re.fullmatch(r"[a-f0-9]{64}", sha) or not re.fullmatch(r"[A-HJ-NPR-Z0-9]{17}", vin) or vin == "0" * 17):
        return None
    start, end, size = map(int, positions.groups())
    if not (0 <= start <= end < size <= MAX_BYTES and size >= 3 and end - start + 1 == int(length)):
        return None
    return upload_id, start, int(length), {"vin": vin, "sha256": sha, "bytes": size}


class Storage:
    def __init__(self, path):
        self.root = Path(path)
        self.root.mkdir(mode=0o700, parents=True, exist_ok=True)
        attrs = self.root.lstat()
        if not stat.S_ISDIR(attrs.st_mode) or stat.S_IMODE(attrs.st_mode) != 0o700 or attrs.st_uid != os.getuid():
            raise ValueError("Report storage must be a private directory owned by the receiver")
        self.lock = threading.Lock()
        self.cleaned = 0

    def begin(self, pending, metadata):
        now = time.time()
        entries = list(self.root.iterdir())
        partials = [entry for entry in entries if entry.name.startswith(".pending-") and
                    HEX_ID.fullmatch(entry.name[len(".pending-"):])]
        if now - self.cleaned > 3600:
            for old in partials[:]:
                if old.stat().st_mtime < now - PARTIAL_TTL:
                    shutil.rmtree(old)
                    partials.remove(old)
            self.cleaned = now
        completed = sum(bool(HEX_ID.fullmatch(entry.name)) for entry in entries)
        if len(partials) >= MAX_PARTIAL or completed + len(partials) >= MAX_COMPLETE:
            return False
        pending.mkdir(mode=0o700, exist_ok=True)
        write_metadata(pending, metadata)
        sync_directory(self.root)
        return True

    def accept(self, upload_id, start, data, metadata):
        with self.lock:
            final = self.root / upload_id
            pending = self.root / (".pending-" + upload_id)
            active = final if final.exists() else pending
            manifest = active / "report.json"
            if manifest.exists():
                existing = json.loads(manifest.read_text(encoding="utf-8"))
                if any(existing.get(key) != value for key, value in metadata.items()):
                    return 409, {}
            elif start:
                return 409, {"next": 0}
            elif not self.begin(pending, metadata):
                return 507, {}

            archive = active / "logs.tar.gz"
            offset = archive.stat().st_size if archive.exists() else 0
            if start > offset:
                return 409, {"next": offset}
            overlaps = min(max(0, offset - start), len(data))
            fd = os.open(archive, os.O_RDWR | os.O_CREAT, 0o600)
            with os.fdopen(fd, "r+b") as file:
                file.seek(start)
                if file.read(overlaps) != data[:overlaps]:
                    return 409, {}
                if overlaps < len(data):
                    file.write(data[overlaps:])
                    file.flush()
                    os.utime(active, None)
                offset = max(offset, start + len(data))
                if active == pending:
                    os.fsync(file.fileno())
                if offset < metadata["bytes"]:
                    sync_directory(active)
                    return 202, {"next": offset}
                if active == final:
                    return 200, {"next": offset, "id": upload_id[:16]}
                file.seek(0)
                digest = hashlib.sha256()
                if file.read(3) != GZIP:
                    digest = None
                if digest is not None:
                    file.seek(0)
                    for block in iter(lambda: file.read(65536), b""):
                        digest.update(block)
                if digest is None or digest.hexdigest() != metadata["sha256"]:
                    shutil.rmtree(pending)
                    sync_directory(self.root)
                    return 422, {}
            write_metadata(pending, dict(metadata, receivedAt=int(time.time())))
            pending.rename(final)
            sync_directory(self.root)
            return 201, {"next": offset, "id": upload_id[:16]}


def make_handler(storage):
    slots = threading.BoundedSemaphore(8)

    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        timeout = 15

        def log_message(self, *_):
            pass

        def reply(self, status, value):
            data = json.dumps(value, separators=(",", ":")).encode("ascii")
            self.close_connection = True
            try:
                self.send_response_only(status)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Cache-Control", "no-store")
                self.send_header("Connection", "close")
                if status in (429, 507):
                    self.send_header("Retry-After", "600" if status == 507 else "30")
                self.end_headers()
                self.wfile.write(data)
            except OSError:
                pass

        def do_GET(self):
            self.reply(404, {})

        def do_POST(self):
            if self.path != UPLOAD_PATH:
                return self.reply(404, {})
            fields = identity(self.headers)
            if fields is None:
                return self.reply(400, {})
            upload_id, start, length, meta = fields
            if length > MAX_CHUNK:
                return self.reply(413, {})
            if not slots.acquire(blocking=False):
                return self.reply(429, {})
            try:
                data = self.rfile.read(length)
                if len(data) == length:
                    self.reply(*storage.accept(upload_id, start, data, meta))
                else:
                    self.reply(400, {})
            except (OSError, ValueError):
                self.reply(507, {})
            finally:
                slots.release()

    return Handler


if __name__ == "__main__":
    reports = Storage(os.environ["FULLMAP_REPORTS_DIR"])
    port = int(os.environ.get("FULLMAP_REPORT_PORT", "8745"))
    with ThreadingHTTPServer(("127.0.0.1", port), make_handler(reports)) as server:
        server.serve_forever()
