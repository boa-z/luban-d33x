"""Strict parsers for the frctl stdin line protocol."""
from dataclasses import dataclass
import base64
import hashlib
import re


class ProtocolError(ValueError):
    pass


_TOKEN = re.compile(r"^[^\x00-\x20\x7f]+$")


@dataclass(frozen=True)
class Response:
    ok: bool
    kind: str
    tokens: tuple[str, ...]
    fields: dict[str, str]
    raw: str
    progress: tuple[int, int] | None = None


@dataclass(frozen=True)
class Status:
    state: str
    generation: int
    model_fingerprint: str
    count: int


@dataclass(frozen=True)
class Target:
    person_id: int
    alias: str
    enabled: bool
    samples: int
    model_fingerprint: str

    def tree_values(self):
        return (self.person_id, self.alias, "yes" if self.enabled else "no",
                self.samples, self.model_fingerprint)


@dataclass(frozen=True)
class TargetList:
    generation: int
    rows: tuple[Target, ...]


def _lines(text: str) -> list[str]:
    if not isinstance(text, str) or not text.endswith("\n") or "\r" in text or "\x00" in text:
        raise ProtocolError("response must be LF-terminated text")
    lines = text[:-1].split("\n")
    if not lines or any(not line for line in lines):
        raise ProtocolError("empty protocol line")
    return lines


def _tokens(line: str) -> list[str]:
    parts = line.split(" ")
    if any(not part or not _TOKEN.fullmatch(part) for part in parts):
        raise ProtocolError("invalid protocol token")
    return parts


def _fields(tokens: list[str]) -> dict[str, str]:
    result: dict[str, str] = {}
    for token in tokens:
        if "=" in token:
            key, value = token.split("=", 1)
            if not key or not value or key in result:
                raise ProtocolError("invalid or duplicate field")
            result[key] = value
    return result


def _integer(fields: dict[str, str], name: str) -> int:
    value = fields.get(name, "")
    if not value.isascii() or not value.isdecimal():
        raise ProtocolError(f"invalid {name}")
    return int(value)


def parse_response(text: str) -> Response:
    lines = _lines(text)
    if len(lines) != 1:
        raise ProtocolError("expected one response line")
    parts = _tokens(lines[0])
    if len(parts) < 2 or parts[0] not in ("OK", "ERR"):
        raise ProtocolError("invalid response prefix")
    fields = _fields(parts[2:])
    progress = None
    if "accepted" in fields and "required" in fields:
        progress = (_integer(fields, "accepted"), _integer(fields, "required"))
    else:
        for token in parts[2:]:
            if token.count("/") == 1:
                left, right = token.split("/")
                if left.isdecimal() and right.isdecimal():
                    progress = (int(left), int(right))
                    break
    return Response(parts[0] == "OK", parts[1], tuple(parts[2:]), fields, lines[0], progress)


def parse_status(text: str) -> Status:
    response = parse_response(text)
    if not response.ok or response.kind != "STATUS":
        raise ProtocolError("expected OK STATUS")
    return Status(
        response.fields["state"], _integer(response.fields, "generation"),
        response.fields["model_fingerprint"], _integer(response.fields, "count"))


def parse_target_list(text: str) -> TargetList:
    lines = _lines(text)
    header = parse_response(lines[0] + "\n")
    if not header.ok or header.kind != "LIST" or lines[-1] != "END":
        raise ProtocolError("invalid LIST envelope")
    generation = _integer(header.fields, "generation")
    count = _integer(header.fields, "count")
    rows = []
    for line in lines[1:-1]:
        parts = _tokens(line)
        if parts[0] != "PERSON":
            raise ProtocolError("invalid LIST record")
        fields = _fields(parts[1:])
        enabled = fields.get("enabled")
        if enabled not in ("0", "1"):
            raise ProtocolError("invalid enabled field")
        rows.append(Target(
            _integer(fields, "id"), fields["alias"], enabled == "1",
            _integer(fields, "samples"), fields["model_fingerprint"]))
    if len(rows) != count:
        raise ProtocolError("LIST count mismatch")
    return TargetList(generation, tuple(rows))


def parse_snapshot_export(text: str):
    """Parse a consistent export: header, optional base64 DATA record, END."""
    from gallery_backup import Snapshot
    lines = _lines(text)
    if len(lines) not in (2, 3) or lines[-1] != "END":
        raise ProtocolError("invalid SNAPSHOT envelope")
    header = parse_response(lines[0] + "\n")
    if not header.ok or header.kind != "SNAPSHOT":
        raise ProtocolError("expected OK SNAPSHOT")
    size = _integer(header.fields, "bytes")
    digest = header.fields["sha256"]
    if len(lines) == 2:
        if size != 0 or header.fields.get("state") != "NO_PREVIOUS_GALLERY":
            raise ProtocolError("snapshot data missing")
        data = b""
    else:
        data_parts = _tokens(lines[1])
        if len(data_parts) != 2 or data_parts[0] != "DATA_BASE64":
            raise ProtocolError("missing snapshot data")
        try:
            data = base64.b64decode(data_parts[1], validate=True)
        except ValueError as exc:
            raise ProtocolError("invalid snapshot base64") from exc
    if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
        raise ProtocolError("snapshot size/hash mismatch")
    return Snapshot(
        _integer(header.fields, "generation"), header.fields["model_fingerprint"],
        size, digest, data if size else None)
