"""Shared logging, key redaction, HTTP helper, and SQLite Store."""

from dataclasses import dataclass
from datetime import datetime
from enum import Enum
import sqlite3
import threading
import time
import urllib.parse
import urllib.request

from proto import AccessEvent

SEAL_HDR = 12
SEAL_TAG = 16
REASON_REPLAY = 18


def log(msg: str) -> None:
    print(f"{datetime.now().strftime('%H:%M:%S')} {msg}", flush=True)


def redact_key(text: str, key: str) -> str:
    s = text if not key else text.replace(key, "***")
    out: list[str] = []
    rest = s
    while True:
        pos = rest.find("k=")
        if pos == -1:
            break
        preceded_ok = pos == 0 or rest[pos - 1] in ("?", "&")
        out.append(rest[: pos + 2])
        rest = rest[pos + 2 :]
        if preceded_ok:
            out.append("***")
            end = len(rest)
            for idx, ch in enumerate(rest):
                if ch == "&" or ch.isspace() or ch in ('"', "'", ")"):
                    end = idx
                    break
            rest = rest[end:]
    out.append(rest)
    return "".join(out)


def http_get(url: str, params: list[tuple[str, str]], key: str, timeout: float = 20.0) -> str:
    parts = urllib.parse.urlsplit(url)
    query_items = urllib.parse.parse_qsl(parts.query, keep_blank_values=True)
    query_items.extend(params)
    full_url = urllib.parse.urlunsplit(
        (parts.scheme, parts.netloc, parts.path, urllib.parse.urlencode(query_items), parts.fragment)
    )
    try:
        with urllib.request.urlopen(full_url, timeout=timeout) as resp:
            return resp.read().decode("utf-8", errors="replace")
    except Exception as exc:
        raise RuntimeError(redact_key(str(exc), key)) from exc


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


class Store:
    def __init__(self, path: str) -> None:
        self._lock = threading.Lock()
        self._db = sqlite3.connect(path, timeout=10.0, check_same_thread=False, isolation_level=None)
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

    def unsent(self, limit: int) -> list[Row]:
        with self._lock:
            rows = self._db.execute(
                """SELECT device, boot, counter, epoch, time_valid, user, method, result, door, reason, rx_epoch
                   FROM events WHERE sent=0 ORDER BY device, boot, counter LIMIT ?""",
                (limit,),
            ).fetchall()
            return [
                Row(
                    device=r[0],
                    boot=r[1],
                    counter=r[2],
                    epoch=r[3],
                    time_valid=bool(r[4]),
                    user=r[5],
                    method=r[6],
                    result=r[7],
                    door=r[8],
                    reason=r[9],
                    rx_epoch=r[10],
                )
                for r in rows
            ]

    def mark_sent(self, rows: list[Row]) -> None:
        if not rows:
            return
        with self._lock:
            self._db.execute("BEGIN")
            try:
                self._db.executemany(
                    "UPDATE events SET sent=1 WHERE device=? AND boot=? AND counter=?",
                    [(r.device, r.boot, r.counter) for r in rows],
                )
                self._db.execute("COMMIT")
            except Exception:
                self._db.execute("ROLLBACK")
                raise

    def close(self) -> None:
        with self._lock:
            self._db.close()
