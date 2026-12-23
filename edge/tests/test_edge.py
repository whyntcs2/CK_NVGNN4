"""
******************************************************************************
@file    test_edge.py
@brief   Test cho phần xử lý dữ liệu: giải mã, chống phát lại, tên, lệnh từ xa và ký firmware.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
import hashlib
from pathlib import Path
import sqlite3
import struct
import sys
import tempfile
import unittest

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import encode_dss_signature
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

# Cho phép import các file trong thư mục edge
EDGE_DIR = Path(__file__).resolve().parent.parent
if str(EDGE_DIR) not in sys.path:
    sys.path.insert(0, str(EDGE_DIR))

import edge
import fwsign
import names
from proto import AccessEvent, Command, CommandResult, DoorStatus, UserName
import remote
from store import Outcome, REASON_REPLAY, Store

# Private constants -----------------------------------------------------------
TEST_KEY = bytes(range(16))  # Khóa chỉ dùng cho test


# Private functions -----------------------------------------------------------
def sample_event() -> AccessEvent:
    """
    @brief  Tạo 1 sự kiện mở cửa bằng vân tay.
    @param  None
    @retval Sự kiện mẫu.
    """
    return AccessEvent(
        device=1,
        boot_id=5,
        counter=123,
        epoch=1765500000,
        time_valid=True,
        user=2,
        method=1,
        result=1,
        door=1,
        reason=0,
    )


def seal_event(aes: AESGCM, ev: AccessEvent) -> bytes:
    """
    @brief  Mã hóa sự kiện giống như STM32 và ESP32.
    @param  aes: bộ mã hóa
    @param  ev: sự kiện cần mã hóa.
    @retval Bản tin như nhận được từ MQTT.
    """
    iv = struct.pack("<III", ev.device, ev.boot_id, ev.counter)
    return struct.pack("<I", 1765500001) + iv + aes.encrypt(iv, ev.encode(), None)


# Tests -----------------------------------------------------------------------
class EdgeTests(unittest.TestCase):
    """
    @brief  Test nhận và lưu sự kiện.
    """

    def test_opens_packets_sealed_by_stm32_code(self) -> None:
        """
        @brief  Mở được bản tin do code C của STM32 tạo ra.
        """
        aes = AESGCM(TEST_KEY)
        msg1 = struct.pack("<I", 1765500001) + bytes.fromhex(
            "01000000050000007b000000ac5f66234038418aab18d301254803ef966e9819a1d56402e571238d6f7bab39a06ca247236f"
        )
        self.assertEqual(edge.open_event(aes, msg1), (1765500001, sample_event()))

        msg2 = struct.pack("<I", 0) + bytes.fromhex(
            "010000000600000001000000b7b71d096741cd791e66cf806b2dce27d41e86f31dd5d0249a6802a6"
        )
        _, ev = edge.open_event(aes, msg2)
        self.assertEqual(
            (ev.boot_id, ev.counter, ev.user, ev.method, ev.result, ev.reason, ev.time_valid),
            (6, 1, None, 3, 2, 14, False),
        )

    def test_proto_optional_user_zero_vs_none(self) -> None:
        """
        @brief  Phân biệt được ID 0 với không có ID.
        """
        ev0 = AccessEvent(device=1, boot_id=2, counter=3, user=0)
        raw0 = ev0.encode()
        # 0x30 là tag của trường user (số 6, kiểu varint)
        self.assertIn(0x30, raw0)
        self.assertEqual(AccessEvent.decode(raw0).user, 0)

        ev_none = AccessEvent(device=1, boot_id=2, counter=3, user=None)
        raw_none = ev_none.encode()
        self.assertIsNone(AccessEvent.decode(raw_none).user)

    def test_rejects_tampering_replay_and_old_events(self) -> None:
        """
        @brief  Bỏ bản tin trùng, bị sửa và phát lại; nhận bản tin mới sau khi khởi động lại.
        """
        aes = AESGCM(TEST_KEY)
        store = Store(":memory:")
        try:
            msg = seal_event(aes, sample_event())
            self.assertEqual(edge.handle(aes, store, msg), Outcome.NEW)
            self.assertEqual(edge.handle(aes, store, msg), Outcome.DUPLICATE)

            bad = bytearray(msg)
            bad[8] ^= 1
            self.assertEqual(edge.handle(aes, store, bytes(bad)), Outcome.BAD)

            with self.assertRaises(edge.OpenError) as ctx:
                edge.open_event(aes, msg[:30])
            self.assertEqual(ctx.exception.kind, "short")

            nxt = sample_event()
            nxt.counter = 124
            nxt.user = None
            self.assertEqual(edge.handle(aes, store, seal_event(aes, nxt)), Outcome.NEW)

            old = sample_event()
            old.counter = 100
            self.assertEqual(edge.handle(aes, store, seal_event(aes, old)), Outcome.REPLAY)

            reboot = sample_event()
            reboot.boot_id = 6
            reboot.counter = 1
            self.assertEqual(edge.handle(aes, store, seal_event(aes, reboot)), Outcome.NEW)

            rows = store.recent_events(1, 10)
            self.assertEqual([(r["boot"], r["counter"]) for r in rows], [(6, 1), (0, 1), (5, 124), (5, 123)])
            self.assertEqual((rows[1]["method"], rows[1]["result"], rows[1]["reason"]), (3, 2, REASON_REPLAY))
            self.assertEqual(store.latest_boot(1), 6)
            last = store.last_open_event(1)
            assert last is not None
            self.assertEqual((last["boot"], last["counter"], last["user"]), (6, 1, 2))
            store.set_user(0, "Trần Nguyễn Nhật Tân")
            self.assertEqual(store.list_users(), [(0, "Trần Nguyễn Nhật Tân")])
            store.delete_user(0)
            self.assertEqual(store.list_users(), [])
        finally:
            store.close()

    def test_parses_key_header(self) -> None:
        """
        @brief  Đọc đúng khóa AES, không nhầm giữa 2 tên gần giống nhau.
        """
        h = (
            "#define COMM_AES_KEY        { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, "
            "0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F }\n#define COMM_SEAL_HDR 12U"
        )
        self.assertEqual(edge.parse_key(h, "COMM_AES_KEY"), TEST_KEY)
        with self.assertRaises(ValueError):
            edge.parse_key(h, "COMM_AES_KEY_DOWN")
        with self.assertRaises(ValueError):
            edge.parse_key("#define COMM_AES_KEY { 0x00 }", "COMM_AES_KEY")
        both = f"#define COMM_AES_KEY_DOWN {{ {', '.join(['0x11'] * 16)} }}\n{h}"
        self.assertEqual(edge.parse_key(both, "COMM_AES_KEY"), TEST_KEY)
        self.assertEqual(edge.parse_key(both, "COMM_AES_KEY_DOWN"), bytes([0x11] * 16))


class NamesTests(unittest.TestCase):
    """
    @brief  Test đồng bộ tên người dùng.
    """

    def test_validates_and_strips_for_oled(self) -> None:
        """
        @brief  Chuẩn hóa tên và bỏ dấu đúng, từ chối tên sai.
        """
        self.assertEqual(names.validate_name("  Trần   Nguyễn Nhật Tân \r"), "Trần Nguyễn Nhật Tân")
        self.assertEqual(names.to_oled_name("Trần Nguyễn Nhật Tân"), "Tran Nguyen Nhat Tan")
        self.assertEqual(names.to_oled_name("Đỗ Minh Đức"), "Do Minh Duc")
        self.assertEqual(len(names.to_oled_name("Nguyen Van Dai Hon Hai Muoi Mot Ky Tu")), names.NAME_MAX)
        for bad in ("", "   ", "A" * (names.DISPLAY_NAME_MAX + 1), "BAD\x07NAME", "😀"):
            with self.assertRaises(ValueError):
                names.validate_name(bad)

    def test_seals_one_user_per_message_and_t_never_repeats(self) -> None:
        """
        @brief  Đúng bố cục bản tin và số T luôn tăng.
        """
        aes = AESGCM(bytes([7] * 16))
        msg = names.seal_name(aes, 1, 376, 0x123456, 7, "Tran Nguyen Nhat Tan")
        self.assertEqual(msg[:12], bytes([1, 0, 0, 0, 0x78, 1, 0, 0, 0x56, 0x34, 0x12, 7]))
        self.assertEqual(len(msg), 12 + 24 + 16)
        plain = aes.decrypt(msg[:12], msg[12:], None)
        self.assertEqual(UserName.decode(plain), UserName(id=7, name="Tran Nguyen Nhat Tan"))
        self.assertEqual(len(names.seal_name(aes, 1, 376, 1, 7, "")), 12 + 2 + 16)
        self.assertEqual(len(names.seal_name(aes, 1, 376, 1, 0, "")), 12 + 16)

        store = Store(":memory:")
        try:
            self.assertEqual(names.next_t(store, names.T_EPOCH - 600), 1)
            now = names.T_EPOCH + 600
            self.assertEqual(names.next_t(store, now), 10)
            self.assertEqual(names.next_t(store, now), 11)
            self.assertEqual(names.next_t(store, now + 3600), 70)
            with self.assertRaises(ValueError):
                names.next_t(store, names.T_EPOCH + ((1 << 24) * 60))
        finally:
            store.close()

    def test_sends_only_changes_and_everything_on_new_boot(self) -> None:
        """
        @brief  Chỉ gửi tên thay đổi, STM32 khởi động lại thì gửi hết.
        """
        published: list[tuple[int, str] | None] = [None] * names.USER_MAX
        rows = [(3, "AN"), (7, "BINH")]
        all_changes = names.changes(published, 376, rows)
        self.assertEqual(len(all_changes), names.USER_MAX)
        self.assertEqual((all_changes[3], all_changes[0]), ((3, "AN"), (0, "")))
        for uid, name in all_changes:
            published[uid] = (376, name)
        self.assertEqual(names.changes(published, 376, rows), [])
        rows2 = [(7, "BINH MOI")]
        self.assertEqual(names.changes(published, 376, rows2), [(3, ""), (7, "BINH MOI")])
        self.assertEqual(len(names.changes(published, 377, rows)), names.USER_MAX)


class RemoteTests(unittest.TestCase):
    """
    @brief  Test lệnh từ xa, kết quả và trạng thái.
    """

    def test_command_layout_and_counter_persist(self) -> None:
        """
        @brief  Đúng bố cục lệnh, bộ đếm luôn tăng kể cả khi mất file dữ liệu.
        """
        aes = AESGCM(TEST_KEY)
        msg = remote.seal_command(aes, 1, 376, 0x0A0B0C, 2, 7)
        self.assertEqual(msg[:12], bytes([1, 0, 0, 0, 0x78, 1, 0, 0, 0x0C, 0x0B, 0x0A, 0xFE]))
        plain = aes.decrypt(msg[:12], msg[12:], None)
        self.assertEqual(Command.decode(plain), Command(device=1, boot_id=376, counter=0x0A0B0C, type=2, user=7))

        store = Store(":memory:")
        try:
            rem = remote.Remote(AESGCM(TEST_KEY), AESGCM(TEST_KEY), 1)
            t0 = 1_767_225_600 - 600
            with self.assertRaises(ValueError):
                rem.command(store, "mo", t0)
            rem.see_boot(376)
            a = rem.command(store, "mo", t0)
            b = rem.command(store, "xoavt 3", t0)
            assert a is not None and b is not None
            self.assertEqual((a[8:11], b[8:11]), (b"\x01\x00\x00", b"\x02\x00\x00"))
            self.assertEqual(rem.command(store, "phatlai", t0), b)
            for bad_cmd in ("xoa abc", "xoa -1", "xoavt 65535"):
                with self.assertRaises(ValueError):
                    rem.command(store, bad_cmd, t0)
            self.assertEqual(store.meta("cmd_counter"), 2)
        finally:
            store.close()

        fresh = Store(":memory:")
        try:
            c = rem.command(fresh, "mo", 1_767_225_600 + 600)
            assert c is not None
            self.assertEqual(c[8:11], b"\x0a\x00\x00")
        finally:
            fresh.close()

    def test_opens_result_and_status_sealed_by_stm32_code(self) -> None:
        """
        @brief  Mở được kết quả và trạng thái do code C của STM32 tạo ra.
        """
        aes = AESGCM(TEST_KEY)
        _, boot, _, plain = remote.open_up(
            aes,
            remote.FRAME_CMD_RESULT,
            bytes.fromhex("010000000900000005000000d0cce3419e5029881c3a7b19ebd84ff95687a508084c"),
        )
        self.assertEqual((boot, CommandResult.decode(plain)), (9, CommandResult(device=1, counter=4, status=remote.STATUS_REPLAY)))

        _, _, counter, plain = remote.open_up(
            aes,
            remote.FRAME_LOCK_STATUS,
            bytes.fromhex("010000000900000006000000af801ad300f2aa52f95f20dd868024b869fe6317194096d6b04a9916b0"),
        )
        self.assertEqual(
            (counter, DoorStatus.decode(plain)),
            (6, DoorStatus(device=1, lock=1, lock_seconds_left=287, door_open=False, sensor_ok=True, fingerprints=3, firmware=6)),
        )

    def test_up_messages_are_bound_to_their_frame_type(self) -> None:
        """
        @brief  Không thể dùng bản tin kết quả làm bản tin trạng thái.
        """
        aes = AESGCM(TEST_KEY)
        iv = bytearray(12)
        iv[0] = 1
        iv[4] = 9
        iv[8] = 5
        r = CommandResult(device=1, counter=4, status=remote.STATUS_REPLAY)
        msg = bytes(iv) + aes.encrypt(bytes(iv), r.encode(), bytes([remote.FRAME_CMD_RESULT]))
        device, boot, counter, plain = remote.open_up(aes, remote.FRAME_CMD_RESULT, msg)
        self.assertEqual((device, boot, counter), (1, 9, 5))
        self.assertEqual(CommandResult.decode(plain), r)
        with self.assertRaises(ValueError):
            remote.open_up(aes, remote.FRAME_LOCK_STATUS, msg)

        store = Store(":memory:")
        try:
            rem = remote.Remote(AESGCM(TEST_KEY), AESGCM(TEST_KEY), 1)
            rem.on_result(store, msg)
            self.assertEqual(len(store.recent_events(1, 10)), 1)
            self.assertEqual(store.recent_events(1, 10)[0]["reason"], REASON_REPLAY)
            self.assertEqual(rem._boot, 9)
            rem.on_result(store, msg)
            self.assertEqual(len(store.recent_events(1, 10)), 1)
        finally:
            store.close()

    def test_status_replay_persists_across_restart(self) -> None:
        """
        @brief  Khởi động lại Edge vẫn nhận ra trạng thái bị phát lại.
        """
        aes = AESGCM(TEST_KEY)

        def make(boot: int, ctr: int) -> bytes:
            """
            @brief  Tạo bản tin trạng thái giống như STM32.
            @param  boot: boot ID
            @param  ctr: bộ đếm.
            @retval Bản tin đã mã hóa.
            """
            iv = struct.pack("<III", 1, boot, ctr)
            s = DoorStatus(device=1, lock=0, lock_seconds_left=0, door_open=False, sensor_ok=True, fingerprints=1, firmware=6)
            return iv + aes.encrypt(iv, s.encode(), bytes([remote.FRAME_LOCK_STATUS]))

        store = Store(":memory:")
        try:
            r1 = remote.Remote(AESGCM(TEST_KEY), AESGCM(TEST_KEY), 1)
            r1.on_status(store, make(9, 10))
            r2 = remote.Remote(AESGCM(TEST_KEY), AESGCM(TEST_KEY), 1)
            r2.on_status(store, make(9, 9))
            self.assertIsNone(r2._boot)
        finally:
            store.close()


class FwSignTests(unittest.TestCase):
    """
    @brief  Test nén và ký firmware.
    """

    @staticmethod
    def _firmware() -> bytes:
        """
        @brief  Tạo firmware giả có 8 byte đầu hợp lệ và phần sau dễ nén.
        @param  None
        @retval Nội dung firmware.
        """
        fw = bytearray([0x00, 0x50, 0x00, 0x20, 0x09, 0x01, 0x00, 0x08])
        for i in range(20_000):
            fw.append((i % 7) * 0x11)
        return bytes(fw)

    def test_package_is_signed_compressed_and_tamper_evident(self) -> None:
        """
        @brief  Gói đúng chữ ký, giải nén ra bản gốc, sửa version thì chữ ký sai.
        """
        key = ec.derive_private_key(int.from_bytes(bytes([0x42] * 32), "big"), ec.SECP256R1())
        fw = self._firmware()
        pkg = fwsign.package(key, fw, 5)
        self.assertEqual(pkg[:4], b"DLFW")
        self.assertEqual(struct.unpack_from("<I", pkg, 8)[0], 5)
        comp_len = struct.unpack_from("<I", pkg, 16)[0]
        self.assertEqual(len(pkg), fwsign.HEADER + comp_len)
        self.assertLess(comp_len, len(fw) // 2)

        r = int.from_bytes(pkg[fwsign.SIGNED : fwsign.SIGNED + 32], "big")
        s = int.from_bytes(pkg[fwsign.SIGNED + 32 : fwsign.HEADER], "big")
        der_sig = encode_dss_signature(r, s)
        key.public_key().verify(der_sig, pkg[: fwsign.SIGNED], ec.ECDSA(hashes.SHA256()))

        bad = bytearray(pkg)
        bad[8] = 6
        with self.assertRaises(Exception):
            key.public_key().verify(der_sig, bytes(bad[: fwsign.SIGNED]), ec.ECDSA(hashes.SHA256()))

        raw = fwsign.heatshrink_decode(pkg[fwsign.HEADER :])
        self.assertEqual(raw, fw)
        self.assertEqual(pkg[20:52], hashlib.sha256(fw).digest())

    def test_reads_version_and_rejects_bad_sizes(self) -> None:
        """
        @brief  Đọc đúng version, từ chối firmware quá nhỏ hoặc quá lớn.
        """
        self.assertEqual(fwsign.read_version("#define COMM_FIRMWARE_VERSION   5UL /* x */"), 5)
        with self.assertRaises(ValueError):
            fwsign.read_version("#define OTHER 1")
        key = ec.derive_private_key(int.from_bytes(bytes([0x42] * 32), "big"), ec.SECP256R1())
        with self.assertRaises(ValueError):
            fwsign.package(key, bytes(4), 1)
        with self.assertRaises(ValueError):
            fwsign.package(key, bytes(fwsign.APP_MAX + 1), 1)
        self.assertIn("FW_PUBKEY[65]", fwsign.pubkey_header(key))

    def test_keygen_load_and_refuse_overwrite(self) -> None:
        """
        @brief  Tạo và đọc lại được khóa, không ghi đè khóa cũ.
        """
        with tempfile.TemporaryDirectory() as tmp:
            key_path = Path(tmp) / "test.key"
            hdr_path = Path(tmp) / "fw_pubkey.h"
            fwsign.run(["keygen", str(key_path), str(hdr_path)])
            loaded = fwsign.load_key(key_path)
            self.assertIn("FW_PUBKEY[65]", hdr_path.read_text(encoding="utf-8"))
            self.assertEqual(fwsign.pubkey_header(loaded), hdr_path.read_text(encoding="utf-8"))
            with self.assertRaises(ValueError):
                fwsign.run(["keygen", str(key_path), str(hdr_path)])


class RepoIntegrationTests(unittest.TestCase):
    """
    @brief  Test với các file thật trong project, không có thì bỏ qua.
    """

    def test_existing_events_db_readable_with_store_queries(self) -> None:
        """
        @brief  Đọc được file events.db đang dùng, mở ở chế độ chỉ đọc.
        """
        db_path = EDGE_DIR / "events.db"
        if not db_path.exists():
            self.skipTest("events.db not present")
        conn = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
        try:
            count = conn.execute("SELECT COUNT(*) FROM events").fetchone()[0]
            self.assertGreaterEqual(count, 0)
            _ = conn.execute("SELECT k, v FROM meta").fetchall()
        finally:
            conn.close()

    def test_parses_real_stm32_comm_files_if_present(self) -> None:
        """
        @brief  Đọc được khóa và version từ file .h thật của STM32.
        """
        root = EDGE_DIR.parent
        key_h = root / "STM32" / "include" / "comm_key.h"
        if key_h.exists():
            txt = key_h.read_text(encoding="utf-8", errors="replace")
            self.assertEqual(len(edge.parse_key(txt, "COMM_AES_KEY")), 16)
            self.assertEqual(len(edge.parse_key(txt, "COMM_AES_KEY_DOWN")), 16)
        cfg_h = root / "STM32" / "include" / "comm_config.h"
        if cfg_h.exists():
            ver = fwsign.read_version(cfg_h.read_text(encoding="utf-8", errors="replace"))
            self.assertGreaterEqual(ver, 1)


if __name__ == "__main__":
    unittest.main()
