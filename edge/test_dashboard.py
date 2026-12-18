"""Exercise Development codecs, SQLite and the local HTTP server with temporary data."""
import json
import struct
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

import edge
from dashboard import Dashboard, serve
from proto import AccessEvent, DoorStatus
from remote import FRAME_LOCK_STATUS, Remote
from store import Store


class DashboardTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.db = Path(tmp.name) / "test log.db"
        self.store = Store(str(self.db))
        self.addCleanup(self.store.close)
        self.view = Dashboard(1, self.db)
        self.view.connection(True)
        self.aes = AESGCM(AESGCM.generate_key(bit_length=128))
        self.remote = Remote(self.aes, self.aes, 1)

    def status(self, counter, retained=False, corrupt=False, topic="door/01/status"):
        iv = struct.pack("<III", 1, 3, counter)
        state = DoorStatus(device=1, sensor_ok=True, firmware=6, door_open=True)
        packet = iv + self.aes.encrypt(iv, state.encode(), bytes([FRAME_LOCK_STATUS]))
        if corrupt:
            packet = packet[:-1] + bytes([packet[-1] ^ 1])
        accepted = self.remote.on_status(self.store, packet)
        self.view.observe(topic, packet, retained, time.monotonic(), accepted)

    def test_only_new_verified_samples(self):
        self.status(3, retained=True)
        self.status(2)
        self.status(3)
        self.status(4, corrupt=True)
        self.status(5, topic="door/02/status")
        self.assertIsNone(self.view.snapshot()["status"])
        self.status(6)
        self.assertTrue(self.view.snapshot()["status"]["sensor_ok"])
        now = time.monotonic()
        with patch("dashboard.time.monotonic", return_value=now + 4):
            self.assertIsNone(self.view.snapshot()["status"]["door_open"])
        with patch("dashboard.time.monotonic", return_value=now + 91):
            self.assertIsNone(self.view.snapshot()["status"])

    def test_disconnect_and_old_queue(self):
        self.status(1)
        self.view.observe("door/02/online", b"0", False, time.monotonic())
        self.assertIsNotNone(self.view.snapshot()["status"])
        self.view.observe("door/01/online", b"0", False, time.monotonic())
        self.assertIsNone(self.view.snapshot()["status"])
        self.status(2)
        self.view.connection(False)
        self.assertIsNone(self.view.snapshot()["status"])
        old = time.monotonic() - 1
        self.view.connection(True)
        self.view.observe("door/01/status", b"", False, old, DoorStatus(device=1))
        self.assertIsNone(self.view.snapshot()["status"])

    def test_event_identity_and_name_reuse(self):
        with patch("dashboard.time.time", return_value=120):
            self.view.update_names([(0, "AN")])
        event = AccessEvent(1, 3, 5, 123, True, 0, 1, 1, 1, 0)
        iv = struct.pack("<III", 1, 3, 5)
        msg = struct.pack("<I", 124) + iv + self.aes.encrypt(iv, event.encode(), None)
        edge.handle(self.aes, self.store, msg)
        edge.handle(self.aes, self.store, msg)
        self.assertEqual(len(self.view.snapshot()["events"]), 1)
        self.store.add(AccessEvent(1, 3, 6, 124, True, None, 2, 1, 0, 7), 124)
        self.store.add(AccessEvent(2, 3, 7, 125, True, 10, 1, 1, 1, 0), 125)
        self.store.add_warning(1)
        self.view.update_names([(0, "AN")])
        self.assertEqual(self.view.snapshot()["last"]["name"], "AN")
        self.view.update_names([(0, "BINH")])
        self.assertNotIn("name", self.view.snapshot()["last"])
        for _ in range(100):
            self.store.add_warning(1)
        self.assertEqual(len(self.view.snapshot()["events"]), 100)
        self.assertEqual(self.view.snapshot()["last"]["user"], 0)
        self.store.add(AccessEvent(1, 3, 8, 126, True, None, 3, 1, 1, 15), 126)
        last = self.view.snapshot()["last"]
        self.assertEqual(last["reason"], 15)
        self.assertIsNone(last["user"])

    def test_no_db_creation(self):
        db = self.db.with_name("missing.db")
        self.assertTrue(Dashboard(1, db, False).snapshot()["dbError"])
        self.assertFalse(db.exists())

    def test_loopback_only(self):
        server = serve(self.view, 0)
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        host, port = server.server_address
        self.assertEqual(host, "127.0.0.1")
        url = f"http://{host}:{port}"
        for path in ["/", "/dashboard.css", "/dashboard.js", "/api/view"]:
            with urlopen(url + path, timeout=3) as response:
                self.assertEqual(response.headers["Cache-Control"], "no-store")
                if path == "/api/view":
                    self.assertEqual(json.load(response)["device"], 1)
        for req, expected in [
            (Request(url + "/config.ini"), 404),
            (Request(url + "/events.db"), 404),
            (Request(url + "/api/view", headers={"Host": "other.invalid"}), 403),
            (Request(url + "/api/view", headers={"Sec-Fetch-Site": "cross-site"}), 403),
            (Request(url + "/api/view", method="POST"), 501),
        ]:
            with self.assertRaises(HTTPError) as ctx:
                urlopen(req, timeout=3)
            self.assertEqual(ctx.exception.code, expected)
            ctx.exception.close()


if __name__ == "__main__":
    unittest.main()
