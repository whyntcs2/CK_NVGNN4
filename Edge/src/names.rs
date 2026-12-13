//! Bang ten: Google Sheet (Apps Script ?a=users) -> ma hoa bang khoa chieu xuong
//! -> MQTT retained, MOI NGUOI 1 TOPIC <topic>/<ID> (door/01/users/0 .. door/01/users/31)
//! -> ESP32 chuyen nguyen xuong STM32 (khung USER).
//!
//! Payload = IV 12 | UserName Protobuf ma hoa | tag 16, voi
//! IV = device LE4 | boot ID hien tai cua STM32 LE4 | T LE3 | ID (bo cuc trong include/comm_key.h).
//!   T tang ngat moi lan gui (luu SQLite): STM32 chi nhan T moi hon ban da nhan cua ID do -> chong phat lai.
//!   Ten gan voi boot ID: STM32 khoi dong lai -> Edge thay boot moi -> gui lai ca 32 ID.
//!   Nguoi bi xoa khoi Sheet -> gui ten RONG (van ma hoa, co tag) thay cho xoa retained bang ban tin rong
//!   (ban tin rong khong co tag, ai cung gia duoc).

use std::sync::Arc;
use std::time::{Duration, Instant};

use aes_gcm::aead::Aead;
use aes_gcm::{Aes128Gcm, Nonce};
use prost::Message;
use rumqttc::{Client, QoS};

use crate::{door, log, Store};

pub const USER_MAX: usize = 32; // = COMM_USER_MAX: ID co ten 0..31
pub const NAME_MAX: usize = 16; // = COMM_NAME_MAX
const T_EPOCH: i64 = 1_767_225_600; // 01/01/2026 UTC: T khoi diem theo phut, khong lap lai du mat events.db

/// "OK\n<id>|<TEN>\n..." (Apps Script da bo dau, viet hoa) -> danh sach hop le voi STM32.
/// Dong sai / ID ngoai 0..31 bi bo qua; ID trung giu dong dau (giong ESP32 truoc day).
pub fn parse_users(body: &str) -> Option<Vec<(u16, String)>> {
    let mut lines = body.lines();
    if !lines.next()?.starts_with("OK") {
        return None;
    }
    let mut out: Vec<(u16, String)> = Vec::new();
    for line in lines {
        let Some((id, name)) = line.split_once('|') else { continue };
        let name = name.trim_end_matches('\r');
        let Ok(id) = id.trim().parse::<u16>() else { continue };
        let ok_name = !name.is_empty() && name.len() <= NAME_MAX && name.bytes().all(|b| (0x20..=0x7E).contains(&b));
        if usize::from(id) < USER_MAX && ok_name && !out.iter().any(|(i, _)| *i == id) {
            out.push((id, name.to_string()));
        }
    }
    Some(out)
}

/// Payload MQTT ten cua 1 ID ("" = xoa ten).
pub fn seal_name(aes: &Aes128Gcm, device: u32, boot: u32, t: u32, id: u8, name: &str) -> Vec<u8> {
    assert!(usize::from(id) < USER_MAX && t < 1 << 24);
    let mut iv = Vec::with_capacity(12);
    iv.extend_from_slice(&device.to_le_bytes());
    iv.extend_from_slice(&boot.to_le_bytes());
    iv.extend_from_slice(&t.to_le_bytes()[..3]);
    iv.push(id);
    let pb = door::UserName { id: u32::from(id), name: name.to_string() }.encode_to_vec();
    let ct = aes.encrypt(Nonce::from_slice(&iv), pb.as_slice()).expect("AES-GCM");
    iv.extend(ct);
    iv
}

/// Ten da gui cho tung ID: (boot, ten). None: chua gui tu luc Edge chay.
type Published = [Option<(u32, String)>; USER_MAX];

/// Cac ID can gui: ten khac ban da gui, hoac da gui cho boot khac. Ten "" = xoa.
fn changes(published: &Published, boot: u32, rows: &[(u16, String)]) -> Vec<(u8, String)> {
    (0..USER_MAX as u8)
        .filter_map(|id| {
            let want = rows.iter().find(|(i, _)| *i == u16::from(id)).map_or("", |(_, n)| n.as_str());
            let same = matches!(&published[usize::from(id)], Some((b, n)) if *b == boot && n == want);
            (!same).then(|| (id, want.to_string()))
        })
        .collect()
}

/// T moi: tang ngat so voi lan truoc (luu SQLite) va khong nho hon so phut tu 2026.
pub fn next_t(store: &Store, now_unix: i64) -> rusqlite::Result<u32> {
    let minutes = u32::try_from((now_unix - T_EPOCH) / 60).unwrap_or(0);
    let t = store.meta("names_t")?.map_or(0, |v| v + 1).max(minutes);
    assert!(t < 1 << 24, "T vuot 24 bit");
    store.set_meta("names_t", t)?;
    Ok(t)
}

fn fetch(url: &str, key: &str) -> Result<Vec<(u16, String)>, String> {
    let body = ureq::get(url)
        .timeout(Duration::from_secs(20))
        .query("k", key).query("a", "users")
        .call().map_err(|e| e.to_string())?
        .into_string().map_err(|e| e.to_string())?;
    parse_users(&body).ok_or_else(|| format!("Sheet tra loi: {}", body.chars().take(60).collect::<String>()))
}

/// Lay bang ten moi `period`; gui ten cua ID nao doi, hoac ca 32 ID khi STM32 co boot ID moi.
#[allow(clippy::too_many_arguments)]
pub fn worker(store: Arc<Store>, client: Client, aes: Aes128Gcm, device: u32, topic: String,
              url: String, key: String, period: Duration) {
    // Don goi ca bang kieu cu (1 topic) con retained tren broker
    if let Err(e) = client.publish(topic.as_str(), QoS::AtLeastOnce, true, Vec::new()) {
        log(&format!("[TEN] Khong xoa duoc retained cu tren {topic}: {e}"));
    }
    let mut rows: Option<Vec<(u16, String)>> = None;
    let mut fetched: Option<Instant> = None;
    let mut published: Published = Default::default();
    loop {
        if fetched.map_or(true, |t| t.elapsed() >= period) {
            fetched = Some(Instant::now());
            match fetch(&url, &key) {
                Ok(r) => rows = Some(r),
                Err(e) => log(&format!("[TEN] Lay bang ten loi ({e})")),
            }
        }
        let boot = store.latest_boot(device).unwrap_or_else(|e| {
            log(&format!("[TEN] Loi SQLite: {e}"));
            None
        });
        if let (Some(r), Some(boot)) = (&rows, boot) {
            let todo = changes(&published, boot, r);
            if !todo.is_empty() {
                match next_t(&store, chrono::Utc::now().timestamp()) {
                    Ok(t) => {
                        let mut sent = 0;
                        for (id, name) in &todo {
                            let msg = seal_name(&aes, device, boot, t, *id, name);
                            match client.publish(format!("{topic}/{id}"), QoS::AtLeastOnce, true, msg) {
                                Ok(()) => {
                                    published[usize::from(*id)] = Some((boot, name.clone()));
                                    sent += 1;
                                }
                                Err(e) => log(&format!("[TEN] Gui ID {id} loi ({e})")),
                            }
                        }
                        log(&format!("[TEN] Gui {sent} ban tin ten (moi nguoi 1 topic {topic}/<ID>) cho boot {boot}, \
                                      T = {t}, hien co {} nguoi", r.len()));
                    }
                    Err(e) => log(&format!("[TEN] Loi SQLite: {e}")),
                }
            }
        }
        std::thread::sleep(Duration::from_secs(2));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use aes_gcm::KeyInit;

    #[test]
    fn parses_like_esp32_did() {
        let rows = parse_users("OK\n0|TRAN NGUYEN NHAT TAN\r\n3|AN\n3|TRUNG ID\nx|SAI\n4|\n5|QUA DAI 17 KY TUX\n7|BINH\n40|NGOAI 0..31\n").unwrap();
        assert_eq!(rows, [(3, "AN".to_string()), (7, "BINH".to_string())]);   // dong 0: ten 20 ky tu > 16
        assert!(parse_users("Loi: sai khoa").is_none());
        assert_eq!(parse_users("OK").unwrap(), []);
    }

    #[test]
    fn seals_one_user_per_message_and_t_never_repeats() {
        let aes = Aes128Gcm::new(&[7u8; 16].into());
        let msg = seal_name(&aes, 1, 376, 0x123456, 7, "BINH");
        // IV: device 1, boot 376, T, ID 7; Protobuf id 2 byte + ten 2 + 4 chu; tag 16
        assert_eq!(&msg[..12], &[1, 0, 0, 0, 0x78, 1, 0, 0, 0x56, 0x34, 0x12, 7]);
        assert_eq!(msg.len(), 12 + 8 + 16);
        let plain = aes.decrypt(Nonce::from_slice(&msg[..12]), &msg[12..]).unwrap();
        assert_eq!(door::UserName::decode(plain.as_slice()).unwrap(), door::UserName { id: 7, name: "BINH".into() });
        assert_eq!(seal_name(&aes, 1, 376, 1, 7, "").len(), 12 + 2 + 16);     // xoa ten: chi con id
        assert_eq!(seal_name(&aes, 1, 376, 1, 0, "").len(), 12 + 16);         // ID 0 rong: 0 byte Protobuf

        let store = Store::open(":memory:").unwrap();
        let now = T_EPOCH + 600; // phut thu 10
        assert_eq!(next_t(&store, now).unwrap(), 10);
        assert_eq!(next_t(&store, now).unwrap(), 11);   // cung phut: van tang
        assert_eq!(next_t(&store, now + 3600).unwrap(), 70);
    }

    #[test]
    fn sends_only_changes_and_everything_on_new_boot() {
        let mut published: Published = Default::default();
        let rows = vec![(3u16, "AN".to_string()), (7, "BINH".to_string())];
        let all = changes(&published, 376, &rows);
        assert_eq!(all.len(), USER_MAX);                                         // lan dau: ca 32 ID
        assert_eq!((&all[3], &all[0]), (&(3, "AN".to_string()), &(0, String::new())));
        for (id, name) in all {
            published[usize::from(id)] = Some((376, name));
        }
        assert!(changes(&published, 376, &rows).is_empty());                     // khong doi: khong gui
        let rows2 = vec![(7u16, "BINH MOI".to_string())];                        // xoa ID 3, doi ID 7
        assert_eq!(changes(&published, 376, &rows2), [(3, String::new()), (7, "BINH MOI".to_string())]);
        assert_eq!(changes(&published, 377, &rows).len(), USER_MAX);              // STM32 khoi dong lai
    }
}
