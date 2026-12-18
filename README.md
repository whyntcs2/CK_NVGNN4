# CK_NVGNN4 · LockScope

Dashboard giám sát cửa cho [Development V2](https://github.com/whyntcs2/CK_NVGNN4/tree/c1ad35338cdc3c2d854d0b3b876d1a7f4785c791). Dashboard dùng chung tiến trình Edge, kết nối MQTT, bộ giải mã và bảng SQLite hiện có. Giữ nguyên firmware STM32, ESP32 trong thư mục STM32-bootloader và định dạng Protobuf.

## Chạy trên máy Edge

**Xem thử không cần phần cứng.** Sau khi tải nhánh về máy, mở [edge/dashboard.html](edge/dashboard.html) bằng trình duyệt từ ổ đĩa. Giữ tệp CSS và JS cùng thư mục. Chọn **Mô phỏng** ở góc phải để thử vân tay, PIN, mở từ xa, lỗi cảm biến, tạm khóa, trạng thái quá hạn và mất kết nối. Chế độ HTTP không dùng dữ liệu mẫu.

### Các màn hình

- **Tổng quan** hiển thị chế độ khóa, lệnh mở gần nhất và 5 hoạt động mới nhất. Chạm vào từng dòng để xem thời gian, phương thức và ID khi có dữ liệu.
- **Nhật ký** hỗ trợ tìm tên, ID, lọc kết quả và xuất CSV cho các sự kiện khớp trong 100 bản ghi gần nhất. Tệp có thể chứa tên và lịch sử cá nhân. Chỉ chia sẻ với người có quyền xem.
- **Thiết bị** cho biết nguồn dữ liệu của từng ngoại vi khi chạm vào thẻ. Biểu tượng chuông mở danh sách cảnh báo và các lượt thất bại. Biểu tượng trăng hoặc mặt trời đổi giao diện tối và sáng.

### Dùng với thiết bị

Chạy từ thư mục gốc với Python 3.10 trở lên. Dùng lại cấu hình Development của đúng thiết bị. Nếu máy đã chạy Edge, dừng tiến trình cũ rồi khởi động lại với cờ mới để tránh trùng MQTT client ID.

```sh
python -m pip install -r edge/requirements.txt
python edge/edge.py edge/config.ini --dashboard
```

Mở [http://127.0.0.1:8765/](http://127.0.0.1:8765/) trên cùng máy. Có thể thêm `--port 8766` để đổi cổng. Nếu cổng bận, Edge ghi cảnh báo rồi tiếp tục chạy không kèm giao diện. Bỏ `--dashboard` để chạy theo cách cũ. Ctrl+C dừng tiến trình.

- Nếu chưa có cấu hình, sao chép [edge/config.example.ini](edge/config.example.ini) thành `edge/config.ini` và điền thông tin MQTT, đường dẫn khóa AES khớp với STM32 và ID cửa ở mục `[names]`. Đường dẫn tệp khóa và DB tính từ thư mục của INI. Các topic trạng thái dùng ID tối thiểu hai chữ số, chẳng hạn `door/01/status`.
- Khi bật Google Sheets, dashboard dùng lại bảng tên của luồng đồng bộ hiện có. Nếu bỏ trống URL thì giao diện hiển thị ID. Không đưa thông tin đăng nhập, khóa hoặc dữ liệu người dùng lên Git.
- Máy chủ chỉ lắng nghe trên 127.0.0.1 và không yêu cầu đăng nhập. Người dùng cục bộ có thể đọc nhật ký. Chỉ dùng trên máy tin cậy. Không chuyển tiếp cổng ra Internet. Dashboard chỉ cho phép xem. Các lệnh trong console của Edge vẫn hoạt động như Development.

**Chỉ xem nhật ký SQLite.** Lệnh này không mở kết nối MQTT, không cần cấu hình thiết bị và không tạo DB mới.

```sh
python edge/dashboard.py edge/events.db --device 1
```

## Ý nghĩa dữ liệu

| Nguồn của Development | Cách hiển thị |
|---|---|
| `door/01/event` → bảng `events` | Tra cứu 100 sự kiện ghi gần nhất theo tên hoặc ID và lọc theo kết quả. Thẻ lệnh mở gần nhất tìm trên toàn bộ DB của cửa theo `boot, counter`, chỉ nhận `result=1`, `door=1`, `reason=0` hoặc `15`. |
| `door/01/status` | Chế độ khóa, thời gian tạm khóa còn lại khi gửi, lệnh servo, phản hồi AS608, số mẫu và phiên bản STM32. Chỉ nhận gói qua kiểm tra của `Remote.on_status`. |
| `door/01/online` và kết nối MQTT của Edge | Phân biệt broker mất kết nối với ESP32 báo ngoại tuyến. Khi mất kết nối, giữ nhật ký và ẩn trạng thái hiện tại. |
| `names.worker` | Hiện tên cho lệnh mở có giờ hợp lệ từ khi Edge quan sát thấy cặp ID và tên trong phiên. Khi đổi tên, mất đồng bộ hoặc khởi động lại, bản ghi cũ có thể chỉ còn ID. |

Trình duyệt đọc `GET /api/view` mỗi 1,5 giây. STM32 gửi trạng thái khi có thay đổi hoặc khoảng 60 giây một lần. Dashboard bỏ qua trạng thái retained, bỏ gói còn chờ xử lý từ phiên Edge trước và ẩn số đo sau 90 giây. Tuổi hiển thị tính từ khi Edge nhận gói. DoorStatus không có thời điểm đo nên gói được broker giao bù có thể trễ. Khi nhật ký thiếu giờ STM32, giao diện ghi rõ giờ nhận của ESP32 hoặc giờ ghi của Edge.

ID thể hiện thông tin xác thực đã dùng. Lệnh mở từ xa chỉ ghi nguồn Edge. Firmware giữ cờ mở servo khoảng 3 giây và không xác nhận vị trí chốt hoặc cánh cửa. AS608 chưa khởi tạo và mất phản hồi đều có thể cho `sensor_ok=false`. OLED, keypad, LED và còi chưa có tín hiệu xác nhận hoạt động trong luồng này.

## Kiểm thử

```sh
python -m unittest discover -s edge -p "test_*.py"
```

Bộ kiểm thử dashboard dùng SQLite tạm và bản tin mã hóa giả lập. Trên bo thật, thử vân tay hợp lệ, PIN sai, mở từ xa và ngắt mạng. Đối chiếu thứ tự nhật ký với console và xác nhận giao diện không hiển thị trạng thái cũ sau khi mất kết nối.
