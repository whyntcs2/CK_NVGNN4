"""
******************************************************************************
@file    proto.py
@brief   Mã hóa và giải mã Protobuf (proto3) cho các bản tin trong STM32/proto/door.proto.
         Chỉ viết phần cần dùng: kiểu varint cho số và kiểu length-delimited cho chuỗi.
         Mỗi trường gồm tag (số thứ tự trường << 3 | wire type) rồi đến giá trị.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
from dataclasses import dataclass


# Exported types --------------------------------------------------------------
class ProtoError(ValueError):
    """
    @brief  Lỗi khi dữ liệu Protobuf bị thiếu hoặc sai định dạng.
    """


# Private functions -----------------------------------------------------------
def _encode_varint(value: int) -> bytes:
    """
    @brief  Mã hóa 1 số nguyên không dấu thành varint.
    @note   Mỗi byte chứa 7 bit, bit cao nhất bằng 1 nghĩa là còn byte tiếp theo.
    @param  value: số cần mã hóa, từ 0 đến 2^64 - 1.
    @retval Các byte của varint.
    """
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
    """
    @brief  Đọc 1 varint từ bộ đệm.
    @param  buf: bộ đệm dữ liệu
    @param  pos: vị trí bắt đầu đọc.
    @retval Giá trị đọc được và vị trí của byte kế tiếp.
    """
    val = 0
    shift = 0
    n = len(buf)
    # Số 64 bit dài tối đa 10 byte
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
    """
    @brief  Kiểm tra giá trị có nằm trong 32 bit hay không.
    @param  val: giá trị cần kiểm tra.
    @retval Chính giá trị đó, báo ProtoError nếu vượt 32 bit.
    """
    if val < 0 or val > 0xFFFFFFFF:
        raise ProtoError("uint32 out of range")
    return val


def _skip_field(buf: bytes | memoryview, pos: int, wire_type: int) -> int:
    """
    @brief  Bỏ qua 1 trường không dùng đến.
    @param  buf: bộ đệm dữ liệu
    @param  pos: vị trí bắt đầu của giá trị
    @param  wire_type: kiểu mã hóa của trường.
    @retval Vị trí của trường kế tiếp.
    """
    n = len(buf)
    if wire_type == 0:  # Varint
        _, pos = _decode_varint(buf, pos)
        return pos
    if wire_type == 1:  # 8 byte cố định
        if pos + 8 > n:
            raise ProtoError("truncated fixed64")
        return pos + 8
    if wire_type == 2:  # Chuỗi hoặc mảng byte, có độ dài đứng trước
        length, pos = _decode_varint(buf, pos)
        if pos + length > n:
            raise ProtoError("truncated length-delimited field")
        return pos + length
    if wire_type == 5:  # 4 byte cố định
        if pos + 4 > n:
            raise ProtoError("truncated fixed32")
        return pos + 4
    raise ProtoError(f"unsupported wire type {wire_type}")


def _iter_fields(data: bytes | bytearray | memoryview):
    """
    @brief  Duyệt lần lượt các trường trong bản tin.
    @param  data: bản tin Protobuf.
    @retval Lần lượt trả về số thứ tự trường, kiểu mã hóa và giá trị.
    """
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
            # Kiểu khác không dùng trong door.proto: bỏ qua
            pos = _skip_field(mv, pos, wire_type)


def _enc_u32(out: bytearray, field_num: int, val: int, *, force: bool = False) -> None:
    """
    @brief  Thêm 1 trường kiểu uint32 vào bản tin.
    @note   proto3 không gửi trường bằng 0, trừ khi bắt buộc.
    @param  out: bản tin đang tạo
    @param  field_num: số thứ tự trường
    @param  val: giá trị cần ghi
    @param  force: True: ghi cả khi giá trị bằng 0.
    @retval None
    """
    if force or val != 0:
        out.extend(_encode_varint((field_num << 3) | 0))
        out.extend(_encode_varint(_uint32(val)))


# Exported types --------------------------------------------------------------
@dataclass
class AccessEvent:
    """
    @brief  Một sự kiện ra vào, STM32 gửi lên.
    """

    device: int = 0           # ID của khóa cửa
    boot_id: int = 0          # Số lần khởi động của STM32
    counter: int = 0          # Số thứ tự sự kiện trong lần khởi động đó
    epoch: int = 0            # Giờ UTC, đơn vị giây
    time_valid: bool = False  # True: STM32 đã đồng bộ giờ
    user: int | None = None   # ID người dùng, None: không xác định
    method: int = 0           # 1: vân tay, 2: PIN, 3: hệ thống
    result: int = 0           # 0: sai, 1: đúng, 2: cảnh báo
    door: int = 0             # 0: lệnh đóng, 1: lệnh mở, 2: chưa rõ
    reason: int = 0           # Mã lý do, xem REASONS trong edge.py

    def encode(self) -> bytes:
        """
        @brief  Mã hóa sự kiện thành Protobuf.
        @param  None
        @retval Nội dung bản tin.
        """
        out = bytearray()
        _enc_u32(out, 1, self.device)
        _enc_u32(out, 2, self.boot_id)
        _enc_u32(out, 3, self.counter)
        _enc_u32(out, 4, self.epoch)
        _enc_u32(out, 5, 1 if self.time_valid else 0)
        # ID 0 là người dùng thật nên vẫn phải ghi, chỉ bỏ khi không xác định
        if self.user is not None:
            _enc_u32(out, 6, self.user, force=True)
        _enc_u32(out, 7, self.method)
        _enc_u32(out, 8, self.result)
        _enc_u32(out, 9, self.door)
        _enc_u32(out, 10, self.reason)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "AccessEvent":
        """
        @brief  Giải mã Protobuf thành sự kiện.
        @note   Trường lạ được bỏ qua, trường đã biết mà sai kiểu thì báo lỗi.
        @param  data: nội dung bản tin.
        @retval Sự kiện đọc được.
        """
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
    """
    @brief  Trạng thái của khóa cửa, STM32 gửi lên định kỳ.
    """

    device: int = 0             # ID của khóa cửa
    lock: int = 0               # 0: bình thường, 1: tạm khóa, 2: đang cập nhật firmware
    lock_seconds_left: int = 0  # Số giây còn lại của lần tạm khóa
    door_open: bool = False     # True: STM32 đã ra lệnh mở servo
    sensor_ok: bool = False     # True: cảm biến vân tay hoạt động tốt
    fingerprints: int = 0       # Số mẫu vân tay đã lưu
    firmware: int = 0           # Version firmware của STM32

    def encode(self) -> bytes:
        """
        @brief  Mã hóa trạng thái thành Protobuf.
        @param  None
        @retval Nội dung bản tin.
        """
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
        """
        @brief  Giải mã Protobuf thành trạng thái.
        @param  data: nội dung bản tin.
        @retval Trạng thái đọc được.
        """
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
    """
    @brief  Một lệnh từ xa, Edge gửi xuống STM32.
    """

    device: int = 0   # ID của khóa cửa nhận lệnh
    boot_id: int = 0  # Lệnh chỉ có hiệu lực trong lần khởi động này
    counter: int = 0  # Số thứ tự lệnh, luôn tăng để chống phát lại
    type: int = 0     # 1: mở cửa, 2: xóa người, 3: xóa vân tay
    user: int = 0     # ID người dùng, không dùng khi mở cửa

    def encode(self) -> bytes:
        """
        @brief  Mã hóa lệnh thành Protobuf.
        @param  None
        @retval Nội dung bản tin.
        """
        out = bytearray()
        _enc_u32(out, 1, self.device)
        _enc_u32(out, 2, self.boot_id)
        _enc_u32(out, 3, self.counter)
        _enc_u32(out, 4, self.type)
        _enc_u32(out, 5, self.user)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "Command":
        """
        @brief  Giải mã Protobuf thành lệnh.
        @param  data: nội dung bản tin.
        @retval Lệnh đọc được.
        """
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
    """
    @brief  Kết quả của lệnh từ xa, STM32 gửi lên.
    """

    device: int = 0   # ID của khóa cửa
    counter: int = 0  # Số thứ tự của lệnh được trả lời
    status: int = 0   # Mã kết quả, xem STATUS_TEXT trong remote.py

    def encode(self) -> bytes:
        """
        @brief  Mã hóa kết quả thành Protobuf.
        @param  None
        @retval Nội dung bản tin.
        """
        out = bytearray()
        _enc_u32(out, 1, self.device)
        _enc_u32(out, 2, self.counter)
        _enc_u32(out, 3, self.status)
        return bytes(out)

    @classmethod
    def decode(cls, data: bytes) -> "CommandResult":
        """
        @brief  Giải mã Protobuf thành kết quả.
        @param  data: nội dung bản tin.
        @retval Kết quả đọc được.
        """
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
    """
    @brief  Tên của 1 người dùng, Edge gửi xuống để hiện trên OLED.
    """

    id: int = 0     # ID người dùng
    name: str = ""  # Tên không dấu, rỗng nghĩa là xóa tên

    def encode(self) -> bytes:
        """
        @brief  Mã hóa tên thành Protobuf.
        @param  None
        @retval Nội dung bản tin.
        """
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
        """
        @brief  Giải mã Protobuf thành tên.
        @param  data: nội dung bản tin.
        @retval ID và tên đọc được.
        """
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
