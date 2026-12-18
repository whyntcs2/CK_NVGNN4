"""Door-edge daemon: MQTT (TLS) -> AES-128-GCM -> Protobuf -> SQLite + Google Sheet."""

import argparse
import configparser
from datetime import datetime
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

from dashboard import Dashboard, serve
import names
from proto import AccessEvent, ProtoError
from remote import Remote
from store import Outcome, REASON_REPLAY, Row, SEAL_HDR, SEAL_TAG, Store, http_get, log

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


def sheet_record(r: Row) -> bytes:
    seq = (r.boot << 32) | r.counter
    user16 = r.user if (r.user is not None and 0 <= r.user <= 0xFFFF) else 0xFFFF
    return struct.pack(
        "<IQIHBBBBBBI",
        r.device,
        seq,
        r.epoch,
        user16,
        r.method & 0xFF,
        r.result & 0xFF,
        r.door & 0xFF,
        r.reason & 0xFF,
        1 if r.time_valid else 0,
        0,
        r.rx_epoch,
    )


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


def sheet_worker(store: Store, url: str, key: str, batch: int) -> None:
    wait = 10
    while True:
        try:
            rows = store.unsent(batch)
        except Exception as exc:
            log(f"[SHEET] Loi SQLite: {exc}")
            time.sleep(wait)
            continue

        if not rows:
            time.sleep(2)
            continue

        hex_data = b"".join(sheet_record(r) for r in rows).hex()
        try:
            body = http_get(url, [("k", key), ("a", "log"), ("d", hex_data)], key)
            if not body.startswith("OK"):
                raise RuntimeError(f"Sheet tra loi: {body[:60]}")
            store.mark_sent(rows)
            log(f"[SHEET] Da gui {len(rows)} su kien")
            wait = 10
        except Exception as exc:
            log(f"[SHEET] Loi ({exc}), thu lai sau {wait}s")
            time.sleep(wait)
            wait = min(wait * 2, 60)


def main() -> int:
    parser = argparse.ArgumentParser(description="Door Edge")
    parser.add_argument("config", nargs="?", type=Path, default=Path("config.ini"))
    parser.add_argument("--dashboard", action="store_true", help="Start a read-only local dashboard")
    parser.add_argument("--port", type=int, default=8765, help="Dashboard HTTP port")
    args = parser.parse_args()
    cfg_path = args.config
    cfg = configparser.ConfigParser(interpolation=None)
    try:
        with cfg_path.open("r", encoding="utf-8") as f:
            cfg.read_file(f)
    except OSError as exc:
        print(
            f"Khong doc duoc {cfg_path} ({exc}): chep config.example.ini thanh config.ini roi dien thong tin",
            file=sys.stderr,
        )
        return 1

    def get(sec: str, key: str) -> str:
        return cfg.get(sec, key, fallback="").strip()

    base_dir = cfg_path.parent if str(cfg_path.parent) else Path(".")
    key_path = base_dir / get("aes", "key_file")
    try:
        key_text = key_path.read_text(encoding="utf-8", errors="replace")
    except OSError as exc:
        print(f"Khong doc duoc {key_path}: {exc}", file=sys.stderr)
        return 1

    try:
        aes = AESGCM(parse_key(key_text, "COMM_AES_KEY"))
        aes_down = AESGCM(parse_key(key_text, "COMM_AES_KEY_DOWN"))
    except ValueError as exc:
        print(str(exc), file=sys.stderr)
        return 1

    db_name = get("edge", "db") or "events.db"
    store = Store(str(base_dir / db_name))

    url = get("sheet", "url")
    sheet_key = get("sheet", "key")
    if not url:
        log("[SHEET] Chua dien url -> chi luu SQLite, khong co bang ten")
    else:
        try:
            batch = int(get("sheet", "batch") or "10")
        except ValueError:
            batch = 10
        batch = max(1, min(25, batch))
        threading.Thread(
            target=sheet_worker,
            args=(store, url, sheet_key, batch),
            daemon=True,
        ).start()

    topic = get("mqtt", "topic") or "door/+/event"
    host = get("mqtt", "host")
    try:
        port = int(get("mqtt", "port") or "8883")
    except ValueError:
        port = 8883
    client_id = get("mqtt", "client_id")

    client = mqtt.Client(
        callback_api_version=CallbackAPIVersion.VERSION2,
        client_id=client_id,
        clean_session=False,
        protocol=mqtt.MQTTv311,
        manual_ack=True,
    )
    client.username_pw_set(get("mqtt", "user"), get("mqtt", "password"))
    client.tls_set()
    client.reconnect_delay_set(min_delay=5, max_delay=5)

    try:
        device = int(get("names", "device") or "1")
    except ValueError:
        device = 1
    remote = Remote(aes, aes_down, device)
    view = None
    server = None
    if args.dashboard:
        try:
            view = Dashboard(device, base_dir / db_name)
            server = serve(view, args.port)
        except (OSError, OverflowError) as exc:
            log(f"[DASHBOARD] Khong mo duoc cong ({exc}), Edge van chay")
            view = None

    cmd_topic = f"door/{device:02d}/cmd"
    threading.Thread(target=remote.console, args=(store, client, cmd_topic), daemon=True).start()

    topics = [topic, "door/+/cmd_result", "door/+/status", "door/+/online"]
    if url:
        names_topic = get("names", "topic") or "door/01/users"
        try:
            period_sec = max(1, int(get("names", "period") or "30"))
        except ValueError:
            period_sec = 30
        threading.Thread(
            target=names.worker,
            args=(store, client, aes_down, device, names_topic, url, sheet_key, float(period_sec)),
            kwargs={"on_names": view.update_names if view else None},
            daemon=True,
        ).start()

    msg_queue: queue.Queue[tuple[float, mqtt.MQTTMessage]] = queue.Queue()

    def msg_worker() -> None:
        online: dict[str, bool] = {}
        while True:
            received, p = msg_queue.get()
            try:
                if p.topic.endswith("/cmd_result"):
                    remote.on_result(store, p.payload)
                elif p.topic.endswith("/status"):
                    accepted = remote.on_status(store, p.payload)
                    if view:
                        view.observe(p.topic, p.payload, p.retain, received, accepted)
                elif p.topic.endswith("/online"):
                    if view:
                        view.observe(p.topic, p.payload, p.retain, received)
                    up = p.payload == b"1"
                    if online.get(p.topic) != up:
                        online[p.topic] = up
                        state_str = "ESP32 DA KET NOI" if up else "ESP32 MAT KET NOI"
                        retain_str = " (trang thai broker luu tu truoc)" if p.retain else ""
                        log(f"[ONLINE] {p.topic}: {state_str}{retain_str}")
                else:
                    handle(aes, store, p.payload)
            except sqlite3.Error as exc:
                log(f"[EDGE] Loi SQLite ({exc}), khong ACK -> broker gui lai")
            except Exception as exc:
                log(f"[EDGE] Loi xu ly ban tin ({exc}), khong ACK")
            else:
                if p.qos >= 1:
                    rc = client.ack(p.mid, p.qos)
                    if rc != mqtt.MQTT_ERR_SUCCESS:
                        log(f"[MQTT] Loi ACK: {mqtt.error_string(rc)}")

    threading.Thread(target=msg_worker, daemon=True).start()

    def on_connect(cli: mqtt.Client, _userdata, _flags, reason_code, _properties) -> None:
        if reason_code.is_failure:
            log(f"[MQTT] Ket noi that bai ({reason_code}), thu lai sau 5s")
            return
        if view:
            view.connection(True)
        log(f"[MQTT] Da ket noi, nghe {', '.join(topics)}")
        for t in topics:
            rc, _ = cli.subscribe(t, qos=1)
            if rc != mqtt.MQTT_ERR_SUCCESS:
                log(f"[MQTT] Loi subscribe {t}: {mqtt.error_string(rc)}")

    def on_disconnect(_cli: mqtt.Client, _userdata, _flags, reason_code, _properties) -> None:
        if view:
            view.connection(False)
        if reason_code != 0:
            log(f"[MQTT] Mat ket noi ({reason_code}), thu lai sau 5s")

    def on_message(_cli: mqtt.Client, _userdata, msg: mqtt.MQTTMessage) -> None:
        msg_queue.put((time.monotonic(), msg))

    client.on_connect = on_connect
    client.on_disconnect = on_disconnect
    client.on_message = on_message

    try:
        while True:
            try:
                client.connect(host, port, keepalive=60)
                break
            except Exception as exc:
                log(f"[MQTT] Mat ket noi ({exc}), thu lai sau 5s")
                time.sleep(5)
        client.loop_forever(retry_first_connection=True)
    except KeyboardInterrupt:
        pass
    finally:
        if server:
            server.shutdown()
            server.server_close()
        store.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
