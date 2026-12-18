"""Shared logging and SQLite Store (fully local, no Google Sheets)."""

from collections import deque
from dataclasses import dataclass
from datetime import datetime
from enum import Enum
import sqlite3
import sys
import threading
import time

from proto import AccessEvent

SEAL_HDR = 12
SEAL_TAG = 16
REASON_REPLAY = 18

_LOG_LOCK = threading.Lock()
_LOG_BUF: deque[str] = deque(maxlen=300)


def log(msg: str) -> None:
    line = f"{datetime.now().strftime('%H:%M:%S')} {msg}"
    with _LOG_LOCK:
        _LOG_BUF.append(line)
    if sys.stdout is not None:
        try:
            print(line, flush=True)
        except OSError:
            pass


def get_logs() -> list[str]:
    with _LOG_LOCK:
        return list(_LOG_BUF)


@dataclass
class Row:
    device: int
    boot: int
    counter: int
    epoch: int
    time_valid: bool
    user: int | None
    method: int
    result: int
    door: int
    reason: int
    rx_epoch: int


class Outcome(Enum):
    NEW = "new"
    DUPLICATE = "duplicate"
    REPLAY = "replay"
    BAD = "bad"


EVENT_COLUMNS = "boot,counter,epoch,time_valid,user,method,result,door,reason,rx_epoch,edge_epoch"


class Store:
    def __init__(self, path: str) -> None:
        self._lock = threading.Lock()
        self._db = sqlite3.connect(path, timeout=10.0, check_same_thread=False, isolation_level=None)
        self._db.row_factory = sqlite3.Row
        self._db.execute("PRAGMA busy_timeout=10000")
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
        with self._lock:
            last = self._db.execute(
                "SELECT boot, counter FROM events WHERE device=? ORDER BY boot DESC, counter DESC LIMIT 1",
                (ev.device,),
            ).fetchone()
            if last is not None and (ev.boot_id, ev.counter) <= (last[0], last[1]):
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
        with self._lock:
            row = self._db.execute(
                "SELECT MAX(boot) FROM events WHERE device=? AND boot > 0",
                (device,),
            ).fetchone()
            return row[0] if row is not None else None

    def add_warning(self, device: int) -> None:
        now = int(time.time())
        with self._lock:
            self._db.execute(
                """INSERT INTO events
                   SELECT ?, 0, COALESCE(MAX(counter), 0) + 1, ?, 1, NULL, 3, 2, 2, ?, ?, ?, 0
                   FROM events WHERE device=? AND boot=0""",
                (device, now, REASON_REPLAY, now, now, device),
            )

    def meta(self, k: str) -> int | None:
        with self._lock:
            row = self._db.execute("SELECT v FROM meta WHERE k=?", (k,)).fetchone()
            return row[0] if row is not None else None

    def set_meta(self, k: str, v: int) -> None:
        with self._lock:
            self._db.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)", (k, v))

    def check_seq(self, prefix: str, device: int, boot: int, counter: int) -> int:
        kb = f"{prefix}_{device}_boot"
        kc = f"{prefix}_{device}_ctr"
        with self._lock:
            self._db.execute("BEGIN")
            try:
                rb = self._db.execute("SELECT v FROM meta WHERE k=?", (kb,)).fetchone()
                rc = self._db.execute("SELECT v FROM meta WHERE k=?", (kc,)).fetchone()
                if rb is not None and rc is not None:
                    cur = (boot, counter)
                    prev = (rb[0], rc[0])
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
        with self._lock:
            rows = self._db.execute(
                f"SELECT {EVENT_COLUMNS} FROM events WHERE device=? ORDER BY rowid DESC LIMIT ?",
                (device, limit),
            ).fetchall()
            return [dict(r) for r in rows]

    def last_open_event(self, device: int) -> dict | None:
        with self._lock:
            row = self._db.execute(
                f"""SELECT {EVENT_COLUMNS} FROM events
                    WHERE device=? AND boot>0 AND result=1 AND door=1 AND reason IN (0,15)
                    ORDER BY boot DESC, counter DESC LIMIT 1""",
                (device,),
            ).fetchone()
            return dict(row) if row is not None else None

    def list_users(self) -> list[tuple[int, str]]:
        with self._lock:
            rows = self._db.execute("SELECT id, name FROM users ORDER BY id").fetchall()
            return [(int(r[0]), str(r[1])) for r in rows]

    def set_user(self, uid: int, name: str) -> None:
        with self._lock:
            self._db.execute("INSERT OR REPLACE INTO users (id, name) VALUES (?, ?)", (uid, name))

    def delete_user(self, uid: int) -> None:
        with self._lock:
            self._db.execute("DELETE FROM users WHERE id=?", (uid,))

    def close(self) -> None:
        with self._lock:
            self._db.close()
