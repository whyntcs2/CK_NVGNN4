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
function badge(el, str, cls = "") {
  el.textContent = str;
  el.className = "badge " + cls;
}
function node(tag, str) {
  const el = document.createElement(tag);
  el.textContent = str;
  return el;
}
function device(name, desc, str, cls = "") {
  const line = node("div", ""),
    part = node("div", ""),
    pill = node("span", "");
  line.className = "device";
  part.append(node("b", name), node("small", desc));
  badge(pill, str, cls);
  line.append(part, pill);
  $("devices").append(line);
}
function stamp(e) {
  return e.time_valid && e.epoch > 0
    ? [e.epoch, ""]
    : e.rx_epoch > 0
      ? [e.rx_epoch, "ESP nhận"]
      : [e.edge_epoch, "Edge ghi"];
}
function renderLog() {
  if (!view.events) return;
  const q = $("query").value.trim().toLowerCase(),
    f = $("filter").value;
  const a = view.events.filter(
    (e) =>
      (who(e) + " " + (e.user == null ? "" : "ID " + e.user)).toLowerCase().includes(q) &&
      { all: true, open: opened(e), err: e.result === 0, warn: e.result === 2, sys: e.method === 3 }[f],
  );
  page = Math.max(0, Math.min(page, Math.max(0, Math.ceil(a.length / pageSize) - 1)));
  const start = page * pageSize;
  $("count").textContent = a.length + " sự kiện";
  $("logs").replaceChildren();
  for (const e of a.slice(start, start + pageSize)) {
    const tr = node("tr", ""),
      [sec, source] = stamp(e),
      t = node("td", date(sec)),
      w = node("td", ""),
      r = node("td", reasons[e.reason] || "Khác"),
      out = node("td", ""),
      pill = node("span", "");
    t.className = "time";
    t.append(node("small", date(sec, "day")));
    if (source) t.append(node("small", source));
    w.append(node("b", who(e)));
    if (e.name) w.append(node("small", "ID " + e.user));
    if (e.reason === 0) r.append(node("small", method(e)));
    badge(
      pill,
      ["Thất bại", "Thành công", "Cảnh báo"][e.result] || "Chưa rõ",
      ["bad", "good", "warn"][e.result],
    );
    out.append(pill);
    tr.append(t, w, r, out);
    $("logs").append(tr);
  }
  $("range").textContent = a.length
    ? start + 1 + "–" + Math.min(start + pageSize, a.length) + " / " + a.length
    : view.dbError
      ? "Chưa đọc được dữ liệu"
      : "Không có sự kiện phù hợp";
  $("prev").disabled = !page;
  $("next").disabled = start + pageSize >= a.length;
}
function render(v) {
  view = v;
  const s = v.status,
    e = v.last,
    now = Date.now() / 1000;
  $("title").textContent = "Giám sát cửa " + String(v.device ?? "—").padStart(2, "0");
  $("stamp").textContent =
    (demo ? "Dữ liệu mẫu · " : "") +
    (v.failed ? "Mất kết nối với ứng dụng" : "Đọc lúc " + date(now) + " · Giờ Việt Nam");
  badge(
    $("mode"),
    demo ? "Mô phỏng" : v.failed ? "Mất kết nối" : v.live ? "Edge · Chỉ đọc" : "Chỉ đọc SQLite",
    demo ? "warn" : v.failed ? "bad" : "",
  );
  const notes = [
    v.failed
      ? "Không truy cập được dịch vụ trên máy. Đang thử kết nối lại."
      : v.dbError
        ? "Không đọc được events.db. Kiểm tra đường dẫn và tiến trình Edge."
        : "",
    !v.failed && v.live && !s
      ? !v.broker
        ? "Chưa kết nối broker MQTT."
        : v.online === false
          ? "Broker báo ESP32 ngoại tuyến."
          : v.age >= 90
            ? "Bản tin đã quá 90 giây. Tạm ẩn trạng thái thiết bị."
            : "Đang chờ gói trạng thái mới. Thiết bị thường gửi mỗi 60 giây hoặc khi có thay đổi."
      : "",
    s && s.lock === 1 ? "Bộ điều khiển chặn truy cập. Kiểm tra thông báo trên OLED." : "",
  ].filter(Boolean);
  $("notice").hidden = !notes.length;
  $("notice").textContent = notes.join(" ");
  $("who").textContent = e ? who(e) : v.dbError ? "Không có dữ liệu" : "Chưa ghi nhận";
  $("how").textContent = e
    ? e.reason === 15
      ? "Chưa có ID người ra lệnh"
      : method(e) + (e.name ? " · ID " + e.user : "")
    : "Theo nhật ký Edge";
  if (e) {
    const [sec, src] = stamp(e);
    badge($("when"), (src ? src + " · " : "") + date(sec) + " · " + date(sec, "day"));
  } else badge($("when"), "Chưa có thời gian");
  $("lock").textContent = s ? ["Bình thường", "Chặn truy cập", "Cập nhật OTA"][s.lock] : "Chưa xác định";
  $("detail").textContent = s
    ? s.lock === 1 && s.lock_seconds_left
      ? "Còn " + s.lock_seconds_left + " giây lúc gửi"
      : "STM32 · Firmware v" + s.firmware
    : v.live
      ? "Thiếu bản tin mới"
      : "Chưa đọc trạng thái";
  badge(
    $("fresh"),
    v.age != null ? "Nhận cách đây " + v.age + " giây" : "Chưa có dữ liệu",
    s ? (s.lock === 0 ? "good" : "warn") : v.age != null ? "warn" : "",
  );
  badge(
    $("servo"),
    s?.door_open === true
      ? "Đã gửi lệnh mở"
      : s?.door_open === false
        ? "Không có lệnh mở"
        : "Chưa rõ lệnh servo",
    s?.door_open === true ? "warn" : "",
  );
  $("devices").replaceChildren();
  device(
    "MQTT",
    "Kết nối của Edge",
    !v.live ? "Chưa theo dõi" : v.broker ? "Đã kết nối" : "Chưa kết nối",
    !v.live ? "" : v.broker ? "good" : "bad",
  );
  device(
    "ESP32",
    "Theo bản tin MQTT",
    s
      ? "Có dữ liệu"
      : v.online === false
        ? "Ngoại tuyến"
        : v.online === true && v.age == null
          ? "Đã kết nối"
          : "Chưa rõ",
    s ? "good" : v.online === false ? "bad" : "",
  );
  device(
    "STM32",
    "Trạng thái từ bộ điều khiển",
    s ? "Đã nhận" : v.age >= 90 ? "Quá hạn" : "Chưa rõ",
    s ? "good" : v.age >= 90 ? "warn" : "",
  );
  device(
    "Vân tay AS608",
    s?.sensor_ok ? s.fingerprints + " mẫu đã lưu" : "Trạng thái giao tiếp",
    !s ? "Chưa rõ" : s.sensor_ok ? "Có phản hồi" : "Cần kiểm tra",
    !s ? "" : s.sensor_ok ? "good" : "warn",
  );
  device("Servo", "Chưa đo vị trí chốt", s ? "Chỉ có lệnh" : "Chưa rõ");
  device("OLED và keypad", "Chưa gửi kết quả tự kiểm tra", "Chưa rõ");
  device("LED và còi", "Chưa đo đầu ra vật lý", "Chưa rõ");
  $("foot").textContent =
    (demo ? "Các tên và sự kiện đều là giả lập. " : "") +
    "Tối đa 100 sự kiện theo thứ tự Edge ghi nhận. Giờ ESP nhận hoặc Edge ghi được đánh dấu khi thiếu giờ thiết bị. ID cho biết thông tin xác thực đã dùng, không xác nhận người đi qua cửa.";
  renderLog();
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
$("scene").hidden = !demo;
$("scene").onchange = () => {
  page = 0;
  update();
};
$("refresh").onclick = update;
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
