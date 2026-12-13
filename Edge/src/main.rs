//! Chuong trinh Edge cua khoa cua van tay (chay tren laptop).
//!
//! MQTT (HiveMQ Cloud, TLS) -> giai ma AES-128-GCM -> giai Protobuf (door.proto) -> chong phat lai
//! -> luu SQLite -> day len Google Sheet qua Apps Script Web App cu (dinh dang 28 byte nhu ESP32 truoc day).
//!
//! Ban tin tren topic door/<id>/event (ESP32 chuyen tiep, khong co khoa):
//!     rx_epoch (LE4, gio ESP32 nhan) | device LE4 | boot LE4 | counter LE4 | ciphertext | tag 16
//!                                      \_______ IV 12 byte (de ro) _______/
//! Chong phat lai: moi thiet bi, (boot, counter) phai tang ngat; ban tin cu / trung bi bo.
//! Ban tin phat lai (su kien cu / trung, lenh bi STM32 tu choi vi phat lai) -> them 1 dong CANH BAO len Sheet.
//! Bang ten (names.rs): Sheet -> ma hoa bang khoa chieu xuong -> MQTT retained door/<id>/users/<ID>
//!   (moi nguoi 1 topic) -> STM32.
//! Dieu khien tu xa (remote.rs): go lenh tren terminal -> door/<id>/cmd; nghe cmd_result, status, online.
//! Chay:  cargo run --release [config.ini]     Kiem tra (khong can mang):  cargo test

use std::path::Path;
use std::sync::{Arc, Mutex};
use std::time::Duration;

use aes_gcm::aead::{Aead, KeyInit};
use aes_gcm::{Aes128Gcm, Nonce};
use chrono::{DateTime, Local};
use prost::Message;
use rumqttc::{Client, Event, MqttOptions, Packet, QoS, Transport};
use rusqlite::{params, Connection, OptionalExtension};

#[allow(dead_code)] // DoorStatus, Command... dung o buoc dieu khien tu xa
mod door {
    include!(concat!(env!("OUT_DIR"), "/door.rs"));
}
mod names;
mod remote;
use door::AccessEvent;

const SEAL_HDR: usize = 12;
const SEAL_TAG: usize = 16;

const REASONS: [&str; 19] = [
    "Mo cua", "Sai van tay", "Sai PIN", "Sai van tay 3 lan -> nhap PIN",
    "KHOA 5 PHUT (nghi dot nhap)", "Sai PIN admin 3 lan -> dem lai",
    "Bat nguon khi dang khoa", "Admin mo khoa", "Het 5 phut, tu mo khoa",
    "Sai PIN admin", "Them nguoi", "Xoa nguoi", "Lam lai van tay", "Doi PIN", "Khoi dong",
    "Mo cua tu xa", "Xoa nguoi tu xa", "Xoa van tay tu xa", "PHAT HIEN BAN TIN PHAT LAI",
];
/// Dong canh bao do Edge tu ghi (STM32 khong gui ma nay); boot = 0, counter = so thu tu canh bao.
const REASON_REPLAY: u8 = 18;
const METHODS: [&str; 4] = ["?", "Van tay", "PIN", "He thong"];
const RESULTS: [&str; 3] = ["SAI", "DUNG", "CANH BAO"];

fn log(msg: &str) {
    println!("{} {}", Local::now().format("%H:%M:%S"), msg);
}

fn le32(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}

/// Lay khoa `name` (COMM_AES_KEY / COMM_AES_KEY_DOWN) tu comm_key.h cua STM32 (1 nguon khoa, khong chep tay).
fn parse_key(header: &str, name: &str) -> Result<[u8; 16], String> {
    let tag = format!("#define {name}");
    let at = header
        .match_indices(&tag)
        .map(|(i, _)| i)
        .find(|&i| header[i + tag.len()..].starts_with(|c: char| c.is_whitespace()))
        .ok_or(format!("khong thay {name}"))?;
    let rest = &header[at..];
    let body = &rest[rest.find('{').ok_or("thieu {")? + 1..rest.find('}').ok_or("thieu }")?];
    let bytes = body
        .split(',')
        .map(|x| u8::from_str_radix(x.trim().trim_start_matches("0x").trim_start_matches("0X"), 16))
        .collect::<Result<Vec<u8>, _>>()
        .map_err(|e| format!("byte khoa sai: {e}"))?;
    bytes.try_into().map_err(|_| format!("{name} phai dung 16 byte"))
}

#[derive(Debug, PartialEq)]
enum OpenError {
    Short(usize),
    Tag,
    Protobuf,
    Mismatch,
}

impl std::fmt::Display for OpenError {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            OpenError::Short(n) => write!(f, "ban tin qua ngan ({n} byte)"),
            OpenError::Tag => write!(f, "sai tag (gia mao / sai khoa)"),
            OpenError::Protobuf => write!(f, "Protobuf hong"),
            OpenError::Mismatch => write!(f, "header khac noi dung da ma hoa"),
        }
    }
}

/// Payload MQTT -> (rx_epoch, AccessEvent).
fn open_event(aes: &Aes128Gcm, msg: &[u8]) -> Result<(u32, AccessEvent), OpenError> {
    if msg.len() <= 4 + SEAL_HDR + SEAL_TAG {
        return Err(OpenError::Short(msg.len()));
    }
    let rx_epoch = le32(msg, 0);
    let (iv, body) = msg[4..].split_at(SEAL_HDR);
    // aes-gcm nhan ciphertext || tag, dung bo cuc STM32 gui; sai 1 bit -> loi tag
    let plain = aes.decrypt(Nonce::from_slice(iv), body).map_err(|_| OpenError::Tag)?;
    let ev = AccessEvent::decode(plain.as_slice()).map_err(|_| OpenError::Protobuf)?;
    if (ev.device, ev.boot_id, ev.counter) != (le32(iv, 0), le32(iv, 4), le32(iv, 8)) {
        return Err(OpenError::Mismatch);
    }
    Ok((rx_epoch, ev))
}

/// 1 dong chua gui Sheet.
#[derive(Debug, Clone, PartialEq)]
struct Row {
    device: u32,
    boot: u32,
    counter: u32,
    epoch: u32,
    time_valid: bool,
    user: Option<u32>,
    method: u8,
    result: u8,
    door: u8,
    reason: u8,
    rx_epoch: u32,
}

/// SQLite: moi su kien 1 dong, khoa chinh (device, boot, counter). sent = 1 khi Sheet da nhan.
struct Store {
    db: Mutex<Connection>,
}

impl Store {
    fn open(path: &str) -> rusqlite::Result<Store> {
        let db = Connection::open(path)?;
        db.busy_timeout(Duration::from_secs(10))?;
        db.execute_batch(
            "CREATE TABLE IF NOT EXISTS events (
                device INTEGER, boot INTEGER, counter INTEGER, epoch INTEGER, time_valid INTEGER,
                user INTEGER, method INTEGER, result INTEGER, door INTEGER, reason INTEGER,
                rx_epoch INTEGER, edge_epoch INTEGER, sent INTEGER DEFAULT 0,
                PRIMARY KEY (device, boot, counter));
             CREATE TABLE IF NOT EXISTS meta (k TEXT PRIMARY KEY, v INTEGER)",
        )?;
        Ok(Store { db: Mutex::new(db) })
    }

    /// true: su kien moi da luu. false: phat lai (cu hon hoac trung su kien da co).
    fn add(&self, ev: &AccessEvent, rx_epoch: u32) -> rusqlite::Result<bool> {
        let db = self.db.lock().unwrap();
        let last: Option<(u32, u32)> = db
            .query_row(
                "SELECT boot, counter FROM events WHERE device=?1 ORDER BY boot DESC, counter DESC LIMIT 1",
                [ev.device],
                |r| Ok((r.get(0)?, r.get(1)?)),
            )
            .optional()?;
        if matches!(last, Some(l) if (ev.boot_id, ev.counter) <= l) {
            return Ok(false);
        }
        db.execute(
            "INSERT INTO events VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,0)",
            params![ev.device, ev.boot_id, ev.counter, ev.epoch, ev.time_valid, ev.user,
                    ev.method, ev.result, ev.door, ev.reason, rx_epoch, Local::now().timestamp()],
        )?;
        Ok(true)
    }

    /// Boot ID moi nhat cua thiet bi (tu su kien da nhan).
    fn latest_boot(&self, device: u32) -> rusqlite::Result<Option<u32>> {
        let db = self.db.lock().unwrap();
        db.query_row("SELECT MAX(boot) FROM events WHERE device=?1 AND boot > 0", [device], |r| r.get(0))
    }

    /// 1 dong CANH BAO phat lai cho Sheet (boot 0: khong trung khoa chinh cua su kien that).
    fn add_warning(&self, device: u32) -> rusqlite::Result<()> {
        let db = self.db.lock().unwrap();
        let now = Local::now().timestamp();
        db.execute(
            "INSERT INTO events SELECT ?1, 0, COALESCE(MAX(counter), 0) + 1, ?2, 1, NULL, 3, 2, 2, ?3, ?2, ?2, 0
             FROM events WHERE device=?1 AND boot=0",
            params![device, now, REASON_REPLAY],
        )
        .map(|_| ())
    }

    fn meta(&self, k: &str) -> rusqlite::Result<Option<u32>> {
        let db = self.db.lock().unwrap();
        db.query_row("SELECT v FROM meta WHERE k=?1", [k], |r| r.get(0)).optional()
    }

    fn set_meta(&self, k: &str, v: u32) -> rusqlite::Result<()> {
        let db = self.db.lock().unwrap();
        db.execute("INSERT OR REPLACE INTO meta VALUES (?1, ?2)", params![k, v]).map(|_| ())
    }

    fn unsent(&self, limit: usize) -> rusqlite::Result<Vec<Row>> {
        let db = self.db.lock().unwrap();
        let mut st = db.prepare(
            "SELECT device, boot, counter, epoch, time_valid, user, method, result, door, reason, rx_epoch
             FROM events WHERE sent=0 ORDER BY device, boot, counter LIMIT ?1",
        )?;
        let rows = st.query_map([limit as i64], |r| {
            Ok(Row {
                device: r.get(0)?, boot: r.get(1)?, counter: r.get(2)?, epoch: r.get(3)?,
                time_valid: r.get(4)?, user: r.get(5)?, method: r.get(6)?, result: r.get(7)?,
                door: r.get(8)?, reason: r.get(9)?, rx_epoch: r.get(10)?,
            })
        })?;
        rows.collect()
    }

    fn mark_sent(&self, rows: &[Row]) -> rusqlite::Result<()> {
        let mut db = self.db.lock().unwrap();
        let tx = db.transaction()?;
        for r in rows {
            tx.execute("UPDATE events SET sent=1 WHERE device=?1 AND boot=?2 AND counter=?3",
                       params![r.device, r.boot, r.counter])?;
        }
        tx.commit()
    }
}

/// 1 dong -> 28 byte Apps Script cu: log 24 byte (= Comm_EncodeLog phia C) + rx_epoch.
fn sheet_record(r: &Row) -> [u8; 28] {
    let mut o = [0u8; 28];
    o[0..4].copy_from_slice(&r.device.to_le_bytes());
    o[4..12].copy_from_slice(&((u64::from(r.boot) << 32) | u64::from(r.counter)).to_le_bytes());
    o[12..16].copy_from_slice(&r.epoch.to_le_bytes());
    let user = r.user.and_then(|u| u16::try_from(u).ok()).unwrap_or(0xFFFF);  // khong co nguoi: 0xFFFF
    o[16..18].copy_from_slice(&user.to_le_bytes());
    o[18..24].copy_from_slice(&[r.method, r.result, r.door, r.reason, r.time_valid as u8, 0]);
    o[24..28].copy_from_slice(&r.rx_epoch.to_le_bytes());
    o
}

fn describe(ev: &AccessEvent) -> String {
    let user = ev.user.map_or("--".to_string(), |u| u.to_string());
    let when = match DateTime::from_timestamp(i64::from(ev.epoch), 0) {
        Some(t) if ev.time_valid => t.with_timezone(&Local).format("%d/%m %H:%M:%S").to_string(),
        _ => "chua co gio".to_string(),
    };
    format!(
        "thiet bi {}, boot {}, su kien {} | ID {} | {} | {} | {} | {}",
        ev.device, ev.boot_id, ev.counter, user,
        METHODS[(ev.method & 3) as usize],
        RESULTS.get(ev.result as usize).unwrap_or(&"?"),
        REASONS.get(ev.reason as usize).unwrap_or(&"?"),
        when
    )
}

#[derive(Debug, PartialEq)]
enum Outcome {
    New,
    Replay,
    Bad,
}

/// Err: loi SQLite -> khong ACK, broker gui lai sau.
fn handle(aes: &Aes128Gcm, store: &Store, msg: &[u8]) -> rusqlite::Result<Outcome> {
    let (rx_epoch, ev) = match open_event(aes, msg) {
        Ok(x) => x,
        Err(e) => {
            log(&format!("[EDGE] BO ban tin hong / gia mao: {e}"));
            return Ok(Outcome::Bad);
        }
    };
    let new = store.add(&ev, rx_epoch)?;
    log(&format!("[EDGE] {} {}", if new { "NHAN" } else { "BO (phat lai / trung)" }, describe(&ev)));
    if !new {
        store.add_warning(ev.device)?;
    }
    Ok(if new { Outcome::New } else { Outcome::Replay })
}

/// Day cac su kien chua gui len Sheet; loi thi giu lai, thu lai sau 10s, 20s ... 60s.
fn sheet_worker(store: Arc<Store>, url: String, key: String, batch: usize) {
    let mut wait = 10;
    loop {
        let rows = match store.unsent(batch) {
            Ok(r) if !r.is_empty() => r,
            Ok(_) => {
                std::thread::sleep(Duration::from_secs(2));
                continue;
            }
            Err(e) => {
                log(&format!("[SHEET] Loi SQLite: {e}"));
                std::thread::sleep(Duration::from_secs(wait));
                continue;
            }
        };
        let hex: String = rows.iter().flat_map(sheet_record).map(|b| format!("{b:02x}")).collect();
        // GET tu theo chuyen huong 302 cua Apps Script
        let sent = ureq::get(&url)
            .timeout(Duration::from_secs(20))
            .query("k", &key).query("a", "log").query("d", &hex)
            .call()
            .map_err(|e| e.to_string())
            .and_then(|r| r.into_string().map_err(|e| e.to_string()))
            .and_then(|body| if body.starts_with("OK") { Ok(()) } else {
                Err(format!("Sheet tra loi: {}", body.chars().take(60).collect::<String>()))
            })
            .and_then(|()| store.mark_sent(&rows).map_err(|e| e.to_string()));
        match sent {
            Ok(()) => {
                log(&format!("[SHEET] Da gui {} su kien", rows.len()));
                wait = 10;
            }
            Err(e) => {
                log(&format!("[SHEET] Loi ({e}), thu lai sau {wait}s"));
                std::thread::sleep(Duration::from_secs(wait));
                wait = (wait * 2).min(60);
            }
        }
    }
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let cfg_path = std::env::args().nth(1).unwrap_or_else(|| "config.ini".into());
    let cfg = ini::Ini::load_from_file(&cfg_path).map_err(|e| {
        format!("Khong doc duoc {cfg_path} ({e}): chep config.example.ini thanh config.ini roi dien thong tin")
    })?;
    let get = |sec: &str, k: &str| cfg.get_from(Some(sec), k).unwrap_or("").to_string();
    let dir = Path::new(&cfg_path).parent().unwrap_or(Path::new("."));

    let key_path = dir.join(get("aes", "key_file"));
    let key_text = String::from_utf8_lossy(&std::fs::read(&key_path)
        .map_err(|e| format!("Khong doc duoc {}: {e}", key_path.display()))?).into_owned();
    let aes = Aes128Gcm::new(&parse_key(&key_text, "COMM_AES_KEY")?.into());
    let aes_down = Aes128Gcm::new(&parse_key(&key_text, "COMM_AES_KEY_DOWN")?.into());
    let db = match get("edge", "db") { s if s.is_empty() => "events.db".to_string(), s => s };
    let store = Arc::new(Store::open(&dir.join(db).to_string_lossy())?);

    let url = get("sheet", "url");
    if url.is_empty() {
        log("[SHEET] Chua dien url -> chi luu SQLite, khong co bang ten");
    } else {
        let (store, key) = (Arc::clone(&store), get("sheet", "key"));
        let batch = get("sheet", "batch").parse().unwrap_or(10);
        let url = url.clone();
        std::thread::spawn(move || sheet_worker(store, url, key, batch));
    }

    let topic = match get("mqtt", "topic") { s if s.is_empty() => "door/+/event".to_string(), s => s };
    let mut opts = MqttOptions::new(get("mqtt", "client_id"), get("mqtt", "host"),
                                    get("mqtt", "port").parse().unwrap_or(8883));
    opts.set_credentials(get("mqtt", "user"), get("mqtt", "password"));
    opts.set_keep_alive(Duration::from_secs(60));
    opts.set_clean_session(false);      // broker giu ban tin QoS 1 trong luc Edge tat, bat lai se nhan bu
    opts.set_manual_acks(true);         // chi PUBACK sau khi da luu SQLite
    opts.set_transport(Transport::tls_with_default_config());   // kiem tra chung chi bang kho CA cua Windows

    let (client, mut connection) = Client::new(opts, 10);
    let device: u32 = get("names", "device").parse().unwrap_or(1);
    let remote = Arc::new(remote::Remote::new(aes.clone(), aes_down.clone(), device));
    {
        let (remote, store, client) = (Arc::clone(&remote), Arc::clone(&store), client.clone());
        let topic = format!("door/{device:02}/cmd");
        std::thread::spawn(move || remote.console(store, client, topic));
    }
    // su kien (topic trong config), ket qua lenh, trang thai khoa, ESP32 online (Last Will)
    let topics = [topic.clone(), "door/+/cmd_result".into(), "door/+/status".into(), "door/+/online".into()];
    if !url.is_empty() {
        let (store, client, key) = (Arc::clone(&store), client.clone(), get("sheet", "key"));
        let topic = match get("names", "topic") { s if s.is_empty() => "door/01/users".to_string(), s => s };
        let period = Duration::from_secs(get("names", "period").parse().unwrap_or(30));
        std::thread::spawn(move || names::worker(store, client, aes_down, device, topic, url, key, period));
    }
    // Xu ly + ACK o luong rieng: client.ack() chan khi hang doi lenh day, ma chi vong
    // connection.iter() ben duoi moi rut hang doi -> goi ack ngay trong vong do se deadlock.
    let (tx, rx) = std::sync::mpsc::channel::<rumqttc::Publish>();
    {
        let client = client.clone();
        let mut online: Option<bool> = None;   // chi in khi doi: ban retained + ban xep hang cua phien cu thuong trung nhau
        std::thread::spawn(move || for p in rx {
            let done = if p.topic.ends_with("/cmd_result") {
                remote.on_result(&store, &p.payload)
            } else if p.topic.ends_with("/status") {
                remote.on_status(&p.payload);
                Ok(())
            } else if p.topic.ends_with("/online") {
                // Last Will: broker tu dang "0" khi ESP32 mat ket noi qua 1.5 x keepalive
                let up = p.payload.as_ref() == b"1";
                if online != Some(up) {
                    online = Some(up);
                    log(&format!("[ONLINE] {}: {}{}", p.topic,
                                 if up { "ESP32 DA KET NOI" } else { "ESP32 MAT KET NOI" },
                                 if p.retain { " (trang thai broker luu tu truoc)" } else { "" }));
                }
                Ok(())
            } else {
                handle(&aes, &store, &p.payload).map(|_| ())
            };
            match done {
                Ok(()) => if let Err(e) = client.ack(&p) { log(&format!("[MQTT] Loi ACK: {e}")) },
                Err(e) => log(&format!("[EDGE] Loi SQLite ({e}), khong ACK -> broker gui lai")),
            }
        });
    }
    for event in connection.iter() {
        match event {
            Ok(Event::Incoming(Packet::ConnAck(_))) => {
                log(&format!("[MQTT] Da ket noi, nghe {}", topics.join(", ")));
                for t in &topics {
                    client.subscribe(t, QoS::AtLeastOnce)?;
                }
            }
            Ok(Event::Incoming(Packet::Publish(p))) => { let _ = tx.send(p); }
            Ok(_) => {}
            Err(e) => {
                log(&format!("[MQTT] Mat ket noi ({e}), thu lai sau 5s"));
                std::thread::sleep(Duration::from_secs(5));
            }
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    const TEST_KEY: [u8; 16] = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15];

    fn hex(s: &str) -> Vec<u8> {
        (0..s.len()).step_by(2).map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap()).collect()
    }

    fn sample() -> AccessEvent {
        AccessEvent { device: 1, boot_id: 5, counter: 123, epoch: 1765500000, time_valid: true,
                      user: Some(2), method: 1, result: 1, door: 1, reason: 0 }
    }

    fn seal(aes: &Aes128Gcm, ev: &AccessEvent) -> Vec<u8> {
        let mut iv = Vec::new();
        for v in [ev.device, ev.boot_id, ev.counter] {
            iv.extend_from_slice(&v.to_le_bytes());
        }
        let mut msg = 1765500001u32.to_le_bytes().to_vec();
        msg.extend_from_slice(&iv);
        msg.extend(aes.encrypt(Nonce::from_slice(&iv), ev.encode_to_vec().as_slice()).unwrap());
        msg
    }

    /// Goi that do code C cua STM32 (comm_seal.c + aes_gcm.c) tao ra voi TEST_KEY.
    #[test]
    fn opens_packets_sealed_by_stm32_code() {
        let aes = Aes128Gcm::new(&TEST_KEY.into());
        let mut msg = 1765500001u32.to_le_bytes().to_vec();
        msg.extend(hex("01000000050000007b000000ac5f66234038418aab18d301254803ef966e9819a1d56402e571238d6f7bab39a06ca247236f"));
        assert_eq!(open_event(&aes, &msg).unwrap(), (1765500001, sample()));

        let mut msg = 0u32.to_le_bytes().to_vec();
        msg.extend(hex("010000000600000001000000b7b71d096741cd791e66cf806b2dce27d41e86f31dd5d0249a6802a6"));
        let (_, ev) = open_event(&aes, &msg).unwrap();
        assert_eq!((ev.boot_id, ev.counter, ev.user, ev.method, ev.result, ev.reason, ev.time_valid),
                   (6, 1, None, 3, 2, 14, false));
    }

    #[test]
    fn rejects_tampering_replay_and_old_events() {
        let aes = Aes128Gcm::new(&TEST_KEY.into());
        let store = Store::open(":memory:").unwrap();
        let msg = seal(&aes, &sample());
        assert_eq!(handle(&aes, &store, &msg).unwrap(), Outcome::New);
        assert_eq!(handle(&aes, &store, &msg).unwrap(), Outcome::Replay);      // gui lai y nguyen
        let mut bad = msg.clone();
        bad[8] ^= 1;                                                           // sua boot ID trong header
        assert_eq!(handle(&aes, &store, &bad).unwrap(), Outcome::Bad);
        assert_eq!(open_event(&aes, &msg[..30]), Err(OpenError::Short(30)));

        let next = AccessEvent { counter: 124, user: None, ..sample() };
        assert_eq!(handle(&aes, &store, &seal(&aes, &next)).unwrap(), Outcome::New);
        let old = AccessEvent { counter: 100, ..sample() };
        assert_eq!(handle(&aes, &store, &seal(&aes, &old)).unwrap(), Outcome::Replay);
        let reboot = AccessEvent { boot_id: 6, counter: 1, ..sample() };          // STM32 khoi dong lai
        assert_eq!(handle(&aes, &store, &seal(&aes, &reboot)).unwrap(), Outcome::New);

        let rows = store.unsent(10).unwrap();
        let ids: Vec<_> = rows.iter().map(|r| (r.boot, r.counter)).collect();
        assert_eq!(ids, [(0, 1), (0, 2), (5, 123), (5, 124), (6, 1)]);          // 2 canh bao phat lai
        assert!(rows[..2].iter().all(|r| (r.method, r.result, r.reason) == (3, 2, REASON_REPLAY)));
        assert_eq!(store.latest_boot(1).unwrap(), Some(6));
        // = Comm_EncodeLog (C) + rx_epoch
        assert_eq!(sheet_record(&rows[2]).to_vec(),
                   hex("010000007b0000000500000060643b69020001010100010061643b69"));
        assert_eq!(sheet_record(&rows[3])[16..18], [0xFF, 0xFF]);                 // khong co nguoi
        store.mark_sent(&rows[..1]).unwrap();
        assert_eq!(store.unsent(10).unwrap().len(), 4);
    }

    #[test]
    fn parses_key_header() {
        let h = "#define COMM_AES_KEY        { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, \
                 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F }\n#define COMM_SEAL_HDR 12U";
        assert_eq!(parse_key(h, "COMM_AES_KEY").unwrap(), TEST_KEY);
        assert!(parse_key(h, "COMM_AES_KEY_DOWN").is_err());
        assert!(parse_key("#define COMM_AES_KEY { 0x00 }", "COMM_AES_KEY").is_err());
        let both = format!("#define COMM_AES_KEY_DOWN {{ {} }}\n{h}", ["0x11"; 16].join(", "));
        assert_eq!(parse_key(&both, "COMM_AES_KEY").unwrap(), TEST_KEY);              // khong nham _DOWN
        assert_eq!(parse_key(&both, "COMM_AES_KEY_DOWN").unwrap(), [0x11; 16]);
    }
}
