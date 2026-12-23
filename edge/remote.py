"""
******************************************************************************
@file    remote.py
@brief   Lệnh từ xa: gửi lệnh xuống STM32, nhận kết quả và trạng thái khóa.
         Mỗi bản tin được mã hóa AES-128-GCM, có boot ID và bộ đếm tăng dần để chống phát lại.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
import struct
import sys
import threading
import time

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import paho.mqtt.client as mqtt

from names import minutes_since_2026
from proto import Command, CommandResult, DoorStatus, ProtoError
from store import SEAL_HDR, SEAL_TAG, Store, log

# Exported constants ----------------------------------------------------------
CMD_INDEX = 0xFE             # Byte cuối của IV: đây là lệnh, khác với ID 0..31 của bản tin tên
FRAME_CMD_RESULT = 14        # Loại khung UART COMM_CMD_RESULT
FRAME_LOCK_STATUS = 15       # Loại khung UART COMM_LOCK_STATUS
COUNTER_MAX = (1 << 24) - 1  # Bộ đếm lệnh chỉ có 3 byte trong IV

# Tên lệnh theo Command.type
CMD_NAMES = ["?", "mo cua", "xoa nguoi", "xoa van tay"]
# Nội dung theo CommandResult.status
STATUS_TEXT = [
    "XONG",
    "TU CHOI: khoa dang tam khoa",
    "TU CHOI: PHAT LAI (bo dem cu / boot cu)",
    "TU CHOI: lenh sai",
    "THAT BAI (khoa dang ban: nhap PIN / menu / OTA, hoac loi cam bien)",
]
STATUS_REPLAY = 2  # STM32 báo lệnh bị phát lại


# Exported functions ----------------------------------------------------------
def seal_command(aes: AESGCM, device: int, boot: int, counter: int, kind: int, user: int) -> bytes:
    """
    @brief  Mã hóa 1 lệnh gửi xuống STM32.
    @note   IV gồm device (4) | boot (4) | bộ đếm (3) | CMD_INDEX (1).
    @param  aes: bộ mã hóa với khóa chiều xuống
    @param  device: ID của khóa cửa
    @param  boot: boot ID của STM32
    @param  counter: số thứ tự lệnh
    @param  kind: loại lệnh: 1, 2 hoặc 3
    @param  user: ID người dùng.
    @retval Bản tin gồm IV, nội dung mã hóa và tag.
    """
    iv = struct.pack("<II", device, boot) + counter.to_bytes(3, "little") + bytes([CMD_INDEX])
    cmd = Command(device=device, boot_id=boot, counter=counter, type=kind, user=user).encode()
    return iv + aes.encrypt(iv, cmd, None)


def open_up(aes: AESGCM, frame: int, msg: bytes) -> tuple[int, int, int, bytes]:
    """
    @brief  Giải mã bản tin do STM32 gửi lên.
    @note   Loại khung nằm trong phần được xác thực, nên không thể lấy bản tin
            trạng thái giả làm bản tin kết quả.
    @param  aes: bộ giải mã với khóa chiều lên
    @param  frame: loại khung mong đợi
    @param  msg: bản tin nhận được.
    @retval Device, boot, bộ đếm trong IV và nội dung đã giải mã.
    """
    if len(msg) <= SEAL_HDR + SEAL_TAG:
        raise ValueError("ban tin qua ngan")
    iv = msg[:SEAL_HDR]
    body = msg[SEAL_HDR:]
    try:
        plain = aes.decrypt(iv, body, bytes([frame]))
    except InvalidTag as exc:
        raise ValueError("sai tag (gia mao / sai khoa)") from exc
    device, boot, counter = struct.unpack("<III", iv)
    return device, boot, counter, plain


def describe_status(s: DoorStatus) -> str:
    """
    @brief  Đổi trạng thái khóa thành 1 dòng chữ để ghi log.
    @param  s: trạng thái nhận được.
    @retval Dòng mô tả.
    """
    if s.lock == 0:
        lock = "binh thuong"
    elif s.lock == 1:
        lock = f"TAM KHOA (con {s.lock_seconds_left}s)"
    elif s.lock == 2:
        lock = "dang cap nhat firmware"
    else:
        lock = "?"
    door_str = "MO" if s.door_open else "dong"
    sensor_str = "OK" if s.sensor_ok else "LOI"
    return (
        f"khoa {lock} | cua {door_str} | cam bien {sensor_str} | "
        f"{s.fingerprints} mau van tay | firmware v{s.firmware}"
    )


# Exported types --------------------------------------------------------------
class Remote:
    """
    @brief  Quản lý lệnh đã gửi và kiểm tra các bản tin STM32 trả về.
    """

    def __init__(self, aes_up: AESGCM, aes_down: AESGCM, device: int) -> None:
        """
        @brief  Khởi tạo, chưa biết boot ID của STM32.
        @param  aes_up: bộ giải mã chiều lên
        @param  aes_down: bộ mã hóa chiều xuống
        @param  device: ID của khóa cửa.
        @retval None
        """
        self.aes_up = aes_up
        self.aes_down = aes_down
        self.device = device
        self._lock = threading.Lock()
        self._boot: int | None = None                # Boot ID mới nhất đã thấy
        self._sent: dict[int, tuple[int, int]] = {}  # Các lệnh đã gửi: bộ đếm -> (loại lệnh, ID)
        self._last: bytes | None = None              # Lệnh gửi gần nhất, dùng cho lệnh thử "phatlai"
        self._shown: str = ""                        # Dòng trạng thái đã in, để không in lặp lại

    def see_boot(self, boot: int) -> None:
        """
        @brief  Ghi nhớ boot ID, chỉ tăng không giảm.
        @param  boot: boot ID vừa nhận.
        @retval None
        """
        with self._lock:
            self._boot = boot if self._boot is None else max(self._boot, boot)

    def on_result(self, store: Store, msg: bytes) -> str | None:
        """
        @brief  Xử lý bản tin kết quả của lệnh.
        @param  store: nơi lưu số đếm và cảnh báo
        @param  msg: bản tin nhận được.
        @retval Dòng tóm tắt kết quả, None nếu bản tin bị bỏ.
        """
        try:
            device, boot, counter_iv, plain = open_up(self.aes_up, FRAME_CMD_RESULT, msg)
            try:
                r = CommandResult.decode(plain)
            except ProtoError as exc:
                raise ValueError("Protobuf hong") from exc
            if boot == 0 or r.device != device:
                raise ValueError("header khac noi dung da ma hoa")
        except ValueError as exc:
            log(f"[LENH] BO ket qua hong / gia mao: {exc}")
            return None

        if device != self.device:
            return None

        # Bỏ bản tin trùng (QoS 1 gửi lại) và bản tin cũ (phát lại)
        ord_val = store.check_seq("res", device, boot, counter_iv)
        if ord_val == 0:
            return None
        if ord_val < 0:
            log(f"[LENH] BO ket qua cu (boot {boot}, so {counter_iv}): phat lai")
            return None

        self.see_boot(boot)
        with self._lock:
            # Tìm lại lệnh đã gửi theo bộ đếm để biết đây là kết quả của lệnh nào
            sent = self._sent.get(r.counter)
        if sent is None:
            what = "lenh khong do Edge nay gui"
        else:
            k, u = sent
            cmd_name = CMD_NAMES[k] if 0 <= k < len(CMD_NAMES) else "?"
            what = cmd_name if k == 1 else f"{cmd_name} ID {u}"
        status_txt = STATUS_TEXT[r.status] if 0 <= r.status < len(STATUS_TEXT) else "?"
        summary = f"#{r.counter} ({what.rstrip()}) -> {status_txt}"
        log(f"[LENH] {summary}")
        # Có người gửi lại lệnh cũ tới STM32: ghi cảnh báo vào nhật ký
        if r.status == STATUS_REPLAY:
            store.add_warning(r.device)
            log("[LENH] Da ghi canh bao PHAT LAI vao SQLite")
        return summary

    def on_status(self, store: Store, msg: bytes) -> DoorStatus | None:
        """
        @brief  Xử lý bản tin trạng thái khóa.
        @param  store: nơi lưu số đếm
        @param  msg: bản tin nhận được.
        @retval Trạng thái mới, None nếu bản tin bị bỏ.
        """
        try:
            device, boot, counter, plain = open_up(self.aes_up, FRAME_LOCK_STATUS, msg)
        except ValueError as exc:
            log(f"[TRANG THAI] BO ban tin hong / gia mao: {exc}")
            return
        try:
            s = DoorStatus.decode(plain)
        except ProtoError:
            log("[TRANG THAI] BO: Protobuf hong")
            return
        # Device trong IV phải khớp với device trong nội dung mã hóa
        if boot == 0 or s.device != device:
            log("[TRANG THAI] BO: header khac noi dung da ma hoa")
            return
        if device != self.device:
            return

        ord_val = store.check_seq("status", device, boot, counter)
        if ord_val == 0:
            self.see_boot(boot)
            return
        if ord_val < 0:
            log(f"[TRANG THAI] BO ban cu (boot {boot}, so {counter}): phat lai")
            return

        line = f"[TRANG THAI] thiet bi {device}, boot {boot}: {describe_status(s)}"
        with self._lock:
            # Trạng thái được gửi định kỳ, chỉ in log khi có thay đổi
            changed = self._shown != line
            if changed:
                self._shown = line
        self.see_boot(boot)
        if changed:
            log(line)
        return s

    def _get_boot(self, store: Store) -> int | None:
        """
        @brief  Lấy boot ID mới nhất từ SQLite và từ các bản tin đã nhận.
        @param  store: nơi lưu sự kiện.
        @retval Boot ID, None nếu chưa biết.
        """
        try:
            db_boot = store.latest_boot(self.device)
        except Exception:
            db_boot = None
        with self._lock:
            seen = self._boot
        if db_boot is None:
            return seen
        if seen is None:
            return db_boot
        return max(db_boot, seen)

    def command(self, store: Store, line: str, now_unix: int) -> bytes | None:
        """
        @brief  Đổi dòng lệnh thành bản tin đã mã hóa, chưa gửi đi.
        @note   Các lệnh: mo | xoa <ID> | xoavt <ID> | phatlai (gửi lại lệnh cũ để thử chống phát lại).
        @param  store: nơi lưu bộ đếm lệnh
        @param  line: dòng lệnh
        @param  now_unix: giờ UTC hiện tại.
        @retval Bản tin cần gửi, None nếu dòng trống, báo ValueError nếu lệnh sai.
        """
        words = line.split()
        if not words:
            return None
        if words == ["mo"]:
            kind, user = 1, 0
        elif len(words) == 2 and words[0] in ("xoa", "xoavt"):
            id_s = words[1]
            if not id_s.isdigit():
                raise ValueError(f"ID sai: {id_s}")
            uid = int(id_s)
            if uid >= 0xFFFF:
                raise ValueError(f"ID qua lon: {uid}")
            kind, user = (2 if words[0] == "xoa" else 3), uid
        elif words == ["phatlai"]:
            with self._lock:
                last = self._last
            if last is None:
                raise ValueError("chua gui lenh nao de phat lai")
            return last
        else:
            raise ValueError("lenh: mo | xoa <ID> | xoavt <ID> | phatlai")

        # Lệnh phải kèm boot ID hiện tại thì STM32 mới nhận
        boot = self._get_boot(store)
        if boot is None:
            raise ValueError("chua biet boot ID cua STM32 (chua nhan su kien / trang thai nao)")

        # Bộ đếm luôn tăng, kể cả sau khi khởi động lại hoặc mất file dữ liệu
        prev = store.meta("cmd_counter")
        base = 0 if prev is None else prev + 1
        counter = max(base, minutes_since_2026(now_unix), 1)
        if counter > COUNTER_MAX:
            raise ValueError("het counter lenh (2^24): doi khoa chieu xuong")
        # Lưu trước khi gửi để không bao giờ dùng lại số cũ
        store.set_meta("cmd_counter", counter)

        msg = seal_command(self.aes_down, self.device, boot, counter, kind, user)
        with self._lock:
            self._sent[counter] = (kind, user)
            self._last = msg
        return msg

    def console(self, store: Store, client: mqtt.Client, topic: str) -> None:
        """
        @brief  Đọc lệnh từ bàn phím và gửi đi, dùng khi chạy với --cli.
        @param  store: nơi lưu bộ đếm lệnh
        @param  client: kết nối MQTT
        @param  topic: topic nhận lệnh, ví dụ door/01/cmd.
        @retval None
        """
        log(f"[LENH] Go lenh roi Enter: mo | xoa <ID> | xoavt <ID> | phatlai   (gui toi {topic})")
        for raw_line in sys.stdin:
            cmd_text = raw_line.strip()
            try:
                msg = self.command(store, cmd_text, int(time.time()))
            except Exception as exc:
                log(f"[LENH] {exc}")
                continue
            if msg is not None:
                # Không retained: lệnh cũ không được chạy lại khi ESP32 kết nối sau
                info = client.publish(topic, msg, qos=1, retain=False)
                if info.rc == mqtt.MQTT_ERR_SUCCESS:
                    log(f'[LENH] Da gui "{cmd_text}"')
                else:
                    log(f"[LENH] Gui loi: {mqtt.error_string(info.rc)}")
