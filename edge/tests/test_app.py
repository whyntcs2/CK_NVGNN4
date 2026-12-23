"""
******************************************************************************
@file    test_app.py
@brief   Test cho EdgeService, xuất CSV, giao diện và gửi firmware.
         MQTT và ESP32 đều được giả lập nên không cần phần cứng.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
from email.parser import BytesParser
from email.policy import default as email_policy
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import struct
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import MagicMock, patch

from cryptography.hazmat.primitives.asymmetric import ec

from cryptography.hazmat.primitives.ciphers.aead import AESGCM
import paho.mqtt.client as mqtt

# Cho phép import các file trong thư mục edge
EDGE_DIR = Path(__file__).resolve().parent.parent
if str(EDGE_DIR) not in sys.path:
    sys.path.insert(0, str(EDGE_DIR))

import app
import edge
from proto import AccessEvent, Command, DoorStatus
from remote import FRAME_LOCK_STATUS
from store import Store


# Tests -----------------------------------------------------------------------
class EdgeServiceTests(unittest.TestCase):
    """
    @brief  Test EdgeService và giao diện với MQTT giả.
    """

    def setUp(self) -> None:
        """
        @brief  Tạo file SQLite tạm và EdgeService cho mỗi test.
        """
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp_dir = Path(tmp.name)
        self.db_path = self.tmp_dir / "events.db"
        self.store = Store(str(self.db_path))
        self.addCleanup(self.store.close)
        self.aes = AESGCM(AESGCM.generate_key(bit_length=128))
        self.client = MagicMock()
        self.client.publish.return_value = MagicMock(rc=mqtt.MQTT_ERR_SUCCESS)
        self.svc = edge.EdgeService(self.store, self.aes, self.aes, 1, client=self.client)
        self.svc.connection(True)

    def _push_status(self, counter: int, retained: bool = False, corrupt: bool = False, topic: str = "door/01/status") -> None:
        """
        @brief  Giả làm STM32 gửi 1 bản tin trạng thái.
        @param  counter: bộ đếm trong IV
        @param  retained: True: bản tin do broker giữ từ trước
        @param  corrupt: True: làm sai tag
        @param  topic: topic của bản tin.
        @retval None
        """
        iv = struct.pack("<III", 1, 3, counter)
        st = DoorStatus(device=1, sensor_ok=True, firmware=6, door_open=True, fingerprints=5)
        pkt = iv + self.aes.encrypt(iv, st.encode(), bytes([FRAME_LOCK_STATUS]))
        if corrupt:
            # Đảo 1 bit ở byte cuối
            pkt = pkt[:-1] + bytes([pkt[-1] ^ 1])
        accepted = self.svc.remote.on_status(self.store, pkt)
        self.svc.observe_status(topic, pkt, retained, time.monotonic(), accepted)

    def test_status_validation_stale_and_disconnect(self) -> None:
        """
        @brief  Trạng thái sai, cũ hoặc mất kết nối thì không được hiện.
        """
        # Lần lượt: retained, bộ đếm cũ, sai tag, của khóa khác
        self._push_status(3, retained=True)
        self._push_status(2)
        self._push_status(4, corrupt=True)
        self._push_status(5, topic="door/02/status")
        self.assertIsNone(self.svc.snapshot()["status"])

        self._push_status(6)
        snap = self.svc.snapshot()
        self.assertTrue(snap["status"]["sensor_ok"])
        self.assertEqual(snap["status"]["fingerprints"], 5)

        # Sau 3 giây không rõ servo còn mở không, sau 90 giây bỏ cả trạng thái
        now = time.monotonic()
        with patch("edge.time.monotonic", return_value=now + 4):
            self.assertIsNone(self.svc.snapshot()["status"]["door_open"])
        with patch("edge.time.monotonic", return_value=now + 91):
            self.assertIsNone(self.svc.snapshot()["status"])

        self.svc.observe_online("door/01/online", b"0", False, time.monotonic())
        self.assertIsNone(self.svc.snapshot()["status"])

    def test_local_users_accented_dashboard_and_oled_conversion(self) -> None:
        """
        @brief  Tên có dấu hiện trên giao diện, tên không dấu gửi xuống OLED.
        """
        self.store.add(AccessEvent(1, 3, 5, 1765500000, True, 0, 1, 1, 1, 0), 1765500001)
        saved = self.svc.save_user(0, "Trần Nguyễn Nhật Tân")
        self.assertEqual(saved, {"id": 0, "name": "Trần Nguyễn Nhật Tân", "oled": "Tran Nguyen Nhat Tan"})

        snap = self.svc.snapshot()
        self.assertEqual(snap["last"]["name"], "Trần Nguyễn Nhật Tân")
        self.assertEqual(snap["users"], [saved])

        self.svc.delete_user(0)
        self.assertEqual(self.svc.snapshot()["users"], [])
        self.assertNotIn("name", self.svc.snapshot()["last"])

    def test_send_command_and_csv_export(self) -> None:
        """
        @brief  Gửi lệnh mở cửa đúng nội dung, CSV không chạy được công thức.
        """
        self.svc.connection(False)
        with self.assertRaises(RuntimeError):
            self.svc.send_command("mo")

        self.svc.connection(True)
        self.svc.remote.see_boot(7)
        msg = self.svc.send_command("mo")
        self.assertIn("mo", msg)
        topic, payload = self.client.publish.call_args[0]
        self.assertEqual(topic, "door/01/cmd")
        cmd = Command.decode(self.aes.decrypt(payload[:12], payload[12:], None))
        self.assertEqual((cmd.device, cmd.boot_id, cmd.type), (1, 7, 1))

        csv_path = self.tmp_dir / "out.csv"
        edge.export_events_csv(
            [
                {
                    "epoch": 1765500000,
                    "time_valid": 1,
                    "user": 0,
                    "name": "=CMD()",
                    "method": 1,
                    "result": 1,
                    "door": 1,
                    "reason": 0,
                    "rx_epoch": 1765500001,
                    "edge_epoch": 1765500001,
                }
            ],
            csv_path,
        )
        txt = csv_path.read_text(encoding="utf-8-sig")
        self.assertIn("'=CMD()", txt)

    def test_customtkinter_app_smoke(self) -> None:
        """
        @brief  Mở thử giao diện, chuyển trang và xuất gói .sfw.
        """
        self.svc.save_user(0, "Trần Nguyễn Nhật Tân")
        self._push_status(1)
        win = app.LockScopeApp(self.svc)
        win.withdraw()
        try:
            win.update_idletasks()
            self.assertEqual(win._hero_lock.cget("text"), "Bình thường")
            self.assertIn("Trần Nguyễn Nhật Tân", win._users_sig)
            win._select_tab("ota")
            win.update_idletasks()
            self.assertEqual(win._page_title.cget("text"), "Nạp OTA STM32")
            win._sync_ota_mode("Chọn file .sfw")
            win._sync_ota_mode("Ký từ .bin")
            out_sfw = self.tmp_dir / "out.sfw"
            with patch.object(win, "_build_sfw_from_bin", return_value=(b"DLFWtest", "out.sfw")), patch(
                "app.filedialog.asksaveasfilename", return_value=str(out_sfw)
            ):
                win._export_ota_sfw()
            self.assertEqual(out_sfw.read_bytes(), b"DLFWtest")
            self.assertTrue(any("[OTA] Đã xuất out.sfw" in line for line in edge.get_logs()))

            # ESP32 nhận gói xong nhưng STM32 từ chối: không được báo thành công
            cli = MagicMock(base_url="http://esp")
            cli.wait_flash.side_effect = RuntimeError("STM32 tu choi")
            with patch.object(win, "_build_sfw_from_bin", return_value=(b"DLFWtest", "out.sfw")), patch.object(
                win, "_make_ota_client", return_value=cli
            ), patch("app.threading.Thread", side_effect=lambda target, daemon: MagicMock(start=target)):
                win._start_ota_flash()
                win.update()
                self.assertIn("thất bại: STM32 tu choi", win._ota_status_label.cget("text"))
                self.assertFalse(win._ota_busy)

                cli.wait_flash.side_effect = lambda show: show({"st": 2, "pct": 40}) or {"st": 3, "flash_ms": 9}
                win._start_ota_flash()
                win.update()
                self.assertIn("thành công (9 ms)", win._ota_status_label.cget("text"))
                self.assertEqual(win._ota_progress.get(), 1.0)
        finally:
            win._on_close()


class OtaClientTests(unittest.TestCase):
    """
    @brief  Test ký và gửi firmware tới web server giả.
    """

    def _make_digest_server(self):
        """
        @brief  Tạo web server giả lập trang nạp của ESP32, có đăng nhập Digest.
        @param  None
        @retval Server, trạng thái trả về và gói đã nhận.
        """
        state = {
            "st": 0,
            "pct": 0,
            "ver": 1,
            "wifi": 1,
            "mqtt": 1,
            "stm32": 1,
            "flash_ms": 420,
            "msg": "San sang",
        }
        uploaded = {"rescue": False, "fw": b"", "filename": "", "next": []}
        realm = "Door OTA"
        nonce = "abc123nonce"
        expected_user = "admin"
        expected_pass = "secret123"

        class Handler(BaseHTTPRequestHandler):
            """
            @brief  Trả lời các yêu cầu HTTP giống như ota.cpp.
            """

            def log_message(self, fmt, *args):
                """
                @brief  Không in log của server khi chạy test.
                @param  fmt: không sử dụng
                @param  args: không sử dụng.
                @retval None
                """
                return

            def _check_digest(self) -> bool:
                """
                @brief  Kiểm tra đăng nhập, sai thì trả 401.
                @param  None
                @retval True nếu đúng tài khoản và mật khẩu.
                """
                auth = self.headers.get("Authorization", "")
                if not auth.startswith("Digest "):
                    self.send_response(401)
                    self.send_header(
                        "WWW-Authenticate",
                        f'Digest realm="{realm}", qop="auth", nonce="{nonce}", opaque="opq"',
                    )
                    self.end_headers()
                    return False

                params = {}
                for part in auth[7:].split(","):
                    if "=" not in part:
                        continue
                    k, v = part.strip().split("=", 1)
                    params[k.strip()] = v.strip().strip('"')

                if params.get("username") != expected_user:
                    self.send_response(401)
                    self.end_headers()
                    return False

                ha1 = hashlib.md5(f"{expected_user}:{realm}:{expected_pass}".encode()).hexdigest()
                ha2 = hashlib.md5(f"{self.command}:{params.get('uri', '')}".encode()).hexdigest()
                if params.get("qop"):
                    resp_str = (
                        f"{ha1}:{params.get('nonce')}:{params.get('nc')}:"
                        f"{params.get('cnonce')}:{params.get('qop')}:{ha2}"
                    )
                else:
                    resp_str = f"{ha1}:{params.get('nonce')}:{ha2}"
                expected = hashlib.md5(resp_str.encode()).hexdigest()
                if params.get("response") != expected:
                    self.send_response(401)
                    self.end_headers()
                    return False
                return True

            def do_GET(self):
                """
                @brief  Trả trạng thái cho /api/status.
                @param  None
                @retval None
                """
                if not self._check_digest():
                    return
                if self.path == "/api/status":
                    # "next": các trạng thái lần lượt trả về cho những lần hỏi tiếp theo
                    if uploaded["next"]:
                        state.update(uploaded["next"].pop(0))
                    payload = json.dumps(state).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(payload)))
                    self.end_headers()
                    self.wfile.write(payload)
                else:
                    self.send_response(404)
                    self.end_headers()

            def do_POST(self):
                """
                @brief  Nhận gói .sfw và ghi lại để test kiểm tra.
                @param  None
                @retval None
                """
                if not self._check_digest():
                    return
                length = int(self.headers.get("Content-Length", "0"))
                raw_body = self.rfile.read(length)
                ct = self.headers.get("Content-Type", "")
                msg = BytesParser(policy=email_policy).parsebytes(
                    f"Content-Type: {ct}\r\nMIME-Version: 1.0\r\n\r\n".encode("utf-8") + raw_body
                )
                fw_bytes = b""
                fw_name = ""
                for part in msg.iter_parts():
                    if part.get_param("name", header="content-disposition") == "fw":
                        fw_bytes = part.get_payload(decode=True) or b""
                        fw_name = part.get_filename() or ""
                if not fw_bytes.startswith(b"DLFW"):
                    err = "File .sfw khong hop le".encode("utf-8")
                    self.send_response(400)
                    self.send_header("Content-Type", "text/plain; charset=utf-8")
                    self.send_header("Content-Length", str(len(err)))
                    self.end_headers()
                    self.wfile.write(err)
                    return

                ver = struct.unpack("<I", fw_bytes[8:12])[0]
                state["ver"] = ver
                state["st"] = 3
                state["pct"] = 100
                uploaded["rescue"] = "rescue=1" in self.path
                uploaded["fw"] = fw_bytes
                uploaded["filename"] = fw_name
                ok = b"OK"
                self.send_response(200)
                self.send_header("Content-Type", "text/plain")
                self.send_header("Content-Length", str(len(ok)))
                self.end_headers()
                self.wfile.write(ok)

        srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        t = threading.Thread(target=srv.serve_forever, daemon=True)
        t.start()
        return srv, state, uploaded

    def test_sign_bin_and_digest_upload(self) -> None:
        """
        @brief  Ký, gửi và nhận lại đúng gói; sai mật khẩu hoặc sai gói thì báo lỗi.
        """
        import ota_client

        srv, state, uploaded = self._make_digest_server()
        try:
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                key_path = root / "test_key.key"
                bin_path = root / "fw.bin"
                priv = ec.generate_private_key(ec.SECP256R1())
                key_path.write_text(f"{priv.private_numbers().private_value:064x}\n", encoding="utf-8")
                bin_path.write_bytes(b"\x00\x01\x02\x03" * 64)

                ver = ota_client.parse_version("5UL")
                pkg, bin_sz, sfw_sz = ota_client.sign_bin(key_path, bin_path, ver)
                self.assertEqual(bin_sz, 256)
                self.assertEqual(sfw_sz, len(pkg))
                self.assertTrue(pkg.startswith(b"DLFW"))

                url = f"http://127.0.0.1:{srv.server_address[1]}"
                client = ota_client.OtaClient(url, "admin", "secret123")
                st0 = client.status()
                self.assertEqual(st0["ver"], 1)

                client.upload_sfw(pkg, filename="door_v5.sfw", rescue=True)
                self.assertTrue(uploaded["rescue"])
                self.assertEqual(uploaded["filename"], "door_v5.sfw")
                self.assertEqual(uploaded["fw"], pkg)

                st1 = client.status()
                self.assertEqual(st1["ver"], 5)
                self.assertEqual(st1["st"], 3)

                bad_client = ota_client.OtaClient(url, "admin", "wrongpass")
                with self.assertRaises(RuntimeError):
                    bad_client.status()

                with self.assertRaises(RuntimeError):
                    client.upload_sfw(b"BAD!", filename="bad.sfw")
        finally:
            srv.shutdown()
            srv.server_close()

    def test_wait_flash_reports_final_result(self) -> None:
        """
        @brief  Chỉ báo thành công khi ESP32 nạp xong; thất bại, khởi động lại hoặc mất liên lạc thì báo lỗi.
        """
        import ota_client

        srv, _, uploaded = self._make_digest_server()
        client = ota_client.OtaClient(f"http://127.0.0.1:{srv.server_address[1]}", "admin", "secret123", timeout=2.0)
        try:
            with patch("ota_client.time.sleep"):
                client.status()
                uploaded["next"] = [{"st": 1, "pct": 0}, {"st": 2, "pct": 50}, {"st": 3, "pct": 100}]
                client.upload_sfw(b"DLFW" + bytes(20))
                seen: list[tuple[int, int]] = []
                self.assertEqual(client.wait_flash(lambda s: seen.append((s["st"], s["pct"])))["st"], 3)
                self.assertEqual(seen, [(1, 0), (2, 50)])

                uploaded["next"] = [{"st": 1}, {"st": 4, "msg": "STM32 tu choi"}]
                with self.assertRaisesRegex(RuntimeError, "STM32 tu choi"):
                    client.wait_flash(lambda s: None)

                uploaded["next"] = [{"st": 2}, {"st": 0}]
                with self.assertRaisesRegex(RuntimeError, "khởi động lại"):
                    client.wait_flash(lambda s: None)
        finally:
            srv.shutdown()
            srv.server_close()
        with self.assertRaisesRegex(RuntimeError, "Mất liên lạc"):
            client.wait_flash(lambda s: None, lost_after=0.0)

    def test_detect_stm32_defaults(self) -> None:
        """
        @brief  Tự tìm được file .bin, khóa ký và version trong project giả.
        """
        import ota_client

        with tempfile.TemporaryDirectory() as tmp:
            ws = Path(tmp)
            edge_dir = ws / "edge"
            stm_inc = ws / "STM32" / "include"
            stm_bin = ws / "STM32" / ".pio" / "build" / "genericSTM32F103C8"
            edge_dir.mkdir(parents=True)
            stm_inc.mkdir(parents=True)
            stm_bin.mkdir(parents=True)
            (stm_inc / "comm_config.h").write_text("#define COMM_FIRMWARE_VERSION   6UL\n", encoding="utf-8")
            (stm_bin / "firmware.bin").write_bytes(b"BIN")
            (edge_dir / "fw.key").write_text("0" * 64 + "\n", encoding="utf-8")

            found = ota_client.detect_stm32_defaults(edge_dir)
            self.assertEqual(found["version"], 6)
            self.assertTrue(found["bin_file"].endswith("firmware.bin"))
            self.assertTrue(found["key_file"].endswith("fw.key"))


if __name__ == "__main__":
    unittest.main()
