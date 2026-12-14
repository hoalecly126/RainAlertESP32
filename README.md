# RainAlertESP32

Thiết bị cảnh báo mưa từ xa của nhóm 02, học phần Nhập môn Kỹ thuật Điện tử Viễn thông, Đại học Bách khoa Hà Nội. ESP32 đọc tấm dò FC-37 và gửi thông báo **“Trời mưa”** qua Blynk IoT.

[Mở sketch Arduino](RainAlertESP32/RainAlertESP32.ino) · [Thuật toán phát hiện](RainAlertESP32/RainAlertLogic.h) · [Bộ kiểm thử mô phỏng](tests/rain_alert_tests.cpp)

## Nguyên lý

ESP32 lấy mẫu mỗi 200 ms. Khi 10 mẫu liên tiếp có ADC dưới 3000, bo ghi một cảnh báo lên Serial và cho phép gửi một sự kiện Blynk. Chỉ cần một mẫu từ 3000 trở lên để kết thúc đợt. Nước bắn hoặc một giọt đọng đủ lâu cũng có thể kích hoạt cảm biến.

| Thông số | Bản đầu | Bản cải tiến |
|---|---:|---:|
| Tần số lấy mẫu | 1 Hz | 5 Hz |
| Số mẫu ướt liên tiếp | 30 | 10 |
| Thời gian lý thuyết từ mẫu ướt đầu tiên đến xác nhận | 29 giây | 1,8 giây |

Mục tiêu là nhận Push trên điện thoại trong 5 giây kể từ lúc nước chạm tấm khi thiết bị đã kết nối. Mốc này cần đo trên thiết bị thật. Mô phỏng chỉ kiểm tra thời gian xử lý tín hiệu và logic gọi sự kiện.

## Đấu dây và nạp bằng Arduino IDE

1. Kết nối FC-37/YL-83 với ESP32 DevKit V1 theo bảng dưới. Chân DO để trống.

   | FC-37/YL-83 | ESP32 |
   |---|---|
   | AO | GPIO34 |
   | VCC | 3V3 |
   | GND | GND |

2. Trên GitHub, chọn **Code → Download ZIP**, giải nén, mở thư mục con `RainAlertESP32` và mở **RainAlertESP32.ino** trong Arduino IDE.
3. Cài **esp32 by Espressif Systems** trong Boards Manager. Chọn **ESP32 Dev Module** và cổng COM của bo. Phiên bản đã dùng để biên dịch là 3.3.12.
4. Để thử riêng cảm biến, đổi `#define ENABLE_BLYNK 1` thành `#define ENABLE_BLYNK 0`. Bấm **Upload**, mở **Serial Monitor** ở **115200 baud**. Làm ướt tấm rồi kiểm tra mẫu 9 chưa báo, mẫu 10 báo một lần. Lau khô để bắt đầu đợt mới.

## Cấu hình Blynk

1. Cài thư viện **Blynk** trong Library Manager. Phiên bản đã dùng để biên dịch là 1.4.0.
2. Trong [Blynk Console](https://blynk.cloud/), chọn **Developer Zone → My Templates**. Tạo hoặc mở template ESP32 dùng Wi-Fi. Tạo V0 kiểu Integer từ 0 đến 4095 và V1 kiểu String.
3. Trong **Events & Notifications**, đặt tên sự kiện là **Trời mưa**, mã `uot_keo_dai`. Bật Push cho **Device Owner** và lưu. Tạo thiết bị từ template nếu cần.
4. Sao chép [secrets.example.h](RainAlertESP32/secrets.example.h) thành `secrets.h` trong cùng thư mục sketch. Điền Template ID, Template Name, Auth Token, tên và mật khẩu Wi-Fi 2,4 GHz trong bản sao riêng. Tệp này đã được loại khỏi Git.
5. Đặt `ENABLE_BLYNK` bằng `1`, nạp lại, chờ Serial hiện **Online qua TLS** và gửi ký tự `t` để thử. Đối chiếu log gọi API, Timeline và thông báo trên điện thoại.

V0 cập nhật tối đa một lần mỗi 10 giây. V1 cập nhật khi đổi trạng thái hoặc kết nối lại. Sự kiện có thể gửi ngay khi đủ mẫu và Blynk đã kết nối. Nếu mất mạng, bo vẫn đo. Khi mạng trở lại, bo chỉ thử gửi sự kiện của đợt còn ướt và chưa gọi API.

## Kiểm thử

Chạy từ thư mục gốc bằng PowerShell trên Windows, với trình biên dịch C++ `g++` trong PATH.

```powershell
.\tests\run-tests.ps1
```

Để chạy mô phỏng và biên dịch cả hai chế độ, cài Arduino CLI, gói ESP32 và thư viện Blynk rồi chạy lệnh dưới đây. Có thể truyền đường dẫn Arduino CLI bằng tham số `-ArduinoCli`.

```powershell
.\tools\verify.ps1
```

Kiểm tra ngày 14/12/2026 đạt 21/21 ca mô phỏng. Với 200 thời điểm chuyển từ khô sang ướt trên đồng hồ lý tưởng, độ trễ xác nhận tại bộ phát hiện nằm trong khoảng 1.800–1.999 ms. Hai chế độ đều biên dịch thành công cho ESP32 Dev Module. Bộ kiểm tra dùng cấu hình giả, không nạp bo hay gửi thông báo thật.

## Tài liệu tham khảo

Phần kết nối TLS dựa trên [ví dụ ESP32 Wi-Fi SSL của Blynk](https://github.com/Blynk-Technologies/blynk-library/blob/v1.4.0/examples/Boards_WiFi/ESP32_WiFi_SSL/ESP32_WiFi_SSL.ino). Phần xử lý thêm gồm đọc GPIO34, đếm mẫu, tác vụ mạng độc lập, chống báo lặp, V0/V1 và lệnh thử qua Serial.

[Cấu hình sự kiện](https://docs.blynk.io/en/blynk.console/templates/events/custom-events/events-general-setting) · [Cài đặt thông báo](https://docs.blynk.io/en/blynk.console/templates/events/events-notification-settings) · [Giới hạn Blynk](https://docs.blynk.io/en/blynk.console/limits)
