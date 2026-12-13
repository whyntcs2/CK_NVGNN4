//! Dieu khien tu xa (de cuong muc 3 "Dieu khien tu xa" + "Chong tan cong phat lai").
//!
//! Lenh: go tren terminal cua Edge -> Command Protobuf -> AES-128-GCM khoa chieu xuong
//!   -> MQTT door/<id>/cmd (QoS 1) -> ESP32 chuyen nguyen -> STM32 kiem tra tag, boot ID, bo dem.
//!   Payload = IV 12 (device LE4 | boot STM32 LE4 | counter LE3 | 0xFE) + ban ma + tag 16.
//!   counter tang ngat, luu trong SQLite (meta "cmd_counter") nen khong lap lai khi Edge chay lai.
//! Ket qua / trang thai: STM32 ma hoa bang khoa chieu len, bo cuc nhu su kien, AAD = loai khung
//!   door/<id>/cmd_result (14): CommandResult        door/<id>/status (15, retained): DoorStatus
//! Lenh "phatlai" gui lai NGUYEN VAN ban lenh vua gui = gia lap ke tan cong bat goi tren broker.

use std::collections::HashMap;
use std::io::BufRead;
use std::sync::{Arc, Mutex};

use aes_gcm::aead::{Aead, Payload};
use aes_gcm::{Aes128Gcm, Nonce};
use prost::Message;
use rumqttc::{Client, QoS};

use crate::door::{Command, CommandResult, DoorStatus};
use crate::{log, Store, SEAL_HDR, SEAL_TAG};

const CMD_INDEX: u8 = 0xFE; // = COMM_SEAL_CMD_INDEX
pub const FRAME_CMD_RESULT: u8 = 14; // = COMM_CMD_RESULT
pub const FRAME_LOCK_STATUS: u8 = 15; // = COMM_LOCK_STATUS
const COUNTER_MAX: u32 = (1 << 24) - 1; // counter nam trong 3 byte IV

const CMD_NAMES: [&str; 4] = ["?", "mo cua", "xoa nguoi", "xoa van tay"];
const STATUS_TEXT: [&str; 5] = [
    "XONG",
    "TU CHOI: khoa dang tam khoa",
    "TU CHOI: PHAT LAI (bo dem cu / boot cu)",
    "TU CHOI: lenh sai",
    "THAT BAI (khoa dang ban: nhap PIN / menu / OTA, hoac loi cam bien)",
];
pub const STATUS_REPLAY: i32 = 2; // = CMD_REJECT_REPLAY

/// Lenh -> payload MQTT (IV + ban ma + tag).
pub fn seal_command(aes: &Aes128Gcm, device: u32, boot: u32, counter: u32, kind: i32, user: u32) -> Vec<u8> {
    let mut iv = [0u8; SEAL_HDR];
    iv[0..4].copy_from_slice(&device.to_le_bytes());
    iv[4..8].copy_from_slice(&boot.to_le_bytes());
    iv[8..11].copy_from_slice(&counter.to_le_bytes()[..3]);
    iv[11] = CMD_INDEX;
    let cmd = Command { device, boot_id: boot, counter, r#type: kind, user };
    let mut out = iv.to_vec();
    out.extend(aes.encrypt(Nonce::from_slice(&iv), cmd.encode_to_vec().as_slice()).expect("aes-gcm"));
    out
}

/// Payload chieu len (ket qua / trang thai) -> (device, boot, counter cua IV, Protobuf ro).
/// AAD = loai khung: ban tin loai nay khong mo duoc nhu loai kia.
pub fn open_up(aes: &Aes128Gcm, frame: u8, msg: &[u8]) -> Result<(u32, u32, u32, Vec<u8>), &'static str> {
    if msg.len() <= SEAL_HDR + SEAL_TAG {
        return Err("ban tin qua ngan");
    }
    let (iv, body) = msg.split_at(SEAL_HDR);
    let plain = aes
        .decrypt(Nonce::from_slice(iv), Payload { msg: body, aad: &[frame] })
        .map_err(|_| "sai tag (gia mao / sai khoa)")?;
    let le = |at: usize| u32::from_le_bytes([iv[at], iv[at + 1], iv[at + 2], iv[at + 3]]);
    Ok((le(0), le(4), le(8), plain))
}

fn describe_status(s: &DoorStatus) -> String {
    let lock = match s.lock {
        0 => "binh thuong".to_string(),
        1 => format!("TAM KHOA (con {}s)", s.lock_seconds_left),
        2 => "dang cap nhat firmware".to_string(),
        _ => "?".to_string(),
    };
    format!("khoa {lock} | cua {} | cam bien {} | {} mau van tay | firmware v{}",
            if s.door_open { "MO" } else { "dong" }, if s.sensor_ok { "OK" } else { "LOI" },
            s.fingerprints, s.firmware)
}

#[derive(Default)]
struct State {
    boot: Option<u32>,                // boot ID STM32 moi nhat thay tren trang thai / ket qua
    status: Option<(u32, u32)>,       // (boot, counter) cua DoorStatus moi nhat
    sent: HashMap<u32, (i32, u32)>,   // counter -> (loai lenh, ID) da gui trong lan chay nay
    last: Option<Vec<u8>>,            // ban lenh vua gui (cho "phatlai")
    shown: String,                    // dong trang thai vua in (ban dinh ky 60s giong het thi khong in lai)
}

pub struct Remote {
    aes_up: Aes128Gcm,
    aes_down: Aes128Gcm,
    device: u32,
    state: Mutex<State>,
}

impl Remote {
    pub fn new(aes_up: Aes128Gcm, aes_down: Aes128Gcm, device: u32) -> Remote {
        Remote { aes_up, aes_down, device, state: Mutex::default() }
    }

    fn see_boot(&self, boot: u32) {
        let mut st = self.state.lock().unwrap();
        st.boot = Some(st.boot.map_or(boot, |b| b.max(boot)));
    }

    /// door/<id>/cmd_result. Lenh bi STM32 tu choi vi phat lai -> ghi canh bao len Sheet.
    pub fn on_result(&self, store: &Store, msg: &[u8]) -> rusqlite::Result<()> {
        let r = match open_up(&self.aes_up, FRAME_CMD_RESULT, msg)
            .and_then(|(device, boot, _, plain)| {
                let r = CommandResult::decode(plain.as_slice()).map_err(|_| "Protobuf hong")?;
                if r.device != device { return Err("header khac noi dung da ma hoa"); }
                Ok((boot, r))
            }) {
            Ok((boot, r)) => { self.see_boot(boot); r }
            Err(e) => { log(&format!("[LENH] BO ket qua hong / gia mao: {e}")); return Ok(()); }
        };
        let what = self.state.lock().unwrap().sent.get(&r.counter).copied();
        let what = what.map_or("lenh khong do Edge nay gui".to_string(),
                               |(k, u)| format!("{} {}", CMD_NAMES.get(k as usize).unwrap_or(&"?"),
                                                if k == 1 { String::new() } else { format!("ID {u}") }));
        log(&format!("[LENH] #{} ({}) -> {}", r.counter, what.trim_end(),
                     STATUS_TEXT.get(r.status as usize).unwrap_or(&"?")));
        if r.status == STATUS_REPLAY {
            store.add_warning(r.device)?;
            log("[LENH] Da ghi canh bao PHAT LAI len Sheet");
        }
        Ok(())
    }

    /// door/<id>/status (retained). Trang thai cu hon ban da co (phat lai) bi bo.
    pub fn on_status(&self, msg: &[u8]) {
        let (device, boot, counter, plain) = match open_up(&self.aes_up, FRAME_LOCK_STATUS, msg) {
            Ok(x) => x,
            Err(e) => { log(&format!("[TRANG THAI] BO ban tin hong / gia mao: {e}")); return; }
        };
        let Ok(s) = DoorStatus::decode(plain.as_slice()) else {
            log("[TRANG THAI] BO: Protobuf hong");
            return;
        };
        if s.device != device {
            log("[TRANG THAI] BO: header khac noi dung da ma hoa");
            return;
        }
        let line = format!("[TRANG THAI] thiet bi {device}, boot {boot}: {}", describe_status(&s));
        let changed = {
            let mut st = self.state.lock().unwrap();
            match st.status {
                Some(last) if (boot, counter) == last => return,     // retained nhan lai khi noi lai
                Some(last) if (boot, counter) < last => {
                    log(&format!("[TRANG THAI] BO ban cu (boot {boot}, so {counter}): phat lai"));
                    return;
                }
                _ => st.status = Some((boot, counter)),
            }
            if st.shown == line { false } else { st.shown = line.clone(); true }
        };
        self.see_boot(boot);
        if changed {
            log(&line);
        }
    }

    /// Boot ID dung cho lenh: moi nhat giua trang thai / ket qua va su kien trong SQLite.
    fn boot(&self, store: &Store) -> Option<u32> {
        let db = store.latest_boot(self.device).ok().flatten();
        let seen = self.state.lock().unwrap().boot;
        db.max(seen)
    }

    /// 1 dong lenh -> payload can gui (None: in huong dan / loi).
    fn command(&self, store: &Store, line: &str) -> Result<Option<Vec<u8>>, String> {
        let words: Vec<&str> = line.split_whitespace().collect();
        let (kind, user) = match words.as_slice() {
            [] => return Ok(None),
            ["mo"] => (1, 0),
            ["xoa", id] | ["xoavt", id] => {
                let id: u32 = id.parse().map_err(|_| format!("ID sai: {id}"))?;
                (if words[0] == "xoa" { 2 } else { 3 }, id)
            }
            ["phatlai"] => {
                let last = self.state.lock().unwrap().last.clone();
                return last.map(Some).ok_or("chua gui lenh nao de phat lai".to_string());
            }
            _ => return Err("lenh: mo | xoa <ID> | xoavt <ID> | phatlai".to_string()),
        };
        let boot = self.boot(store).ok_or("chua biet boot ID cua STM32 (chua nhan su kien / trang thai nao)")?;
        let counter = store.meta("cmd_counter").map_err(|e| e.to_string())?.unwrap_or(0) + 1;
        if counter > COUNTER_MAX {
            return Err("het counter lenh (2^24): doi khoa chieu xuong".to_string());
        }
        store.set_meta("cmd_counter", counter).map_err(|e| e.to_string())?;     // luu TRUOC khi gui
        let msg = seal_command(&self.aes_down, self.device, boot, counter, kind, user);
        let mut st = self.state.lock().unwrap();
        st.sent.insert(counter, (kind, user));
        st.last = Some(msg.clone());
        Ok(Some(msg))
    }

    /// Doc lenh tu terminal (stdin) va gui len door/<id>/cmd.
    pub fn console(self: Arc<Self>, store: Arc<Store>, client: Client, topic: String) {
        log(&format!("[LENH] Go lenh roi Enter: mo | xoa <ID> | xoavt <ID> | phatlai   (gui toi {topic})"));
        for line in std::io::stdin().lock().lines() {
            let Ok(line) = line else { break };
            match self.command(&store, line.trim()) {
                Ok(Some(msg)) => match client.publish(&topic, QoS::AtLeastOnce, false, msg) {
                    Ok(()) => log(&format!("[LENH] Da gui \"{}\"", line.trim())),
                    Err(e) => log(&format!("[LENH] Gui loi: {e}")),
                },
                Ok(None) => {}
                Err(e) => log(&format!("[LENH] {e}")),
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use aes_gcm::KeyInit;

    const KEY: [u8; 16] = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15];

    #[test]
    fn command_layout_and_counter_persist() {
        let aes = Aes128Gcm::new(&KEY.into());
        let msg = seal_command(&aes, 1, 376, 0x0A0B0C, 2, 7);
        assert_eq!(&msg[..12], &[1, 0, 0, 0, 0x78, 1, 0, 0, 0x0C, 0x0B, 0x0A, 0xFE]);
        let plain = aes.decrypt(Nonce::from_slice(&msg[..12]), &msg[12..]).unwrap();
        assert_eq!(Command::decode(plain.as_slice()).unwrap(),
                   Command { device: 1, boot_id: 376, counter: 0x0A0B0C, r#type: 2, user: 7 });

        let store = Store::open(":memory:").unwrap();
        let remote = Remote::new(Aes128Gcm::new(&KEY.into()), Aes128Gcm::new(&KEY.into()), 1);
        assert!(remote.command(&store, "mo").is_err());                  // chua biet boot
        remote.see_boot(376);
        let a = remote.command(&store, "mo").unwrap().unwrap();
        let b = remote.command(&store, "xoavt 3").unwrap().unwrap();
        assert_eq!((&a[8..11], &b[8..11]), (&[1u8, 0, 0][..], &[2u8, 0, 0][..]));
        assert_eq!(remote.command(&store, "phatlai").unwrap().unwrap(), b); // gui lai y nguyen
        assert!(remote.command(&store, "xoa abc").is_err());
        assert_eq!(store.meta("cmd_counter").unwrap(), Some(2));
    }

    fn hex(s: &str) -> Vec<u8> {
        (0..s.len()).step_by(2).map(|i| u8::from_str_radix(&s[i..i + 2], 16).unwrap()).collect()
    }

    /// Goi that do comm_seal.c + comm_pb.c cua STM32 tao (KEY, boot 9, so dem 5 / 6).
    #[test]
    fn opens_result_and_status_sealed_by_stm32_code() {
        let aes = Aes128Gcm::new(&KEY.into());
        let (_, boot, _, plain) = open_up(&aes, FRAME_CMD_RESULT,
            &hex("010000000900000005000000d0cce3419e5029881c3a7b19ebd84ff95687a508084c")).unwrap();
        assert_eq!((boot, CommandResult::decode(plain.as_slice()).unwrap()),
                   (9, CommandResult { device: 1, counter: 4, status: STATUS_REPLAY }));
        let (_, _, counter, plain) = open_up(&aes, FRAME_LOCK_STATUS,
            &hex("010000000900000006000000af801ad300f2aa52f95f20dd868024b869fe6317194096d6b04a9916b0")).unwrap();
        assert_eq!((counter, DoorStatus::decode(plain.as_slice()).unwrap()),
                   (6, DoorStatus { device: 1, lock: 1, lock_seconds_left: 287, door_open: false,
                                    sensor_ok: true, fingerprints: 3, firmware: 6 }));
    }

    #[test]
    fn up_messages_are_bound_to_their_frame_type() {
        let aes = Aes128Gcm::new(&KEY.into());
        let mut iv = [0u8; 12];
        iv[0] = 1;
        iv[4] = 9;
        iv[8] = 5;
        let r = CommandResult { device: 1, counter: 4, status: STATUS_REPLAY };
        let mut msg = iv.to_vec();
        msg.extend(aes.encrypt(Nonce::from_slice(&iv),
                               Payload { msg: &r.encode_to_vec(), aad: &[FRAME_CMD_RESULT] }).unwrap());
        let (device, boot, counter, plain) = open_up(&aes, FRAME_CMD_RESULT, &msg).unwrap();
        assert_eq!((device, boot, counter), (1, 9, 5));
        assert_eq!(CommandResult::decode(plain.as_slice()).unwrap(), r);
        assert!(open_up(&aes, FRAME_LOCK_STATUS, &msg).is_err());          // doi loai -> sai tag

        let store = Store::open(":memory:").unwrap();
        let remote = Remote::new(Aes128Gcm::new(&KEY.into()), Aes128Gcm::new(&KEY.into()), 1);
        remote.on_result(&store, &msg).unwrap();
        assert_eq!(store.unsent(10).unwrap()[0].reason, crate::REASON_REPLAY);  // canh bao len Sheet
        assert_eq!(remote.state.lock().unwrap().boot, Some(9));
    }
}
