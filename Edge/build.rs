// Sinh kieu Rust tu ../proto/door.proto (cung 1 file voi nanopb phia STM32).
// protoc di kem crate protoc-bin-vendored: khong phai cai protoc rieng.
fn main() {
    std::env::set_var("PROTOC", protoc_bin_vendored::protoc_bin_path().expect("protoc"));
    prost_build::compile_protos(&["../proto/door.proto"], &["../proto"]).expect("door.proto");
    println!("cargo:rerun-if-changed=../proto/door.proto");
}
