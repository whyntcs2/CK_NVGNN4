"""Door-edge service & desktop entrypoint: MQTT (TLS) -> AES-128-GCM -> Protobuf -> SQLite."""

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

STALE_SECONDS = 90
SERVO_SECONDS = 3
VN_TZ = timezone(timedelta(hours=7))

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
METHODS = ["?", "Van tay", "PIN", "He thong"]
RESULTS = ["SAI", "DUNG", "CANH BAO"]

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


def is_open_event(ev: dict) -> bool:
    return ev.get("result") == 1 and ev.get("door") == 1 and ev.get("reason") in (0, 15)


def event_method_vi(ev: dict) -> str:
    if ev.get("reason") == 15:
        return "Từ xa qua Edge"
    m = ev.get("method", 0)
    return METHODS_VI[m] if 0 <= m < len(METHODS_VI) else "Chưa rõ"


def event_who_vi(ev: dict) -> str:
    if ev.get("reason") == 15:
        return "Từ xa qua Edge"
    uid = ev.get("user")
    if uid is None:
        return "Hệ thống" if ev.get("method") == 3 else "Chưa rõ ID"
    return ev.get("name") or f"ID {uid}"


def event_desc_vi(ev: dict) -> str:
    reason = ev.get("reason", -1)
    if reason == 0:
        return "Lệnh mở bằng " + event_method_vi(ev).lower().replace("pin", "PIN")
    return REASONS_VI[reason] if 0 <= reason < len(REASONS_VI) else "Sự kiện khác"


def event_time_info(ev: dict) -> tuple[int, str]:
    if ev.get("time_valid") and (ev.get("epoch") or 0) > 0:
        return int(ev["epoch"]), ""
    if (ev.get("rx_epoch") or 0) > 0:
        return int(ev["rx_epoch"]), "ESP nhận"
    return int(ev.get("edge_epoch") or 0), "Edge ghi"


def format_vn_time(epoch: int, with_date: bool = True) -> str:
    if epoch <= 0:
        return "Chưa rõ thời gian"
    dt = datetime.fromtimestamp(epoch, tz=VN_TZ)
    return dt.strftime("%H:%M:%S · %d/%m/%Y" if with_date else "%H:%M:%S")


def export_events_csv(events: list[dict], path: Path) -> None:
    def safe_cell(val: object) -> str:
        s = "" if val is None else str(val)
        return ("'" + s) if s.lstrip().startswith(("=", "+", "@", "-")) else s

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
    tag = f"#define {name}"
    start = 0
    at = -1
    while True:
        idx = header.find(tag, start)
        if idx == -1:
            break
        after_pos = idx + len(tag)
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


class OpenError(Exception):
    def __init__(self, kind: str, message: str) -> None:
        super().__init__(message)
        self.kind = kind


def open_event(aes: AESGCM, msg: bytes) -> tuple[int, AccessEvent]:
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
    if ev.boot_id == 0 or (ev.device, ev.boot_id, ev.counter) != (iv_dev, iv_boot, iv_ctr):
        raise OpenError("mismatch", "header khac noi dung da ma hoa")
    return rx_epoch, ev


def describe(ev: AccessEvent) -> str:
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
    if outcome is Outcome.REPLAY:
        store.add_warning(ev.device)
    return outcome


class EdgeService:
    """Thread-safe controller bridging MQTT, SQLite, encrypted commands, and the desktop UI."""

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

        self._mu = threading.Lock()
        self._broker = False
        self._online: bool | None = None
        self._status: dict | None = None
        self._status_at: float | None = None
        self._connected_at = 0.0
        self._last_cmd_result: str | None = None

        self._msg_queue: queue.Queue[tuple[float, mqtt.MQTTMessage]] = queue.Queue()
        self._names_wake = threading.Event()
        self._stop = threading.Event()

        if client is not None:
            self.client = client
        else:
            cli = mqtt.Client(
                callback_api_version=CallbackAPIVersion.VERSION2,
                client_id=self.mqtt_cfg.get("client_id", "door-edge-01"),
                clean_session=False,
                protocol=mqtt.MQTTv311,
                manual_ack=True,
            )
            cli.username_pw_set(self.mqtt_cfg.get("user", ""), self.mqtt_cfg.get("password", ""))
            cli.tls_set()
            cli.reconnect_delay_set(min_delay=5, max_delay=5)
            cli.on_connect = self._on_connect
            cli.on_disconnect = self._on_disconnect
            cli.on_message = self._on_message
            self.client = cli

    def connection(self, connected: bool) -> None:
        with self._mu:
            self._broker = connected
            self._connected_at = time.monotonic()
            self._online = None
            self._status = None
            self._status_at = None

    def observe_online(self, topic: str, payload: bytes, retained: bool, received: float) -> None:
        with self._mu:
            if not self._broker or received < self._connected_at:
                return
            if topic == self.prefix + "online":
                if payload == b"0":
                    self._online = False
                    self._status = None
                    self._status_at = None
                elif payload == b"1" and not retained:
                    self._online = True

    def observe_status(
        self,
        topic: str,
        payload: bytes,
        retained: bool,
        received: float,
        accepted: DoorStatus | None,
    ) -> None:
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
        with self._mu:
            age = int(time.monotonic() - self._status_at) if self._status_at is not None else None
            fresh = self._broker and bool(self._online) and age is not None and age < STALE_SECONDS
            state = dict(self._status) if (fresh and self._status is not None) else None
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
        if not isinstance(uid, int) or isinstance(uid, bool) or not (0 <= uid < names.USER_MAX):
            raise ValueError(f"ID phải từ 0 đến {names.USER_MAX - 1}")
        name = names.validate_name(raw_name)
        self.store.set_user(uid, name)
        self._names_wake.set()
        oled = names.to_oled_name(name)
        log(f"[TEN] Luu ID {uid}: {name} (OLED: {oled})")
        return {"id": uid, "name": name, "oled": oled}

    def delete_user(self, uid: int) -> None:
        if not isinstance(uid, int) or isinstance(uid, bool) or not (0 <= uid < names.USER_MAX):
            raise ValueError(f"ID phải từ 0 đến {names.USER_MAX - 1}")
        self.store.delete_user(uid)
        self._names_wake.set()
        log(f"[TEN] Da xoa ten ID {uid}")

    def send_command(self, cmd_text: str) -> str:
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
        self.connection(False)
        if reason_code != 0 and not self._stop.is_set():
            log(f"[MQTT] Mat ket noi ({reason_code}), thu lai sau 5s")

    def _on_message(self, _cli: mqtt.Client, _userdata, msg: mqtt.MQTTMessage) -> None:
        self._msg_queue.put((time.monotonic(), msg))

    def _msg_worker(self) -> None:
        online: dict[str, bool] = {}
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
                if p.qos >= 1:
                    rc = self.client.ack(p.mid, p.qos)
                    if rc != mqtt.MQTT_ERR_SUCCESS:
                        log(f"[MQTT] Loi ACK: {mqtt.error_string(rc)}")

    def _mqtt_worker(self) -> None:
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
        threading.Thread(target=self._msg_worker, daemon=True).start()
        threading.Thread(
            target=names.worker,
            args=(self.store, self.client, self.aes_down, self.device, self.names_topic),
            kwargs={"wake": self._names_wake, "stop_event": self._stop},
            daemon=True,
        ).start()
        threading.Thread(target=self._mqtt_worker, daemon=True).start()

    def stop(self) -> None:
        self._stop.set()
        self._names_wake.set()
        try:
            self.client.disconnect()
        except Exception:
            pass
        self.store.close()


def _show_startup_error(msg: str, cli: bool) -> None:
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


def main() -> int:
    frozen = getattr(sys, "frozen", False)
    default_cfg = Path(sys.executable).resolve().parent / "config.ini" if frozen else Path("config.ini")
    parser = argparse.ArgumentParser(description="LockScope Door Edge")
    parser.add_argument("config", nargs="?", type=Path, default=default_cfg)
    parser.add_argument("--cli", action="store_true", help="Run headless in terminal without GUI")
    args = parser.parse_args()

    cfg_path = args.config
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
        return cfg.get(sec, key, fallback="").strip()

    base_dir = cfg_path.parent if str(cfg_path.parent) else Path(".")
    key_path = base_dir / get("aes", "key_file")
    try:
        key_text = key_path.read_text(encoding="utf-8", errors="replace")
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
            import app

            app.run_app(service)
    except KeyboardInterrupt:
        pass
    finally:
        service.stop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
