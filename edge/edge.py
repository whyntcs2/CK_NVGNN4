"""
******************************************************************************
@file    edge.py
@brief   Chương trình chính trên máy tính: nhận sự kiện từ MQTT, giải mã, lưu SQLite,
         gửi tên và lệnh xuống STM32, cung cấp dữ liệu cho giao diện app.py.
         Luồng dữ liệu: MQTT (TLS) -> AES-128-GCM -> Protobuf -> SQLite.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
import argparse
import configparser
import csv
from dataclasses import asdict
from datetime import datetime, timedelta, timezone
from pathlib import Path
import queue
import sqlite3
import struct
import sys
import threading
import time

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import paho.mqtt.client as mqtt
from paho.mqtt.enums import CallbackAPIVersion

import names
from proto import AccessEvent, DoorStatus, ProtoError
from remote import Remote
from store import Outcome, REASON_REPLAY, SEAL_HDR, SEAL_TAG, Store, get_logs, log

# Exported constants ----------------------------------------------------------
STALE_SECONDS = 90                    # Trạng thái cũ hơn chừng này thì coi như không còn đúng
SERVO_SECONDS = 3                     # Servo tự đóng sau thời gian này
VN_TZ = timezone(timedelta(hours=7))  # Múi giờ Việt Nam, UTC+7

# Nội dung theo mã lý do LOG_R_xxx của STM32, dùng khi ghi log
REASONS = [
    "Mo cua",
    "Sai van tay",
    "Sai PIN",
    "Sai van tay 3 lan -> nhap PIN",
    "KHOA 5 PHUT (nghi dot nhap)",
    "Sai PIN admin 3 lan -> dem lai",
    "Bat nguon khi dang khoa",
    "Admin mo khoa",
    "Het 5 phut, tu mo khoa",
    "Sai PIN admin",
    "Them nguoi",
    "Xoa nguoi",
    "Lam lai van tay",
    "Doi PIN",
    "Khoi dong",
    "Mo cua tu xa",
    "Xoa nguoi tu xa",
    "Xoa van tay tu xa",
    "PHAT HIEN BAN TIN PHAT LAI",
]
METHODS = ["?", "Van tay", "PIN", "He thong"]  # Theo AccessEvent.method
RESULTS = ["SAI", "DUNG", "CANH BAO"]          # Theo AccessEvent.result

# Các bảng tương tự nhưng có dấu, dùng cho giao diện và file CSV
REASONS_VI = [
    "Lệnh mở",
    "Vân tay không khớp",
    "Sai PIN",
    "Chuyển sang PIN",
    "Tạm khóa",
    "Đặt lại thời gian khóa",
    "Tiếp tục khóa",
    "Gỡ tạm khóa",
    "Hết hạn khóa",
    "Sai PIN quản trị",
    "Thêm ID",
    "Xóa ID",
    "Đăng ký lại vân tay",
    "Đổi PIN",
    "Khởi động",
    "Lệnh mở từ xa",
    "Xóa ID từ xa",
    "Xóa vân tay từ xa",
    "Phát hiện phát lại",
]
METHODS_VI = ["Chưa rõ", "Vân tay", "PIN", "Hệ thống"]
RESULTS_VI = ["Thất bại", "Thành công", "Cảnh báo"]


# Exported functions ----------------------------------------------------------
def is_open_event(ev: dict) -> bool:
    """
    @brief  Kiểm tra sự kiện có phải là mở cửa thành công hay không.
    @param  ev: 1 dòng của bảng events.
    @retval True nếu là mở cửa tại chỗ (lý do 0) hoặc từ xa (lý do 15).
    """
    return ev.get("result") == 1 and ev.get("door") == 1 and ev.get("reason") in (0, 15)


def event_method_vi(ev: dict) -> str:
    """
    @brief  Lấy tên cách mở cửa.
    @param  ev: 1 dòng của bảng events.
    @retval Tên có dấu.
    """
    if ev.get("reason") == 15:
        return "Từ xa qua Edge"
    m = ev.get("method", 0)
    return METHODS_VI[m] if 0 <= m < len(METHODS_VI) else "Chưa rõ"


def event_who_vi(ev: dict) -> str:
    """
    @brief  Lấy tên người thực hiện sự kiện.
    @param  ev: 1 dòng của bảng events, có thêm trường name nếu ID đã có tên.
    @retval Tên người, hoặc ID nếu chưa đặt tên.
    """
    if ev.get("reason") == 15:
        return "Từ xa qua Edge"
    uid = ev.get("user")
    if uid is None:
        return "Hệ thống" if ev.get("method") == 3 else "Chưa rõ ID"
    return ev.get("name") or f"ID {uid}"


def event_desc_vi(ev: dict) -> str:
    """
    @brief  Lấy mô tả của sự kiện.
    @param  ev: 1 dòng của bảng events.
    @retval Mô tả có dấu.
    """
    reason = ev.get("reason", -1)
    if reason == 0:
        return "Lệnh mở bằng " + event_method_vi(ev).lower().replace("pin", "PIN")
    return REASONS_VI[reason] if 0 <= reason < len(REASONS_VI) else "Sự kiện khác"


def event_time_info(ev: dict) -> tuple[int, str]:
    """
    @brief  Chọn giờ đáng tin nhất của sự kiện.
    @note   Thứ tự ưu tiên: giờ STM32 đã đồng bộ, giờ ESP32 nhận, giờ Edge lưu.
    @param  ev: 1 dòng của bảng events.
    @retval Giờ UTC và nguồn giờ, nguồn rỗng nghĩa là giờ của STM32.
    """
    if ev.get("time_valid") and (ev.get("epoch") or 0) > 0:
        return int(ev["epoch"]), ""
    if (ev.get("rx_epoch") or 0) > 0:
        return int(ev["rx_epoch"]), "ESP nhận"
    return int(ev.get("edge_epoch") or 0), "Edge ghi"


def format_vn_time(epoch: int, with_date: bool = True) -> str:
    """
    @brief  Đổi giờ UTC thành chuỗi giờ Việt Nam.
    @param  epoch: giờ UTC, đơn vị giây
    @param  with_date: True: hiện cả ngày.
    @retval Chuỗi giờ.
    """
    if epoch <= 0:
        return "Chưa rõ thời gian"
    dt = datetime.fromtimestamp(epoch, tz=VN_TZ)
    return dt.strftime("%H:%M:%S · %d/%m/%Y" if with_date else "%H:%M:%S")


def export_events_csv(events: list[dict], path: Path) -> None:
    """
    @brief  Xuất các sự kiện ra file CSV mở được bằng Excel.
    @param  events: các sự kiện cần xuất
    @param  path: đường dẫn file CSV.
    @retval None
    """

    def safe_cell(val: object) -> str:
        """
        @brief  Thêm dấu nháy trước ô bắt đầu bằng = + @ - để Excel không chạy như công thức.
        @param  val: giá trị của ô.
        @retval Chuỗi an toàn để ghi vào CSV.
        """
        s = "" if val is None else str(val)
        return ("'" + s) if s.lstrip().startswith(("=", "+", "@", "-")) else s

    # utf-8-sig: có BOM để Excel hiện đúng tiếng Việt
    with path.open("w", encoding="utf-8-sig", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["Thời gian", "Nguồn giờ", "Người dùng", "ID", "Phương thức", "Sự kiện", "Kết quả"])
        for ev in events:
            sec, src = event_time_info(ev)
            res = ev.get("result", -1)
            res_txt = RESULTS_VI[res] if 0 <= res < len(RESULTS_VI) else "Chưa rõ"
            writer.writerow(
                [
                    safe_cell(format_vn_time(sec, with_date=True)),
                    safe_cell(src or "STM32"),
                    safe_cell(event_who_vi(ev)),
                    safe_cell("" if ev.get("user") is None else ev["user"]),
                    safe_cell(event_method_vi(ev)),
                    safe_cell(event_desc_vi(ev)),
                    safe_cell(res_txt),
                ]
            )


def parse_key(header: str, name: str) -> bytes:
    """
    @brief  Đọc khóa AES 16 byte từ file comm_key.h của STM32.
    @param  header: nội dung file comm_key.h
    @param  name: tên macro: COMM_AES_KEY hoặc COMM_AES_KEY_DOWN.
    @retval Khóa 16 byte, báo ValueError nếu không đúng.
    """
    tag = f"#define {name}"
    start = 0
    at = -1
    while True:
        idx = header.find(tag, start)
        if idx == -1:
            break
        after_pos = idx + len(tag)
        # Sau tên phải là khoảng trắng, để COMM_AES_KEY không khớp với COMM_AES_KEY_DOWN
        if after_pos < len(header) and header[after_pos].isspace():
            at = idx
            break
        start = idx + 1
    if at == -1:
        raise ValueError(f"khong thay {name}")

    rest = header[at:]
    open_idx = rest.find("{")
    if open_idx == -1:
        raise ValueError("thieu {")
    after = rest[open_idx + 1 :]
    close_idx = after.find("}")
    if close_idx == -1:
        raise ValueError("thieu }")

    body = after[:close_idx]
    out = bytearray()
    for token in body.split(","):
        s = token.strip()
        if s.startswith(("0x", "0X")):
            s = s[2:]
        try:
            b = int(s, 16)
        except ValueError as exc:
            raise ValueError(f"byte khoa sai: {exc}") from exc
        if b < 0 or b > 0xFF:
            raise ValueError(f"byte khoa sai: {token.strip()}")
        out.append(b)
    if len(out) != 16:
        raise ValueError(f"{name} phai dung 16 byte")
    return bytes(out)


# Exported types --------------------------------------------------------------
class OpenError(Exception):
    """
    @brief  Lỗi khi mở bản tin sự kiện.
    """

    def __init__(self, kind: str, message: str) -> None:
        """
        @brief  Tạo lỗi kèm phân loại.
        @param  kind: loại lỗi: short, tag, protobuf hoặc mismatch
        @param  message: nội dung lỗi.
        @retval None
        """
        super().__init__(message)
        self.kind = kind


# Exported functions ----------------------------------------------------------
def open_event(aes: AESGCM, msg: bytes) -> tuple[int, AccessEvent]:
    """
    @brief  Giải mã 1 bản tin sự kiện.
    @note   Bố cục: giờ ESP32 nhận (4) | IV (12) | nội dung mã hóa | tag (16).
    @param  aes: bộ giải mã với khóa chiều lên
    @param  msg: bản tin MQTT.
    @retval Giờ ESP32 nhận và sự kiện, báo OpenError nếu bản tin hỏng.
    """
    if len(msg) <= 4 + SEAL_HDR + SEAL_TAG:
        raise OpenError("short", f"ban tin qua ngan ({len(msg)} byte)")
    rx_epoch = struct.unpack_from("<I", msg, 0)[0]
    iv = msg[4 : 4 + SEAL_HDR]
    body = msg[4 + SEAL_HDR :]
    try:
        plain = aes.decrypt(iv, body, None)
    except InvalidTag as exc:
        raise OpenError("tag", "sai tag (gia mao / sai khoa)") from exc
    try:
        ev = AccessEvent.decode(plain)
    except ProtoError as exc:
        raise OpenError("protobuf", "Protobuf hong") from exc
    iv_dev, iv_boot, iv_ctr = struct.unpack("<III", iv)
    # IV không mã hóa, phải khớp với nội dung bên trong
    if ev.boot_id == 0 or (ev.device, ev.boot_id, ev.counter) != (iv_dev, iv_boot, iv_ctr):
        raise OpenError("mismatch", "header khac noi dung da ma hoa")
    return rx_epoch, ev


def describe(ev: AccessEvent) -> str:
    """
    @brief  Đổi sự kiện thành 1 dòng chữ để ghi log.
    @param  ev: sự kiện đã giải mã.
    @retval Dòng mô tả.
    """
    user = "--" if ev.user is None else str(ev.user)
    when = "chua co gio"
    if ev.time_valid:
        try:
            when = datetime.fromtimestamp(ev.epoch).strftime("%d/%m %H:%M:%S")
        except (OSError, OverflowError, ValueError):
            pass
    method = METHODS[ev.method & 3]
    result = RESULTS[ev.result] if 0 <= ev.result < len(RESULTS) else "?"
    reason = REASONS[ev.reason] if 0 <= ev.reason < len(REASONS) else "?"
    return (
        f"thiet bi {ev.device}, boot {ev.boot_id}, su kien {ev.counter} | "
        f"ID {user} | {method} | {result} | {reason} | {when}"
    )


def handle(aes: AESGCM, store: Store, msg: bytes) -> Outcome:
    """
    @brief  Xử lý 1 bản tin sự kiện: giải mã, kiểm tra và lưu.
    @param  aes: bộ giải mã với khóa chiều lên
    @param  store: nơi lưu sự kiện
    @param  msg: bản tin MQTT.
    @retval Kết quả xử lý.
    """
    try:
        rx_epoch, ev = open_event(aes, msg)
    except OpenError as exc:
        log(f"[EDGE] BO ban tin hong / gia mao: {exc}")
        return Outcome.BAD

    outcome = store.add(ev, rx_epoch)
    if outcome is Outcome.NEW:
        what = "NHAN"
    elif outcome is Outcome.DUPLICATE:
        what = "BO (trung, QoS 1 gui lai)"
    else:
        what = "BO (phat lai: cu hon ban tin cuoi)"
    log(f"[EDGE] {what} {describe(ev)}")
    # Ghi thêm 1 dòng cảnh báo để người dùng thấy trong nhật ký
    if outcome is Outcome.REPLAY:
        store.add_warning(ev.device)
    return outcome


# Exported types --------------------------------------------------------------
class EdgeService:
    """
    @brief  Nối MQTT, SQLite, lệnh từ xa và giao diện với nhau.
    @note   Các hàm public gọi được từ nhiều luồng.
    """

    def __init__(
        self,
        store: Store,
        aes: AESGCM,
        aes_down: AESGCM,
        device: int,
        mqtt_cfg: dict | None = None,
        topic: str = "door/+/event",
        names_topic: str = "door/01/users",
        ota_cfg: dict | None = None,
        client: mqtt.Client | None = None,
    ) -> None:
        """
        @brief  Khởi tạo dữ liệu và kết nối MQTT, chưa kết nối tới broker.
        @param  store: nơi lưu dữ liệu
        @param  aes: bộ giải mã chiều lên
        @param  aes_down: bộ mã hóa chiều xuống
        @param  device: ID của khóa cửa
        @param  mqtt_cfg: host, port, user, password, client_id
        @param  topic: topic nhận sự kiện
        @param  names_topic: tiền tố topic gửi tên
        @param  ota_cfg: cấu hình trang nạp firmware
        @param  client: kết nối MQTT giả khi test, None để tự tạo.
        @retval None
        """
        self.store = store
        self.aes = aes
        self.aes_down = aes_down
        self.device = device
        self.prefix = f"door/{device:02d}/"
        self.cmd_topic = f"door/{device:02d}/cmd"
        self.names_topic = names_topic
        self.topics = [topic, "door/+/cmd_result", "door/+/status", "door/+/online"]
        self.remote = Remote(aes, aes_down, device)
        self.mqtt_cfg = mqtt_cfg or {}
        self.ota_cfg = ota_cfg or {}

        self._mu = threading.Lock()               # Bảo vệ các biến trạng thái bên dưới
        self._broker = False                      # True: đang kết nối broker
        self._online: bool | None = None          # ESP32 có đang online hay không, None: chưa rõ
        self._status: dict | None = None          # Trạng thái khóa gần nhất
        self._status_at: float | None = None      # Lúc nhận trạng thái đó
        self._connected_at = 0.0                  # Lúc kết nối broker gần nhất
        self._last_cmd_result: str | None = None  # Kết quả lệnh gần nhất

        self._msg_queue: queue.Queue[tuple[float, mqtt.MQTTMessage]] = queue.Queue()  # Bản tin chờ xử lý
        self._names_wake = threading.Event()                                          # Báo có tên vừa thay đổi
        self._stop = threading.Event()                                                # Báo các luồng dừng lại

        if client is not None:
            self.client = client
        else:
            # clean_session=False: broker giữ các bản tin gửi tới trong lúc Edge tắt.
            # manual_ack=True: lưu xong mới xác nhận, bị lỗi thì broker gửi lại.
            cli = mqtt.Client(
                callback_api_version=CallbackAPIVersion.VERSION2,
                client_id=self.mqtt_cfg.get("client_id", "door-edge-01"),
                clean_session=False,
                protocol=mqtt.MQTTv311,
                manual_ack=True,
            )
            cli.username_pw_set(self.mqtt_cfg.get("user", ""), self.mqtt_cfg.get("password", ""))
            cli.tls_set()  # Kiểm tra chứng chỉ của broker
            cli.reconnect_delay_set(min_delay=5, max_delay=5)
            cli.on_connect = self._on_connect
            cli.on_disconnect = self._on_disconnect
            cli.on_message = self._on_message
            self.client = cli

    def connection(self, connected: bool) -> None:
        """
        @brief  Cập nhật trạng thái kết nối broker và xóa trạng thái cũ của khóa.
        @param  connected: True: vừa kết nối, False: vừa mất kết nối.
        @retval None
        """
        with self._mu:
            self._broker = connected
            self._connected_at = time.monotonic()
            self._online = None
            self._status = None
            self._status_at = None

    def observe_online(self, topic: str, payload: bytes, retained: bool, received: float) -> None:
        """
        @brief  Cập nhật trạng thái online của ESP32.
        @param  topic: topic của bản tin
        @param  payload: b"1": online, b"0": offline
        @param  retained: True: bản tin do broker giữ từ trước
        @param  received: lúc nhận bản tin.
        @retval None
        """
        with self._mu:
            # Bỏ bản tin của lần kết nối trước
            if not self._broker or received < self._connected_at:
                return
            if topic == self.prefix + "online":
                if payload == b"0":
                    self._online = False
                    self._status = None
                    self._status_at = None
                elif payload == b"1" and not retained:
                    # Chỉ tin bản tin mới, "1" do broker giữ từ trước có thể không còn đúng
                    self._online = True

    def observe_status(
        self,
        topic: str,
        payload: bytes,
        retained: bool,
        received: float,
        accepted: DoorStatus | None,
    ) -> None:
        """
        @brief  Cập nhật trạng thái khóa để hiện trên giao diện.
        @note   Bản tin retained có thể đã cũ nên không được dùng.
        @param  topic: topic của bản tin
        @param  payload: nội dung bản tin, không sử dụng
        @param  retained: True: bản tin do broker giữ từ trước
        @param  received: lúc nhận bản tin
        @param  accepted: trạng thái đã kiểm tra, None nếu bị bỏ.
        @retval None
        """
        with self._mu:
            if not self._broker or received < self._connected_at:
                return
            if (
                topic == self.prefix + "status"
                and not retained
                and accepted is not None
                and accepted.device == self.device
                and accepted.lock in (0, 1, 2)
            ):
                self._status = asdict(accepted)
                self._status_at = received
                self._online = True

    def snapshot(self) -> dict:
        """
        @brief  Lấy toàn bộ dữ liệu cần hiện trên giao diện.
        @param  None
        @retval Trạng thái kết nối, trạng thái khóa, sự kiện, người dùng và log.
        """
        with self._mu:
            age = int(time.monotonic() - self._status_at) if self._status_at is not None else None
            fresh = self._broker and bool(self._online) and age is not None and age < STALE_SECONDS
            state = dict(self._status) if (fresh and self._status is not None) else None
            # Quá thời gian servo tự đóng mà chưa có bản tin mới: không biết cửa còn mở không
            if state and state["door_open"] and age is not None and age >= SERVO_SECONDS:
                state["door_open"] = None
            data: dict = {
                "device": self.device,
                "broker": self._broker,
                "online": self._online,
                "age": age,
                "status": state,
                "events": [],
                "last": None,
                "users": [],
                "last_cmd_result": self._last_cmd_result,
                "logs": get_logs(),
            }
        try:
            user_rows = self.store.list_users()
            name_map = dict(user_rows)
            events = self.store.recent_events(self.device, 100)
            last = self.store.last_open_event(self.device)
        except sqlite3.Error:
            data["dbError"] = True
            return data

        # Gắn tên vào sự kiện theo ID, trừ lệnh mở từ xa
        for ev in events:
            uid = ev.get("user")
            if uid is not None and ev.get("reason") != 15 and uid in name_map:
                ev["name"] = name_map[uid]
        if last is not None:
            uid = last.get("user")
            if uid is not None and last.get("reason") != 15 and uid in name_map:
                last["name"] = name_map[uid]

        data["events"] = events
        data["last"] = last
        data["users"] = [
            {"id": uid, "name": name, "oled": names.to_oled_name(name)} for uid, name in user_rows
        ]
        return data

    def save_user(self, uid: int, raw_name: str) -> dict:
        """
        @brief  Lưu tên người dùng và gửi xuống OLED.
        @param  uid: ID người dùng, từ 0 đến 31
        @param  raw_name: tên có dấu.
        @retval ID, tên đã chuẩn hóa và tên trên OLED, báo ValueError nếu sai.
        """
        if not isinstance(uid, int) or isinstance(uid, bool) or not (0 <= uid < names.USER_MAX):
            raise ValueError(f"ID phải từ 0 đến {names.USER_MAX - 1}")
        name = names.validate_name(raw_name)
        self.store.set_user(uid, name)
        self._names_wake.set()
        oled = names.to_oled_name(name)
        log(f"[TEN] Luu ID {uid}: {name} (OLED: {oled})")
        return {"id": uid, "name": name, "oled": oled}

    def delete_user(self, uid: int) -> None:
        """
        @brief  Xóa tên người dùng, không xóa vân tay và PIN trên khóa.
        @param  uid: ID người dùng, từ 0 đến 31.
        @retval None
        """
        if not isinstance(uid, int) or isinstance(uid, bool) or not (0 <= uid < names.USER_MAX):
            raise ValueError(f"ID phải từ 0 đến {names.USER_MAX - 1}")
        self.store.delete_user(uid)
        self._names_wake.set()
        log(f"[TEN] Da xoa ten ID {uid}")

    def send_command(self, cmd_text: str) -> str:
        """
        @brief  Gửi 1 lệnh từ xa xuống STM32.
        @param  cmd_text: dòng lệnh, ví dụ "mo" hoặc "xoa 3".
        @retval Thông báo đã gửi. Kết quả thực hiện đến sau trong last_cmd_result.
        """
        with self._mu:
            connected = self._broker
        if not connected:
            raise RuntimeError("Chưa kết nối MQTT tới broker")
        msg = self.remote.command(self.store, cmd_text, int(time.time()))
        if msg is None:
            raise ValueError("Lệnh trống")
        info = self.client.publish(self.cmd_topic, msg, qos=1, retain=False)
        if info.rc != mqtt.MQTT_ERR_SUCCESS:
            raise RuntimeError(f"Gửi lệnh lỗi: {mqtt.error_string(info.rc)}")
        log(f'[LENH] Da gui "{cmd_text}"')
        return f'Đã gửi lệnh "{cmd_text}"'

    def _on_connect(self, cli: mqtt.Client, _userdata, _flags, reason_code, _properties) -> None:
        """
        @brief  Thư viện MQTT gọi khi có kết quả kết nối: đăng ký các topic.
        @param  cli: kết nối MQTT
        @param  _userdata: không sử dụng
        @param  _flags: không sử dụng
        @param  reason_code: mã kết quả kết nối
        @param  _properties: không sử dụng.
        @retval None
        """
        if reason_code.is_failure:
            log(f"[MQTT] Ket noi that bai ({reason_code}), thu lai sau 5s")
            return
        self.connection(True)
        self._names_wake.set()
        log(f"[MQTT] Da ket noi, nghe {', '.join(self.topics)}")
        for t in self.topics:
            rc, _ = cli.subscribe(t, qos=1)
            if rc != mqtt.MQTT_ERR_SUCCESS:
                log(f"[MQTT] Loi subscribe {t}: {mqtt.error_string(rc)}")

    def _on_disconnect(self, _cli: mqtt.Client, _userdata, _flags, reason_code, _properties) -> None:
        """
        @brief  Thư viện MQTT gọi khi mất kết nối.
        @param  _cli: không sử dụng
        @param  _userdata: không sử dụng
        @param  _flags: không sử dụng
        @param  reason_code: lý do mất kết nối
        @param  _properties: không sử dụng.
        @retval None
        """
        self.connection(False)
        if reason_code != 0 and not self._stop.is_set():
            log(f"[MQTT] Mat ket noi ({reason_code}), thu lai sau 5s")

    def _on_message(self, _cli: mqtt.Client, _userdata, msg: mqtt.MQTTMessage) -> None:
        """
        @brief  Thư viện MQTT gọi khi có bản tin: chỉ đưa vào hàng đợi.
        @param  _cli: không sử dụng
        @param  _userdata: không sử dụng
        @param  msg: bản tin nhận được.
        @retval None
        """
        self._msg_queue.put((time.monotonic(), msg))

    def _msg_worker(self) -> None:
        """
        @brief  Luồng xử lý bản tin: chọn hàm xử lý theo topic rồi xác nhận với broker.
        @param  None
        @retval None
        """
        online: dict[str, bool] = {}  # Trạng thái đã in của từng ESP32
        while not self._stop.is_set():
            try:
                received, p = self._msg_queue.get(timeout=0.5)
            except queue.Empty:
                continue
            try:
                if p.topic.endswith("/cmd_result"):
                    res = self.remote.on_result(self.store, p.payload)
                    if res is not None:
                        with self._mu:
                            self._last_cmd_result = res
                elif p.topic.endswith("/status"):
                    accepted = self.remote.on_status(self.store, p.payload)
                    self.observe_status(p.topic, p.payload, p.retain, received, accepted)
                elif p.topic.endswith("/online"):
                    self.observe_online(p.topic, p.payload, p.retain, received)
                    up = p.payload == b"1"
                    if online.get(p.topic) != up:
                        online[p.topic] = up
                        state_str = "ESP32 DA KET NOI" if up else "ESP32 MAT KET NOI"
                        retain_str = " (trang thai broker luu tu truoc)" if p.retain else ""
                        log(f"[ONLINE] {p.topic}: {state_str}{retain_str}")
                else:
                    handle(self.aes, self.store, p.payload)
            except sqlite3.Error as exc:
                log(f"[EDGE] Loi SQLite ({exc}), khong ACK -> broker gui lai")
            except Exception as exc:
                log(f"[EDGE] Loi xu ly ban tin ({exc}), khong ACK")
            else:
                # Chỉ đến đây khi không có lỗi. Bản tin hỏng cũng được xác nhận để broker không gửi lại mãi
                if p.qos >= 1:
                    rc = self.client.ack(p.mid, p.qos)
                    if rc != mqtt.MQTT_ERR_SUCCESS:
                        log(f"[MQTT] Loi ACK: {mqtt.error_string(rc)}")

    def _mqtt_worker(self) -> None:
        """
        @brief  Luồng giữ kết nối MQTT, lỗi thì thử lại sau 5 giây.
        @param  None
        @retval None
        """
        host = self.mqtt_cfg.get("host", "")
        port = int(self.mqtt_cfg.get("port", 8883))
        while not self._stop.is_set():
            try:
                self.client.connect(host, port, keepalive=60)
                break
            except Exception as exc:
                log(f"[MQTT] Mat ket noi ({exc}), thu lai sau 5s")
                if self._stop.wait(5.0):
                    return
        if not self._stop.is_set():
            self.client.loop_forever(retry_first_connection=True)

    def start(self) -> None:
        """
        @brief  Chạy các luồng: xử lý bản tin, gửi tên và kết nối MQTT.
        @param  None
        @retval None
        """
        threading.Thread(target=self._msg_worker, daemon=True).start()
        threading.Thread(
            target=names.worker,
            args=(self.store, self.client, self.aes_down, self.device, self.names_topic),
            kwargs={"wake": self._names_wake, "stop_event": self._stop},
            daemon=True,
        ).start()
        threading.Thread(target=self._mqtt_worker, daemon=True).start()

    def stop(self) -> None:
        """
        @brief  Dừng các luồng, ngắt MQTT và đóng SQLite.
        @param  None
        @retval None
        """
        self._stop.set()
        self._names_wake.set()
        try:
            self.client.disconnect()
        except Exception:
            pass
        self.store.close()


# Private functions -----------------------------------------------------------
def _show_startup_error(msg: str, cli: bool) -> None:
    """
    @brief  Báo lỗi khi khởi động bằng cửa sổ hoặc in ra màn hình.
    @param  msg: nội dung lỗi
    @param  cli: True: đang chạy với --cli, không mở cửa sổ.
    @retval None
    """
    if not cli:
        try:
            import tkinter as tk
            from tkinter import messagebox

            root = tk.Tk()
            root.withdraw()
            messagebox.showerror("LockScope - Lỗi cấu hình", msg)
            root.destroy()
            return
        except Exception:
            pass
    if sys.stderr is not None:
        print(msg, file=sys.stderr)


# Main ------------------------------------------------------------------------
def main() -> int:
    """
    @brief  Đọc config.ini và khóa AES, rồi chạy giao diện hoặc chế độ dòng lệnh.
    @param  None
    @retval 0 nếu kết thúc bình thường, 1 nếu lỗi cấu hình.
    """
    frozen = getattr(sys, "frozen", False)  # True: đang chạy từ file .exe
    default_cfg = Path(sys.executable).resolve().parent / "config.ini" if frozen else Path("config.ini")
    parser = argparse.ArgumentParser(description="LockScope Door Edge")
    parser.add_argument("config", nargs="?", type=Path, default=default_cfg)
    parser.add_argument("--cli", action="store_true", help="Run headless in terminal without GUI")
    args = parser.parse_args()

    cfg_path = args.config
    # Tắt interpolation để mật khẩu chứa ký tự % vẫn đọc đúng
    cfg = configparser.ConfigParser(interpolation=None)
    try:
        with cfg_path.open("r", encoding="utf-8") as f:
            cfg.read_file(f)
    except OSError as exc:
        _show_startup_error(
            f"Không đọc được {cfg_path} ({exc}).\nHãy chép config.example.ini thành config.ini rồi điền thông tin.",
            args.cli,
        )
        return 1

    def get(sec: str, key: str) -> str:
        """
        @brief  Đọc 1 giá trị trong config.ini.
        @param  sec: tên mục
        @param  key: tên giá trị.
        @retval Giá trị đã bỏ khoảng trắng, rỗng nếu không có.
        """
        return cfg.get(sec, key, fallback="").strip()

    base_dir = cfg_path.parent if str(cfg_path.parent) else Path(".")
    key_path = base_dir / get("aes", "key_file")
    try:
        key_text = key_path.read_text(encoding="utf-8", errors="replace")
        # Mỗi chiều dùng 1 khóa riêng: STM32 gửi lên và Edge gửi xuống
        aes = AESGCM(parse_key(key_text, "COMM_AES_KEY"))
        aes_down = AESGCM(parse_key(key_text, "COMM_AES_KEY_DOWN"))
    except (OSError, ValueError) as exc:
        _show_startup_error(f"Lỗi khóa AES ({key_path}): {exc}", args.cli)
        return 1

    db_name = get("edge", "db") or "events.db"
    store = Store(str(base_dir / db_name))
    topic = get("mqtt", "topic") or "door/+/event"
    try:
        port = int(get("mqtt", "port") or "8883")
    except ValueError:
        port = 8883
    try:
        device = int(get("names", "device") or "1")
    except ValueError:
        device = 1

    ota_base = Path(sys.executable).resolve().parent if getattr(sys, "frozen", False) else Path(__file__).resolve().parent
    service = EdgeService(
        store=store,
        aes=aes,
        aes_down=aes_down,
        device=device,
        mqtt_cfg={
            "host": get("mqtt", "host"),
            "port": port,
            "user": get("mqtt", "user"),
            "password": get("mqtt", "password"),
            "client_id": get("mqtt", "client_id") or f"door-edge-{device:02d}",
        },
        topic=topic,
        names_topic=get("names", "topic") or f"door/{device:02d}/users",
        ota_cfg={
            "host": get("ota", "host"),
            "user": get("ota", "user") or "admin",
            "password": get("ota", "password"),
            "key_file": get("ota", "key_file"),
            "bin_file": get("ota", "bin_file"),
            "base_dir": str(ota_base),
        },
    )

    service.start()
    try:
        if args.cli:
            service.remote.console(store, service.client, service.cmd_topic)
        else:
            # Chỉ nạp giao diện khi cần, --cli chạy được cả khi không có customtkinter
            import app

            app.run_app(service)
    except KeyboardInterrupt:
        pass
    finally:
        service.stop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
