#!/usr/bin/env python3
"""Dependency-free mobile HTTP to fixed ADB stdin protocol bridge."""
from __future__ import annotations

import argparse
import hmac
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs

from gallery_backup import backup_snapshot
from protocol import parse_snapshot_export, parse_target_list

HERE = Path(__file__).resolve().parent

_ALIAS = re.compile(r"^[A-Za-z0-9_-]{1,16}$")
_ID = re.compile(r"^[1-9][0-9]{0,9}$")
_MAX_FORM_BODY = 1024
_PHOTO_BYTES = 320 * 320 * 3
_PHOTO_BATCH_BYTES = 5 * _PHOTO_BYTES
_REMOTE_PHOTO = "/tmp/fr-face-recognition/photo-import.rgb"


class PhotoResultUnknown(Exception):
    """The command was sent, but its board result could not be established."""


class MutationBlocked(Exception):
    """Writes are blocked until the operator reconciles authoritative state."""


class BridgeState:
    def __init__(self, adb, token: str):
        self.adb = adb
        self.token = token
        # Empty token means authentication was not enabled by the PC operator.
        self.mutation_lock = threading.Lock()
        self.blocked = False

    def check_reply(self, output: str) -> str:
        if (output.startswith(("ERR SAVE_UNCERTAIN", "ERR READ_ONLY")) or
                "gallery_mode=RECOVERY_READ_ONLY" in output or
                "reason=SAVE_UNCERTAIN" in output or "reason=READ_ONLY" in output):
            self.blocked = True
        return output

    def generation_for_mutation(self) -> int:
        if self.blocked:
            raise MutationBlocked()
        return self.adb.prepare_mutation()

    def mutate(self, command: str) -> str:
        with self.mutation_lock:
            generation = self.generation_for_mutation()
            try:
                return self.check_reply(self.adb.raw(f"{command} expected_generation={generation}"))
            except (subprocess.TimeoutExpired, RuntimeError, OSError) as exc:
                self.blocked = True
                # Readback is diagnostic, never an automatic replay or proof of attribution.
                try:
                    self.adb.raw("LIST")
                except Exception:
                    pass
                raise PhotoResultUnknown() from exc

    def import_photo(self, person_id: str, alias: str, rgb_batch: bytes) -> str:
        with self.mutation_lock:
            generation = self.generation_for_mutation()
            self.adb.upload_photo(rgb_batch)
            cleanup_photo = True
            try:
                try:
                    return self.check_reply(self.adb.raw(
                        f"PHOTO_IMPORT {person_id} {alias} expected_generation={generation}"))
                except (subprocess.TimeoutExpired, RuntimeError, OSError) as exc:
                    # Never replay a mutation after losing its reply.
                    try:
                        gallery = parse_target_list(self.adb.raw("LIST"))
                        person = next((row for row in gallery.rows
                                       if row.person_id == int(person_id)), None)
                        if (gallery.generation > generation and person is not None and
                                person.alias == alias and person.samples == 5):
                            return (f"OK PHOTO_ALREADY_REGISTERED generation={gallery.generation} "
                                    f"id={person_id} samples=5\n")
                    except Exception:
                        pass
                    cleanup_photo = False  # Board may still be reading the uploaded batch.
                    self.blocked = True
                    raise PhotoResultUnknown() from exc
            finally:
                if cleanup_photo:
                    try:
                        self.adb.remove_photo()
                    except (subprocess.TimeoutExpired, RuntimeError, OSError) as exc:
                        sys.stderr.write(f"[fr-bridge] photo cleanup: {type(exc).__name__}\n")


class LiveAdb:
    def __init__(self, serial: str, remote_frctl: str, backup_dir: Path, adb="adb"):
        if not re.fullmatch(r"/[A-Za-z0-9_./-]+", remote_frctl):
            raise ValueError("remote frctl must be a shell-safe absolute path")
        self.serial = serial
        self.remote_frctl = remote_frctl
        self.backup_dir = backup_dir
        self.adb = adb

    def raw(self, command: str) -> str:
        if not command or command != command.strip() or any(c in command for c in "\r\n\x00"):
            raise ValueError("protocol request must be one non-empty line")
        remote = f"stty -echo; exec {self.remote_frctl} --stdin"
        completed = subprocess.run(
            [self.adb, "-s", self.serial, "shell", remote],
            input=command + "\n", shell=False, text=True,
            capture_output=True,
            timeout=120 if command.startswith("PHOTO_IMPORT ") else 5,
            check=False,
        )
        if completed.returncode:
            detail = (completed.stderr or completed.stdout).strip()
            raise RuntimeError(detail or f"adb exit {completed.returncode}")
        text = completed.stdout.replace("\r\r\n", "\n").replace("\r\n", "\n")
        lines = [line for line in text.splitlines() if line]
        if lines and lines[0] == command:
            lines.pop(0)
        output = "\n".join(lines)
        if output:
            output += "\n"
        if not output.startswith(("OK ", "ERR ")):
            raise RuntimeError("invalid board protocol response")
        return output

    def prepare_mutation(self) -> int:
        output = self.raw("SNAPSHOT EXPORT")
        if output.startswith(("ERR SAVE_UNCERTAIN", "ERR READ_ONLY")):
            raise MutationBlocked()
        snapshot = parse_snapshot_export(output)
        record = backup_snapshot(snapshot, self.backup_dir, self.serial)
        return record.generation

    def upload_photo(self, rgb_batch: bytes) -> None:
        if len(rgb_batch) != _PHOTO_BATCH_BYTES:
            raise ValueError("photo RGB batch size mismatch")
        descriptor, name = tempfile.mkstemp(prefix="fr-photo-", suffix=".rgb")
        try:
            with os.fdopen(descriptor, "wb") as file:
                file.write(rgb_batch)
                file.flush()
                os.fsync(file.fileno())
            completed = subprocess.run(
                [self.adb, "-s", self.serial, "push", name, _REMOTE_PHOTO],
                shell=False, capture_output=True, timeout=15, check=False,
            )
            if completed.returncode:
                detail = (completed.stderr or completed.stdout).decode(
                    "utf-8", "replace").strip()
                raise RuntimeError(detail or f"adb exit {completed.returncode}")
        finally:
            try:
                os.unlink(name)
            except OSError:
                pass

    def remove_photo(self) -> None:
        subprocess.run(
            [self.adb, "-s", self.serial, "shell", "rm", "-f", _REMOTE_PHOTO],
            shell=False, capture_output=True, timeout=5, check=False,
        )


class Handler(BaseHTTPRequestHandler):
    server_version = "FRMobileBridge/1"

    def log_message(self, fmt, *args):
        sys.stderr.write("[fr-bridge] " + fmt % args + "\n")

    def send_bytes(self, status: int, body: bytes, content_type="text/plain; charset=utf-8"):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.end_headers()
        self.wfile.write(body)

    def authorized(self) -> bool:
        supplied = self.headers.get("X-FR-Token", "")
        return not self.server.state.token or hmac.compare_digest(
            supplied.encode(), self.server.state.token.encode())

    def require_auth(self) -> bool:
        if self.authorized():
            return True
        self.send_bytes(401, b"ERR UNAUTHORIZED\n")
        return False

    def do_GET(self):
        if self.path == "/":
            try:
                body = self.server.page.read_bytes()
            except OSError:
                self.send_bytes(500, b"ERR PAGE_UNAVAILABLE\n")
                return
            self.send_bytes(200, body, "text/html; charset=utf-8")
            return
        routes = {
            "/api/status": "STATUS",
            "/api/persons": "LIST",
            "/api/enrollment": "ENROLL_STATUS",
        }
        command = routes.get(self.path)
        if command is None:
            self.send_bytes(404, b"ERR NOT_FOUND\n")
            return
        if not self.require_auth():
            return
        try:
            output = self.server.state.check_reply(self.server.state.adb.raw(command))
            self.send_bytes(200, output.encode())
        except Exception as exc:
            self.send_bytes(502, f"ERR TRANSPORT {type(exc).__name__}\n".encode())

    def read_form(self):
        if self.headers.get("Transfer-Encoding"):
            self.send_bytes(400, b"ERR CHUNKED_UNSUPPORTED\n")
            return None
        raw_length = self.headers.get("Content-Length", "")
        if not raw_length.isdecimal():
            self.send_bytes(411, b"ERR LENGTH_REQUIRED\n")
            return None
        length = int(raw_length)
        if length > _MAX_FORM_BODY:
            self.send_bytes(413, b"ERR TOO_LARGE\n")
            return None
        try:
            decoded = self.rfile.read(length).decode("ascii")
            values = parse_qs(decoded, keep_blank_values=True, strict_parsing=True)
        except (UnicodeError, ValueError):
            self.send_bytes(400, b"ERR BAD_FORM\n")
            return None
        if any(len(items) != 1 for items in values.values()):
            self.send_bytes(400, b"ERR BAD_FORM\n")
            return None
        return {key: items[0] for key, items in values.items()}

    def import_photo(self):
        person_id = self.headers.get("X-FR-Person-ID", "")
        alias = self.headers.get("X-FR-Alias", "")
        raw_length = self.headers.get("Content-Length", "")
        if (self.headers.get("Transfer-Encoding") or
                self.headers.get("Content-Type") != "application/octet-stream" or
                not raw_length.isdecimal() or int(raw_length) > _PHOTO_BATCH_BYTES):
            self.send_bytes(400, b"ERR BAD_PHOTO_REQUEST\n")
            return
        length = int(raw_length)
        rgb = self.rfile.read(length)
        if (length != _PHOTO_BATCH_BYTES or len(rgb) != _PHOTO_BATCH_BYTES or
                not _ID.fullmatch(person_id) or not _ALIAS.fullmatch(alias)):
            self.send_bytes(400, b"ERR PHOTO_BATCH_REQUIRES_FIVE_FRAMES\n")
            return
        try:
            output = self.server.state.import_photo(person_id, alias, rgb)
            self.send_bytes(200 if output.startswith("OK ") else 409,
                            output.encode())
        except PhotoResultUnknown:
            self.send_bytes(202, b"ERR PHOTO_RESULT_UNKNOWN CHECK_PERSON_LIST_DO_NOT_RETRY\n")
        except MutationBlocked:
            self.send_bytes(409, b"ERR READ_ONLY RECONCILE_BEFORE_RESTART\n")
        except Exception as exc:
            self.send_bytes(502, f"ERR TRANSPORT {type(exc).__name__}\n".encode())

    def do_POST(self):
        if not self.require_auth():
            return
        if self.path == "/api/photo/import":
            self.import_photo()
            return
        form = self.read_form()
        if form is None:
            return
        route_fields = {
            "/api/enrollment/start": ("enroll", {"person_id", "alias"}),
            "/api/enrollment/cancel": ("cancel", set()),
            "/api/person/rename": ("rename", {"person_id", "alias"}),
            "/api/person/enable": ("enable", {"person_id"}),
            "/api/person/disable": ("disable", {"person_id"}),
            "/api/person/delete": ("delete", {"person_id"}),
        }
        entry = route_fields.get(self.path)
        if entry is None:
            self.send_bytes(404, b"ERR NOT_FOUND\n")
            return
        action, fields = entry
        if set(form) != fields:
            self.send_bytes(400, b"ERR BAD_FIELDS\n")
            return
        person_id = form.get("person_id", "")
        alias = form.get("alias", "")
        if fields and "person_id" in fields and not _ID.fullmatch(person_id):
            self.send_bytes(400, b"ERR BAD_PERSON_ID\n")
            return
        if "alias" in fields and not _ALIAS.fullmatch(alias):
            self.send_bytes(400, b"ERR BAD_ALIAS\n")
            return
        commands = {
            "enroll": f"ENROLL_BEGIN {person_id} {alias} 5",
            "cancel": "ENROLL_CANCEL",
            "rename": f"RENAME {person_id} {alias}",
            "enable": f"ENABLE {person_id}",
            "disable": f"DISABLE {person_id}",
            "delete": f"DELETE {person_id}",
        }
        try:
            output = self.server.state.mutate(commands[action])
            status = 200 if output.startswith("OK ") else 409
            self.send_bytes(status, output.encode())
        except PhotoResultUnknown:
            self.send_bytes(202, b"ERR MUTATION_RESULT_UNKNOWN CHECK_PERSON_LIST_DO_NOT_RETRY\n")
        except MutationBlocked:
            self.send_bytes(409, b"ERR READ_ONLY RECONCILE_BEFORE_RESTART\n")
        except Exception as exc:
            self.send_bytes(502, f"ERR TRANSPORT {type(exc).__name__}\n".encode())


def create_server(host: str, port: int, state: BridgeState, page: Path):
    server = ThreadingHTTPServer((host, port), Handler)
    server.state = state
    server.page = Path(page)
    return server


def main():
    parser = argparse.ArgumentParser(
        description="FR mobile enrollment host bridge (Python stdlib + ADB)")
    parser.add_argument(
        "--bind", "--listen", dest="bind", default="127.0.0.1",
        help="listen address; LAN access must be explicitly enabled")
    parser.add_argument("--port", type=int, default=8080, help="HTTP port (default: 8080)")
    parser.add_argument("--serial", required=True, help="explicit ADB device serial")
    parser.add_argument("--adb", default="adb", help="ADB executable path (default: adb)")
    parser.add_argument(
        "--remote-frctl", default="/usr/local/bin/frctl",
        help="board frctl path (default: /usr/local/bin/frctl)")
    parser.add_argument(
        "--backup-dir", type=Path,
        default=Path.home() / ".fr-mobile-web" / "backups",
        help="private host snapshot directory (default: ~/.fr-mobile-web/backups)")
    parser.add_argument(
        "--token", default="",
        help="optional management token; empty disables authentication")
    args = parser.parse_args()
    token = args.token
    adb = LiveAdb(args.serial, args.remote_frctl, args.backup_dir, args.adb)
    server = create_server(
        args.bind, args.port, BridgeState(adb, token), HERE / "index.html")
    print(f"FR mobile bridge: http://{args.bind}:{server.server_port}/", flush=True)
    print(
        "Authentication: enabled" if token
        else "Authentication: disabled (trusted access only)", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
