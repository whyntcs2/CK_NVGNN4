"""
******************************************************************************
@file    store.py
@brief   Ghi log chung và lưu dữ liệu vào SQLite trên máy tính.
         Bảng events: nhật ký ra vào. Bảng users: tên người dùng.
         Bảng meta: các số đếm cần giữ lại sau khi tắt chương trình.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
from collections import deque
from dataclasses import dataclass
from datetime import datetime
from enum import Enum
import sqlite3
import sys
import threading
import time

from proto import AccessEvent

# Exported constants ----------------------------------------------------------
SEAL_HDR = 12       # Số byte IV ở đầu bản tin: device | boot | bộ đếm
SEAL_TAG = 16       # Số byte tag của AES-GCM ở cuối bản tin
REASON_REPLAY = 18  # Mã lý do: phát hiện bản tin phát lại

# Private variables -----------------------------------------------------------
_LOG_LOCK = threading.Lock()              # Nhiều luồng cùng ghi log
_LOG_BUF: deque[str] = deque(maxlen=300)  # 300 dòng log gần nhất, để hiện trên giao diện


# Exported functions ----------------------------------------------------------
def log(msg: str) -> None:
    """
    @brief  Ghi 1 dòng log kèm giờ vào bộ nhớ và in ra màn hình.
    @param  msg: nội dung cần ghi.
    @retval None
    """
    line = f"{datetime.now().strftime('%H:%M:%S')} {msg}"
    with _LOG_LOCK:
        _LOG_BUF.append(line)
    # Bản .exe không có cửa sổ console nên stdout là None
    if sys.stdout is not None:
        try:
            print(line, flush=True)
        except OSError:
            pass


def get_logs() -> list[str]:
    """
    @brief  Lấy các dòng log gần nhất.
    @param  None
    @retval Danh sách dòng log, cũ trước mới sau.
    """
    with _LOG_LOCK:
        return list(_LOG_BUF)


# Exported types --------------------------------------------------------------
@dataclass
class Row:
    """
    @brief  Một dòng của bảng events.
    """

    device: int       # ID của khóa cửa
    boot: int         # Số lần khởi động, 0: dòng do Edge tự thêm
    counter: int      # Số thứ tự sự kiện
    epoch: int        # Giờ UTC do STM32 ghi
    time_valid: bool  # True: giờ của STM32 đã đồng bộ
    user: int | None  # ID người dùng, None: không xác định
    method: int       # Cách mở cửa
    result: int       # Kết quả
    door: int         # Lệnh cửa
    reason: int       # Mã lý do
    rx_epoch: int     # Giờ UTC lúc ESP32 nhận được


class Outcome(Enum):
    """
    @brief  Kết quả xử lý 1 bản tin sự kiện.
    """

    NEW = "new"              # Sự kiện mới, đã lưu
    DUPLICATE = "duplicate"  # Đã có trong bảng, do MQTT QoS 1 gửi lại
    REPLAY = "replay"        # Cũ hơn sự kiện cuối mà chưa từng có: nghi bị phát lại
    BAD = "bad"              # Bản tin hỏng hoặc giả mạo


# Private constants -----------------------------------------------------------
# Các cột được đọc ra cho giao diện
EVENT_COLUMNS = "boot,counter,epoch,time_valid,user,method,result,door,reason,rx_epoch,edge_epoch"


# Exported types --------------------------------------------------------------
class Store:
    """
    @brief  Đọc và ghi file SQLite. Dùng được từ nhiều luồng.
    """

    def __init__(self, path: str) -> None:
        """
        @brief  Mở file dữ liệu, tạo các bảng nếu chưa có.
        @param  path: đường dẫn file, ":memory:" để chỉ lưu trong RAM (dùng khi test).
        @retval None
        """
        self._lock = threading.Lock()
        # Mọi luồng dùng chung 1 kết nối, _lock bảo đảm mỗi lúc chỉ 1 luồng dùng
        self._db = sqlite3.connect(path, timeout=10.0, check_same_thread=False, isolation_level=None)
        self._db.row_factory = sqlite3.Row
        self._db.execute("PRAGMA busy_timeout=10000")
        # WAL: chương trình khác vẫn đọc được file trong lúc đang ghi
        # Khóa chính (device, boot, counter) không cho lưu trùng sự kiện.
        # Cột sent hiện không dùng.
        self._db.execute("PRAGMA journal_mode=WAL")
        self._db.execute("PRAGMA synchronous=NORMAL")
        self._db.execute(
            """CREATE TABLE IF NOT EXISTS events (
                device INTEGER, boot INTEGER, counter INTEGER, epoch INTEGER, time_valid INTEGER,
                user INTEGER, method INTEGER, result INTEGER, door INTEGER, reason INTEGER,
                rx_epoch INTEGER, edge_epoch INTEGER, sent INTEGER DEFAULT 0,
                PRIMARY KEY (device, boot, counter))"""
        )
        self._db.execute("CREATE TABLE IF NOT EXISTS meta (k TEXT PRIMARY KEY, v INTEGER)")
        self._db.execute("CREATE TABLE IF NOT EXISTS users (id INTEGER PRIMARY KEY, name TEXT NOT NULL)")

    def add(self, ev: AccessEvent, rx_epoch: int) -> Outcome:
        """
        @brief  Lưu 1 sự kiện sau khi kiểm tra trùng và phát lại.
        @note   Sự kiện phải mới hơn sự kiện cuối theo thứ tự (boot, counter).
        @param  ev: sự kiện đã giải mã
        @param  rx_epoch: giờ ESP32 nhận được, 0 nếu chưa có giờ.
        @retval NEW, DUPLICATE hoặc REPLAY.
        """
        with self._lock:
            # Sự kiện mới nhất đã lưu của khóa này
            last = self._db.execute(
                "SELECT boot, counter FROM events WHERE device=? ORDER BY boot DESC, counter DESC LIMIT 1",
                (ev.device,),
            ).fetchone()
            if last is not None and (ev.boot_id, ev.counter) <= (last[0], last[1]):
                # Không mới hơn: đã có trong bảng thì là gửi trùng, chưa có thì là phát lại
                seen = self._db.execute(
                    "SELECT 1 FROM events WHERE device=? AND boot=? AND counter=?",
                    (ev.device, ev.boot_id, ev.counter),
                ).fetchone()
                return Outcome.DUPLICATE if seen is not None else Outcome.REPLAY
            self._db.execute(
                "INSERT INTO events VALUES (?,?,?,?,?,?,?,?,?,?,?,?,0)",
                (
                    ev.device,
                    ev.boot_id,
                    ev.counter,
                    ev.epoch,
                    1 if ev.time_valid else 0,
                    ev.user,
                    ev.method,
                    ev.result,
                    ev.door,
                    ev.reason,
                    rx_epoch,
                    int(time.time()),
                ),
            )
            return Outcome.NEW

    def latest_boot(self, device: int) -> int | None:
        """
        @brief  Lấy số lần khởi động mới nhất của STM32.
        @param  device: ID của khóa cửa.
        @retval Boot ID, None nếu chưa có sự kiện nào.
        """
        with self._lock:
            row = self._db.execute(
                "SELECT MAX(boot) FROM events WHERE device=? AND boot > 0",
                (device,),
            ).fetchone()
            return row[0] if row is not None else None

    def add_warning(self, device: int) -> None:
        """
        @brief  Thêm 1 cảnh báo phát lại vào nhật ký.
        @note   Dòng này dùng boot = 0 và bộ đếm riêng để không lẫn với sự kiện của STM32.
        @param  device: ID của khóa cửa.
        @retval None
        """
        now = int(time.time())
        with self._lock:
            self._db.execute(
                """INSERT INTO events
                   SELECT ?, 0, COALESCE(MAX(counter), 0) + 1, ?, 1, NULL, 3, 2, 2, ?, ?, ?, 0
                   FROM events WHERE device=? AND boot=0""",
                (device, now, REASON_REPLAY, now, now, device),
            )

    def meta(self, k: str) -> int | None:
        """
        @brief  Đọc 1 số trong bảng meta.
        @param  k: tên của số cần đọc.
        @retval Giá trị, None nếu chưa có.
        """
        with self._lock:
            row = self._db.execute("SELECT v FROM meta WHERE k=?", (k,)).fetchone()
            return row[0] if row is not None else None

    def set_meta(self, k: str, v: int) -> None:
        """
        @brief  Ghi 1 số vào bảng meta.
        @param  k: tên của số
        @param  v: giá trị mới.
        @retval None
        """
        with self._lock:
            self._db.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)", (k, v))

    def check_seq(self, prefix: str, device: int, boot: int, counter: int) -> int:
        """
        @brief  Kiểm tra bản tin có mới hơn bản tin trước hay không, nếu mới thì ghi nhớ.
        @note   Lưu trong SQLite nên vẫn chống được phát lại sau khi khởi động lại Edge.
        @param  prefix: loại bản tin: "res" hoặc "status"
        @param  device: ID của khóa cửa
        @param  boot: boot ID trong bản tin
        @param  counter: bộ đếm trong bản tin.
        @retval 1 nếu mới hơn, 0 nếu trùng, -1 nếu cũ hơn.
        """
        kb = f"{prefix}_{device}_boot"
        kc = f"{prefix}_{device}_ctr"
        with self._lock:
            self._db.execute("BEGIN")  # Đọc và ghi 2 số trong cùng 1 giao dịch
            try:
                rb = self._db.execute("SELECT v FROM meta WHERE k=?", (kb,)).fetchone()
                rc = self._db.execute("SELECT v FROM meta WHERE k=?", (kc,)).fetchone()
                if rb is not None and rc is not None:
                    cur = (boot, counter)  # So boot trước, cùng boot mới so bộ đếm
                    prev = (rb[0], rc[0])
                    # Bản tin đầu tiên của khóa này
                    ord_val = 1 if cur > prev else (-1 if cur < prev else 0)
                else:
                    ord_val = 1
                if ord_val > 0:
                    self._db.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)", (kb, boot))
                    self._db.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)", (kc, counter))
                    self._db.execute("COMMIT")
                else:
                    self._db.execute("ROLLBACK")
                return ord_val
            except Exception:
                self._db.execute("ROLLBACK")
                raise

    def recent_events(self, device: int, limit: int = 100) -> list[dict]:
        """
        @brief  Lấy các sự kiện gần nhất.
        @param  device: ID của khóa cửa
        @param  limit: số sự kiện tối đa.
        @retval Danh sách sự kiện, mới nhất đứng đầu.
        """
        with self._lock:
            rows = self._db.execute(
                f"SELECT {EVENT_COLUMNS} FROM events WHERE device=? ORDER BY rowid DESC LIMIT ?",
                (device, limit),
            ).fetchall()
            return [dict(r) for r in rows]

    def last_open_event(self, device: int) -> dict | None:
        """
        @brief  Tìm lần mở cửa gần nhất.
        @note   Chỉ tính lý do 0 (mở tại chỗ) và 15 (mở từ xa).
        @param  device: ID của khóa cửa.
        @retval Sự kiện mở cửa, None nếu chưa có.
        """
        with self._lock:
            row = self._db.execute(
                f"""SELECT {EVENT_COLUMNS} FROM events
                    WHERE device=? AND boot>0 AND result=1 AND door=1 AND reason IN (0,15)
                    ORDER BY boot DESC, counter DESC LIMIT 1""",
                (device,),
            ).fetchone()
            return dict(row) if row is not None else None

    def list_users(self) -> list[tuple[int, str]]:
        """
        @brief  Lấy danh sách người dùng.
        @param  None
        @retval Danh sách (ID, tên), sắp xếp theo ID.
        """
        with self._lock:
            rows = self._db.execute("SELECT id, name FROM users ORDER BY id").fetchall()
            return [(int(r[0]), str(r[1])) for r in rows]

    def set_user(self, uid: int, name: str) -> None:
        """
        @brief  Thêm hoặc sửa tên của 1 người.
        @param  uid: ID người dùng
        @param  name: tên có dấu.
        @retval None
        """
        with self._lock:
            self._db.execute("INSERT OR REPLACE INTO users (id, name) VALUES (?, ?)", (uid, name))

    def delete_user(self, uid: int) -> None:
        """
        @brief  Xóa tên của 1 người.
        @param  uid: ID người dùng.
        @retval None
        """
        with self._lock:
            self._db.execute("DELETE FROM users WHERE id=?", (uid,))

    def close(self) -> None:
        """
        @brief  Đóng file dữ liệu.
        @param  None
        @retval None
        """
        with self._lock:
            self._db.close()
