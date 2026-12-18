# LockScope — Hệ thống Khóa cửa Vân tay & Giám sát từ xa (`CK_NVGNN4`)

## 1. Giới thiệu dự án

**LockScope** là hệ thống khóa cửa thông minh kết hợp xác thực sinh trắc học (vân tay + mã PIN) với giám sát, điều khiển từ xa và cập nhật firmware không dây (OTA) có chữ ký số. Toàn bộ dữ liệu nhạy cảm được mã hóa đầu cuối (End-to-End) giữa vi điều khiển khóa cửa và phần mềm quản trị trên máy tính; gateway Wi-Fi và MQTT broker chỉ đóng vai trò trung chuyển gói tin đã mã hóa.

### Kiến trúc 3 tầng

```text
[STM32F103C8 + FreeRTOS]  <── UART (115200 bps, CRC16) ──>  [ESP32-C3 Super Mini]  <── MQTT TLS (8883) ──>  [LockScope Edge (PC)]
  • AS608, Keypad 4×4                                         • Wi-Fi + NTP                                    • GUI CustomTkinter / CLI
  • OLED 128×64, Servo, Buzzer                                • Đệm log LittleFS (2000 bản ghi)                • Giải mã AES-128-GCM + Protobuf
  • AES-128-GCM + Nanopb                                      • Web Server OTA (Digest Auth + ECDSA P-256)     • SQLite + Xuất CSV + Nạp OTA
                                                              • OLED 0.42" 72×40 trạng thái
```

### Cấu trúc thư mục

| Thư mục / File | Vai trò |
| :--- | :--- |
| `STM32/` | Firmware điều khiển khóa cửa trên **STM32F103C8** (CMSIS + StdPeriph + FreeRTOS + Nanopb), giới hạn vùng ứng dụng 59 KB (`stm32f103c8_59k.ld`), dành 5 trang Flash cuối cho dữ liệu bền vững. |
| `STM32-bootloader/` | Firmware gateway & bộ nạp OTA trên **ESP32-C3 Super Mini** (Arduino/PlatformIO): cầu nối UART–MQTT TLS, đệm log LittleFS, đồng bộ NTP, màn hình OLED 72×40 và nạp ROM bootloader STM32 qua BOOT0/NRST. |
| `edge/` | Phần mềm **LockScope** (Python 3 + CustomTkinter + SQLite), hỗ trợ chế độ giao diện desktop, chế độ CLI, công cụ ký firmware `fwsign.py` và script đóng gói `LockScope.exe`. |
| `shared/comm_protocol/` | Thư viện giao thức khung truyền UART (đóng gói/tách khung, CRC-16, CRC-32) dùng chung cho cả `STM32` và `STM32-bootloader`. |
| `package_release.ps1` | Script PowerShell đóng gói mã nguồn sạch ra file `.zip`, tự động loại bỏ file bí mật và build artifacts. |

---

## 2. Tính năng

### Trên thiết bị khóa cửa (STM32F103C8)
- **Xác thực đa phương thức**: Mở cửa bằng vân tay (**AS608**, hỗ trợ quản lý tối đa 32 người dùng gắn PIN từ ID `0`–`31`) hoặc mã **PIN 4 chữ số** riêng cho từng ID; tự động chuyển sang nhập PIN nếu quét sai vân tay 3 lần liên tiếp.
- **Chống dò mật khẩu bền vững qua mất điện**: Nhập sai PIN 3 lần sẽ tạm khóa hệ thống **5 phút** và bật còi cảnh báo. Trạng thái khóa, số lần sai PIN và bảng PIN được lưu trên Flash nội (cơ chế ping-pong có CRC) nên không bị xóa khi ngắt nguồn. Trong lúc tạm khóa, có thể nhập PIN Admin để gỡ khóa ngay (nhập sai PIN Admin 3 lần sẽ khóa bàn phím và đếm lại 5 phút).
- **Quản trị trực tiếp trên khóa**: Menu bảo vệ bằng PIN Admin cho phép thêm người dùng (đăng ký vân tay 2 lần + đặt PIN không trùng), xóa người dùng (vân tay + PIN), đăng ký lại vân tay, tra cứu ID/tên từ vân tay, đổi PIN và xem chẩn đoán FreeRTOS (Heap/Stack).
- **Hiển thị & phản hồi trực quan**: Màn hình **OLED SSD1306 128×64** hiển thị hướng dẫn, tên người dùng (đồng bộ từ Edge), trạng thái Wi-Fi/ESP32 và số mẫu vân tay; điều khiển **Servo** chốt cửa (tự đóng sau 3 giây), còi **Buzzer** đa âm sắc, **LED PC13** báo nhịp và **Watchdog (IWDG)** giám sát treo task.

### Bảo mật & truyền thông
- **Mã hóa đầu cuối AES-128-GCM + Protobuf**: Sự kiện truy cập, trạng thái cửa, bảng tên và lệnh từ xa được tuần tự hóa bằng **Protobuf (Nanopb)** và mã hóa riêng biệt hai chiều (`COMM_AES_KEY` chiều lên, `COMM_AES_KEY_DOWN` chiều xuống).
- **Chống phát lại (Anti-Replay)**: Mỗi gói tin gắn `(device, boot_id, counter)` trong IV/payload; cả STM32 và Edge đều kiểm tra đơn điệu, từ chối và ghi cảnh báo khi phát hiện gói tin phát lại hoặc giả mạo.
- **Không mất log khi mất mạng**: ESP32-C3 đệm tối đa **2.000 sự kiện** vào hàng đợi bền vững trên **LittleFS**, tự động đẩy lên HiveMQ Cloud (MQTT QoS 1 qua TLS 8883) kèm Last Will (`door/01/online`) khi có kết nối trở lại.

### Cập nhật firmware không dây (OTA) qua ESP32-C3
- **Gói firmware `.sfw` nén & ký số**: Công cụ `fwsign.py` nén file `.bin` bằng **Heatshrink** và ký số bằng **ECDSA P-256 (SHA-256)**.
- **Xác thực nhiều lớp trước khi nạp**: Web server tích hợp trên ESP32-C3 yêu cầu **HTTP Digest Auth**, xác minh chữ ký số bằng khóa công khai (`fw_pubkey.h`), kiểm tra **chống hạ phiên bản** (`min_ver` lưu trong NVS), kiểm tra vector table của STM32F103 và bắt tay `OTA_PREPARE`/`OTA_READY` để đảm bảo cửa đang đóng và ở trạng thái chờ quét vân tay.
- **Nạp & kiểm chứng tự động**: ESP32-C3 tự điều khiển chân `BOOT0` và `NRST` đưa STM32 vào ROM Bootloader (USART1 8E1), xóa/ghi/đọc kiểm tra từng khối Flash; hỗ trợ chế độ **nạp cứu hộ (`?rescue=1`)** khi STM32 không phản hồi UART.

### Ứng dụng quản trị LockScope (PC — `edge/`)
- **Giao diện desktop hiện đại** (CustomTkinter, hỗ trợ giao diện Tối/Sáng) gồm 5 tab:
  1. **Tổng quan**: Trạng thái trực tuyến của MQTT/ESP32/STM32/AS608, trạng thái khóa, lượt mở gần nhất và thống kê nhanh.
  2. **Nhật ký truy cập**: Lưu trữ lịch sử trong **SQLite** (`events.db`), tìm kiếm theo tên/ID (hỗ trợ cả có dấu và không dấu), lọc theo loại sự kiện và **xuất file CSV (UTF-8 BOM)**.
  3. **Quản lý người dùng**: Gán/sửa/xóa tên hiển thị cho ID `0`–`31`, xem trước chuỗi ASCII tối đa 21 ký tự cho OLED STM32 và tự động đồng bộ qua MQTT retained (đã mã hóa).
  4. **Thiết bị & Hệ thống**: Theo dõi tình trạng từng thành phần và nhật ký hệ thống thời gian thực.
  5. **Nạp OTA**: Kiểm tra trạng thái ESP32-C3, tự dò `firmware.bin` / `comm_config.h`, ký tạo gói `.sfw` trực tiếp và nạp qua Wi-Fi với thanh tiến trình.
- **Điều khiển từ xa**: Hỗ trợ mở cửa từ xa (`mo`), xóa toàn bộ người dùng (`xoa <ID>`) hoặc chỉ xóa vân tay (`xoavt <ID>`) qua cả GUI và chế độ dòng lệnh (`--cli`).

---

## 3. Hướng dẫn sử dụng

### 3.1. Chuẩn bị môi trường
- **Firmware (STM32 & ESP32-C3)**: [VS Code](https://code.visualstudio.com/) + tiện ích mở rộng **PlatformIO IDE** (hoặc PlatformIO CLI `pio`), mạch nạp **CMSIS-DAP** cho lần nạp STM32 đầu tiên.
- **Phần mềm LockScope (`edge/`)**: Python 3.10+ (hoặc dùng bản đóng gói `LockScope.exe` trên Windows).
- **MQTT Broker**: Một cluster [HiveMQ Cloud](https://www.hivemq.com/mqtt-cloud-broker/) (TLS cổng `8883`) với 2 tài khoản truy cập riêng biệt (1 cho ESP32-C3, 1 cho Edge).

### 3.2. Kết nối phần cứng

#### Ngoại vi nối với STM32F103C8 (Blue Pill)
| Thiết bị | Chân STM32 | Ghi chú |
| :--- | :--- | :--- |
| Cảm biến vân tay **AS608** | `PB10` (TX), `PB11` (RX) | `USART3`, 57600 bps |
| Màn hình **OLED SSD1306 128×64** | `PB6` (SCL), `PB7` (SDA) | `I2C1`, địa chỉ `0x3C` |
| Bàn phím ma trận **4×4** | Hàng: `PA0`–`PA3`; Cột: `PA4`–`PA7` | Hàng Out_OD, Cột Pull-up |
| **Servo** chốt cửa | `PA8` | `TIM1_CH1`, PWM 50 Hz (1–2 ms) |
| Còi **Buzzer** | `PB4` | Cảnh báo / phản hồi thao tác |
| **LED** trạng thái | `PC13` | LED có sẵn trên Blue Pill |

#### Kết nối giữa ESP32-C3 Super Mini và STM32F103C8
| ESP32-C3 | STM32F103C8 | Chức năng |
| :--- | :--- | :--- |
| `GPIO3` (TX) | `PA10` (USART1 RX) | Truyền dữ liệu & nạp OTA (115200 bps) |
| `GPIO4` (RX) | `PA9` (USART1 TX) | Nhận dữ liệu & phản hồi bootloader |
| `GPIO7` | `BOOT0` | Chuyển chế độ ROM Bootloader (**rút jumper BOOT0, đặt BOOT1 = 0**) |
| `GPIO10` | `NRST` (`R`) | Reset STM32 (Open-Drain) |
| `GND` | `GND` | Chung mass |

> Màn hình OLED 0.42" 72×40 trên ESP32-C3 Super Mini sử dụng `GPIO5` (SDA) và `GPIO6` (SCL).

### 3.3. Cấu hình các file bí mật (bắt buộc trước khi build)

Các file chứa mật khẩu/khóa không được đưa lên Git; hãy tạo từ các file mẫu có sẵn:

1. **Khóa AES và PIN Admin cho STM32**:
   - Sao chép `STM32/include/comm_key.h.example` thành `STM32/include/comm_key.h`.
   - Đổi giá trị 16 byte ngẫu nhiên cho `COMM_AES_KEY`, `COMM_AES_KEY_DOWN` và đổi `CTRL_ADMIN_PIN` (đúng 4 phím, mặc định `"*123"`).
2. **Cặp khóa ký firmware OTA (ECDSA P-256)** (chỉ cần tạo 1 lần):
   ```powershell
   cd edge
   pip install -r requirements.txt
   python fwsign.py keygen ../STM32/keys/fw_sign.key ../STM32-bootloader/include/fw_pubkey.h
   ```
   > Giữ bí mật file `fw_sign.key`; chỉ nạp `fw_pubkey.h` vào ESP32-C3.
3. **Cấu hình Wi-Fi, MQTT và mật khẩu OTA cho ESP32-C3**:
   - Sao chép `STM32-bootloader/include/config.h.example` thành `STM32-bootloader/include/config.h`.
   - Điền `WIFI_SSID`, `WIFI_PASS`, `OTA_PASSWORD`, `MQTT_HOST`, `MQTT_USER`, `MQTT_PASS`.
4. **Cấu hình cho ứng dụng Edge (`LockScope`)**:
   - Sao chép `edge/config.example.ini` thành `edge/config.ini`.
   - Điền thông tin HiveMQ Cloud (tài khoản dành riêng cho Edge), giữ nguyên `key_file = ../STM32/include/comm_key.h` (hoặc trỏ tới đúng đường dẫn) và tùy chọn điền mục `[ota]` để nạp nhanh từ giao diện.

### 3.4. Biên dịch và nạp firmware lần đầu

- **Nạp STM32F103C8** (qua CMSIS-DAP):
  ```powershell
  cd STM32
  pio run -t upload
  ```
- **Nạp ESP32-C3 Super Mini** (qua cổng USB-C):
  ```powershell
  cd STM32-bootloader
  pio run -t upload
  pio device monitor
  ```
  Sau khi khởi động, màn hình OLED trên ESP32-C3 sẽ hiển thị trạng thái `WIFI`, `STM`, `MQTT`, số `LOG CHO` và luân phiên giờ NTP với **địa chỉ IP LAN** dùng cho OTA.

### 3.5. Chạy ứng dụng quản trị LockScope

- **Chạy giao diện desktop (GUI)**:
  ```powershell
  cd edge
  python edge.py
  ```
- **Chạy chế độ dòng lệnh (CLI không giao diện)**:
  ```powershell
  cd edge
  python edge.py --cli
  ```
  Các lệnh hỗ trợ trong terminal: `mo` (mở cửa), `xoa <ID>` (xóa vân tay + PIN), `xoavt <ID>` (chỉ xóa vân tay), `phatlai` (gửi lại gói lệnh gần nhất để kiểm thử chống phát lại).
- **Đóng gói thành file thực thi `LockScope.exe` (tùy chọn)**:
  ```powershell
  cd edge
  python -m pip install pyinstaller
  .\build_exe.ps1
  ```
  Khi chạy `LockScope.exe`, đặt file `config.ini` cùng thư mục với file `.exe`.

### 3.6. Thao tác trực tiếp trên bàn phím khóa cửa

- **Mở cửa bằng vân tay**: Đặt ngón tay trực tiếp lên cảm biến AS608 ở màn hình chính (`MOI DAT NGON TAY`).
- **Mở cửa bằng PIN**: Nhấn `*` → nhập 4 chữ số PIN (`C`: xóa nhập lại, `B`: thoát về quét vân tay).
- **Vào Menu quản trị**: Nhấn `D` → nhập PIN Admin 4 phím (mặc định `*123`):
  - `1`: Thêm người mới (quét vân tay 2 lần, sau đó đặt PIN 4 số).
  - `2`: Xóa người dùng (dùng `A`/`B` cuộn danh sách, `#` chọn & xác nhận xóa cả vân tay + PIN, `C`/`B` quay lại).
  - `3`: Làm lại vân tay cho ID đã tồn tại.
  - `4`: Tra cứu vân tay (đặt ngón tay để xem ID, trạng thái PIN và tên).
  - `5`: Đổi mã PIN cho ID đã chọn.
  - `0`: Xem thông số chẩn đoán RAM/Stack của FreeRTOS.
  - `B`: Thoát Menu.

### 3.7. Cập nhật firmware STM32 qua OTA (Wi-Fi)

1. Tăng số phiên bản `COMM_FIRMWARE_VERSION` trong `STM32/include/comm_config.h`, sau đó biên dịch file `.bin`:
   ```powershell
   cd STM32
   pio run
   ```
2. Đảm bảo khóa cửa đang ở màn hình chờ quét vân tay (không mở menu, không đang tạm khóa).
3. Thực hiện nạp bằng một trong hai cách:
   - **Cách 1 (Khuyên dùng — ngay trong LockScope)**: Mở tab **Nạp OTA**, nhập IP ESP32 (hiển thị trên OLED 0.42"), tài khoản/mật khẩu OTA → bấm **Kiểm tra ESP32** → chọn `firmware.bin`, `fw_sign.key` (hoặc file `.sfw` đã ký sẵn) → bấm **Nạp OTA qua Wi-Fi**.
   - **Cách 2 (Trình duyệt web)**: Ký gói thủ công bằng lệnh:
     ```powershell
     cd edge
     python fwsign.py sign ../STM32/keys/fw_sign.key ../STM32/.pio/build/genericSTM32F103C8/firmware.bin firmware.sfw
     ```
     Sau đó truy cập `http://<IP_ESP32>/`, đăng nhập tài khoản OTA và tải lên file `firmware.sfw`.
   - Nếu STM32 bị treo không phản hồi UART, tích chọn **Chế độ cứu hộ** (`?rescue=1`) để ESP32 cưỡng bức đưa STM32 vào ROM Bootloader và nạp lại.

### 3.8. Kiểm thử và đóng gói mã nguồn sạch

- **Chạy unit test cho phần `edge/`**:
  ```powershell
  cd edge
  python -m unittest discover -s tests
  ```
- **Đóng gói bản chia sẻ/nộp bài không chứa mật khẩu & file rác** (tại thư mục gốc):
  ```powershell
  .\package_release.ps1
  ```
  Script tạo file `NVGN_clean.zip` đã tự động loại trừ `*.key`, `comm_key.h`, `config.h`, `config.ini`, `events.db`, `*.exe` và thư mục build.
