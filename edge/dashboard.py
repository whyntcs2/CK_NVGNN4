"""Read-only local view of Development's existing Edge outputs."""
import argparse
import json
import sqlite3
import threading
import time
from contextlib import closing
from dataclasses import asdict
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from proto import DoorStatus

HERE = Path(__file__).resolve().parent
COLUMNS = "boot,counter,epoch,time_valid,user,method,result,door,reason,rx_epoch,edge_epoch"
STALE_SECONDS = 90  # COMM_STATUS_MS = 60000, allow for transport delays.
SERVO_SECONDS = 3   # SERVO_HOLD_MS_DEFAULT, not a position measurement.


def read_log(db: Path, device: int):
    """Keep web queries off the MQTT writer connection and its lock."""
    uri = db.resolve().as_uri() + "?mode=ro"
    with closing(sqlite3.connect(uri, uri=True, timeout=1)) as con:
        con.row_factory = sqlite3.Row
        con.execute("PRAGMA query_only=ON")
        con.execute("BEGIN")
        rows = con.execute(
            f"SELECT {COLUMNS} FROM events WHERE device=? ORDER BY rowid DESC LIMIT 100", (device,)
        )
        events = [dict(row) for row in rows]
        # Logs can arrive after reconnection. The device sequence establishes order.
        last = con.execute(
            f"""SELECT {COLUMNS} FROM events
                WHERE device=? AND boot>0 AND result=1 AND door=1 AND reason IN (0,15)
                ORDER BY boot DESC, counter DESC LIMIT 1""",
            (device,),
        ).fetchone()
        return events, dict(last) if last else None


class Dashboard:
    def __init__(self, device: int, db: Path, live: bool = True):
        self.device = device
        self.db = db
        self.live = live
        self.prefix = f"door/{device:02d}/"
        self._mu = threading.Lock()
        self._broker = False
        self._online = None
        self._status = None
        self._at = None
        self._connected_at = 0.0
        self._names: dict[int, tuple[str, int]] = {}

    def connection(self, connected: bool):
        with self._mu:
            self._broker = connected
            self._connected_at = time.monotonic()
            self._online = self._status = self._at = None

    def update_names(self, rows: list[tuple[int, str]]):
        # Never apply newly assigned names to older events, including buffered logs.
        now = int(time.time())
        with self._mu:
            table = {}
            for uid, name in rows:
                old = self._names.get(uid)
                table[uid] = old if old and old[0] == name else (name, now)
            self._names = table

    def observe(self, topic: str, payload: bytes, retained: bool, received: float,
                accepted: DoorStatus | None = None):
        """Only Remote.on_status can supply accepted, after authentication and replay checks."""
        with self._mu:
            if not self._broker or received < self._connected_at:
                return
            if topic == self.prefix + "online":
                if payload == b"0":
                    self._online = False
                    self._at = self._status = None
                elif payload == b"1" and not retained:
                    self._online = True
            elif (topic == self.prefix + "status" and not retained and accepted is not None
                  and accepted.device == self.device and accepted.lock in (0, 1, 2)):
                self._status = asdict(accepted)
                self._at = received
                self._online = True

    def snapshot(self):
        with self._mu:
            age = int(time.monotonic() - self._at) if self._at is not None else None
            fresh = self._broker and self._online and age is not None and age < STALE_SECONDS
            state = dict(self._status) if fresh else None
            if state and state["door_open"] and age >= SERVO_SECONDS:
                state["door_open"] = None
            data = dict(device=self.device, live=self.live, broker=self._broker, online=self._online,
                        age=age, status=state, events=[], last=None)
            names = self._names
        try:
            rows, last = read_log(self.db, self.device)
        except sqlite3.Error:
            data["dbError"] = True
            return data
        for event in rows + [last]:
            if (event and event["reason"] == 0 and event["result"] == event["door"] == 1
                    and event["time_valid"] and event["user"] in names):
                name, since = names[event["user"]]
                if since <= event["epoch"] <= int(time.time()):
                    event["name"] = name
        data.update(events=rows, last=last)
        return data


ASSETS = {
    "/": ("dashboard.html", "text/html"),
    "/dashboard.css": ("dashboard.css", "text/css"),
    "/dashboard.js": ("dashboard.js", "text/javascript"),
}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if (self.headers.get("Host") != f"127.0.0.1:{self.server.server_port}"
                or self.headers.get("Sec-Fetch-Site") == "cross-site"):
            return self.send_error(403)
        if self.path in ASSETS:
            file, mime = ASSETS[self.path]
            body = (HERE / file).read_bytes()
        elif self.path == "/api/view":
            body = json.dumps(self.server.dashboard.snapshot()).encode()
            mime = "application/json"
        else:
            return self.send_error(404)
        self.send_response(200)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy",
                         "default-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
        self.end_headers()
        self.wfile.write(body)


def serve(view: Dashboard, port: int):
    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    server.dashboard = view
    threading.Thread(target=server.serve_forever, daemon=True).start()
    print(f"Dashboard: http://127.0.0.1:{server.server_port}/", flush=True)
    return server


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Read an existing Edge SQLite log without MQTT")
    parser.add_argument("db", type=Path)
    parser.add_argument("--device", type=int, default=1)
    parser.add_argument("--port", type=int, default=8765)
    args = parser.parse_args()
    with serve(Dashboard(args.device, args.db, live=False), args.port) as http:
        try:
            threading.Event().wait()
        except KeyboardInterrupt:
            http.shutdown()
