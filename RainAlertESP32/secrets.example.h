#pragma once

// Chỉ cần điền khi ENABLE_BLYNK = 1. Không đăng thông tin thật lên GitHub.
// secrets.h đã được loại khỏi Git; file mẫu này chỉ chứa chỗ điền.
#define BLYNK_TEMPLATE_ID "TMPL_REPLACE_ME"
#define BLYNK_TEMPLATE_NAME "RainAlertESP32"
#define BLYNK_AUTH_TOKEN "REPLACE_WITH_DEVICE_AUTH_TOKEN"

static const char WIFI_SSID[] = "REPLACE_WITH_WIFI_SSID";
static const char WIFI_PASSWORD[] = "REPLACE_WITH_WIFI_PASSWORD";
// Wi-Fi không đặt mật khẩu: dùng "" cho WIFI_PASSWORD. ESP32 dùng Wi-Fi 2.4 GHz.
