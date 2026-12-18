"""Local SQLite user-name sync over encrypted retained MQTT topics."""

import struct
import threading
import time
import unicodedata

from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import paho.mqtt.client as mqtt

from proto import UserName
from store import Store, log

USER_MAX = 32
NAME_MAX = 21
DISPLAY_NAME_MAX = 64
T_EPOCH = 1_767_225_600


def to_oled_name(name: str) -> str:
    """Strip Vietnamese diacritics and clamp to printable ASCII <= NAME_MAX for OLED."""
    s = unicodedata.normalize("NFKD", name.replace("Đ", "D").replace("đ", "d"))
    ascii_only = "".join(c for c in s if not unicodedata.combining(c) and 0x20 <= ord(c) <= 0x7E)
    return " ".join(ascii_only.split())[:NAME_MAX].rstrip()


def validate_name(raw_name: str) -> str:
    """Validate and normalize a UTF-8 display name for desktop UI + OLED."""
    cleaned = raw_name.rstrip("\r")
    if not all(ord(c) >= 0x20 and ord(c) != 0x7F for c in cleaned):
        raise ValueError("Ten chua ky tu khong hop le")
    name = " ".join(cleaned.split())
    if not name:
        raise ValueError("Ten khong duoc de trong")
    if len(name) > DISPLAY_NAME_MAX:
        raise ValueError(f"Ten toi da {DISPLAY_NAME_MAX} ky tu")
    if not to_oled_name(name):
        raise ValueError("Ten phai co it nhat 1 chu cai hoac chu so")
    return name


def seal_name(aes: AESGCM, device: int, boot: int, t: int, user_id: int, name: str) -> bytes:
    assert 0 <= user_id < USER_MAX and 0 <= t < (1 << 24)
    iv = struct.pack("<II", device, boot) + t.to_bytes(3, "little") + bytes([user_id])
    pb = UserName(id=user_id, name=name).encode()
    return iv + aes.encrypt(iv, pb, None)


def changes(published: list[tuple[int, str] | None], boot: int, rows: list[tuple[int, str]]) -> list[tuple[int, str]]:
    row_map = dict(rows)
    out: list[tuple[int, str]] = []
    for uid in range(USER_MAX):
        want = row_map.get(uid, "")
        if published[uid] != (boot, want):
            out.append((uid, want))
    return out


def minutes_since_2026(now_unix: int) -> int:
    if now_unix < T_EPOCH:
        return 0
    return (now_unix - T_EPOCH) // 60


def next_t(store: Store, now_unix: int) -> int:
    prev = store.meta("names_t")
    base = 0 if prev is None else prev + 1
    t = max(base, minutes_since_2026(now_unix), 1)
    if t >= (1 << 24):
        raise ValueError("T vuot 24 bit: doi khoa chieu xuong")
    store.set_meta("names_t", t)
    return t


def worker(
    store: Store,
    client: mqtt.Client,
    aes: AESGCM,
    device: int,
    topic: str,
    wake: threading.Event | None = None,
    stop_event: threading.Event | None = None,
) -> None:
    cleared_legacy = False
    published: list[tuple[int, str] | None] = [None] * USER_MAX

    while stop_event is None or not stop_event.is_set():
        if not cleared_legacy and client.is_connected():
            info = client.publish(topic, b"", qos=1, retain=True)
            if info.rc == mqtt.MQTT_ERR_SUCCESS:
                cleared_legacy = True

        try:
            rows = store.list_users()
            boot = store.latest_boot(device)
        except Exception as exc:
            log(f"[TEN] Loi SQLite: {exc}")
            rows = None
            boot = None

        if rows is not None and boot is not None and client.is_connected():
            oled_rows = [(uid, to_oled_name(name)) for uid, name in rows]
            todo = changes(published, boot, oled_rows)
            if todo:
                try:
                    t = next_t(store, int(time.time()))
                    sent = 0
                    for uid, name in todo:
                        msg = seal_name(aes, device, boot, t, uid, name)
                        pub_info = client.publish(f"{topic}/{uid}", msg, qos=1, retain=True)
                        if pub_info.rc == mqtt.MQTT_ERR_SUCCESS:
                            published[uid] = (boot, name)
                            sent += 1
                        else:
                            log(f"[TEN] Gui ID {uid} loi ({mqtt.error_string(pub_info.rc)})")
                    if sent:
                        log(
                            f"[TEN] Gui {sent} ban tin ten ({topic}/<ID>) cho boot {boot}, "
                            f"T = {t}, hien co {len(rows)} nguoi"
                        )
                except Exception as exc:
                    log(f"[TEN] {exc}")

        if wake is not None:
            wake.wait(2.0)
            wake.clear()
        else:
            time.sleep(2)
