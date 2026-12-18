"use strict";
const $ = (id) => document.getElementById(id),
  demo = location.protocol === "file:",
  pageSize = 6;
let view = {},
  page = 0,
  reading = false;
const date = (sec, mode = "time") =>
  new Intl.DateTimeFormat("vi-VN", {
    timeZone: "Asia/Ho_Chi_Minh",
    ...(mode === "time"
      ? { hour: "2-digit", minute: "2-digit", second: "2-digit", hourCycle: "h23" }
      : { day: "2-digit", month: "2-digit", year: "numeric" }),
  }).format(new Date(sec * 1000));
const reasons = [
  "Lệnh mở",
  "Vân tay không khớp",
  "Sai PIN",
  "Chuyển sang PIN",
  "Tạm khóa",
  "Đặt lại thời gian khóa",
  "Tiếp tục khóa",
  "Gỡ tạm khóa",
  "Hết hạn khóa",
  "Sai PIN quản trị",
  "Thêm ID",
  "Xóa ID",
  "Đăng ký lại vân tay",
  "Đổi PIN",
  "Khởi động",
  "Lệnh mở từ xa",
  "Xóa ID từ xa",
  "Xóa vân tay từ xa",
  "Phát hiện phát lại",
];
const method = (e) =>
  e.reason === 15 ? "Từ xa qua Edge" : ["Chưa rõ", "Vân tay", "PIN", "Hệ thống"][e.method] || "Chưa rõ";
const who = (e) =>
  e.reason === 15
    ? "Từ xa qua Edge"
    : e.user == null
      ? e.method === 3
        ? "Hệ thống"
        : "Chưa rõ ID"
      : e.name || "ID " + e.user;
const opened = (e) => e.result === 1 && e.door === 1 && [0, 15].includes(e.reason);
function node(tag, str) {
  const el = document.createElement(tag);
  el.textContent = str;
  return el;
}
function stamp(e) {
  return e.time_valid && e.epoch > 0
    ? [e.epoch, ""]
    : e.rx_epoch > 0
      ? [e.rx_epoch, "ESP nhận"]
      : [e.edge_epoch, "Edge ghi"];
}
function sample() {
  const k = $("scene").value,
    t = Math.floor(Date.now() / 1000),
    events = [];
  function add(dt, user, name, method, result, door, reason) {
    events.push({ epoch: t - dt, time_valid: true, user, name, method, result, door, reason });
  }
  if (k === "lock") {
    add(5, null, "", 3, 2, 0, 4);
    add(6, null, "", 2, 0, 0, 2);
    add(10, null, "", 2, 0, 0, 2);
    add(13, null, "", 2, 0, 0, 2);
  }
  if (k === "remote") add(1, null, "", 3, 1, 1, 15);
  if (k === "pin") add(1, 5, "Minh Anh", 2, 1, 1, 0);
  add(k === "ok" ? 1 : 180, 3, "Ngọc An", 1, 1, 1, 0);
  add(274, null, "", 1, 0, 0, 1);
  add(815, 5, "Minh Anh", 2, 1, 1, 0);
  add(954, null, "", 3, 1, 1, 15);
  add(1678, 7, "Gia Huy", 1, 1, 1, 0);
  add(2702, null, "", 2, 0, 0, 2);
  add(2750, null, "", 3, 2, 0, 3);
  add(3102, null, "", 3, 1, 0, 14);
  return {
    device: 1,
    live: true,
    broker: true,
    online: k !== "lost",
    age: k === "old" ? 131 : k === "lost" ? null : 1,
    events,
    last: events.find(opened),
    status: ["old", "lost"].includes(k)
      ? null
      : {
          lock: k === "lock" ? 1 : 0,
          lock_seconds_left: 295,
          door_open: ["ok", "pin", "remote"].includes(k),
          sensor_ok: k !== "fail",
          fingerprints: 8,
          firmware: 6,
        },
  };
}
// Local SVG paths keep the dashboard usable offline and within Edge's CSP.
const icons = {
  grid: "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z",
  history: "M3 5v5h5M3 10a9 9 0 1 1 1.6 7M12 7v5l3 2",
  chip: "M5 5h14v14H5zM9 9h6v6H9zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3",
  moon: "M21 13a9 9 0 0 1-10-10 9.2 9.2 0 1 0 10 10Z",
  sun: "M16 12a4 4 0 1 1-8 0 4 4 0 1 1 8 0M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1.5 1.5m11 11L19 19M5 19l1.5-1.5m11-11L19 5",
  bell: "M18.5 10a6.5 6.5 0 0 0-13 0c0 4-2.5 5-2.5 7h18c0-2-2.5-3-2.5-7ZM10 20a2.5 2.5 0 0 0 4 0M12 2v1",
  flask: "M9 3h6m-5 0v6l-6 10a1.5 1.5 0 0 0 1.5 2h13a1.5 1.5 0 0 0 1.5-2L14 9V3M8 14h8",
  down: "m6 9 6 6 6-6",
  right: "m9 6 6 6-6 6",
  left: "m15 6-6 6 6 6",
  arrow: "M5 19 19 5M6 5h13v13",
  refresh: "M20 4v6h-6m6 0A8 8 0 1 0 19 16",
  shield: "M12 2 3.7 5.6v5.1c0 5.3 3.9 9.3 8.3 11.3 4.4-2 8.3-6 8.3-11.3V5.6ZM8.5 12l2.4 2.4L16 9",
  pulse: "M2 12h5l3-9 4 18 3-9h5",
  door: "M3 21h18M6 21V4a1 1 0 0 1 1-1h10a1 1 0 0 1 1 1v17M14 12h.3",
  clock: "M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M12 7v5l3 2",
  calendar: "M5 5h14a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V7a2 2 0 0 1 2-2ZM3 10h18M8 3v4m8-4v4",
  save: "M12 2v13m-5-5 5 5 5-5M4 15v5h16v-5",
  search: "M17 10.5a6.5 6.5 0 1 1-13 0 6.5 6.5 0 1 1 13 0M15 15l6 6",
  reset: "M3 5v5h5M3 10a9 9 0 1 1 1.6 7",
  close: "M6 6l12 12M6 18 18 6",
  finger:
    "M3 10C4 0 20 0 21 11m-18 3-.5 3M6 19c1-3 1-5 1-8 0-7 10-7 10 0 0 4-.6 8-2 11M10 22c2-4 2-7 2-11M20 18l.7-4",
  keypad:
    "M5 3h14a1 1 0 0 1 1 1v16a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1ZM8 8h.1m4 0h.1m4 0h.1M8 12h.1m4 0h.1m4 0h.1M8 16h.1m4 0h.1m4 0h.1",
  cloud: "M7 19a5 5 0 1 1 0-10 6.5 6.5 0 0 1 12 2 4.1 4.1 0 0 1-1.2 8Z",
  wifi: "M2 8a16 16 0 0 1 20 0M5 12a11 11 0 0 1 14 0M8.5 16a5.5 5.5 0 0 1 7 0M12 20h.01",
  remote: "M7 4h10v16H7zM11 17h2M3 8a8 8 0 0 0 0 8M21 8a8 8 0 0 1 0 8",
  warn: "M10.4 4a1.8 1.8 0 0 1 3.2 0l8 14a1.7 1.7 0 0 1-1.6 2.5H4A1.7 1.7 0 0 1 2.4 18ZM12 9v5m0 3h.01",
  screen: "M3 4h18v13H3zM12 17v4m-4 0h8",
  user: "M16 8a4 4 0 1 1-8 0 4 4 0 1 1 8 0M4 21a8 7 0 0 1 16 0",
};
function icon(key) {
  const ns = "http://www.w3.org/2000/svg",
    svg = document.createElementNS(ns, "svg"),
    path = document.createElementNS(ns, "path");
  for (const [k, v] of Object.entries({
    viewBox: "0 0 24 24",
    class: "ico",
    fill: "none",
    stroke: "currentColor",
    "stroke-width": "1.8",
    "stroke-linejoin": "round",
    "stroke-linecap": "round",
    "aria-hidden": "true",
  }))
    svg.setAttribute(k, v);
  path.setAttribute("d", icons[key]);
  svg.append(path);
  return svg;
}
document.querySelectorAll("[data-icon]").forEach((el) => el.prepend(icon(el.dataset.icon)));
const put = (id, value) => ($(id).textContent = value);
const sym = (key, cls = "") => {
  const el = node("span", "");
  el.className = "symbol " + cls;
  el.append(icon(key));
  return el;
};
function badge(el, str, cls = "") {
  el.className = "tag " + cls;
  el.textContent = str;
}
const results = ["Thất bại", "Thành công", "Cảnh báo"],
  tones = ["bad", "good", "warn"];
const describe = (e) =>
  e.reason === 0
    ? "Lệnh mở bằng " + method(e).toLowerCase().replace("pin", "PIN")
    : reasons[e.reason] || "Sự kiện khác";
const dateTime = (e) => {
  const [sec, src] = stamp(e);
  return date(sec) + " · " + date(sec, "day") + (src ? " (" + src + ")" : "");
};
const tab = () => (["history", "devices"].includes(location.hash.slice(1)) ? location.hash.slice(1) : "home");
function show(title, details = [], help = "", showScenes = false) {
  put("dialogTitle", title);
  const content = $("content");
  content.replaceChildren();
  for (const [key, value] of details) {
    const row = node("div", "");
    row.className = "info";
    row.append(node("span", key), node("b", value));
    content.append(row);
  }
  if (help) {
    const p = node("p", help);
    p.className = "help";
    content.append(p);
  }
  $("scenarios").hidden = $("scene").hidden = !showScenes;
  if (!$("popup").open) $("popup").showModal();
  $("popup").scrollTop = 0;
}
function detailEvent(e) {
  const details = [
    ["Thời gian", dateTime(e)],
    ["Sự kiện", describe(e)],
    ["Kết quả", results[e.result] || "Chưa rõ"],
  ];
  if (e.reason === 15) details.push(["Nguồn", "Edge"]);
  else if (e.user != null)
    details.push([
      opened(e) ? "Thông tin xác thực" : "ID liên quan",
      e.name ? e.name + " · ID " + e.user : "ID " + e.user,
    ]);
  if (e.boot != null) details.push(["Phiên khởi động", e.boot], ["Số thứ tự", e.counter]);
  show(
    "Chi tiết sự kiện",
    details,
    e.reason === 15
      ? "Lệnh từ xa chưa có ID người gửi."
      : opened(e)
        ? "Đây là lệnh điều khiển servo. Chưa có cảm biến xác nhận người đi qua cửa."
        : "",
  );
}
function entry(e, full) {
  const row = node("button", "");
  row.className = "entry";
  const info = node("span", ""),
    meta = node("span", describe(e)),
    tag = node("span", ""),
    [sec, src] = stamp(e),
    time = node("span", date(sec));
  const key =
    e.method === 1
      ? "finger"
      : e.method === 2
        ? "keypad"
        : e.reason === 15
          ? "remote"
          : e.result === 2
            ? "warn"
            : "chip";
  const color =
    e.result === 0
      ? "bad"
      : e.result === 2
        ? "warn"
        : e.method === 2
          ? "blue"
          : e.reason === 15
            ? "green"
            : e.method === 3
              ? "gray"
              : "";
  info.className = "name";
  meta.className = "meta";
  time.className = "time";
  if (full && e.name) meta.textContent += " · ID " + e.user;
  info.append(node("b", who(e)), meta);
  if (full || date(sec, "day") !== date(Date.now() / 1000, "day") || src) {
    const day = node("span", date(sec, "day") + (src ? " · " + src : ""));
    day.className = "day";
    time.append(day);
  }
  badge(tag, results[e.result] || "Chưa rõ", tones[e.result]);
  row.append(sym(key, color), info, tag, time, icon("right"));
  row.onclick = () => detailEvent(e);
  return row;
}
function filtered() {
  const q = $("query").value.trim().toLowerCase(),
    f = $("filter").value;
  return view.events.filter(
    (e) =>
      (who(e) + " " + (e.user == null ? "" : "ID " + e.user)).toLowerCase().includes(q) &&
      { all: true, open: opened(e), err: e.result === 0, warn: e.result === 2, sys: e.method === 3 }[f],
  );
}
let lastList = "";
function renderLog() {
  if (!view.events || tab() === "devices") return;
  const full = tab() === "history",
    rows = full ? filtered() : view.events;
  page = full ? Math.max(0, Math.min(page, Math.ceil(rows.length / pageSize) - 1)) : 0;
  const start = page * pageSize,
    shown = rows.slice(start, start + (full ? pageSize : 5));
  const signature = JSON.stringify([
    shown,
    full,
    page,
    rows.length,
    view.dbError,
    date(Date.now() / 1000, "day"),
  ]);
  if (lastList === signature) return;
  lastList = signature;
  const list = $("logs");
  list.replaceChildren(...shown.map((e) => entry(e, full)));
  if (!shown.length) {
    const empty = node(
      "p",
      view.dbError
        ? "Chưa đọc được nhật ký."
        : view.events.length
          ? "Không có sự kiện phù hợp."
          : "Chưa ghi nhận sự kiện nào.",
    );
    empty.className = "empty";
    list.append(empty);
  }
  put("range", rows.length ? start + 1 + "–" + (start + shown.length) + " / " + rows.length : "0 sự kiện");
  $("prev").disabled = !page;
  $("next").disabled = start + pageSize >= rows.length;
  $("export").disabled = !rows.length;
}
function deviceData(v) {
  const s = v.status,
    stale = v.age >= 90;
  return [
    [
      "MQTT",
      "cloud",
      "blue",
      !v.live ? "Chưa theo dõi" : v.broker ? "Đã kết nối" : "Chưa kết nối",
      !v.live ? "" : v.broker ? "good" : "bad",
      "Kết nối giữa Edge và máy chủ MQTT.",
    ],
    [
      "ESP32",
      "wifi",
      "",
      s
        ? "Có dữ liệu"
        : v.online === false
          ? "Ngoại tuyến"
          : v.online === true && !stale
            ? "Đã kết nối"
            : "Chưa rõ",
      s ? "good" : v.online === false ? "bad" : "",
      "Trạng thái gateway dựa trên bản tin MQTT của cửa.",
    ],
    [
      "STM32",
      "chip",
      "green",
      s ? "Đã nhận" : stale ? "Quá hạn" : "Chưa rõ",
      s ? "good" : stale ? "warn" : "",
      s
        ? "Firmware v" + s.firmware + " · Nhận trạng thái cách đây " + v.age + " giây."
        : "Chờ bản tin trạng thái mới từ bộ điều khiển.",
    ],
    [
      "AS608",
      "finger",
      "",
      !s ? "Chưa rõ" : s.sensor_ok ? "Có phản hồi" : "Cần kiểm tra",
      !s ? "" : s.sensor_ok ? "good" : "warn",
      s?.sensor_ok
        ? s.fingerprints + " mẫu đã lưu. Cảm biến vân tay có phản hồi với STM32."
        : "Chưa xác nhận được giao tiếp. Kiểm tra quá trình khởi tạo và kết nối cảm biến.",
    ],
    [
      "Servo",
      "pulse",
      "gray",
      s ? "Chỉ có lệnh" : "Chưa rõ",
      "",
      "Chưa có phản hồi vị trí chốt. " + servoLabel(s) + ".",
    ],
    ["Cánh cửa", "door", "gray", "Chưa đo được", "", "Chưa có cảm biến đóng mở trên cánh cửa."],
    ["OLED", "screen", "gray", "Chưa rõ", "", "Firmware chưa gửi kết quả ghi màn hình OLED."],
    [
      "Keypad",
      "keypad",
      "gray",
      "Chưa rõ",
      "",
      "Các lần nhập PIN xuất hiện trong nhật ký. Chưa có kiểm tra từng phím.",
    ],
    ["LED và còi", "bell", "gray", "Chưa rõ", "", "Chưa có tín hiệu xác nhận ánh sáng hoặc âm thanh."],
  ];
}
const servoLabel = (s) =>
  s?.door_open === true
    ? "Đã gửi lệnh mở servo"
    : s?.door_open === false
      ? "Không có lệnh mở"
      : "Chưa rõ lệnh servo";
let currentDevices = [],
  deviceKey = "";
function renderDevices() {
  const full = tab() === "devices";
  currentDevices = deviceData(view);
  const list = currentDevices.slice(0, full ? undefined : 4);
  const key = JSON.stringify(list.map((x) => x.slice(0, 5)));
  if (key === deviceKey) return;
  deviceKey = key;
  $("deviceList").replaceChildren(
    ...list.map(([name, key, color, state, tone], i) => {
      const btn = node("button", ""),
        top = node("span", ""),
        info = node("span", ""),
        n = node("span", name),
        status = node("span", state);
      btn.className = "device";
      top.className = "deviceTop";
      top.append(sym(key, color), icon("right"));
      n.className = "deviceName";
      status.className = "status " + tone;
      info.append(n, status);
      btn.append(top, info);
      btn.onclick = () => {
        const d = currentDevices[i];
        show(d[0], [["Trạng thái", d[3]]], d[5]);
      };
      return btn;
    }),
  );
}
function render(v) {
  view = v;
  const s = v.status,
    e = v.last,
    now = Date.now() / 1000,
    id = String(v.device ?? "—").padStart(2, "0");
  put("title", tab() === "home" ? "Cửa " + id : tab() === "history" ? "Nhật ký truy cập" : "Thiết bị");
  put(
    "stamp",
    (tab() === "home" ? "" : "Cửa " + id + " · ") +
      (v.failed ? "Mất kết nối với Edge" : "Cập nhật lúc " + date(now)),
  );
  put("modeText", demo ? "Mô phỏng" : v.live ? "Chỉ đọc" : v.failed ? "Mất kết nối" : "SQLite");
  badge(
    $("online"),
    s
      ? "Trực tuyến"
      : v.failed
        ? "Mất kết nối"
        : !v.live
          ? "Nhật ký"
          : !v.broker || v.online === false
            ? "Ngoại tuyến"
            : v.age >= 90
              ? "Quá hạn"
              : "Đang chờ",
    s ? "good" : v.failed || (v.live && (!v.broker || v.online === false)) ? "bad" : "",
  );
  const notes = [
    v.failed
      ? "Không truy cập được Edge. Đang thử lại."
      : v.dbError
        ? "Không đọc được events.db. Kiểm tra đường dẫn của Edge."
        : "",
    !v.failed && v.live && !s
      ? !v.broker
        ? "Edge chưa kết nối MQTT."
        : v.online === false
          ? "ESP32 ngoại tuyến. Nhật ký vẫn hiển thị dữ liệu đã lưu."
          : v.age >= 90
            ? "Bản tin đã quá 90 giây. Đang chờ trạng thái mới."
            : "Đang chờ trạng thái mới. Thiết bị thường gửi mỗi 60 giây hoặc khi có thay đổi."
      : "",
    s?.lock === 1 ? "Bộ điều khiển đang chặn truy cập. Kiểm tra OLED." : "",
    s && !s.sensor_ok ? "AS608 chưa sẵn sàng. Kiểm tra khởi tạo và kết nối cảm biến." : "",
  ].filter(Boolean);
  $("notice").hidden = !notes.length;
  put("notice", notes.join(" "));
  $("alerts").classList.toggle("dot", !!notes.length || v.events.some((e) => e.result !== 1));
  $("hero").className = "hero" + (!s ? " unknown" : s.lock === 1 ? " locked" : "");
  put("lock", s ? ["Bình thường", "Tạm khóa", "Cập nhật OTA"][s.lock] : "Chưa xác định");
  put(
    "detail",
    s
      ? s.lock === 1 && s.lock_seconds_left
        ? "Còn " + s.lock_seconds_left + " giây lúc gửi"
        : "STM32 · Firmware v" + s.firmware
      : "Chưa có dữ liệu mới",
  );
  put("servo", servoLabel(s));
  put("who", e ? who(e) : v.dbError ? "Thiếu dữ liệu" : "Chưa ghi nhận");
  put(
    "how",
    e
      ? e.reason === 15
        ? "Chưa có ID người gửi"
        : method(e) + (e.name ? " · ID " + e.user : "")
      : "Theo nhật ký Edge",
  );
  $("lastBtn").disabled = !e;
  $("avatar").replaceChildren(
    e?.name
      ? e.name
          .trim()
          .split(/\s+/)
          .slice(-2)
          .map((w) => w[0])
          .join("")
          .toUpperCase()
      : icon(e?.reason === 15 ? "remote" : "user"),
  );
  const [sec, source] = e ? stamp(e) : [];
  $("when").replaceChildren(
    icon("clock"),
    e ? date(sec) + (source ? " · " + source : "") : "Chưa có thời gian",
  );
  $("day").hidden = !e;
  if (e) $("day").replaceChildren(icon("calendar"), date(sec, "day"));
  put("fresh", v.age != null ? "Nhận cách đây " + v.age + " giây" : "Chưa có dữ liệu mới");
  put(
    "foot",
    (demo ? "Dữ liệu mô phỏng · " : "") +
      "Giờ Việt Nam" +
      (tab() === "history"
        ? " · Tối đa 100 sự kiện gần nhất theo thứ tự Edge ghi nhận."
        : tab() === "devices"
          ? " · Trạng thái giao tiếp không xác nhận hoạt động cơ khí."
          : " · Lệnh mở không xác nhận vị trí cánh cửa."),
  );
  renderLog();
  renderDevices();
}
function navigate() {
  const current = tab(),
    home = current === "home",
    history = current === "history";
  document.querySelectorAll("nav a").forEach((a) => {
    if (a.hash === "#" + current) a.setAttribute("aria-current", "page");
    else a.removeAttribute("aria-current");
  });
  $("popup").close();
  $("home").hidden = !home;
  $("lower").classList.toggle("full", !home);
  $("activity").hidden = current === "devices";
  $("hardware").hidden = history;
  $("viewAll").hidden = $("more").hidden = !home;
  $("fresh").hidden = home;
  $("filters").hidden = $("export").hidden = document.querySelector(".pager").hidden = !history;
  put("actTitle", history ? "Sự kiện" : "Hoạt động gần đây");
  put("hardwareTitle", home ? "Kết nối và thiết bị" : "Tất cả thiết bị");
  page = 0;
  if (view.events) render(view);
  window.scrollTo(0, 0);
}
function downloadCSV() {
  const rows = [
    ["Thời gian", "Người dùng", "ID", "Phương thức", "Sự kiện", "Kết quả"],
    ...filtered().map((e) => [dateTime(e), who(e), e.user ?? "", method(e), describe(e), results[e.result]]),
  ];
  const quote = (x) => {
    let s = String(x);
    if (/^\s*[=+@-]/.test(s)) s = "'" + s;
    return '"' + s.replaceAll('"', '""') + '"';
  };
  const blob = new Blob(["\ufeff" + rows.map((row) => row.map(quote).join(",")).join("\r\n")], {
    type: "text/csv;charset=utf-8",
  });
  const link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = "LockScope-" + (demo ? "demo-" : "") + Date.now() + ".csv";
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}
function theme(dark) {
  document.documentElement.classList.toggle("dark", dark);
  $("theme").replaceChildren(icon(dark ? "sun" : "moon"));
  $("theme").setAttribute("aria-label", dark ? "Bật giao diện sáng" : "Bật giao diện tối");
}
theme(false);
try {
  theme(localStorage.getItem("lockscope-theme") === "dark");
} catch {}
$("theme").onclick = () => {
  const dark = !document.documentElement.classList.contains("dark");
  theme(dark);
  try {
    localStorage.setItem("lockscope-theme", dark ? "dark" : "light");
  } catch {}
};
$("mode").firstElementChild.replaceWith(icon(demo ? "flask" : "shield"));
$("mode").onclick = () =>
  show(
    demo ? "Chế độ mô phỏng" : "Nguồn dữ liệu",
    [],
    demo
      ? "Tên và sự kiện đều là dữ liệu mẫu. Chọn một tình huống để xem phản hồi của dashboard."
      : view.live
        ? "Edge đọc nhật ký từ SQLite và trạng thái từ MQTT. Giao diện chỉ giám sát."
        : "Đang xem nhật ký cục bộ. Trạng thái trực tiếp cần kết nối với Edge.",
    demo,
  );
$("alerts").onclick = () => {
  const entries = (view.events || []).filter((e) => e.result !== 1);
  show(
    "Cảnh báo",
    [],
    !entries.length && $("notice").hidden ? "Chưa ghi nhận cảnh báo hoặc thất bại." : $("notice").textContent,
  );
  $("content").append(...entries.map((e) => entry(e, true)));
};
$("lastBtn").onclick = () => {
  if (view.last) detailEvent(view.last);
};
$("close").onclick = () => $("popup").close();
$("popup").onclick = (e) => {
  if (e.target === $("popup")) {
    const r = e.target.getBoundingClientRect();
    if (e.clientX < r.left || e.clientX > r.right || e.clientY < r.top || e.clientY > r.bottom)
      e.target.close();
  }
};
$("export").onclick = downloadCSV;
$("scene").onchange = () => {
  $("popup").close();
  page = 0;
  update();
};
$("refresh").onclick = () => {
  $("refresh").classList.add("spin");
  setTimeout(() => $("refresh").classList.remove("spin"), 550);
  update();
};
window.addEventListener("hashchange", navigate);
navigate();
async function update() {
  if (reading) return;
  reading = true;
  const ctl = new AbortController(),
    timer = setTimeout(() => ctl.abort(), 3500);
  try {
    if (demo) render(sample());
    else {
      const r = await fetch("/api/view", { cache: "no-store", signal: ctl.signal });
      if (!r.ok) throw Error();
      render(await r.json());
    }
  } catch {
    render({ failed: true, dbError: true, events: [], device: view.device });
  } finally {
    clearTimeout(timer);
    reading = false;
  }
}
$("query").oninput = $("filter").onchange = () => {
  page = 0;
  renderLog();
};
$("clear").onclick = () => {
  $("query").value = "";
  $("filter").value = "all";
  page = 0;
  renderLog();
};
$("prev").onclick = () => {
  page--;
  renderLog();
};
$("next").onclick = () => {
  page++;
  renderLog();
};
update();
if (!demo) setInterval(update, 1500);
