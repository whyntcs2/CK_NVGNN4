"""
******************************************************************************
@file    ota_client.py
@brief   Gửi gói firmware .sfw tới trang nạp của ESP32 qua HTTP (đăng nhập Digest).
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import re
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid
from collections.abc import Callable

import fwsign

# Exported constants ----------------------------------------------------------
# Nội dung theo trường "st" của /api/status
OTA_STATES = {
    0: "Sẵn sàng",
    1: "Đang chờ STM32 đồng ý",
    2: "Đang nạp Flash STM32",
    3: "Nạp thành công",
    4: "Nạp thất bại",
}

# Private constants -----------------------------------------------------------
DEFAULT_REL_BIN = "../STM32/.pio/build/genericSTM32F103C8/firmware.bin"  # File do PlatformIO build ra
DEFAULT_REL_CONFIG_H = "../STM32/include/comm_config.h"                  # Nơi khai báo version
DEFAULT_KEY_NAMES = ("fw.key", "../STM32/include/fw.key")                # Các nơi tìm khóa ký


# Private functions -----------------------------------------------------------
def _parse_digest_challenge(header: str) -> dict[str, str]:
    """
    @brief  Tách các trường trong header WWW-Authenticate.
    @param  header: nội dung header.
    @retval Các trường realm, nonce, qop..., rỗng nếu không phải Digest.
    """
    if not header.lower().startswith("digest "):
        return {}
    out: dict[str, str] = {}
    for m in re.finditer(r'([a-zA-Z0-9_-]+)=("([^"]*)"|([^,\s]+))', header[7:]):
        out[m.group(1).lower()] = m.group(3) if m.group(3) is not None else (m.group(4) or "")
    return out


# Exported types --------------------------------------------------------------
class OtaClient:
    """
    @brief  Giao tiếp với web server nạp firmware của ESP32-C3.
    """

    def __init__(
        self,
        host: str,
        user: str = "admin",
        password: str = "",
        timeout: float = 15.0,
    ) -> None:
        """
        @brief  Lưu địa chỉ và tài khoản, chưa kết nối.
        @param  host: địa chỉ IP hoặc URL của ESP32
        @param  user: tên đăng nhập
        @param  password: mật khẩu
        @param  timeout: thời gian chờ tối đa, đơn vị giây.
        @retval None
        """
        raw = host.strip().rstrip("/")
        if not raw:
            raise ValueError("Chưa nhập địa chỉ IP hoặc URL của ESP32.")
        if not raw.startswith(("http://", "https://")):
            raw = f"http://{raw}"
        self.base_url = raw
        self.user = user.strip() or "admin"
        self.password = password
        self.timeout = timeout
        self._challenge: dict[str, str] | None = None  # Thông tin Digest ESP32 gửi về, None: chưa có
        self._nc = 0                                   # Số lần đã dùng nonce hiện tại
        # Bỏ qua proxy của Windows vì ESP32 nằm trong mạng nội bộ
        self._opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def _build_digest_auth(self, method: str, uri: str) -> str:
        """
        @brief  Tạo header Authorization, không gửi mật khẩu dạng rõ.
        @param  method: phương thức HTTP
        @param  uri: đường dẫn kèm tham số.
        @retval Nội dung header.
        """
        ch = self._challenge or {}
        realm = ch.get("realm", "")
        nonce = ch.get("nonce", "")
        qop_opts = [q.strip() for q in ch.get("qop", "").split(",") if q.strip()]
        qop = "auth" if "auth" in qop_opts else (qop_opts[0] if qop_opts else "")
        opaque = ch.get("opaque", "")

        # Công thức theo RFC 2617: MD5(HA1:nonce:nc:cnonce:qop:HA2)
        ha1 = hashlib.md5(f"{self.user}:{realm}:{self.password}".encode("utf-8")).hexdigest()
        if ch.get("algorithm", "").lower() == "md5-sess":
            cnonce_init = os.urandom(8).hex()
            ha1 = hashlib.md5(f"{ha1}:{nonce}:{cnonce_init}".encode("utf-8")).hexdigest()
        ha2 = hashlib.md5(f"{method}:{uri}".encode("utf-8")).hexdigest()

        fields = [
            f'username="{self.user}"',
            f'realm="{realm}"',
            f'nonce="{nonce}"',
            f'uri="{uri}"',
        ]
        if qop:
            self._nc += 1
            nc_str = f"{self._nc:08x}"
            cnonce = os.urandom(8).hex()
            resp = hashlib.md5(f"{ha1}:{nonce}:{nc_str}:{cnonce}:{qop}:{ha2}".encode("utf-8")).hexdigest()
            fields.extend([f"qop={qop}", f"nc={nc_str}", f'cnonce="{cnonce}"'])
        else:
            resp = hashlib.md5(f"{ha1}:{nonce}:{ha2}".encode("utf-8")).hexdigest()
        fields.append(f'response="{resp}"')
        if opaque:
            fields.append(f'opaque="{opaque}"')
        return "Digest " + ", ".join(fields)

    def _request_text(
        self,
        method: str,
        path: str,
        body: bytes | None = None,
        headers: dict[str, str] | None = None,
        timeout: float | None = None,
    ) -> str:
        """
        @brief  Gửi 1 yêu cầu HTTP và tự đăng nhập khi cần.
        @param  method: phương thức HTTP
        @param  path: đường dẫn kèm tham số
        @param  body: nội dung gửi đi, None nếu không có
        @param  headers: các header thêm vào
        @param  timeout: thời gian chờ, None để dùng mặc định.
        @retval Nội dung trả lời, báo RuntimeError nếu lỗi.
        """
        url = f"{self.base_url}{path}"
        parsed = urllib.parse.urlsplit(url)
        uri = parsed.path + (f"?{parsed.query}" if parsed.query else "")
        t = timeout if timeout is not None else self.timeout

        # Lần đầu có thể bị 401 để lấy nonce, lần 2 gửi lại kèm Authorization
        for attempt in range(2):
            hdrs = dict(headers or {})
            if self._challenge is not None:
                hdrs["Authorization"] = self._build_digest_auth(method, uri)
            req = urllib.request.Request(url, data=body, method=method, headers=hdrs)
            try:
                with self._opener.open(req, timeout=t) as resp:
                    return resp.read().decode("utf-8", errors="replace")
            except urllib.error.HTTPError as exc:
                try:
                    err_body = exc.read().decode("utf-8", errors="replace").strip()
                    www_auth = exc.headers.get("WWW-Authenticate", "") if exc.headers else ""
                    code = exc.code
                finally:
                    exc.close()

                # Đã có nonce còn hạn mà vẫn bị 401: sai tài khoản hoặc mật khẩu
                if code == 401:
                    parsed_ch = _parse_digest_challenge(www_auth)
                    if attempt == 0 and parsed_ch and (self._challenge is None or parsed_ch.get("stale", "").lower() == "true"):
                        self._challenge = parsed_ch
                        self._nc = 0
                        continue
                    self._challenge = None
                    raise RuntimeError("Sai tài khoản hoặc mật khẩu OTA (HTTP 401).") from exc
                raise RuntimeError(err_body or f"ESP32 trả về lỗi HTTP {code}.") from exc
            except urllib.error.URLError as exc:
                raise RuntimeError(f"Không kết nối được tới ESP32 ({exc.reason}).") from exc
            except OSError as exc:
                raise RuntimeError(f"Lỗi kết nối tới ESP32 ({exc}).") from exc

        raise RuntimeError("Không thể xác thực Digest với ESP32.")

    def status(self) -> dict:
        """
        @brief  Đọc trạng thái nạp (GET /api/status).
        @param  None
        @retval Các trường st, pct, ver, msg...
        """
        text = self._request_text("GET", "/api/status", timeout=self.timeout)
        try:
            return json.loads(text)
        except json.JSONDecodeError as exc:
            raise RuntimeError(f"Phản hồi /api/status không hợp lệ: {text[:120]}") from exc

    def upload_sfw(
        self,
        data: bytes,
        filename: str = "firmware.sfw",
        rescue: bool = False,
    ) -> None:
        """
        @brief  Gửi gói .sfw (POST /api/firmware[?rescue=1]).
        @note   ESP32 trả lời ngay khi nhận gói hợp lệ, việc nạp vào STM32 chạy sau đó.
                Muốn biết kết quả phải gọi wait_flash().
        @param  data: nội dung gói .sfw
        @param  filename: tên file
        @param  rescue: True: cho phép nạp khi STM32 không trả lời.
        @retval None
        """
        if not data:
            raise ValueError("Dữ liệu .sfw rỗng.")
        if self._challenge is None:
            # Gọi GET trước để lấy nonce Digest, tránh đẩy payload .sfw 2 lần qua Wi-Fi.
            self.status()

        boundary = f"----LockScopeOTA{uuid.uuid4().hex}"
        safe_name = Path(filename or "firmware.sfw").name.replace('"', "")
        # Đóng gói dạng multipart/form-data giống như form trên trang web
        body = (
            f"--{boundary}\r\n"
            f'Content-Disposition: form-data; name="fw"; filename="{safe_name}"\r\n'
            f"Content-Type: application/octet-stream\r\n\r\n"
        ).encode("utf-8") + data + f"\r\n--{boundary}--\r\n".encode("utf-8")

        suffix = "?rescue=1" if rescue else ""
        self._request_text(
            "POST",
            f"/api/firmware{suffix}",
            body=body,
            headers={
                "Content-Type": f"multipart/form-data; boundary={boundary}",
                "Content-Length": str(len(body)),
            },
            timeout=max(self.timeout, 30.0),
        )

    def wait_flash(self, on_progress: Callable[[dict], None], lost_after: float = 30.0) -> dict:
        """
        @brief  Chờ ESP32 nạp xong STM32, gọi ngay sau upload_sfw().
        @note   Lỗi mạng tạm thời được bỏ qua, chỉ dừng khi mất liên lạc quá lâu.
        @param  on_progress: hàm nhận trạng thái mới trong lúc đang nạp
        @param  lost_after: thời gian mất liên lạc tối đa, đơn vị giây.
        @retval Trạng thái khi nạp thành công, báo RuntimeError nếu thất bại.
        """
        last_ok = time.monotonic()
        while True:
            try:
                st = self.status()
            except Exception as exc:
                if time.monotonic() - last_ok >= lost_after:
                    raise RuntimeError("Mất liên lạc với ESP32, chưa rõ kết quả nạp. Hãy xem màn hình ESP32.") from exc
            else:
                last_ok = time.monotonic()
                code = st.get("st")
                if code == 3:
                    return st
                if code == 4:
                    raise RuntimeError(st.get("msg") or "ESP32 báo nạp thất bại.")
                # Đang nạp mà về trạng thái 0 nghĩa là ESP32 đã khởi động lại
                if code not in (1, 2):
                    raise RuntimeError("ESP32 khởi động lại giữa chừng, firmware STM32 có thể chưa nạp xong.")
                on_progress(st)
            time.sleep(0.5)


# Exported functions ----------------------------------------------------------
def parse_version(text: str) -> int:
    """
    @brief  Đổi chuỗi version ('6', '6UL', '0x10002') thành số.
    @param  text: chuỗi người dùng nhập.
    @retval Version, báo ValueError nếu sai.
    """
    s = text.strip().rstrip("ULul")
    if not s:
        raise ValueError("Chưa nhập số phiên bản firmware.")
    val = int(s, 0)
    if val < 0 or val > 0xFFFFFFFF:
        raise ValueError("Phiên bản phải nằm trong khoảng 0..4294967295.")
    return val


def sign_bin(key_path: Path, bin_path: Path, version: int) -> tuple[bytes, int, int]:
    """
    @brief  Ký file .bin thành gói .sfw.
    @param  key_path: file khóa bí mật
    @param  bin_path: file firmware .bin
    @param  version: version của firmware.
    @retval Nội dung gói, kích thước file .bin và kích thước gói.
    """
    fw = bin_path.read_bytes()
    try:
        key = fwsign.load_key(key_path)
        pkg = fwsign.package(key, fw, version)
    except SystemExit as exc:
        raise RuntimeError(str(exc) or "Lỗi ký firmware (.sfw).") from exc
    return pkg, len(fw), len(pkg)


def detect_stm32_defaults(base_dir: Path) -> dict:
    """
    @brief  Tự tìm file firmware, khóa ký và version trong project.
    @param  base_dir: thư mục edge.
    @retval Các trường bin_file, key_file (rỗng nếu không thấy) và version (None nếu không thấy).
    """
    bin_file = (base_dir / DEFAULT_REL_BIN).resolve()
    cfg_h = (base_dir / DEFAULT_REL_CONFIG_H).resolve()

    key_file_str = ""
    for rel in DEFAULT_KEY_NAMES:
        cand = (base_dir / rel).resolve()
        if cand.is_file():
            key_file_str = str(cand)
            break

    version: int | None = None
    if cfg_h.is_file():
        try:
            version = fwsign.read_version(cfg_h.read_text(encoding="utf-8", errors="ignore"))
        except (SystemExit, ValueError):
            version = None

    return {
        "bin_file": str(bin_file) if bin_file.is_file() else "",
        "key_file": key_file_str,
        "version": version,
    }
