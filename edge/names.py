"""Google Sheet user-name sync over encrypted retained MQTT topics."""

from collections.abc import Callable
import struct
import time

from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import paho.mqtt.client as mqtt

from proto import UserName
from store import Store, http_get, log

USER_MAX = 32
NAME_MAX = 16
T_EPOCH = 1_767_225_600


def parse_users(body: str) -> list[tuple[int, str]] | None:
    lines = body.split("\n")
    if not lines or not lines[0].startswith("OK"):
        return None
    out: list[tuple[int, str]] = []
    for raw_line in lines[1:]:
        id_part, sep, name_part = raw_line.partition("|")
        if not sep:
            continue
        name = name_part.rstrip("\r")
        id_s = id_part.strip()
        if not id_s.isdigit():
            continue
        uid = int(id_s)
        ok_name = bool(name) and len(name) <= NAME_MAX and all(0x20 <= ord(c) <= 0x7E for c in name)
        if uid < USER_MAX and ok_name and not any(i == uid for i, _ in out):
            out.append((uid, name))
    return out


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


def fetch(url: str, key: str) -> list[tuple[int, str]]:
    body = http_get(url, [("k", key), ("a", "users")], key)
    users = parse_users(body)
    if users is None:
        raise RuntimeError(f"Sheet tra loi: {body[:60]}")
    return users


def worker(
    store: Store,
    client: mqtt.Client,
    aes: AESGCM,
    device: int,
    topic: str,
    url: str,
    key: str,
    period_sec: float,
    on_names: Callable[[list[tuple[int, str]]], None] | None = None,
) -> None:
    info = client.publish(topic, b"", qos=1, retain=True)
    if info.rc != mqtt.MQTT_ERR_SUCCESS:
        log(f"[TEN] Khong xoa duoc retained cu tren {topic}: {mqtt.error_string(info.rc)}")

    rows: list[tuple[int, str]] | None = None
    fetched: float | None = None
    published: list[tuple[int, str] | None] = [None] * USER_MAX

    while True:
        now_mono = time.monotonic()
        if fetched is None or (now_mono - fetched) >= period_sec:
            fetched = now_mono
            try:
                rows = fetch(url, key)
            except Exception as exc:
                log(f"[TEN] Lay bang ten loi ({exc})")
                if on_names:
                    on_names([])
            else:
                if on_names:
                    on_names(rows)

        try:
            boot = store.latest_boot(device)
        except Exception as exc:
            log(f"[TEN] Loi SQLite: {exc}")
            boot = None

        if rows is not None and boot is not None:
            todo = changes(published, boot, rows)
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
                    log(
                        f"[TEN] Gui {sent} ban tin ten (moi nguoi 1 topic {topic}/<ID>) cho boot {boot}, "
                        f"T = {t}, hien co {len(rows)} nguoi"
                    )
                except Exception as exc:
                    log(f"[TEN] {exc}")

        time.sleep(2)
