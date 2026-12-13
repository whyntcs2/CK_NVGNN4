//! Nen (heatshrink) + ky (ECDSA P-256) firmware STM32 de nap qua ESP32 (OTA).
//!
//!   cargo run --release --bin fwsign -- keygen <khoa_ky.key> <fw_pubkey.h>
//!   cargo run --release --bin fwsign -- sign <khoa_ky.key> <firmware.bin> <firmware.sfw> [comm_config.h]
//!
//! Goi .sfw (ESP32 kiem tra trong ota.cpp, phai khop tung byte):
//!   [0..4)    "DLFW"
//!   [4..8)    dinh dang 1 | window_sz2 10 | lookahead_sz2 4 | 0
//!   [8..12)   version firmware LE (= COMM_FIRMWARE_VERSION, ESP32 chan ha cap)
//!   [12..16)  so byte firmware goc LE
//!   [16..20)  so byte da nen LE
//!   [20..52)  SHA-256 firmware goc
//!   [52..116) chu ky ECDSA P-256 (r || s) tren SHA-256 cua [0..52)
//!   [116..)   firmware nen heatshrink
//! Chu ky phu header, header chua hash firmware goc: sua 1 byte bat ky -> ESP32 tu choi.

use p256::ecdsa::{signature::Signer, Signature, SigningKey, VerifyingKey};
use sha2::{Digest, Sha256};

const MAGIC: &[u8; 4] = b"DLFW";
const FORMAT: u8 = 1;
const WINDOW: u8 = 10; // cua so 1 KB: ESP32 giai nen voi bo dem tinh nho
const LOOKAHEAD: u8 = 4;
const SIGNED: usize = 52;
const HEADER: usize = SIGNED + 64;
const APP_MAX: usize = 60 * 1024; // = STM_APP_BYTES / COMM_APP_BYTES

fn hs_config() -> heatshrink::Config {
    heatshrink::Config::new(WINDOW, LOOKAHEAD).expect("tham so heatshrink")
}

/// Lay COMM_FIRMWARE_VERSION tu comm_config.h (dung so STM32 bao trong HELLO).
fn read_version(text: &str) -> Result<u32, String> {
    let line = text
        .lines()
        .find(|l| l.trim_start().starts_with("#define COMM_FIRMWARE_VERSION"))
        .ok_or("khong thay COMM_FIRMWARE_VERSION")?;
    let num = line.split_whitespace().nth(2).ok_or("thieu so version")?;
    num.trim_end_matches(['U', 'L', 'u', 'l']).parse().map_err(|_| format!("version sai: {num}"))
}

fn package(key: &SigningKey, fw: &[u8], version: u32) -> Result<Vec<u8>, String> {
    if fw.len() < 8 || fw.len() > APP_MAX {
        return Err(format!("firmware {} byte, phai tu 8 den {APP_MAX}", fw.len()));
    }
    let mut buf = vec![0u8; fw.len() * 2 + 64]; // du ca khi khong nen duoc (9 bit / byte)
    let comp = heatshrink::encode(fw, &mut buf, &hs_config()).map_err(|e| format!("nen loi: {e:?}"))?;
    let mut out = Vec::with_capacity(HEADER + comp.len());
    out.extend_from_slice(MAGIC);
    out.extend_from_slice(&[FORMAT, WINDOW, LOOKAHEAD, 0]);
    out.extend_from_slice(&version.to_le_bytes());
    out.extend_from_slice(&(fw.len() as u32).to_le_bytes());
    out.extend_from_slice(&(comp.len() as u32).to_le_bytes());
    out.extend_from_slice(&Sha256::digest(fw));
    let sig: Signature = key.sign(&out[..SIGNED]); // RFC 6979 + SHA-256
    out.extend_from_slice(&sig.to_bytes());
    out.extend_from_slice(comp);
    Ok(out)
}

fn load_key(path: &str) -> Result<SigningKey, String> {
    let text = std::fs::read_to_string(path).map_err(|e| format!("Khong doc duoc {path}: {e}"))?;
    let hex = text.trim();
    let bytes: Vec<u8> = (0..hex.len())
        .step_by(2)
        .map(|i| hex.get(i..i + 2).and_then(|h| u8::from_str_radix(h, 16).ok()))
        .collect::<Option<_>>()
        .ok_or("khoa ky sai dinh dang")?;
    SigningKey::from_slice(&bytes).map_err(|_| "khoa ky sai".to_string())
}

fn pubkey_header(key: &SigningKey) -> String {
    let point = VerifyingKey::from(key).to_encoded_point(false);
    let bytes: Vec<String> = point.as_bytes().iter().map(|b| format!("0x{b:02X}")).collect();
    let rows: Vec<String> = bytes.chunks(13).map(|c| format!("    {},", c.join(", "))).collect();
    format!(
        "#ifndef FW_PUBKEY_H\n#define FW_PUBKEY_H\n\n\
         /* Khoa CONG ECDSA P-256 (dang khong nen 04 || X || Y) de ESP32 kiem tra goi .sfw.\n \
         * Sinh bang: fwsign keygen. Khoa BI MAT tuong ung chi nam tren may ky, khong chep vao ESP32. */\n\
         static const unsigned char FW_PUBKEY[65] = {{\n{}\n}};\n\n#endif /* FW_PUBKEY_H */\n",
        rows.join("\n")
    )
}

fn run(args: &[String]) -> Result<(), String> {
    match args {
        [cmd, key_out, header_out] if cmd == "keygen" => {
            if std::path::Path::new(key_out).exists() {
                return Err(format!("{key_out} da ton tai: khong ghi de khoa cu (xoa tay neu that su muon doi khoa)"));
            }
            let key = SigningKey::random(&mut rand_core::OsRng);
            let hex: String = key.to_bytes().iter().map(|b| format!("{b:02x}")).collect();
            std::fs::write(key_out, hex + "\n").map_err(|e| e.to_string())?;
            std::fs::write(header_out, pubkey_header(&key)).map_err(|e| e.to_string())?;
            println!("Da tao khoa ky {key_out} (BI MAT) va khoa cong {header_out} (chep vao ESP32 include/)");
            Ok(())
        }
        [cmd, key, bin, out, rest @ ..] if cmd == "sign" && rest.len() <= 1 => {
            let cfg = rest.first().map_or("../include/comm_config.h", String::as_str);
            let version = read_version(&String::from_utf8_lossy(
                &std::fs::read(cfg).map_err(|e| format!("Khong doc duoc {cfg}: {e}"))?))?;
            let fw = std::fs::read(bin).map_err(|e| format!("Khong doc duoc {bin}: {e}"))?;
            let pkg = package(&load_key(key)?, &fw, version)?;
            std::fs::write(out, &pkg).map_err(|e| e.to_string())?;
            println!("Da ky {out}: firmware v{version}, {} byte -> nen con {} byte ({}%), goi {} byte",
                     fw.len(), pkg.len() - HEADER, (pkg.len() - HEADER) * 100 / fw.len(), pkg.len());
            Ok(())
        }
        _ => Err("Cach dung:\n  fwsign keygen <khoa_ky.key> <fw_pubkey.h>\n  \
                  fwsign sign <khoa_ky.key> <firmware.bin> <firmware.sfw> [comm_config.h]".into()),
    }
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if let Err(e) = run(&args) {
        eprintln!("{e}");
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use p256::ecdsa::signature::Verifier;

    fn firmware() -> Vec<u8> {
        // giong firmware that: bang vector + code lap lai nhieu
        let mut fw = vec![0x00, 0x50, 0x00, 0x20, 0x09, 0x01, 0x00, 0x08];
        for i in 0..20_000u32 {
            fw.push((i % 7) as u8 * 0x11);
        }
        fw
    }

    #[test]
    fn package_is_signed_compressed_and_tamper_evident() {
        let key = SigningKey::from_slice(&[0x42; 32]).unwrap();
        let fw = firmware();
        let pkg = package(&key, &fw, 5).unwrap();
        assert_eq!(&pkg[..4], b"DLFW");
        assert_eq!(u32::from_le_bytes(pkg[8..12].try_into().unwrap()), 5);
        let comp_len = u32::from_le_bytes(pkg[16..20].try_into().unwrap()) as usize;
        assert_eq!(pkg.len(), HEADER + comp_len);
        assert!(comp_len < fw.len() / 2);

        let sig = Signature::from_slice(&pkg[SIGNED..HEADER]).unwrap();
        VerifyingKey::from(&key).verify(&pkg[..SIGNED], &sig).unwrap();
        let mut bad = pkg.clone();
        bad[8] = 6; // doi version
        assert!(VerifyingKey::from(&key).verify(&bad[..SIGNED], &sig).is_err());

        let mut out = vec![0u8; APP_MAX];
        let raw = heatshrink::decode(&pkg[HEADER..], &mut out, &hs_config()).unwrap();
        assert_eq!(raw, &fw[..]);
        assert_eq!(&pkg[20..52], Sha256::digest(&fw).as_slice());
    }

    #[test]
    fn reads_version_and_rejects_bad_sizes() {
        assert_eq!(read_version("#define COMM_FIRMWARE_VERSION   5UL /* x */").unwrap(), 5);
        assert!(read_version("#define OTHER 1").is_err());
        let key = SigningKey::from_slice(&[0x42; 32]).unwrap();
        assert!(package(&key, &[0; 4], 1).is_err());
        assert!(package(&key, &vec![0; APP_MAX + 1], 1).is_err());
        assert!(pubkey_header(&key).contains("FW_PUBKEY[65]"));
    }
}
