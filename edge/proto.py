"""Minimal proto3 wire codec matching STM32/proto/door.proto."""

from dataclasses import dataclass


class ProtoError(ValueError):
    """Raised when a protobuf payload is truncated or malformed."""


def _encode_varint(value: int) -> bytes:
    if value < 0 or value > 0xFFFFFFFFFFFFFFFF:
        raise ProtoError("varint out of range")
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        if value:
            out.append(byte | 0x80)
        else:
            out.append(byte)
            return bytes(out)


def _decode_varint(buf: bytes | memoryview, pos: int) -> tuple[int, int]:
    val = 0
    shift = 0
    n = len(buf)
    for _ in range(10):
        if pos >= n:
            raise ProtoError("truncated varint")
        b = buf[pos]
        pos += 1
        val |= (b & 0x7F) << shift
        if not (b & 0x80):
            return val, pos
        shift += 7
    raise ProtoError("varint too long")


def _uint32(val: int) -> int:
    if val < 0 or val > 0xFFFFFFFF:
        raise ProtoError("uint32 out of range")
    return val


def _skip_field(buf: bytes | memoryview, pos: int, wire_type: int) -> int:
    n = len(buf)
    if wire_type == 0:
        _, pos = _decode_varint(buf, pos)
        return pos
    if wire_type == 1:
        if pos + 8 > n:
            raise ProtoError("truncated fixed64")
        return pos + 8
    if wire_type == 2:
        length, pos = _decode_varint(buf, pos)
        if pos + length > n:
            raise ProtoError("truncated length-delimited field")
        return pos + length
    if wire_type == 5:
        if pos + 4 > n:
            raise ProtoError("truncated fixed32")
        return pos + 4
    raise ProtoError(f"unsupported wire type {wire_type}")


def _iter_fields(data: bytes | bytearray | memoryview):
    mv = memoryview(data)
    pos = 0
    n = len(mv)
    while pos < n:
        tag, pos = _decode_varint(mv, pos)
        field_num = tag >> 3
        wire_type = tag & 0x07
        if field_num == 0:
            raise ProtoError("invalid field number 0")
        if wire_type == 0:
            val, pos = _decode_varint(mv, pos)
            yield field_num, wire_type, val
        elif wire_type == 2:
            length, pos = _decode_varint(mv, pos)
            if pos + length > n:
                raise ProtoError("truncated bytes field")
            yield field_num, wire_type, bytes(mv[pos : pos + length])
            pos += length
        else:
            pos = _skip_field(mv, pos, wire_type)


def _enc_u32(out: bytearray, field_num: int, val: int, *, force: bool = False) -> None:
    if force or val != 0:
        out.extend(_encode_varint((field_num << 3) | 0))
        out.extend(_encode_varint(_uint32(val)))


@dataclass
class AccessEvent:
    device: int = 0
    boot_id: int = 0
    counter: int = 0
    epoch: int = 0
    time_valid: bool = False
    user: int | None = None
    method: int = 0
    result: int = 0
    door: int = 0
    reason: int = 0

    def encode(self) -> bytes:
        out = bytearray()
        _enc_u32(out, 1, self.device)
        _enc_u32(out, 2, self.boot_id)
        _enc_u32(out, 3, self.counter)
        _enc_u32(out, 4, self.epoch)
        _enc_u32(out, 5, 1 if self.time_valid else 0)
        if self.user is not None:
            _enc_u32(out, 6, self.user, force=True)
        _enc_u32(out, 7, self.method)
        _enc_u32(out, 8, self.result)
        _enc_u32(out, 9, self.door)
        _enc_u32(out, 10, self.reason)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "AccessEvent":
        msg = cls()
        for f, wt, val in _iter_fields(data):
            if wt != 0:
                if f in range(1, 11):
                    raise ProtoError(f"unexpected wire type {wt} for field {f}")
                continue
            v = _uint32(val)
            if f == 1:
                msg.device = v
            elif f == 2:
                msg.boot_id = v
            elif f == 3:
                msg.counter = v
            elif f == 4:
                msg.epoch = v
            elif f == 5:
                msg.time_valid = v != 0
            elif f == 6:
                msg.user = v
            elif f == 7:
                msg.method = v
            elif f == 8:
                msg.result = v
            elif f == 9:
                msg.door = v
            elif f == 10:
                msg.reason = v
        return msg


@dataclass
class DoorStatus:
    device: int = 0
    lock: int = 0
    lock_seconds_left: int = 0
    door_open: bool = False
    sensor_ok: bool = False
    fingerprints: int = 0
    firmware: int = 0

    def encode(self) -> bytes:
        out = bytearray()
        _enc_u32(out, 1, self.device)
        _enc_u32(out, 2, self.lock)
        _enc_u32(out, 3, self.lock_seconds_left)
        _enc_u32(out, 4, 1 if self.door_open else 0)
        _enc_u32(out, 5, 1 if self.sensor_ok else 0)
        _enc_u32(out, 6, self.fingerprints)
        _enc_u32(out, 7, self.firmware)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "DoorStatus":
        msg = cls()
        for f, wt, val in _iter_fields(data):
            if wt != 0:
                if f in range(1, 8):
                    raise ProtoError(f"unexpected wire type {wt} for field {f}")
                continue
            v = _uint32(val)
            if f == 1:
                msg.device = v
            elif f == 2:
                msg.lock = v
            elif f == 3:
                msg.lock_seconds_left = v
            elif f == 4:
                msg.door_open = v != 0
            elif f == 5:
                msg.sensor_ok = v != 0
            elif f == 6:
                msg.fingerprints = v
            elif f == 7:
                msg.firmware = v
        return msg


@dataclass
class Command:
    device: int = 0
    boot_id: int = 0
    counter: int = 0
    type: int = 0
    user: int = 0

    def encode(self) -> bytes:
        out = bytearray()
        _enc_u32(out, 1, self.device)
        _enc_u32(out, 2, self.boot_id)
        _enc_u32(out, 3, self.counter)
        _enc_u32(out, 4, self.type)
        _enc_u32(out, 5, self.user)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "Command":
        msg = cls()
        for f, wt, val in _iter_fields(data):
            if wt != 0:
                if f in range(1, 6):
                    raise ProtoError(f"unexpected wire type {wt} for field {f}")
                continue
            v = _uint32(val)
            if f == 1:
                msg.device = v
            elif f == 2:
                msg.boot_id = v
            elif f == 3:
                msg.counter = v
            elif f == 4:
                msg.type = v
            elif f == 5:
                msg.user = v
        return msg


@dataclass
class CommandResult:
    device: int = 0
    counter: int = 0
    status: int = 0

    def encode(self) -> bytes:
        out = bytearray()
        _enc_u32(out, 1, self.device)
        _enc_u32(out, 2, self.counter)
        _enc_u32(out, 3, self.status)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "CommandResult":
        msg = cls()
        for f, wt, val in _iter_fields(data):
            if wt != 0:
                if f in range(1, 4):
                    raise ProtoError(f"unexpected wire type {wt} for field {f}")
                continue
            v = _uint32(val)
            if f == 1:
                msg.device = v
            elif f == 2:
                msg.counter = v
            elif f == 3:
                msg.status = v
        return msg


@dataclass
class UserName:
    id: int = 0
    name: str = ""

    def encode(self) -> bytes:
        out = bytearray()
        _enc_u32(out, 1, self.id)
        if self.name:
            raw = self.name.encode("utf-8")
            out.extend(_encode_varint((2 << 3) | 2))
            out.extend(_encode_varint(len(raw)))
            out.extend(raw)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "UserName":
        msg = cls()
        for f, wt, val in _iter_fields(data):
            if f == 1:
                if wt != 0:
                    raise ProtoError(f"unexpected wire type {wt} for UserName.id")
                msg.id = _uint32(val)
            elif f == 2:
                if wt != 2:
                    raise ProtoError(f"unexpected wire type {wt} for UserName.name")
                try:
                    msg.name = val.decode("utf-8")
                except UnicodeDecodeError as exc:
                    raise ProtoError("invalid utf-8 in UserName.name") from exc
        return msg
