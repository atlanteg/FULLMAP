#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Deliver completed FULLMAP reports to a configured private Telegram chat."""

import http.client
import io
import json
import os
import re
import secrets
import time
import urllib.parse
import zipfile
from pathlib import Path

REPORT_ID = re.compile(r"[a-f0-9]{32}")
REPORT_LIMIT = 16 * 1024 * 1024
RETRY_FILE = "telegram-retry.json"
SENT_FILE = ".telegram-sent.json"


class TelegramError(Exception):
    def __init__(self, status, wait=0):
        self.status = status
        self.wait = wait


def read_config(path):
    config = json.loads(path.read_text(encoding="utf-8"))
    token = config["bot_token"]
    chat = str(config["chat_id"])
    since = config["send_after"]
    if (not isinstance(token, str) or not re.fullmatch(r"[0-9]{1,14}:[A-Za-z0-9_-]{20,128}", token)
            or not re.fullmatch(r"[1-9][0-9]{0,15}", chat) or type(since) is not int or since <= 0):
        raise ValueError("Invalid Telegram configuration")
    return token, int(chat), since


class Telegram:
    def __init__(self, token, chat):
        self.token = token
        self.chat = chat

    def request(self, method, body, content_type):
        connection = http.client.HTTPSConnection("api.telegram.org", timeout=30)
        try:
            connection.request("POST", f"/bot{self.token}/{method}", body, {"Content-Type": content_type})
            response = connection.getresponse()
            raw = response.read(65537)
            if len(raw) > 65536:
                raise TelegramError(0)
            try:
                value = json.loads(raw)
            except ValueError:
                raise TelegramError(response.status) from None
            if response.status != 200 or not isinstance(value, dict) or value.get("ok") is not True:
                parameters = value.get("parameters", {}) if isinstance(value, dict) else {}
                delay = parameters.get("retry_after", 0) if isinstance(parameters, dict) else 0
                raise TelegramError(response.status, delay if type(delay) is int and delay > 0 else 0)
            result = value.get("result")
            if not isinstance(result, dict):
                raise TelegramError(0)
            return result
        finally:
            connection.close()

    def check_chat(self):
        body = urllib.parse.urlencode({"chat_id": self.chat}).encode()
        chat = self.request("getChat", body, "application/x-www-form-urlencoded")
        if chat.get("id") != self.chat or chat.get("type") != "private":
            raise ValueError("Telegram destination must be the configured private chat")

    def send(self, report, data):
        boundary = secrets.token_hex(16)
        caption = "FULLMAP " + report[:16]
        fields = {"chat_id": str(self.chat), "caption": caption}
        head = b"".join(
            f'--{boundary}\r\nContent-Disposition: form-data; name="{name}"\r\n\r\n{value}\r\n'.encode()
            for name, value in fields.items()
        )
        head += (f'--{boundary}\r\nContent-Disposition: form-data; name="document"; '
                 f'filename="{caption.replace(" ", "-")}.zip"\r\nContent-Type: application/zip\r\n\r\n').encode()
        body = head + data + f"\r\n--{boundary}--\r\n".encode()
        result = self.request("sendDocument", body, f"multipart/form-data; boundary={boundary}")
        if (result.get("chat", {}).get("id") != self.chat or result.get("chat", {}).get("type") != "private"
                or type(result.get("message_id")) is not int):
            raise TelegramError(0)
        return result["message_id"]


def atomic_json(path, value):
    temp = path.with_name(path.name + ".tmp")
    fd = os.open(temp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as file:
        json.dump(value, file, separators=(",", ":"))
        file.flush()
        os.fsync(file.fileno())
    temp.replace(path)
    fd = os.open(path.parent, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def package(folder):
    archive = folder / "logs.tar.gz"
    if not 3 <= archive.stat().st_size <= REPORT_LIMIT:
        raise ValueError("Invalid FULLMAP archive size")
    buffer = io.BytesIO()
    # Keep the original compressed report intact. A public upload is never extracted.
    with zipfile.ZipFile(buffer, "w", compression=zipfile.ZIP_STORED) as output:
        output.write(archive, "logs.tar.gz")
        output.write(folder / "report.json", "report.json")
    return buffer.getvalue()


def pending_reports(root, since):
    for folder in sorted(root.iterdir()):
        if not REPORT_ID.fullmatch(folder.name) or not folder.is_dir() or (folder / SENT_FILE).exists():
            continue
        try:
            metadata = json.loads((folder / "report.json").read_text(encoding="utf-8"))
            if type(metadata.get("receivedAt")) is int and metadata["receivedAt"] >= since:
                yield folder
        except (OSError, ValueError):
            print("FULLMAP Telegram: unreadable report " + folder.name[:16], flush=True)


def deliver(root, bot, since):
    retry_file = root.parent / RETRY_FILE
    if retry_file.exists():
        retry = json.loads(retry_file.read_text(encoding="utf-8"))
        if retry["until"] > time.time():
            return
    else:
        retry = {"failures": 0}
    folders = list(pending_reports(root, since))
    if not folders:
        return
    try:
        bot.check_chat()
        for folder in folders[:3]:
            try:
                document = package(folder)
            except (OSError, ValueError):
                print("FULLMAP Telegram: cannot package report " + folder.name[:16], flush=True)
                continue
            message = bot.send(folder.name, document)
            atomic_json(folder / SENT_FILE, {"message_id": message, "sentAt": int(time.time())})
            print("FULLMAP Telegram: delivered " + folder.name[:16], flush=True)
        if retry_file.exists():
            retry_file.unlink()
    except (OSError, http.client.HTTPException, TelegramError, ValueError) as err:
        failures = retry["failures"] + 1
        backoff = [30, 120, 600][min(failures - 1, 2)]
        if isinstance(err, TelegramError):
            if err.status in (400, 401, 403, 404):
                backoff = 3600
            backoff = max(backoff, err.wait)
        elif isinstance(err, ValueError):
            backoff = 3600
        atomic_json(retry_file, {"until": int(time.time()) + backoff, "failures": failures})
        print("FULLMAP Telegram: delivery deferred", flush=True)


def main():
    directory = Path(os.environ["CREDENTIALS_DIRECTORY"])
    root = Path(os.environ["FULLMAP_REPORTS_DIR"])
    token, chat, since = read_config(directory / "telegram.json")
    deliver(root, Telegram(token, chat), since)


if __name__ == "__main__":
    try:
        main()
    except (KeyError, OSError, ValueError):
        raise SystemExit("FULLMAP Telegram: private configuration or report storage is unavailable") from None
