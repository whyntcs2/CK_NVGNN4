"""
******************************************************************************
@file    names.py
@brief   Đồng bộ tên người dùng từ SQLite xuống OLED của STM32.
         Mỗi người 1 topic <topic>/<ID>, nội dung được mã hóa và broker giữ lại (retained)
         để ESP32 kết nối lúc nào cũng nhận được tên mới nhất.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
import struct
import threading
import time
import unicodedata

from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import paho.mqtt.client as mqtt

from proto import UserName
from store import Store, log

# Exported constants ----------------------------------------------------------
USER_MAX = 32            # Số người dùng tối đa, ID 0..31
NAME_MAX = 21            # Số ký tự tối đa trên OLED, vừa 1 dòng
DISPLAY_NAME_MAX = 64    # Số ký tự tối đa của tên hiện trên máy tính
T_EPOCH = 1_767_225_600  # 00:00 ngày 01/01/2026 giờ UTC


# Exported functions ----------------------------------------------------------
def to_oled_name(name: str) -> str:
    """
    @brief  Đổi tên có dấu thành tên không dấu để hiện trên OLED.
    @note   Ký tự không có trong bảng ASCII (ví dụ emoji) bị bỏ.
    @param  name: tên có dấu.
    @retval Tên không dấu, tối đa NAME_MAX ký tự.
    """
    # NFKD tách chữ và dấu thành 2 ký tự riêng để bỏ dấu; chữ Đ không tách được nên đổi tay
    s = unicodedata.normalize("NFKD", name.replace("Đ", "D").replace("đ", "d"))
    ascii_only = "".join(c for c in s if not unicodedata.combining(c) and 0x20 <= ord(c) <= 0x7E)
    return " ".join(ascii_only.split())[:NAME_MAX].rstrip()


def validate_name(raw_name: str) -> str:
    """
    @brief  Kiểm tra tên người dùng nhập và bỏ khoảng trắng thừa.
    @param  raw_name: tên vừa nhập.
    @retval Tên hợp lệ, báo ValueError nếu tên sai.
    """
    cleaned = raw_name.rstrip("\r")
    if not all(ord(c) >= 0x20 and ord(c) != 0x7F for c in cleaned):
        raise ValueError("Ten chua ky tu khong hop le")
    name = " ".join(cleaned.split())
    if not name:
        raise ValueError("Ten khong duoc de trong")
    if len(name) > DISPLAY_NAME_MAX:
        raise ValueError(f"Ten toi da {DISPLAY_NAME_MAX} ky tu")
    # Tên chỉ có emoji thì trên OLED không còn ký tự nào
    if not to_oled_name(name):
        raise ValueError("Ten phai co it nhat 1 chu cai hoac chu so")
    return name


def seal_name(aes: AESGCM, device: int, boot: int, t: int, user_id: int, name: str) -> bytes:
    """
    @brief  Mã hóa tên của 1 người bằng AES-128-GCM.
    @note   IV gồm device (4) | boot (4) | T (3) | ID (1), không được lặp lại với cùng 1 khóa.
            Có boot ID nên STM32 chỉ nhận tên được mã hóa cho lần khởi động hiện tại.
    @param  aes: bộ mã hóa với khóa chiều xuống
    @param  device: ID của khóa cửa
    @param  boot: boot ID của STM32
    @param  t: số T lấy từ next_t()
    @param  user_id: ID người dùng
    @param  name: tên không dấu, rỗng để xóa tên.
    @retval Bản tin gồm IV, nội dung mã hóa và tag.
    """
    assert 0 <= user_id < USER_MAX and 0 <= t < (1 << 24)
    iv = struct.pack("<II", device, boot) + t.to_bytes(3, "little") + bytes([user_id])
    pb = UserName(id=user_id, name=name).encode()
    return iv + aes.encrypt(iv, pb, None)


def changes(published: list[tuple[int, str] | None], boot: int, rows: list[tuple[int, str]]) -> list[tuple[int, str]]:
    """
    @brief  Tìm những tên cần gửi lại.
    @note   STM32 khởi động lại (đổi boot) thì phải gửi lại toàn bộ.
    @param  published: (boot, tên) đã gửi của từng ID
    @param  boot: boot ID hiện tại
    @param  rows: danh sách (ID, tên) đang có.
    @retval Danh sách (ID, tên) cần gửi, tên rỗng nghĩa là xóa.
    """
    row_map = dict(rows)
    out: list[tuple[int, str]] = []
    for uid in range(USER_MAX):
        want = row_map.get(uid, "")
        if published[uid] != (boot, want):
            out.append((uid, want))
    return out


def minutes_since_2026(now_unix: int) -> int:
    """
    @brief  Đổi giờ UTC thành số phút tính từ đầu năm 2026.
    @param  now_unix: giờ UTC, đơn vị giây.
    @retval Số phút, 0 nếu trước năm 2026.
    """
    if now_unix < T_EPOCH:
        return 0
    return (now_unix - T_EPOCH) // 60


def next_t(store: Store, now_unix: int) -> int:
    """
    @brief  Lấy số T tiếp theo cho IV và lưu vào SQLite.
    @note   Lấy số lớn hơn giữa số trước cộng 1 và số phút từ 2026, để mất file
            dữ liệu thì T vẫn không quay về giá trị đã dùng.
    @param  store: nơi lưu số T trước
    @param  now_unix: giờ UTC hiện tại.
    @retval Số T mới, luôn lớn hơn lần trước.
    """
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
    """
    @brief  Luồng gửi tên: cứ 2 giây hoặc khi có thay đổi thì gửi những tên mới.
    @param  store: nơi lưu tên và boot ID
    @param  client: kết nối MQTT
    @param  aes: bộ mã hóa với khóa chiều xuống
    @param  device: ID của khóa cửa
    @param  topic: tiền tố topic, ví dụ door/01/users
    @param  wake: sự kiện báo có tên mới, None nếu không dùng
    @param  stop_event: sự kiện báo dừng, None nếu chạy mãi.
    @retval None
    """
    cleared_legacy = False
    published: list[tuple[int, str] | None] = [None] * USER_MAX  # (boot, tên) đã gửi của từng ID

    while stop_event is None or not stop_event.is_set():
        # Bản cũ gửi cả bảng tên vào 1 topic: gửi nội dung rỗng để broker xóa đi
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

        # Phải biết boot ID thì STM32 mới chấp nhận tên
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
                            # Gửi được mới đánh dấu, bị lỗi thì vòng sau gửi lại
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
            # Chờ 2 giây, nhưng dậy ngay khi giao diện vừa sửa tên
            wake.wait(2.0)
            wake.clear()
        else:
            time.sleep(2)
