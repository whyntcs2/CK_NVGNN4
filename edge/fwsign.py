"""
******************************************************************************
@file    fwsign.py
@brief   Nén và ký firmware STM32 thành gói .sfw để nạp qua WiFi.
         Bố cục gói (số nhiều byte theo thứ tự little-endian):
           "DLFW" (4) | định dạng (1) | window (1) | lookahead (1) | dư (1) | version (4)
           | kích thước gốc (4) | kích thước nén (4) | SHA-256 của bản gốc (32)
           | chữ ký ECDSA P-256 (64) | firmware nén heatshrink
         ESP32 kiểm tra gói này trong STM32-bootloader/src/ota.cpp.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
import hashlib
from pathlib import Path
import secrets
import struct
import sys

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature

# Exported constants ----------------------------------------------------------
MAGIC = b"DLFW"       # Dấu nhận biết gói .sfw
FORMAT = 1            # Version của định dạng gói
WINDOW = 10           # Cửa sổ tìm kiếm 2^10 = 1024 byte
LOOKAHEAD = 4         # Đoạn lặp dài nhất 2^4 = 16 byte
SIGNED = 52           # Số byte đầu gói được ký
HEADER = SIGNED + 64  # Phần đầu gói gồm cả chữ ký
APP_MAX = 59 * 1024   # Vùng flash dành cho firmware, các trang sau dùng để lưu dữ liệu


# Exported functions ----------------------------------------------------------
def heatshrink_encode(data: bytes, window_bits: int = WINDOW, lookahead_bits: int = LOOKAHEAD) -> bytes:
    """
    @brief  Nén dữ liệu theo định dạng heatshrink (LZSS).
    @note   Đoạn lặp lại được thay bằng (khoảng cách, độ dài): bit 0 | khoảng cách - 1 | độ dài - 1.
            Byte không lặp được giữ nguyên: bit 1 | 8 bit dữ liệu.
    @param  data: dữ liệu gốc
    @param  window_bits: số bit của cửa sổ tìm kiếm
    @param  lookahead_bits: số bit của độ dài đoạn lặp.
    @retval Dữ liệu đã nén.
    """
    if not (4 <= window_bits <= 15) or not (3 <= lookahead_bits < window_bits):
        raise ValueError("tham so heatshrink khong hop le")
    n = len(data)
    if n == 0:
        return b""

    win_size = 1 << window_bits
    max_len = 1 << lookahead_bits
    out = bytearray()
    bit_buf = 0
    bit_cnt = 0

    def write_bits(val: int, count: int) -> None:
        """
        @brief  Ghi các bit vào kết quả, bit cao trước.
        @param  val: giá trị cần ghi
        @param  count: số bit cần ghi.
        @retval None
        """
        nonlocal bit_buf, bit_cnt
        for shift in range(count - 1, -1, -1):
            bit_buf = (bit_buf << 1) | ((val >> shift) & 1)
            bit_cnt += 1
            if bit_cnt == 8:
                out.append(bit_buf)
                bit_buf = 0
                bit_cnt = 0

    # 2-byte prefix table for fast LZSS match lookup within the sliding window.
    table: list[list[int]] = [[] for _ in range(65536)]
    pos = 0
    while pos < n:
        best_len = 0
        best_off = 0
        avail = min(max_len, n - pos)
        if avail >= 2:
            # Tìm từ vị trí gần nhất trở về trước, thử tối đa 64 vị trí để không quá chậm
            min_pos = max(0, pos - win_size)
            key = (data[pos] << 8) | data[pos + 1]
            cands = table[key]
            checked = 0
            for idx in range(len(cands) - 1, -1, -1):
                cand = cands[idx]
                if cand < min_pos:
                    # Các vị trí này đã ra ngoài cửa sổ, sau này cũng không dùng
                    del cands[: idx + 1]
                    break
                mlen = 2
                while mlen < avail and data[cand + mlen] == data[pos + mlen]:
                    mlen += 1
                if mlen > best_len:
                    best_len = mlen
                    best_off = pos - cand
                    if best_len == avail:
                        break
                checked += 1
                if checked >= 64:
                    break

        if best_len >= 2:
            # Có đoạn lặp
            write_bits(0, 1)
            write_bits(best_off - 1, window_bits)
            write_bits(best_len - 1, lookahead_bits)
            end = pos + best_len
            for p in range(pos, min(end, n - 1)):
                table[(data[p] << 8) | data[p + 1]].append(p)
            pos = end
        else:
            # Không có đoạn lặp
            write_bits(1, 1)
            write_bits(data[pos], 8)
            if pos + 1 < n:
                table[(data[pos] << 8) | data[pos + 1]].append(pos)
            pos += 1

    if bit_cnt > 0:
        # Thêm bit 0 cho đủ byte cuối
        out.append(bit_buf << (8 - bit_cnt))
    return bytes(out)


def heatshrink_decode(data: bytes, window_bits: int = WINDOW, lookahead_bits: int = LOOKAHEAD) -> bytes:
    """
    @brief  Giải nén dữ liệu heatshrink, dùng để kiểm tra kết quả nén.
    @param  data: dữ liệu đã nén
    @param  window_bits: số bit của cửa sổ tìm kiếm
    @param  lookahead_bits: số bit của độ dài đoạn lặp.
    @retval Dữ liệu gốc.
    """
    if not (4 <= window_bits <= 15) or not (3 <= lookahead_bits < window_bits):
        raise ValueError("tham so heatshrink khong hop le")

    total_bits = len(data) * 8
    bit_pos = 0

    def get_bits(count: int) -> int | None:
        """
        @brief  Đọc các bit tiếp theo, bit cao trước.
        @param  count: số bit cần đọc.
        @retval Giá trị đọc được, None nếu không còn đủ bit.
        """
        nonlocal bit_pos
        if bit_pos + count > total_bits:
            return None
        val = 0
        for _ in range(count):
            byte = data[bit_pos >> 3]
            bit = (byte >> (7 - (bit_pos & 7))) & 1
            val = (val << 1) | bit
            bit_pos += 1
        return val

    win_mask = (1 << window_bits) - 1
    window = bytearray(1 << window_bits)  # Bộ đệm vòng chứa các byte vừa giải nén
    head = 0
    out = bytearray()

    while True:
        tag = get_bits(1)
        if tag is None:
            break
        if tag == 1:  # Byte giữ nguyên
            byte = get_bits(8)
            if byte is None:
                break
            window[head & win_mask] = byte
            head += 1
            out.append(byte)
        else:
            # Đoạn lặp: đọc khoảng cách rồi đến độ dài
            if window_bits > 8:
                msb = get_bits(window_bits - 8)
                if msb is None:
                    break
                lsb = get_bits(8)
                if lsb is None:
                    break
                index = (msb << 8) | lsb
            else:
                index = get_bits(window_bits)
                if index is None:
                    break
            if lookahead_bits > 8:
                msb = get_bits(lookahead_bits - 8)
                if msb is None:
                    break
                lsb = get_bits(8)
                if lsb is None:
                    break
                count = (msb << 8) | lsb
            else:
                count = get_bits(lookahead_bits)
                if count is None:
                    break
            neg_offset = index + 1
            length = count + 1
            # Chép lại đoạn đã giải nén trước đó
            for _ in range(length):
                c = window[(head - neg_offset) & win_mask]
                out.append(c)
                window[head & win_mask] = c
                head += 1
    return bytes(out)


def read_version(text: str) -> int:
    """
    @brief  Đọc COMM_FIRMWARE_VERSION trong comm_config.h.
    @param  text: nội dung file comm_config.h.
    @retval Version firmware, báo ValueError nếu không tìm thấy.
    """
    for line in text.splitlines():
        if line.lstrip().startswith("#define COMM_FIRMWARE_VERSION"):
            parts = line.split()
            if len(parts) < 3:
                raise ValueError("thieu so version")
            num_str = parts[2].rstrip("ULul")
            try:
                val = int(num_str, 10)
                if val < 0:
                    raise ValueError
                return val
            except ValueError as exc:
                raise ValueError(f"version sai: {parts[2]}") from exc
    raise ValueError("khong thay COMM_FIRMWARE_VERSION")


def load_key(path: str | Path) -> ec.EllipticCurvePrivateKey:
    """
    @brief  Đọc khóa bí mật dùng để ký.
    @param  path: đường dẫn file khóa, nội dung là 64 ký tự hex.
    @retval Khóa bí mật ECDSA P-256.
    """
    try:
        text = Path(path).read_text(encoding="utf-8")
    except OSError as exc:
        raise ValueError(f"Khong doc duoc {path}: {exc}") from exc
    hex_str = text.strip()
    if len(hex_str) != 64:
        raise ValueError("khoa ky sai dinh dang")
    try:
        raw = bytes.fromhex(hex_str)
    except ValueError as exc:
        raise ValueError("khoa ky sai dinh dang") from exc
    scalar = int.from_bytes(raw, "big")
    try:
        return ec.derive_private_key(scalar, ec.SECP256R1())
    except ValueError as exc:
        raise ValueError("khoa ky sai") from exc


def pubkey_header(key: ec.EllipticCurvePrivateKey) -> str:
    """
    @brief  Tạo nội dung file fw_pubkey.h chứa khóa công khai cho ESP32.
    @param  key: khóa bí mật.
    @retval Nội dung file header C.
    """
    point = key.public_key().public_bytes(
        serialization.Encoding.X962,
        serialization.PublicFormat.UncompressedPoint,
    )
    items = [f"0x{b:02X}" for b in point]
    rows = [f"    {', '.join(items[i : i + 13])}," for i in range(0, len(items), 13)]
    return (
        "#ifndef FW_PUBKEY_H\n"
        "#define FW_PUBKEY_H\n\n"
        "/* Khoa CONG ECDSA P-256 (dang khong nen 04 || X || Y) de ESP32 kiem tra goi .sfw.\n"
        " * Sinh bang: fwsign keygen. Khoa BI MAT tuong ung chi nam tren may ky, khong chep vao ESP32. */\n"
        "static const unsigned char FW_PUBKEY[65] = {\n"
        + "\n".join(rows)
        + "\n};\n\n#endif /* FW_PUBKEY_H */\n"
    )


def package(key: ec.EllipticCurvePrivateKey, fw: bytes, version: int) -> bytes:
    """
    @brief  Tạo gói .sfw từ file firmware.
    @param  key: khóa bí mật
    @param  fw: nội dung file .bin
    @param  version: version của firmware.
    @retval Nội dung gói .sfw.
    """
    if len(fw) < 8 or len(fw) > APP_MAX:
        raise ValueError(f"firmware {len(fw)} byte, phai tu 8 den {APP_MAX}")
    comp = heatshrink_encode(fw, WINDOW, LOOKAHEAD)
    hdr = bytearray()
    hdr.extend(MAGIC)
    hdr.extend((FORMAT, WINDOW, LOOKAHEAD, 0))
    hdr.extend(struct.pack("<III", version, len(fw), len(comp)))
    hdr.extend(hashlib.sha256(fw).digest())
    assert len(hdr) == SIGNED
    # Ký phần đầu gói. SHA-256 của firmware nằm trong đó nên firmware cũng được bảo vệ
    der_sig = key.sign(bytes(hdr), ec.ECDSA(hashes.SHA256()))
    # Đổi chữ ký từ dạng DER sang R
    # S, mỗi số 32 byte
    r, s = decode_dss_signature(der_sig)
    raw_sig = r.to_bytes(32, "big") + s.to_bytes(32, "big")
    return bytes(hdr) + raw_sig + comp


def run(args: list[str]) -> None:
    """
    @brief  Chạy lệnh keygen (tạo khóa) hoặc sign (ký firmware).
    @param  args: các tham số trên dòng lệnh.
    @retval None
    """
    if len(args) == 3 and args[0] == "keygen":
        _, key_out, header_out = args
        key_path = Path(key_out)
        if key_path.exists():
            raise ValueError(
                f"{key_out} da ton tai: khong ghi de khoa cu (xoa tay neu that su muon doi khoa)"
            )
        # Generate random 32-byte P-256 scalar matching Rust SigningKey::random.
        curve_order = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
        while True:
            raw = secrets.token_bytes(32)
            scalar = int.from_bytes(raw, "big")
            if 1 <= scalar < curve_order:
                break
        key = ec.derive_private_key(scalar, ec.SECP256R1())
        key_path.parent.mkdir(parents=True, exist_ok=True)
        key_path.write_text(raw.hex() + "\n", encoding="utf-8")
        Path(header_out).write_text(pubkey_header(key), encoding="utf-8")
        print(f"Da tao khoa ky {key_out} (BI MAT) va khoa cong {header_out} (chep vao ESP32 include/)")
    elif len(args) in (4, 5) and args[0] == "sign":
        _, key_path, bin_path, out_path, *rest = args
        cfg = rest[0] if rest else "../STM32/include/comm_config.h"
        try:
            cfg_text = Path(cfg).read_text(encoding="utf-8", errors="replace")
        except OSError as exc:
            raise ValueError(f"Khong doc duoc {cfg}: {exc}") from exc
        version = read_version(cfg_text)
        try:
            fw = Path(bin_path).read_bytes()
        except OSError as exc:
            raise ValueError(f"Khong doc duoc {bin_path}: {exc}") from exc
        pkg = package(load_key(key_path), fw, version)
        Path(out_path).write_bytes(pkg)
        comp_len = len(pkg) - HEADER
        print(
            f"Da ky {out_path}: firmware v{version}, {len(fw)} byte -> nen con {comp_len} byte "
            f"({comp_len * 100 // len(fw)}%), goi {len(pkg)} byte"
        )
    else:
        raise ValueError(
            "Cach dung:\n"
            "  python fwsign.py keygen <khoa_ky.key> <fw_pubkey.h>\n"
            "  python fwsign.py sign <khoa_ky.key> <firmware.bin> <firmware.sfw> [comm_config.h]"
        )


def main() -> int:
    """
    @brief  Điểm bắt đầu khi chạy từ dòng lệnh.
    @param  None
    @retval 0 nếu thành công, 1 nếu lỗi.
    """
    try:
        run(sys.argv[1:])
        return 0
    except Exception as exc:
        print(str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
