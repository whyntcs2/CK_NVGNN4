"""
******************************************************************************
@file    app.py
@brief   Giao diện trên máy tính của LockScope, viết bằng CustomTkinter.
         Chỉ hiển thị và nhận thao tác, dữ liệu lấy từ EdgeService trong edge.py.
         Gồm 5 trang: tổng quan, nhật ký, người dùng, thiết bị và nạp firmware.
******************************************************************************
"""

# Imports ---------------------------------------------------------------------
from datetime import datetime
import json
from pathlib import Path
import threading
from tkinter import filedialog, messagebox

import customtkinter as ctk

import edge
import names
import ota_client

# Private constants -----------------------------------------------------------
ctk.set_appearance_mode("Dark")
ctk.set_default_color_theme("blue")

FONT = "Segoe UI"
MONO = "Consolas"

# Bảng màu: (giao diện sáng, giao diện tối)
PALETTE = {
    "bg": ("#eef2f9", "#0b1020"),
    "sidebar": ("#ffffff", "#11172b"),
    "card": ("#ffffff", "#151d36"),
    "soft": ("#f3f5fb", "#1c2645"),
    "line": ("#dde3f0", "#263254"),
    "ink": ("#141933", "#f1f5ff"),
    "muted": ("#64708c", "#98a6c7"),
    "accent": ("#4f46e5", "#6366f1"),
    "accent_tint": ("#ecebff", "#262857"),
    "good": ("#08775c", "#4ade80"),
    "good_bg": ("#dff7ed", "#133629"),
    "warn": ("#9c5700", "#fbbf24"),
    "warn_bg": ("#fff1d6", "#3d2d16"),
    "bad": ("#be344c", "#fb7185"),
    "bad_bg": ("#ffebef", "#3f1c29"),
    "blue": ("#235cd1", "#60a5fa"),
    "blue_bg": ("#e6f0ff", "#1a2f52"),
}

# Màu nền của thẻ lớn theo chế độ khóa
HERO_THEMES = {
    "normal": ("#4338ca", "#312e81"),
    "locked": ("#be123c", "#881337"),
    "ota": ("#0369a1", "#0c4a6e"),
    "unknown": ("#475569", "#2c3648"),
}

FILTER_OPTIONS = ["Mọi sự kiện", "Lệnh mở", "Thất bại", "Cảnh báo", "Hệ thống"]  # Các lựa chọn lọc nhật ký


# Private functions -----------------------------------------------------------
def _tone_colors(tone: str) -> tuple[tuple[str, str], tuple[str, str]]:
    """
    @brief  Chọn màu chữ và màu nền theo mức độ.
    @param  tone: good, warn, bad, blue hoặc chuỗi khác cho màu xám.
    @retval Màu chữ và màu nền.
    """
    if tone == "good":
        return PALETTE["good"], PALETTE["good_bg"]
    if tone == "warn":
        return PALETTE["warn"], PALETTE["warn_bg"]
    if tone == "bad":
        return PALETTE["bad"], PALETTE["bad_bg"]
    if tone == "blue":
        return PALETTE["blue"], PALETTE["blue_bg"]
    return PALETTE["muted"], PALETTE["soft"]


# Exported types --------------------------------------------------------------
class LockScopeApp(ctk.CTk):
    """
    @brief  Cửa sổ chính để giám sát và điều khiển cửa.
    @note   Chỉ luồng chính được sửa giao diện, luồng khác phải gọi qua _ota_dispatch().
    """

    def __init__(self, service: edge.EdgeService) -> None:
        """
        @brief  Tạo cửa sổ, các trang và bắt đầu cập nhật định kỳ.
        @param  service: nơi cung cấp dữ liệu và nhận lệnh.
        @retval None
        """
        super().__init__()
        self.service = service
        self._closing = False              # True: cửa sổ đang đóng, không cập nhật nữa
        self._after_id: str | None = None  # Mã hẹn giờ của lần cập nhật kế tiếp
        self._current_tab = "home"         # Trang đang mở
        self._dark = True                  # True: giao diện tối
        self._snapshot: dict = {}          # Dữ liệu của lần cập nhật gần nhất

        # Nội dung đã vẽ lần trước, không đổi thì không vẽ lại để tránh nháy
        self._recent_sig = ""
        self._history_sig = ""
        self._users_sig = ""
        self._logs_sig = ""
        self._ota_busy = False  # True: đang kiểm tra hoặc đang nạp

        self.title("LockScope · Giám sát & Điều khiển cửa")
        self.geometry("1160x760")
        self.minsize(960, 620)
        self.configure(fg_color=PALETTE["bg"])
        self.protocol("WM_DELETE_WINDOW", self._on_close)

        self.grid_columnconfigure(0, weight=0)
        self.grid_columnconfigure(1, weight=1)
        self.grid_rowconfigure(0, weight=1)

        self._build_sidebar()
        self._build_main()
        self._select_tab("home")
        self._refresh()

    # ------------------------------------------------------------------ Layout
    def _build_sidebar(self) -> None:
        """
        @brief  Tạo thanh bên trái: tên, trạng thái, menu và nút mở cửa.
        @param  None
        @retval None
        """
        sb = ctk.CTkFrame(
            self,
            width=232,
            corner_radius=0,
            fg_color=PALETTE["sidebar"],
            border_width=1,
            border_color=PALETTE["line"],
        )
        sb.grid(row=0, column=0, sticky="nsew")
        sb.grid_propagate(False)
        sb.grid_rowconfigure(7, weight=1)

        brand = ctk.CTkFrame(sb, fg_color="transparent")
        brand.grid(row=0, column=0, sticky="ew", padx=18, pady=(22, 6))
        ctk.CTkLabel(
            brand, text="LockScope", font=(FONT, 22, "bold"), text_color=PALETTE["ink"]
        ).pack(anchor="w")
        ctk.CTkLabel(
            brand, text="STM32F103 · ESP32-C3", font=(FONT, 11, "bold"), text_color=PALETTE["accent"]
        ).pack(anchor="w", pady=(2, 0))

        self._sb_badge = ctk.CTkLabel(
            sb,
            text="Đang chờ",
            font=(FONT, 12, "bold"),
            corner_radius=12,
            padx=12,
            pady=5,
            fg_color=PALETTE["soft"],
            text_color=PALETTE["muted"],
        )
        self._sb_badge.grid(row=1, column=0, sticky="w", padx=18, pady=(6, 18))

        self._nav_btns: dict[str, ctk.CTkButton] = {}
        nav_items = [
            ("home", "Tổng quan"),
            ("history", "Nhật ký truy cập"),
            ("users", "Quản lý người dùng"),
            ("devices", "Thiết bị & Hệ thống"),
            ("ota", "Nạp OTA"),
        ]
        for idx, (key, label) in enumerate(nav_items, start=2):
            btn = ctk.CTkButton(
                sb,
                text=f"  {label}",
                anchor="w",
                height=40,
                corner_radius=12,
                font=(FONT, 13, "bold"),
                # k=key: giữ giá trị của từng vòng lặp, nếu không mọi nút đều mở trang cuối
                command=lambda k=key: self._select_tab(k),
            )
            btn.grid(row=idx, column=0, sticky="ew", padx=14, pady=4)
            self._nav_btns[key] = btn

        bottom = ctk.CTkFrame(sb, fg_color="transparent")
        bottom.grid(row=8, column=0, sticky="ew", padx=14, pady=(10, 18))
        bottom.grid_columnconfigure(0, weight=1)

        ctk.CTkButton(
            bottom,
            text="Mở cửa từ xa",
            height=40,
            corner_radius=12,
            font=(FONT, 13, "bold"),
            fg_color=("#059669", "#059669"),
            hover_color=("#047857", "#047857"),
            text_color="#ffffff",
            command=lambda: self._run_command("mo", "Xác nhận gửi lệnh MỞ CỬA từ xa xuống STM32?"),
        ).grid(row=0, column=0, sticky="ew", pady=(0, 8))

        self._theme_btn = ctk.CTkButton(
            bottom,
            text="Chế độ sáng",
            height=34,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["soft"],
            hover_color=PALETTE["accent_tint"],
            text_color=PALETTE["ink"],
            command=self._toggle_theme,
        )
        self._theme_btn.grid(row=1, column=0, sticky="ew", pady=(0, 10))

        ctk.CTkLabel(
            bottom,
            text="AES-128-GCM · MQTT TLS · SQLite",
            font=(FONT, 11),
            text_color=PALETTE["muted"],
        ).grid(row=2, column=0, sticky="w", padx=4)

    def _build_main(self) -> None:
        """
        @brief  Tạo phần bên phải: tiêu đề, dòng cảnh báo và các trang.
        @param  None
        @retval None
        """
        main = ctk.CTkFrame(self, fg_color="transparent")
        main.grid(row=0, column=1, sticky="nsew", padx=22, pady=18)
        main.grid_columnconfigure(0, weight=1)
        main.grid_rowconfigure(2, weight=1)
        self._main = main

        # Header
        hdr = ctk.CTkFrame(main, fg_color="transparent")
        hdr.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        hdr.grid_columnconfigure(0, weight=1)

        title_col = ctk.CTkFrame(hdr, fg_color="transparent")
        title_col.grid(row=0, column=0, sticky="w")
        self._page_title = ctk.CTkLabel(
            title_col, text="Tổng quan", font=(FONT, 24, "bold"), text_color=PALETTE["ink"]
        )
        self._page_title.pack(anchor="w")
        self._stamp_lbl = ctk.CTkLabel(
            title_col, text="Đang đọc dữ liệu…", font=(FONT, 12), text_color=PALETTE["muted"]
        )
        self._stamp_lbl.pack(anchor="w")

        hdr_right = ctk.CTkFrame(hdr, fg_color="transparent")
        hdr_right.grid(row=0, column=1, sticky="e")
        self._cmd_toast = ctk.CTkLabel(
            hdr_right, text="", font=(FONT, 12, "bold"), text_color=PALETTE["good"]
        )
        self._cmd_toast.pack(side="left", padx=(0, 12))
        ctk.CTkButton(
            hdr_right,
            text="Làm mới",
            width=92,
            height=34,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["card"],
            hover_color=PALETTE["soft"],
            border_width=1,
            border_color=PALETTE["line"],
            text_color=PALETTE["ink"],
            command=self._refresh_once,
        ).pack(side="left")

        # Notice bar
        self._notice_lbl = ctk.CTkLabel(
            main,
            text="",
            font=(FONT, 12, "bold"),
            corner_radius=12,
            padx=14,
            pady=9,
            anchor="w",
            justify="left",
            fg_color=PALETTE["warn_bg"],
            text_color=PALETTE["warn"],
        )

        # Pages
        self._pages: dict[str, ctk.CTkFrame] = {
            "home": self._build_home_page(main),
            "history": self._build_history_page(main),
            "users": self._build_users_page(main),
            "devices": self._build_devices_page(main),
            "ota": self._build_ota_page(main),
        }

    # ------------------------------------------------------------------ Page: Home
    def _build_home_page(self, parent: ctk.CTkFrame) -> ctk.CTkFrame:
        """
        @brief  Tạo trang tổng quan.
        @param  parent: khung chứa trang.
        @retval Khung của trang.
        """
        page = ctk.CTkFrame(parent, fg_color="transparent")
        page.grid_columnconfigure(0, weight=3)
        page.grid_columnconfigure(1, weight=2)
        page.grid_rowconfigure(2, weight=1)

        # Hero
        self._hero = ctk.CTkFrame(page, corner_radius=18, fg_color=HERO_THEMES["unknown"])
        self._hero.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 14))
        self._hero.grid_columnconfigure(0, weight=1)

        hero_left = ctk.CTkFrame(self._hero, fg_color="transparent")
        hero_left.grid(row=0, column=0, sticky="w", padx=22, pady=18)
        ctk.CTkLabel(
            hero_left, text="CHẾ ĐỘ KHÓA", font=(FONT, 11, "bold"), text_color="#e0e7ff"
        ).pack(anchor="w")
        self._hero_lock = ctk.CTkLabel(
            hero_left, text="Chưa xác định", font=(FONT, 28, "bold"), text_color="#ffffff"
        )
        self._hero_lock.pack(anchor="w", pady=(2, 2))
        self._hero_detail = ctk.CTkLabel(
            hero_left, text="Đang chờ dữ liệu mới từ STM32", font=(FONT, 13), text_color="#e5e7eb"
        )
        self._hero_detail.pack(anchor="w")
        self._hero_meta = ctk.CTkLabel(
            hero_left, text="AES-128-GCM · Chưa rõ lệnh servo", font=(FONT, 12), text_color="#cbd5e1"
        )
        self._hero_meta.pack(anchor="w", pady=(8, 0))

        hero_right = ctk.CTkFrame(self._hero, fg_color="transparent")
        hero_right.grid(row=0, column=1, sticky="e", padx=22, pady=18)
        ctk.CTkButton(
            hero_right,
            text="Mở cửa ngay",
            height=42,
            width=148,
            corner_radius=12,
            font=(FONT, 13, "bold"),
            fg_color="#ffffff",
            hover_color="#e2e8f0",
            text_color="#1e1b4b",
            command=lambda: self._run_command("mo", "Xác nhận mở cửa từ xa?"),
        ).pack()

        # 4 KPI Cards
        kpi_row = ctk.CTkFrame(page, fg_color="transparent")
        kpi_row.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(0, 14))
        for i in range(4):
            kpi_row.grid_columnconfigure(i, weight=1, uniform="kpi")

        self._kpis: list[tuple[ctk.CTkLabel, ctk.CTkLabel]] = []
        kpi_titles = ["Lượt mở", "Cảnh báo & lỗi", "Mẫu vân tay AS608", "Phiên & Firmware"]
        for i, title in enumerate(kpi_titles):
            card = ctk.CTkFrame(
                kpi_row,
                corner_radius=16,
                fg_color=PALETTE["card"],
                border_width=1,
                border_color=PALETTE["line"],
            )
            card.grid(row=0, column=i, sticky="nsew", padx=(0 if i == 0 else 6, 0 if i == 3 else 6))
            ctk.CTkLabel(
                card, text=title, font=(FONT, 12, "bold"), text_color=PALETTE["muted"]
            ).pack(anchor="w", padx=16, pady=(14, 4))
            val = ctk.CTkLabel(card, text="—", font=(FONT, 22, "bold"), text_color=PALETTE["ink"])
            val.pack(anchor="w", padx=16)
            sub = ctk.CTkLabel(
                card, text="Đang chờ dữ liệu", font=(FONT, 11), text_color=PALETTE["muted"], anchor="w"
            )
            sub.pack(anchor="w", fill="x", padx=16, pady=(2, 14))
            self._kpis.append((val, sub))

        # Lower Left: Last open + Recent 5 events
        left_col = ctk.CTkFrame(page, fg_color="transparent")
        left_col.grid(row=2, column=0, sticky="nsew", padx=(0, 8))
        left_col.grid_columnconfigure(0, weight=1)
        left_col.grid_rowconfigure(1, weight=1)

        last_card = ctk.CTkFrame(
            left_col, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        last_card.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        ctk.CTkLabel(
            last_card, text="Lệnh mở gần nhất", font=(FONT, 14, "bold"), text_color=PALETTE["ink"]
        ).pack(anchor="w", padx=18, pady=(14, 4))
        self._last_who = ctk.CTkLabel(
            last_card, text="Chưa ghi nhận", font=(FONT, 19, "bold"), text_color=PALETTE["ink"]
        )
        self._last_who.pack(anchor="w", padx=18)
        self._last_how = ctk.CTkLabel(
            last_card, text="Theo nhật ký SQLite", font=(FONT, 12), text_color=PALETTE["muted"]
        )
        self._last_how.pack(anchor="w", padx=18, pady=(2, 14))

        recent_card = ctk.CTkFrame(
            left_col, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        recent_card.grid(row=1, column=0, sticky="nsew")
        recent_card.grid_columnconfigure(0, weight=1)
        recent_card.grid_rowconfigure(1, weight=1)

        rec_hdr = ctk.CTkFrame(recent_card, fg_color="transparent")
        rec_hdr.grid(row=0, column=0, sticky="ew", padx=18, pady=(14, 6))
        ctk.CTkLabel(
            rec_hdr, text="Hoạt động gần đây", font=(FONT, 15, "bold"), text_color=PALETTE["ink"]
        ).pack(side="left")
        ctk.CTkButton(
            rec_hdr,
            text="Xem tất cả",
            width=84,
            height=28,
            corner_radius=8,
            font=(FONT, 11, "bold"),
            fg_color=PALETTE["accent_tint"],
            hover_color=PALETTE["soft"],
            text_color=PALETTE["accent"],
            command=lambda: self._select_tab("history"),
        ).pack(side="right")

        self._recent_box = ctk.CTkScrollableFrame(recent_card, fg_color="transparent")
        self._recent_box.grid(row=1, column=0, sticky="nsew", padx=10, pady=(0, 10))
        self._recent_box.grid_columnconfigure(0, weight=1)

        # Lower Right: Pipeline + Quick summary
        right_card = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        right_card.grid(row=2, column=1, sticky="nsew", padx=(8, 0))
        right_card.grid_columnconfigure(0, weight=1)

        pipe_hdr = ctk.CTkFrame(right_card, fg_color="transparent")
        pipe_hdr.pack(fill="x", padx=18, pady=(14, 8))
        ctk.CTkLabel(
            pipe_hdr, text="Luồng dữ liệu hệ thống", font=(FONT, 15, "bold"), text_color=PALETTE["ink"]
        ).pack(side="left")
        ctk.CTkButton(
            pipe_hdr,
            text="Chi tiết",
            width=66,
            height=28,
            corner_radius=8,
            font=(FONT, 11, "bold"),
            fg_color=PALETTE["accent_tint"],
            hover_color=PALETTE["soft"],
            text_color=PALETTE["accent"],
            command=lambda: self._select_tab("devices"),
        ).pack(side="right")

        self._home_pipe_rows: list[tuple[ctk.CTkLabel, ctk.CTkLabel]] = []
        stages = [
            ("STM32F103", "FreeRTOS · AS608"),
            ("ESP32-C3", "Gateway · WiFi/NTP"),
            ("MQTT TLS", "Broker bảo mật"),
            ("Edge SQLite", "Cơ sở dữ liệu cục bộ"),
        ]
        for title, sub in stages:
            row = ctk.CTkFrame(
                right_card, corner_radius=12, fg_color=PALETTE["soft"], border_width=1, border_color=PALETTE["line"]
            )
            row.pack(fill="x", padx=16, pady=5)
            info = ctk.CTkFrame(row, fg_color="transparent")
            info.pack(side="left", padx=12, pady=10)
            ctk.CTkLabel(info, text=title, font=(FONT, 13, "bold"), text_color=PALETTE["ink"]).pack(anchor="w")
            ctk.CTkLabel(info, text=sub, font=(FONT, 11), text_color=PALETTE["muted"]).pack(anchor="w")
            pill = ctk.CTkLabel(
                row, text="Đang chờ", font=(FONT, 11, "bold"), corner_radius=10, padx=10, pady=4
            )
            pill.pack(side="right", padx=12)
            self._home_pipe_rows.append((pill, info))

        return page

    # ------------------------------------------------------------------ Page: History
    def _build_history_page(self, parent: ctk.CTkFrame) -> ctk.CTkFrame:
        """
        @brief  Tạo trang nhật ký: ô tìm kiếm, bộ lọc và nút xuất CSV.
        @param  parent: khung chứa trang.
        @retval Khung của trang.
        """
        page = ctk.CTkFrame(
            parent, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        page.grid_columnconfigure(0, weight=1)
        page.grid_rowconfigure(1, weight=1)

        bar = ctk.CTkFrame(page, fg_color="transparent")
        bar.grid(row=0, column=0, sticky="ew", padx=18, pady=(16, 10))
        bar.grid_columnconfigure(0, weight=1)

        self._search_var = ctk.StringVar()
        self._search_var.trace_add("write", lambda *_: self._render_history())
        self._search_entry = ctk.CTkEntry(
            bar,
            textvariable=self._search_var,
            placeholder_text="Tìm theo tên (có dấu hoặc không dấu) hoặc ID…",
            height=36,
            corner_radius=10,
            font=(FONT, 13),
        )
        self._search_entry.grid(row=0, column=0, sticky="ew", padx=(0, 8))

        self._filter_var = ctk.StringVar(value=FILTER_OPTIONS[0])
        ctk.CTkOptionMenu(
            bar,
            variable=self._filter_var,
            values=FILTER_OPTIONS,
            width=145,
            height=36,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            command=lambda _: self._render_history(),
        ).grid(row=0, column=1, padx=(0, 8))

        ctk.CTkButton(
            bar,
            text="Xóa lọc",
            width=76,
            height=36,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["soft"],
            hover_color=PALETTE["accent_tint"],
            text_color=PALETTE["ink"],
            command=self._clear_filters,
        ).grid(row=0, column=2, padx=(0, 8))

        ctk.CTkButton(
            bar,
            text="Xuất CSV",
            width=94,
            height=36,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["accent"],
            text_color="#ffffff",
            command=self._export_csv,
        ).grid(row=0, column=3)

        self._history_box = ctk.CTkScrollableFrame(page, fg_color="transparent")
        self._history_box.grid(row=1, column=0, sticky="nsew", padx=12, pady=(0, 10))
        self._history_box.grid_columnconfigure(0, weight=1)

        self._history_count = ctk.CTkLabel(
            page, text="0 sự kiện", font=(FONT, 12), text_color=PALETTE["muted"]
        )
        self._history_count.grid(row=2, column=0, sticky="w", padx=18, pady=(0, 12))
        return page

    # ------------------------------------------------------------------ Page: Users & Remote
    def _build_users_page(self, parent: ctk.CTkFrame) -> ctk.CTkFrame:
        """
        @brief  Tạo trang người dùng: nhập tên, danh sách và lệnh xóa theo ID.
        @param  parent: khung chứa trang.
        @retval Khung của trang.
        """
        page = ctk.CTkFrame(parent, fg_color="transparent")
        page.grid_columnconfigure(0, weight=1)
        page.grid_rowconfigure(1, weight=1)

        # Form Card
        form = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        form.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        form.grid_columnconfigure(1, weight=1)

        ctk.CTkLabel(
            form,
            text="Nhập tên tiếng Việt có dấu (hiển thị trên app) · App tự chuyển không dấu tối đa 21 ký tự gửi xuống OLED STM32",
            font=(FONT, 12),
            text_color=PALETTE["muted"],
        ).grid(row=0, column=0, columnspan=4, sticky="w", padx=18, pady=(14, 10))

        ctk.CTkLabel(form, text="ID (0–31)", font=(FONT, 12, "bold"), text_color=PALETTE["ink"]).grid(
            row=1, column=0, sticky="w", padx=(18, 8)
        )
        self._uid_entry = ctk.CTkEntry(form, width=80, height=36, corner_radius=10, placeholder_text="0")
        self._uid_entry.grid(row=1, column=0, sticky="w", padx=(84, 12))

        self._uname_entry = ctk.CTkEntry(
            form,
            height=36,
            corner_radius=10,
            font=(FONT, 13),
            placeholder_text="Họ và tên có dấu, VD: Trần Nguyễn Nhật Tân",
        )
        self._uname_entry.grid(row=1, column=1, sticky="ew", padx=(0, 10))
        self._uname_entry.bind("<KeyRelease>", lambda _e: self._update_oled_preview())

        ctk.CTkButton(
            form,
            text="Lưu & đồng bộ OLED",
            height=36,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["accent"],
            text_color="#ffffff",
            command=self._save_user,
        ).grid(row=1, column=2, padx=(0, 8))

        ctk.CTkButton(
            form,
            text="Hủy",
            width=64,
            height=36,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["soft"],
            hover_color=PALETTE["accent_tint"],
            text_color=PALETTE["ink"],
            command=self._reset_user_form,
        ).grid(row=1, column=3, padx=(0, 18))

        foot = ctk.CTkFrame(form, fg_color="transparent")
        foot.grid(row=2, column=0, columnspan=4, sticky="ew", padx=18, pady=(10, 14))
        self._oled_preview = ctk.CTkLabel(
            foot,
            text="OLED: Chưa nhập tên (0/21)",
            font=(MONO, 12, "bold"),
            corner_radius=8,
            padx=10,
            pady=4,
            fg_color=PALETTE["soft"],
            text_color=PALETTE["accent"],
        )
        self._oled_preview.pack(side="left")
        self._user_msg = ctk.CTkLabel(foot, text="", font=(FONT, 12, "bold"), text_color=PALETTE["good"])
        self._user_msg.pack(side="right")

        # Users List
        list_card = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        list_card.grid(row=1, column=0, sticky="nsew")
        list_card.grid_columnconfigure(0, weight=1)
        list_card.grid_rowconfigure(1, weight=1)

        lhdr = ctk.CTkFrame(list_card, fg_color="transparent")
        lhdr.grid(row=0, column=0, sticky="ew", padx=18, pady=(14, 6))
        ctk.CTkLabel(
            lhdr, text="Danh sách người dùng đã lưu", font=(FONT, 15, "bold"), text_color=PALETTE["ink"]
        ).pack(side="left")
        self._user_count = ctk.CTkLabel(
            lhdr, text="0 người dùng", font=(FONT, 12, "bold"), text_color=PALETTE["muted"]
        )
        self._user_count.pack(side="right")

        self._users_box = ctk.CTkScrollableFrame(list_card, fg_color="transparent")
        self._users_box.grid(row=1, column=0, sticky="nsew", padx=12, pady=(0, 8))
        self._users_box.grid_columnconfigure(0, weight=1)

        # Remote by ID bar
        rem = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        rem.grid(row=2, column=0, sticky="ew", pady=(12, 0))
        ctk.CTkLabel(
            rem, text="Điều khiển thiết bị theo ID:", font=(FONT, 13, "bold"), text_color=PALETTE["ink"]
        ).pack(side="left", padx=(18, 10), pady=12)
        self._cmd_uid_entry = ctk.CTkEntry(rem, width=80, height=34, corner_radius=10, placeholder_text="ID")
        self._cmd_uid_entry.pack(side="left", padx=(0, 10))
        ctk.CTkButton(
            rem,
            text="Xóa vân tay",
            height=34,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["warn_bg"],
            hover_color=PALETTE["soft"],
            text_color=PALETTE["warn"],
            command=lambda: self._remote_by_id("xoavt"),
        ).pack(side="left", padx=(0, 8))
        ctk.CTkButton(
            rem,
            text="Xóa người trên khóa",
            height=34,
            corner_radius=10,
            font=(FONT, 12, "bold"),
            fg_color=PALETTE["bad_bg"],
            hover_color=PALETTE["soft"],
            text_color=PALETTE["bad"],
            command=lambda: self._remote_by_id("xoa"),
        ).pack(side="left")
        return page

    # ------------------------------------------------------------------ Page: Devices & Logs
    def _build_devices_page(self, parent: ctk.CTkFrame) -> ctk.CTkFrame:
        """
        @brief  Tạo trang thiết bị: trạng thái từng phần và log hệ thống.
        @param  parent: khung chứa trang.
        @retval Khung của trang.
        """
        page = ctk.CTkFrame(parent, fg_color="transparent")
        page.grid_columnconfigure(0, weight=1)
        page.grid_rowconfigure(1, weight=1)

        grid_card = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        grid_card.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        for c in range(4):
            grid_card.grid_columnconfigure(c, weight=1, uniform="dev")

        ctk.CTkLabel(
            grid_card,
            text="Trạng thái kết nối & phần cứng (STM32F103 · ESP32-C3)",
            font=(FONT, 15, "bold"),
            text_color=PALETTE["ink"],
        ).grid(row=0, column=0, columnspan=4, sticky="w", padx=18, pady=(14, 8))

        self._dev_cards: list[tuple[ctk.CTkLabel, ctk.CTkLabel]] = []
        dev_names = [
            "MQTT TLS",
            "ESP32-C3",
            "STM32F103",
            "AS608 Vân tay",
        ]
        for idx, dname in enumerate(dev_names):
            box = ctk.CTkFrame(
                grid_card, corner_radius=12, fg_color=PALETTE["soft"], border_width=1, border_color=PALETTE["line"]
            )
            box.grid(row=1, column=idx, sticky="nsew", padx=(14 if idx == 0 else 6, 14 if idx == 3 else 6), pady=(4, 14))
            ctk.CTkLabel(box, text=dname, font=(FONT, 13, "bold"), text_color=PALETTE["ink"]).pack(
                anchor="w", padx=12, pady=(10, 2)
            )
            st = ctk.CTkLabel(box, text="Chưa rõ", font=(FONT, 12, "bold"), text_color=PALETTE["muted"])
            st.pack(anchor="w", padx=12)
            desc = ctk.CTkLabel(
                box, text="", font=(FONT, 11), text_color=PALETTE["muted"], anchor="w", justify="left"
            )
            desc.pack(anchor="w", fill="x", padx=12, pady=(2, 10))
            self._dev_cards.append((st, desc))

        log_card = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        log_card.grid(row=1, column=0, sticky="nsew")
        log_card.grid_columnconfigure(0, weight=1)
        log_card.grid_rowconfigure(1, weight=1)

        ctk.CTkLabel(
            log_card, text="Nhật ký hệ thống trực tiếp", font=(FONT, 14, "bold"), text_color=PALETTE["ink"]
        ).grid(row=0, column=0, sticky="w", padx=18, pady=(12, 6))
        self._log_text = ctk.CTkTextbox(
            log_card, font=(MONO, 12), corner_radius=10, fg_color=PALETTE["soft"], text_color=PALETTE["ink"]
        )
        self._log_text.grid(row=1, column=0, sticky="nsew", padx=14, pady=(0, 14))
        self._log_text.configure(state="disabled")
        return page

    def _build_ota_page(self, parent: ctk.CTkFrame) -> ctk.CTkFrame:
        """
        @brief  Tạo trang nạp firmware: địa chỉ ESP32, chọn file và tiến độ.
        @param  parent: khung chứa trang.
        @retval Khung của trang.
        """
        page = ctk.CTkFrame(parent, fg_color="transparent")
        page.grid_columnconfigure(0, weight=1)
        page.grid_rowconfigure(1, weight=1)

        ota_cfg = getattr(self.service, "ota_cfg", {}) or {}
        base_dir = Path(ota_cfg.get("base_dir") or Path(__file__).resolve().parent)
        # Điền sẵn file .bin, khóa ký và version nếu tìm thấy trong project
        detected = ota_client.detect_stm32_defaults(base_dir)

        conn_card = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        conn_card.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        conn_card.grid_columnconfigure((0, 1, 2), weight=1)

        ctk.CTkLabel(
            conn_card,
            text="Kết nối ESP32-C3 (OTA Bootloader)",
            font=(FONT, 14, "bold"),
            text_color=PALETTE["ink"],
        ).grid(row=0, column=0, columnspan=4, sticky="w", padx=18, pady=(14, 8))

        self._ota_host_var = ctk.StringVar(value=ota_cfg.get("host", ""))
        self._ota_user_var = ctk.StringVar(value=ota_cfg.get("user") or "admin")
        self._ota_pass_var = ctk.StringVar(value=ota_cfg.get("password", ""))

        ctk.CTkLabel(conn_card, text="IP / URL ESP32", font=(FONT, 11), text_color=PALETTE["muted"]).grid(
            row=1, column=0, sticky="w", padx=(18, 6)
        )
        ctk.CTkLabel(conn_card, text="Tài khoản", font=(FONT, 11), text_color=PALETTE["muted"]).grid(
            row=1, column=1, sticky="w", padx=6
        )
        ctk.CTkLabel(conn_card, text="Mật khẩu OTA", font=(FONT, 11), text_color=PALETTE["muted"]).grid(
            row=1, column=2, sticky="w", padx=6
        )

        ctk.CTkEntry(
            conn_card,
            textvariable=self._ota_host_var,
            placeholder_text="VD: 192.168.1.50",
            font=(FONT, 13),
        ).grid(row=2, column=0, sticky="ew", padx=(18, 6), pady=(2, 8))
        ctk.CTkEntry(
            conn_card,
            textvariable=self._ota_user_var,
            placeholder_text="admin",
            font=(FONT, 13),
        ).grid(row=2, column=1, sticky="ew", padx=6, pady=(2, 8))
        ctk.CTkEntry(
            conn_card,
            textvariable=self._ota_pass_var,
            placeholder_text="Mật khẩu trong config.h",
            show="*",
            font=(FONT, 13),
        ).grid(row=2, column=2, sticky="ew", padx=6, pady=(2, 8))

        self._ota_check_btn = ctk.CTkButton(
            conn_card,
            text="Kiểm tra ESP32",
            width=140,
            font=(FONT, 13, "bold"),
            fg_color=PALETTE["soft"],
            hover_color=PALETTE["line"],
            text_color=PALETTE["ink"],
            command=self._check_ota_status,
        )
        self._ota_check_btn.grid(row=2, column=3, sticky="e", padx=(6, 18), pady=(2, 8))

        self._ota_conn_label = ctk.CTkLabel(
            conn_card,
            text="Nhập IP ESP32 và bấm 'Kiểm tra ESP32' để xem phiên bản STM32 hiện tại.",
            font=(FONT, 12),
            text_color=PALETTE["muted"],
            anchor="w",
        )
        self._ota_conn_label.grid(row=3, column=0, columnspan=4, sticky="ew", padx=18, pady=(0, 14))

        fw_card = ctk.CTkFrame(
            page, corner_radius=16, fg_color=PALETTE["card"], border_width=1, border_color=PALETTE["line"]
        )
        fw_card.grid(row=1, column=0, sticky="nsew")
        fw_card.grid_columnconfigure(0, weight=1)

        top_row = ctk.CTkFrame(fw_card, fg_color="transparent")
        top_row.grid(row=0, column=0, sticky="ew", padx=18, pady=(14, 10))
        top_row.grid_columnconfigure(0, weight=1)
        ctk.CTkLabel(
            top_row,
            text="Firmware STM32",
            font=(FONT, 14, "bold"),
            text_color=PALETTE["ink"],
        ).grid(row=0, column=0, sticky="w")

        self._ota_mode_var = ctk.StringVar(value="Ký từ .bin")
        self._ota_mode_seg = ctk.CTkSegmentedButton(
            top_row,
            values=["Ký từ .bin", "Chọn file .sfw"],
            variable=self._ota_mode_var,
            font=(FONT, 12, "bold"),
            command=self._sync_ota_mode,
        )
        self._ota_mode_seg.grid(row=0, column=1, sticky="e")

        # Ưu tiên giá trị trong config.ini, không có thì dùng giá trị tự tìm
        default_bin = self._resolve_ota_path(base_dir, ota_cfg.get("bin_file", "")) or detected["bin_file"]
        default_key = self._resolve_ota_path(base_dir, ota_cfg.get("key_file", "")) or detected["key_file"]
        default_ver = str(detected["version"]) if detected["version"] is not None else "1"

        self._ota_bin_var = ctk.StringVar(value=default_bin)
        self._ota_key_var = ctk.StringVar(value=default_key)
        self._ota_ver_var = ctk.StringVar(value=default_ver)
        self._ota_sfw_var = ctk.StringVar(value="")
        self._ota_rescue_var = ctk.BooleanVar(value=False)

        self._ota_bin_frame = ctk.CTkFrame(fw_card, fg_color=PALETTE["soft"], corner_radius=12)
        self._ota_bin_frame.grid(row=1, column=0, sticky="ew", padx=18, pady=(0, 12))
        self._ota_bin_frame.grid_columnconfigure(1, weight=1)

        ctk.CTkLabel(self._ota_bin_frame, text="File .bin", font=(FONT, 12, "bold"), text_color=PALETTE["ink"]).grid(
            row=0, column=0, sticky="w", padx=(14, 10), pady=(12, 6)
        )
        ctk.CTkEntry(self._ota_bin_frame, textvariable=self._ota_bin_var, font=(MONO, 12)).grid(
            row=0, column=1, sticky="ew", padx=6, pady=(12, 6)
        )
        ctk.CTkButton(
            self._ota_bin_frame,
            text="Chọn .bin...",
            width=110,
            font=(FONT, 12),
            command=lambda: self._browse_ota_file(self._ota_bin_var, "Chọn firmware STM32 (.bin)", [("BIN files", "*.bin"), ("All files", "*.*")]),
        ).grid(row=0, column=2, padx=(6, 14), pady=(12, 6))

        ctk.CTkLabel(self._ota_bin_frame, text="Khóa ký (.key)", font=(FONT, 12, "bold"), text_color=PALETTE["ink"]).grid(
            row=1, column=0, sticky="w", padx=(14, 10), pady=6
        )
        ctk.CTkEntry(self._ota_bin_frame, textvariable=self._ota_key_var, font=(MONO, 12)).grid(
            row=1, column=1, sticky="ew", padx=6, pady=6
        )
        ctk.CTkButton(
            self._ota_bin_frame,
            text="Chọn key...",
            width=110,
            font=(FONT, 12),
            command=lambda: self._browse_ota_file(self._ota_key_var, "Chọn khóa ký fw.key (ECDSA 64 hex)", [("Key files", "*.key"), ("All files", "*.*")]),
        ).grid(row=1, column=2, padx=(6, 14), pady=6)

        ctk.CTkLabel(self._ota_bin_frame, text="Phiên bản", font=(FONT, 12, "bold"), text_color=PALETTE["ink"]).grid(
            row=2, column=0, sticky="w", padx=(14, 10), pady=(6, 12)
        )
        ver_row = ctk.CTkFrame(self._ota_bin_frame, fg_color="transparent")
        ver_row.grid(row=2, column=1, sticky="ew", padx=6, pady=(6, 12))
        ver_row.grid_columnconfigure(1, weight=1)
        ctk.CTkEntry(ver_row, textvariable=self._ota_ver_var, width=140, font=(MONO, 12)).grid(
            row=0, column=0, sticky="w"
        )
        ctk.CTkLabel(
            ver_row,
            text="Số nguyên (vd: 7), mặc định đọc COMM_FIRMWARE_VERSION trong comm_config.h",
            font=(FONT, 11),
            text_color=PALETTE["muted"],
        ).grid(row=0, column=1, sticky="w", padx=(10, 0))

        self._ota_export_btn = ctk.CTkButton(
            self._ota_bin_frame,
            text="Xuất .sfw...",
            width=110,
            font=(FONT, 12),
            fg_color=PALETTE["card"],
            hover_color=PALETTE["line"],
            text_color=PALETTE["ink"],
            command=self._export_ota_sfw,
        )
        self._ota_export_btn.grid(row=2, column=2, padx=(6, 14), pady=(6, 12))

        self._ota_sfw_frame = ctk.CTkFrame(fw_card, fg_color=PALETTE["soft"], corner_radius=12)
        self._ota_sfw_frame.grid_columnconfigure(1, weight=1)
        ctk.CTkLabel(self._ota_sfw_frame, text="File .sfw", font=(FONT, 12, "bold"), text_color=PALETTE["ink"]).grid(
            row=0, column=0, sticky="w", padx=(14, 10), pady=14
        )
        ctk.CTkEntry(self._ota_sfw_frame, textvariable=self._ota_sfw_var, font=(MONO, 12)).grid(
            row=0, column=1, sticky="ew", padx=6, pady=14
        )
        ctk.CTkButton(
            self._ota_sfw_frame,
            text="Chọn .sfw...",
            width=110,
            font=(FONT, 12),
            command=lambda: self._browse_ota_file(self._ota_sfw_var, "Chọn gói firmware đã ký (.sfw)", [("SFW files", "*.sfw"), ("All files", "*.*")]),
        ).grid(row=0, column=2, padx=(6, 14), pady=14)

        action_row = ctk.CTkFrame(fw_card, fg_color="transparent")
        action_row.grid(row=2, column=0, sticky="ew", padx=18, pady=(0, 12))
        action_row.grid_columnconfigure(0, weight=1)
        ctk.CTkCheckBox(
            action_row,
            text="Chế độ cứu hộ (nạp cả khi STM32 không phản hồi, ?rescue=1)",
            variable=self._ota_rescue_var,
            font=(FONT, 12),
            text_color=PALETTE["ink"],
        ).grid(row=0, column=0, sticky="w")

        self._ota_flash_btn = ctk.CTkButton(
            action_row,
            text="Nạp OTA qua Wi-Fi",
            height=38,
            width=170,
            font=(FONT, 13, "bold"),
            fg_color=PALETTE["accent"],
            command=self._start_ota_flash,
        )
        self._ota_flash_btn.grid(row=0, column=1, sticky="e")

        self._ota_progress = ctk.CTkProgressBar(fw_card, height=12, progress_color=PALETTE["accent"])
        self._ota_progress.set(0.0)
        self._ota_progress.grid(row=3, column=0, sticky="ew", padx=18, pady=(0, 8))

        self._ota_status_label = ctk.CTkLabel(
            fw_card,
            text="Chưa thực hiện nạp OTA.",
            font=(FONT, 12),
            text_color=PALETTE["muted"],
            anchor="w",
        )
        self._ota_status_label.grid(row=4, column=0, sticky="ew", padx=18, pady=(0, 14))
        self._sync_ota_mode(self._ota_mode_var.get())
        return page

    # ------------------------------------------------------------------ Actions
    def _select_tab(self, key: str) -> None:
        """
        @brief  Chuyển sang trang khác và đổi màu nút menu.
        @param  key: tên trang: home, history, users, devices hoặc ota.
        @retval None
        """
        self._current_tab = key
        for k, frame in self._pages.items():
            if k == key:
                frame.grid(row=2, column=0, sticky="nsew")
            else:
                frame.grid_forget()
        for k, btn in self._nav_btns.items():
            active = k == key
            btn.configure(
                fg_color=PALETTE["accent_tint"] if active else "transparent",
                hover_color=PALETTE["accent_tint"] if active else PALETTE["soft"],
                text_color=PALETTE["accent"] if active else PALETTE["ink"],
            )
        self._render_header_title()
        if key == "history":
            self._render_history()

    def _toggle_theme(self) -> None:
        """
        @brief  Đổi giữa giao diện sáng và tối.
        @param  None
        @retval None
        """
        self._dark = not self._dark
        ctk.set_appearance_mode("Dark" if self._dark else "Light")
        self._theme_btn.configure(text="Chế độ sáng" if self._dark else "Chế độ tối")

    def _clear_filters(self) -> None:
        """
        @brief  Xóa ô tìm kiếm và bộ lọc của nhật ký.
        @param  None
        @retval None
        """
        self._search_var.set("")
        self._filter_var.set(FILTER_OPTIONS[0])
        self._render_history()

    def _update_oled_preview(self) -> None:
        """
        @brief  Hiện trước tên không dấu sẽ thấy trên OLED.
        @param  None
        @retval None
        """
        oled = names.to_oled_name(self._uname_entry.get())
        self._oled_preview.configure(
            text=f"OLED: {oled or 'Chưa nhập tên'} ({len(oled)}/{names.NAME_MAX})"
        )

    def _reset_user_form(self) -> None:
        """
        @brief  Xóa trắng ô nhập ID và tên.
        @param  None
        @retval None
        """
        self._uid_entry.delete(0, "end")
        self._uname_entry.delete(0, "end")
        self._user_msg.configure(text="")
        self._update_oled_preview()

    def _save_user(self) -> None:
        """
        @brief  Lưu tên vừa nhập, sai thì báo lỗi ngay dưới ô nhập.
        @param  None
        @retval None
        """
        raw_id = self._uid_entry.get().strip()
        if not raw_id.isdigit():
            self._user_msg.configure(text="ID phải là số nguyên 0–31.", text_color=PALETTE["bad"])
            return
        try:
            saved = self.service.save_user(int(raw_id), self._uname_entry.get())
        except ValueError as exc:
            self._user_msg.configure(text=str(exc), text_color=PALETTE["bad"])
            return
        self._user_msg.configure(
            text=f"Đã lưu ID {saved['id']}: {saved['name']} · OLED: {saved['oled']}",
            text_color=PALETTE["good"],
        )
        self._uid_entry.delete(0, "end")
        self._uname_entry.delete(0, "end")
        self._update_oled_preview()
        self._refresh_once()

    def _delete_user_name(self, uid: int) -> None:
        """
        @brief  Hỏi lại rồi xóa tên trong SQLite.
        @param  uid: ID người dùng.
        @retval None
        """
        if not messagebox.askyesno("Xóa tên", f"Xóa tên hiển thị của ID {uid} khỏi cơ sở dữ liệu?"):
            return
        self.service.delete_user(uid)
        self._user_msg.configure(text=f"Đã xóa tên ID {uid} và đồng bộ OLED.", text_color=PALETTE["good"])
        self._refresh_once()

    def _run_command(self, cmd_text: str, confirm_msg: str | None = None) -> None:
        """
        @brief  Gửi 1 lệnh từ xa.
        @param  cmd_text: dòng lệnh, ví dụ "mo"
        @param  confirm_msg: câu hỏi xác nhận, None để gửi ngay.
        @retval None
        """
        if confirm_msg and not messagebox.askyesno("Xác nhận lệnh từ xa", confirm_msg):
            return
        try:
            ok_msg = self.service.send_command(cmd_text)
        except Exception as exc:
            self._cmd_toast.configure(text=f"Lỗi: {exc}", text_color=PALETTE["bad"])
            messagebox.showerror("Không gửi được lệnh", str(exc))
            return
        self._cmd_toast.configure(text=ok_msg, text_color=PALETTE["good"])
        self._refresh_once()

    def _remote_by_id(self, verb: str) -> None:
        """
        @brief  Gửi lệnh xóa cho ID đang nhập.
        @param  verb: "xoavt": xóa vân tay, "xoa": xóa cả vân tay và PIN.
        @retval None
        """
        raw_id = self._cmd_uid_entry.get().strip()
        if not raw_id.isdigit():
            messagebox.showwarning("Thiếu ID", "Hãy nhập ID số nguyên (0–31).")
            return
        uid = int(raw_id)
        label = "XÓA VÂN TAY" if verb == "xoavt" else "XÓA NGƯỜI (VÂN TAY + PIN)"
        self._run_command(f"{verb} {uid}", f"Gửi lệnh {label} cho ID {uid} xuống STM32?")

    def _export_csv(self) -> None:
        """
        @brief  Xuất các sự kiện đang lọc ra file CSV.
        @param  None
        @retval None
        """
        events = self._filtered_events()
        if not events:
            messagebox.showinfo("Xuất CSV", "Không có sự kiện phù hợp để xuất.")
            return
        default_name = f"LockScope-{datetime.now().strftime('%Y%m%d-%H%M%S')}.csv"
        out = filedialog.asksaveasfilename(
            defaultextension=".csv",
            filetypes=[("CSV UTF-8", "*.csv")],
            initialfile=default_name,
        )
        if not out:
            return
        edge.export_events_csv(events, Path(out))
        self._cmd_toast.configure(text=f"Đã xuất {len(events)} dòng CSV", text_color=PALETTE["good"])

    # ------------------------------------------------------------------ Rendering
    def _render_header_title(self) -> None:
        """
        @brief  Hiện tên của trang đang mở.
        @param  None
        @retval None
        """
        titles = {
            "home": "Tổng quan",
            "history": "Nhật ký truy cập",
            "users": "Quản lý người dùng",
            "devices": "Thiết bị & Hệ thống",
            "ota": "Nạp OTA STM32",
        }
        self._page_title.configure(text=titles[self._current_tab])

    def _filtered_events(self) -> list[dict]:
        """
        @brief  Lọc sự kiện theo ô tìm kiếm và loại sự kiện.
        @param  None
        @retval Các sự kiện phù hợp.
        """
        events = self._snapshot.get("events") or []
        # Tìm được cả khi gõ có dấu và không dấu
        q = names.to_oled_name(self._search_var.get()).lower()
        q_raw = self._search_var.get().strip().lower()
        flt = self._filter_var.get()
        out = []
        for ev in events:
            who = edge.event_who_vi(ev)
            uid_txt = "" if ev.get("user") is None else f"id {ev['user']}"
            hay_raw = f"{who} {uid_txt}".lower()
            hay_ascii = names.to_oled_name(who).lower() + " " + uid_txt
            if q_raw and q_raw not in hay_raw and (not q or q not in hay_ascii):
                continue
            if flt == "Lệnh mở" and not edge.is_open_event(ev):
                continue
            if flt == "Thất bại" and ev.get("result") != 0:
                continue
            if flt == "Cảnh báo" and ev.get("result") != 2:
                continue
            if flt == "Hệ thống" and ev.get("method") != 3:
                continue
            out.append(ev)
        return out

    def _populate_event_rows(self, box: ctk.CTkScrollableFrame, rows: list[dict], full: bool) -> None:
        """
        @brief  Vẽ lại danh sách sự kiện.
        @param  box: khung chứa danh sách
        @param  rows: các sự kiện cần hiện
        @param  full: True: hiện cả ID và ngày.
        @retval None
        """
        for child in box.winfo_children():
            child.destroy()
        if not rows:
            ctk.CTkLabel(
                box, text="Chưa có sự kiện phù hợp.", font=(FONT, 13), text_color=PALETTE["muted"]
            ).grid(row=0, column=0, pady=24)
            return
        for idx, ev in enumerate(rows):
            row = ctk.CTkFrame(box, corner_radius=12, fg_color=PALETTE["soft"])
            row.grid(row=idx, column=0, sticky="ew", pady=4)
            row.grid_columnconfigure(0, weight=1)

            who = edge.event_who_vi(ev)
            desc = edge.event_desc_vi(ev)
            if full and ev.get("name") and ev.get("user") is not None:
                desc = f"{desc} · ID {ev['user']}"
            left = ctk.CTkFrame(row, fg_color="transparent")
            left.grid(row=0, column=0, sticky="w", padx=12, pady=8)
            ctk.CTkLabel(left, text=who, font=(FONT, 13, "bold"), text_color=PALETTE["ink"]).pack(anchor="w")
            ctk.CTkLabel(left, text=desc, font=(FONT, 11), text_color=PALETTE["muted"]).pack(anchor="w")

            res = ev.get("result", 0)
            tone = "good" if res == 1 else ("warn" if res == 2 else "bad")
            fg, bg = _tone_colors(tone)
            res_txt = edge.RESULTS_VI[res] if 0 <= res < len(edge.RESULTS_VI) else "Chưa rõ"
            ctk.CTkLabel(
                row, text=res_txt, font=(FONT, 11, "bold"), corner_radius=8, padx=9, pady=3, fg_color=bg, text_color=fg
            ).grid(row=0, column=1, padx=8)

            sec, src = edge.event_time_info(ev)
            t_txt = edge.format_vn_time(sec, with_date=full) + (f"\n{src}" if src else "")
            ctk.CTkLabel(
                row, text=t_txt, font=(FONT, 11), text_color=PALETTE["muted"], justify="right"
            ).grid(row=0, column=2, padx=(4, 12))

    def _render_history(self) -> None:
        """
        @brief  Vẽ lại trang nhật ký nếu dữ liệu hoặc bộ lọc thay đổi.
        @param  None
        @retval None
        """
        rows = self._filtered_events()
        sig = json.dumps([rows, self._search_var.get(), self._filter_var.get()], ensure_ascii=False, sort_keys=True)
        if sig == self._history_sig:
            return
        self._history_sig = sig
        self._populate_event_rows(self._history_box, rows, full=True)
        self._history_count.configure(text=f"{len(rows)} sự kiện (tối đa 100 bản ghi gần nhất)")

    def _render_users(self, v: dict) -> None:
        """
        @brief  Vẽ lại danh sách người dùng nếu có thay đổi.
        @param  v: dữ liệu từ snapshot().
        @retval None
        """
        users = v.get("users") or []
        self._user_count.configure(text=f"{len(users)} người dùng")
        sig = json.dumps(users, ensure_ascii=False)
        if sig == self._users_sig:
            return
        self._users_sig = sig
        for child in self._users_box.winfo_children():
            child.destroy()
        if not users:
            ctk.CTkLabel(
                self._users_box,
                text="Chưa có người dùng nào. Nhập ID (0–31) và họ tên ở trên để lưu.",
                font=(FONT, 13),
                text_color=PALETTE["muted"],
            ).grid(row=0, column=0, pady=24)
            return
        for idx, u in enumerate(users):
            uid = u["id"]
            row = ctk.CTkFrame(
                self._users_box,
                corner_radius=12,
                fg_color=PALETTE["soft"],
                border_width=1,
                border_color=PALETTE["line"],
            )
            row.grid(row=idx, column=0, sticky="ew", pady=4)
            row.grid_columnconfigure(1, weight=1)

            ctk.CTkLabel(
                row,
                text=f"ID {uid:02d}",
                font=(MONO, 12, "bold"),
                corner_radius=8,
                padx=10,
                pady=6,
                fg_color=PALETTE["accent_tint"],
                text_color=PALETTE["accent"],
            ).grid(row=0, column=0, padx=(12, 10), pady=10)

            info = ctk.CTkFrame(row, fg_color="transparent")
            info.grid(row=0, column=1, sticky="w", pady=8)
            ctk.CTkLabel(info, text=u["name"], font=(FONT, 14, "bold"), text_color=PALETTE["ink"]).pack(anchor="w")
            ctk.CTkLabel(
                info, text=f"OLED: {u['oled']}", font=(MONO, 11), text_color=PALETTE["muted"]
            ).pack(anchor="w")

            btns = ctk.CTkFrame(row, fg_color="transparent")
            btns.grid(row=0, column=2, padx=12)

            def load_edit(u_obj=u):
                """
                @brief  Đưa thông tin của 1 người lên ô nhập để sửa.
                @param  u_obj: người được chọn.
                @retval None
                """
                self._uid_entry.delete(0, "end")
                self._uid_entry.insert(0, str(u_obj["id"]))
                self._uname_entry.delete(0, "end")
                self._uname_entry.insert(0, u_obj["name"])
                self._update_oled_preview()
                self._uname_entry.focus()

            ctk.CTkButton(
                btns, text="Sửa", width=56, height=30, corner_radius=8, font=(FONT, 12, "bold"),
                fg_color=PALETTE["card"], hover_color=PALETTE["accent_tint"], text_color=PALETTE["ink"],
                command=load_edit,
            ).pack(side="left", padx=3)
            ctk.CTkButton(
                btns, text="Xóa tên", width=68, height=30, corner_radius=8, font=(FONT, 12, "bold"),
                fg_color=PALETTE["card"], hover_color=PALETTE["bad_bg"], text_color=PALETTE["bad"],
                command=lambda id_=uid: self._delete_user_name(id_),
            ).pack(side="left", padx=3)
            ctk.CTkButton(
                btns, text="Xóa VT", width=68, height=30, corner_radius=8, font=(FONT, 12, "bold"),
                fg_color=PALETTE["warn_bg"], hover_color=PALETTE["card"], text_color=PALETTE["warn"],
                command=lambda id_=uid: self._run_command(f"xoavt {id_}", f"Xóa mẫu vân tay của ID {id_} trên AS608?"),
            ).pack(side="left", padx=3)
            ctk.CTkButton(
                btns, text="Xóa khóa", width=76, height=30, corner_radius=8, font=(FONT, 12, "bold"),
                fg_color=PALETTE["bad_bg"], hover_color=PALETTE["card"], text_color=PALETTE["bad"],
                command=lambda id_=uid: self._run_command(f"xoa {id_}", f"Xóa hoàn toàn ID {id_} (vân tay + PIN) trên STM32?"),
            ).pack(side="left", padx=3)

    def _refresh_once(self) -> None:
        """
        @brief  Lấy dữ liệu mới và cập nhật toàn bộ giao diện 1 lần.
        @param  None
        @retval None
        """
        v = self.service.snapshot()
        self._snapshot = v
        s = v.get("status")  # None nếu không có trạng thái mới
        age = v.get("age")
        stale = age is not None and age >= edge.STALE_SECONDS  # Trạng thái đã quá hạn
        events = v.get("events") or []

        self._render_header_title()
        self._stamp_lbl.configure(text=f"Cập nhật lúc {datetime.now().strftime('%H:%M:%S')} · SQLite cục bộ")
        if v.get("last_cmd_result"):
            self._cmd_toast.configure(text=f"Phản hồi: {v['last_cmd_result']}", text_color=PALETTE["blue"])

        # Sidebar badge
        if s:
            badge_txt, badge_tone = "Trực tuyến", "good"
        elif not v.get("broker") or v.get("online") is False:
            badge_txt, badge_tone = "Ngoại tuyến", "bad"
        elif stale:
            badge_txt, badge_tone = "Quá hạn", "warn"
        else:
            badge_txt, badge_tone = "Đang chờ", ""
        bfg, bbg = _tone_colors(badge_tone)
        self._sb_badge.configure(text=badge_txt, text_color=bfg, fg_color=bbg)

        # Notice
        notes = []
        if v.get("dbError"):
            notes.append("Không đọc được events.db.")
        elif not s:
            if not v.get("broker"):
                notes.append("Edge chưa kết nối được MQTT broker (đang tự thử lại).")
            elif v.get("online") is False:
                notes.append("ESP32 ngoại tuyến. Nhật ký SQLite vẫn hoạt động bình thường.")
            elif stale:
                notes.append("Bản tin trạng thái đã quá 90 giây. Đang chờ gói mới.")
        if s and s.get("lock") == 1:
            notes.append("CẢNH BÁO: Khóa đang ở chế độ TẠM KHÓA.")
        if s and not s.get("sensor_ok"):
            notes.append("CẢNH BÁO: Cảm biến vân tay AS608 chưa sẵn sàng.")
        if notes:
            self._notice_lbl.configure(text="  ".join(notes))
            self._notice_lbl.grid(row=1, column=0, sticky="ew", pady=(0, 12))
        else:
            self._notice_lbl.grid_forget()

        # Hero
        hero_mode = "unknown" if not s else ("locked" if s["lock"] == 1 else ("ota" if s["lock"] == 2 else "normal"))
        self._hero.configure(fg_color=HERO_THEMES[hero_mode])
        lock_names = ["Bình thường", "Tạm khóa", "Cập nhật OTA"]
        self._hero_lock.configure(text=lock_names[s["lock"]] if s else "Chưa xác định")
        self._hero_detail.configure(
            text=(
                f"Còn {s['lock_seconds_left']} giây lúc gửi"
                if (s and s["lock"] == 1 and s.get("lock_seconds_left"))
                else (f"STM32 · Firmware v{s['firmware']}" if s else "Chưa có bản tin trạng thái mới")
            )
        )
        servo = (
            "Đã gửi lệnh mở servo"
            if s and s.get("door_open") is True
            else ("Không có lệnh mở" if s and s.get("door_open") is False else "Chưa rõ lệnh servo")
        )
        sensor_txt = "AS608 OK" if (s and s.get("sensor_ok")) else ("AS608 lỗi" if s else "Chờ cảm biến")
        self._hero_meta.configure(text=f"AES-128-GCM · {servo} · {sensor_txt}")

        # KPIs
        # Thống kê trên tối đa 100 sự kiện gần nhất
        opens = [ev for ev in events if edge.is_open_event(ev)]
        fp = sum(1 for ev in opens if ev.get("method") == 1 and ev.get("reason") == 0)
        pin = sum(1 for ev in opens if ev.get("method") == 2 and ev.get("reason") == 0)
        rem = sum(1 for ev in opens if ev.get("reason") == 15)
        open_parts = [p for p in (fp and f"{fp} vân tay", pin and f"{pin} PIN", rem and f"{rem} từ xa") if p]
        self._kpis[0][0].configure(text=str(len(opens)))
        self._kpis[0][1].configure(text=" · ".join(open_parts) if open_parts else "Chưa có lượt mở")

        fails = sum(1 for ev in events if ev.get("result") == 0)
        warns = sum(1 for ev in events if ev.get("result") == 2)
        bad_total = fails + warns
        bad_parts = [p for p in (warns and f"{warns} cảnh báo", fails and f"{fails} thất bại") if p]
        self._kpis[1][0].configure(
            text=str(bad_total),
            text_color=PALETTE["warn"] if warns else (PALETTE["bad"] if fails else PALETTE["ink"]),
        )
        self._kpis[1][1].configure(text=" · ".join(bad_parts) if bad_parts else "Không có lỗi/cảnh báo")

        self._kpis[2][0].configure(text=f"{s['fingerprints']} mẫu" if s else "—")
        self._kpis[2][1].configure(
            text=("AS608 phản hồi tốt" if s.get("sensor_ok") else "AS608 cần kiểm tra") if s else "Chờ trạng thái"
        )

        # Boot 0 là cảnh báo do Edge tự thêm nên bỏ qua
        last_boot = next((ev.get("boot") for ev in events if (ev.get("boot") or 0) > 0), None)
        self._kpis[3][0].configure(text=f"v{s['firmware']}" if s else (f"Boot #{last_boot}" if last_boot else "—"))
        self._kpis[3][1].configure(
            text=(f"Nhận {age}s trước" + (f" · Boot #{last_boot}" if last_boot else "")) if age is not None else "Đang chờ gói mới"
        )

        # Last open card
        last = v.get("last")
        if last:
            sec, src = edge.event_time_info(last)
            self._last_who.configure(text=edge.event_who_vi(last))
            how = edge.event_method_vi(last) + (f" · ID {last['user']}" if last.get("name") else "")
            self._last_how.configure(text=f"{how}  |  {edge.format_vn_time(sec, True)}" + (f" ({src})" if src else ""))
        else:
            self._last_who.configure(text="Chưa ghi nhận")
            self._last_how.configure(text="Theo nhật ký SQLite")

        # Home recent 5
        top5 = events[:5]
        rec_sig = json.dumps(top5, ensure_ascii=False, sort_keys=True)
        if rec_sig != self._recent_sig:
            self._recent_sig = rec_sig
            self._populate_event_rows(self._recent_box, top5, full=False)

        # Pipeline pills
        pipe_states = [
            ("FW v" + str(s["firmware"]), "good") if s else (("Quá hạn", "warn") if stale else ("Đang chờ", "")),
            ("Trực tuyến", "good") if s else (("Ngoại tuyến", "bad") if v.get("online") is False else (("Đã kết nối", "good") if (v.get("online") is True and not stale) else ("Chưa rõ", ""))),
            ("Đã kết nối", "good") if v.get("broker") else ("Mất kết nối", "bad"),
            ("Lỗi DB", "bad") if v.get("dbError") else (f"{len(events)} sự kiện", "good"),
        ]
        for (pill, _), (txt, tone) in zip(self._home_pipe_rows, pipe_states):
            fg, bg = _tone_colors(tone)
            pill.configure(text=txt, text_color=fg, fg_color=bg)

        # Devices page cards
        dev_info = [
            (
                "Đã kết nối" if v.get("broker") else "Chưa kết nối",
                "good" if v.get("broker") else "bad",
                "Kết nối TLS tới HiveMQ Cloud.",
            ),
            (
                "Có dữ liệu" if s else ("Ngoại tuyến" if v.get("online") is False else ("Đã kết nối" if v.get("online") is True and not stale else "Chưa rõ")),
                "good" if s else ("bad" if v.get("online") is False else ""),
                "Gateway WiFi/NTP cầu nối UART ↔ MQTT.",
            ),
            (
                "Đã nhận" if s else ("Quá hạn" if stale else "Chưa rõ"),
                "good" if s else ("warn" if stale else ""),
                f"Firmware v{s['firmware']} · {age}s trước." if s else "Chờ gói trạng thái mới.",
            ),
            (
                "Chưa rõ" if not s else ("Có phản hồi" if s.get("sensor_ok") else "Cần kiểm tra"),
                "" if not s else ("good" if s.get("sensor_ok") else "warn"),
                f"{s['fingerprints']} mẫu đã lưu." if (s and s.get("sensor_ok")) else "Kiểm tra cảm biến AS608.",
            ),
        ]
        for (st_lbl, desc_lbl), (st_txt, tone, desc_txt) in zip(self._dev_cards, dev_info):
            fg, _ = _tone_colors(tone)
            st_lbl.configure(text=st_txt, text_color=fg)
            desc_lbl.configure(text=desc_txt)

        # Console logs box
        logs_txt = "\n".join(v.get("logs") or [])
        if logs_txt != self._logs_sig:
            self._logs_sig = logs_txt
            self._log_text.configure(state="normal")
            self._log_text.delete("1.0", "end")
            self._log_text.insert("1.0", logs_txt or "Chưa có log hệ thống.")
            self._log_text.see("end")
            self._log_text.configure(state="disabled")

        if self._current_tab == "history":
            self._render_history()
        self._render_users(v)

    def _refresh(self) -> None:
        """
        @brief  Cập nhật giao diện rồi hẹn lại sau 1 giây.
        @param  None
        @retval None
        """
        if self._closing:
            return
        self._refresh_once()
        self._after_id = self.after(1000, self._refresh)

    def _ota_dispatch(self, fn) -> None:
        """
        @brief  Chạy 1 hàm trên luồng chính, dùng khi luồng nạp cần sửa giao diện.
        @param  fn: hàm cần chạy.
        @retval None
        """
        if self._closing:
            return
        self.after(0, lambda: None if self._closing else fn())

    @staticmethod
    def _resolve_ota_path(base_dir: Path, raw: str) -> str:
        """
        @brief  Đổi đường dẫn trong config.ini thành đường dẫn đầy đủ.
        @param  base_dir: thư mục gốc của đường dẫn tương đối
        @param  raw: đường dẫn trong config.ini.
        @retval Đường dẫn đầy đủ, rỗng nếu không cấu hình.
        """
        raw = raw.strip()
        if not raw:
            return ""
        p = Path(raw)
        if not p.is_absolute():
            p = (base_dir / p).resolve()
        return str(p)

    def _browse_ota_file(self, var: ctk.StringVar, title: str, filetypes: list[tuple[str, str]]) -> None:
        """
        @brief  Mở hộp thoại chọn file.
        @param  var: biến nhận đường dẫn
        @param  title: tiêu đề hộp thoại
        @param  filetypes: các loại file được chọn.
        @retval None
        """
        current = var.get().strip()
        init_dir = str(Path(current).parent) if current and Path(current).parent.is_dir() else None
        path = filedialog.askopenfilename(title=title, initialdir=init_dir, filetypes=filetypes)
        if path:
            var.set(path)

    def _sync_ota_mode(self, mode: str) -> None:
        """
        @brief  Hiện ô nhập theo cách nạp đã chọn.
        @param  mode: "Ký từ .bin" hoặc "Chọn file .sfw".
        @retval None
        """
        if mode == "Ký từ .bin":
            self._ota_sfw_frame.grid_forget()
            self._ota_bin_frame.grid(row=1, column=0, sticky="ew", padx=18, pady=(0, 12))
        else:
            self._ota_bin_frame.grid_forget()
            self._ota_sfw_frame.grid(row=1, column=0, sticky="ew", padx=18, pady=(0, 12))

    def _ota_set_busy(
        self,
        busy: bool,
        status_text: str | None = None,
        tone: str = "muted",
        progress: float | None = None,
    ) -> None:
        """
        @brief  Khóa hoặc mở các nút của trang nạp và cập nhật trạng thái.
        @param  busy: True: khóa các nút
        @param  status_text: nội dung trạng thái, None để giữ nguyên
        @param  tone: màu chữ theo PALETTE
        @param  progress: tiến độ từ 0 đến 1, None để giữ nguyên.
        @retval None
        """
        self._ota_busy = busy
        state = "disabled" if busy else "normal"
        self._ota_check_btn.configure(state=state)
        self._ota_flash_btn.configure(state=state)
        self._ota_export_btn.configure(state=state)
        if status_text is not None:
            color = PALETTE["muted"] if tone == "muted" else PALETTE[tone]
            self._ota_status_label.configure(text=status_text, text_color=color)
        if progress is not None:
            self._ota_progress.set(max(0.0, min(1.0, progress)))

    def _make_ota_client(self) -> ota_client.OtaClient:
        """
        @brief  Tạo kết nối tới ESP32 từ thông tin đang nhập.
        @param  None
        @retval Đối tượng OtaClient.
        """
        return ota_client.OtaClient(
            host=self._ota_host_var.get(),
            user=self._ota_user_var.get(),
            password=self._ota_pass_var.get(),
        )

    def _build_sfw_from_bin(self) -> tuple[bytes, str]:
        """
        @brief  Kiểm tra các ô nhập rồi ký file .bin thành gói .sfw.
        @param  None
        @retval Nội dung gói và tên file gợi ý.
        """
        bin_path = Path(self._ota_bin_var.get().strip())
        key_path = Path(self._ota_key_var.get().strip())
        ver_raw = self._ota_ver_var.get().strip()
        if not bin_path.is_file():
            raise ValueError(f"Không tìm thấy file .bin: {bin_path}")
        if not key_path.is_file():
            raise ValueError(f"Không tìm thấy file khóa ECDSA: {key_path}")
        try:
            version = ota_client.parse_version(ver_raw)
        except ValueError as exc:
            raise ValueError(f"Phiên bản không hợp lệ '{ver_raw}': {exc}") from exc
        pkg, _, _ = ota_client.sign_bin(key_path, bin_path, version)
        return pkg, f"{bin_path.stem}.sfw"

    def _export_ota_sfw(self) -> None:
        """
        @brief  Ký và lưu gói .sfw ra file, không nạp.
        @param  None
        @retval None
        """
        try:
            pkg, default_name = self._build_sfw_from_bin()
        except Exception as exc:
            messagebox.showerror("Xuất .sfw thất bại", str(exc))
            return
        save_path = filedialog.asksaveasfilename(
            title="Lưu gói firmware .sfw",
            initialfile=default_name,
            defaultextension=".sfw",
            filetypes=[("SFW files", "*.sfw"), ("All files", "*.*")],
        )
        if not save_path:
            return
        Path(save_path).write_bytes(pkg)
        edge.log(f"[OTA] Đã xuất {Path(save_path).name} ({len(pkg)} bytes)")
        self._ota_status_label.configure(
            text=f"Đã xuất {Path(save_path).name} ({len(pkg)} bytes).",
            text_color=PALETTE["good"],
        )

    def _format_ota_conn(self, st: dict) -> str:
        """
        @brief  Đổi trả lời của /api/status thành 1 dòng chữ.
        @param  st: dữ liệu từ OtaClient.status().
        @retval Dòng trạng thái.
        """
        state_name = ota_client.OTA_STATES.get(st.get("st", 0), f"st={st.get('st')}")
        stm_ok = "kết nối" if st.get("stm32") else "chưa thấy"
        mqtt_ok = "OK" if st.get("mqtt") else "chưa"
        msg = st.get("msg") or ""
        extra = f" · {msg}" if msg else ""
        return f"FW hiện tại: v{st.get('ver', 0)} · Bootloader: {state_name} · STM32: {stm_ok} · MQTT ESP32: {mqtt_ok}{extra}"

    def _check_ota_status(self) -> None:
        """
        @brief  Kiểm tra kết nối ESP32 và version firmware của STM32.
        @param  None
        @retval None
        """
        if self._ota_busy:
            return
        try:
            client = self._make_ota_client()
        except Exception as exc:
            self._ota_conn_label.configure(text=str(exc), text_color=PALETTE["bad"])
            return

        self._ota_set_busy(True, "Đang kiểm tra trạng thái ESP32...", "muted")
        self._ota_conn_label.configure(text="Đang kết nối ESP32...", text_color=PALETTE["muted"])

        def worker() -> None:
            """
            @brief  Đọc trạng thái trong luồng riêng để cửa sổ không bị treo.
            @param  None
            @retval None
            """
            try:
                st = client.status()
            except Exception as exc:
                msg = str(exc)
                edge.log(f"[OTA] Kiểm tra ESP32 lỗi: {msg}")
                self._ota_dispatch(
                    lambda: (
                        self._ota_conn_label.configure(text=msg, text_color=PALETTE["bad"]),
                        self._ota_set_busy(False, f"Kiểm tra thất bại: {msg}", "bad"),
                    )
                )
                return
            summary = self._format_ota_conn(st)
            edge.log(f"[OTA] ESP32 {client.base_url}: FW v{st.get('ver', 0)}, st={st.get('st', 0)}")
            self._ota_dispatch(
                lambda: (
                    self._ota_conn_label.configure(text=summary, text_color=PALETTE["good"]),
                    self._ota_set_busy(False, "ESP32 sẵn sàng nhận firmware.", "good"),
                )
            )

        threading.Thread(target=worker, daemon=True).start()

    def _start_ota_flash(self) -> None:
        """
        @brief  Chuẩn bị gói .sfw và gửi tới ESP32.
        @param  None
        @retval None
        """
        if self._ota_busy:
            return
        try:
            client = self._make_ota_client()
            mode = self._ota_mode_var.get()
            rescue = bool(self._ota_rescue_var.get())
            if mode == "Ký từ .bin":
                pkg, filename = self._build_sfw_from_bin()
            else:
                sfw_path = Path(self._ota_sfw_var.get().strip())
                if not sfw_path.is_file():
                    raise ValueError(f"Không tìm thấy file .sfw: {sfw_path}")
                pkg = sfw_path.read_bytes()
                filename = sfw_path.name
        except Exception as exc:
            messagebox.showerror("Không thể nạp OTA", str(exc))
            return

        if rescue and not messagebox.askyesno(
            "Xác nhận chế độ cứu hộ",
            "Chế độ cứu hộ (?rescue=1) sẽ bỏ qua bắt tay UART khi STM32 không phản hồi (vẫn kiểm tra chữ ký và chống hạ cấp). Bạn chắc chắn muốn nạp?",
        ):
            return

        self._ota_set_busy(True, f"Đang tải {filename} ({len(pkg)} bytes) lên ESP32...", "blue", 0.05)
        edge.log(f"[OTA] Bắt đầu nạp {filename} ({len(pkg)} bytes) tới {client.base_url} (rescue={int(rescue)})")

        def show_progress(st: dict) -> None:
            """
            @brief  Hiện tiến độ nạp.
            @param  st: trạng thái đọc từ ESP32.
            @retval None
            """
            pct = max(0, min(100, int(st.get("pct", 0))))
            text = f"{ota_client.OTA_STATES[st['st']]} ({pct}%)..."
            self._ota_dispatch(lambda: self._ota_set_busy(True, text, "blue", max(0.05, pct / 100.0)))

        def worker() -> None:
            """
            @brief  Gửi gói trong luồng riêng rồi chờ đến khi có kết quả nạp.
            @param  None
            @retval None
            """
            try:
                client.upload_sfw(pkg, filename=filename, rescue=rescue)
                st = client.wait_flash(show_progress)
            except Exception as exc:
                msg = str(exc)
                edge.log(f"[OTA] Nạp thất bại: {msg}")
                self._ota_dispatch(
                    lambda: self._ota_set_busy(False, f"Nạp OTA thất bại: {msg}", "bad", 0.0)
                )
                return

            flash_ms = st.get("flash_ms", 0)
            edge.log(f"[OTA] Nạp thành công ({flash_ms} ms)")
            # Không hiện version: STM32 vừa khởi động lại nên ESP32 chưa đọc được
            self._ota_dispatch(
                lambda: (
                    self._ota_conn_label.configure(
                        text="Bấm 'Kiểm tra ESP32' để xem phiên bản STM32 mới.", text_color=PALETTE["muted"]
                    ),
                    self._ota_set_busy(False, f"Nạp OTA thành công ({flash_ms} ms).", "good", 1.0),
                )
            )

        threading.Thread(target=worker, daemon=True).start()

    def _on_close(self) -> None:
        """
        @brief  Hủy hẹn giờ cập nhật và đóng cửa sổ.
        @param  None
        @retval None
        """
        self._closing = True
        if self._after_id is not None:
            try:
                self.after_cancel(self._after_id)
            except Exception:
                pass
        self.destroy()


# Exported functions ----------------------------------------------------------
def run_app(service: edge.EdgeService) -> None:
    """
    @brief  Mở cửa sổ và chạy đến khi người dùng đóng.
    @param  service: nơi cung cấp dữ liệu và nhận lệnh.
    @retval None
    """
    app = LockScopeApp(service)
    app.mainloop()
