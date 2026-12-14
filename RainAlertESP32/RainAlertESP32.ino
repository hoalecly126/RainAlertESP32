/*
  ESP32 DevKit V1 / Arduino IDE: ESP32 Dev Module, COM5, Serial 115200.
  FC-37/YL-83: AO -> GPIO34, VCC -> 3V3, GND -> GND.
  Bản của nhóm dùng Blynk. Đặt ENABLE_BLYNK = 0 để chỉ chạy Serial.
  Dựa trên ví dụ ESP32_WiFi_SSL của thư viện Blynk chính thức; xem README.
*/
#ifndef ENABLE_BLYNK
#define ENABLE_BLYNK 1
#endif

#if ENABLE_BLYNK != 0 && ENABLE_BLYNK != 1
#error "ENABLE_BLYNK must be 0 (Serial) or 1 (Blynk)."
#endif

#include <Arduino.h>
#include "RainAlertLogic.h"

#if ENABLE_BLYNK
#include "secrets.h"
// Không bật BLYNK_PRINT/BLYNK_DEBUG: log tự viết không chứa thông tin bí mật.
#ifdef BLYNK_PRINT
#undef BLYNK_PRINT
#endif
#ifdef BLYNK_DEBUG
#undef BLYNK_DEBUG
#endif
#ifdef BLYNK_DEBUG_ALL
#undef BLYNK_DEBUG_ALL
#endif
#define BLYNK_MAX_SENDBYTES 256
#include <BlynkSimpleEsp32_SSL.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#endif

using namespace rainalert;

Detector detector;
SampleSchedule sampleSchedule;
uint32_t sampleNumber = 0;

#if ENABLE_BLYNK
// Chỉ giữ khóa khi sao chép/cập nhật dữ liệu nhỏ; không làm I/O trong khóa.
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
bool cloudOnline = false;
bool networkStarted = false;
struct NetworkLog { char text[192]; };
QueueHandle_t networkLogs = nullptr;
QueueHandle_t testRequests = nullptr;

Snapshot readSnapshot() {
  portENTER_CRITICAL(&stateMux);
  const Snapshot result = detector.snapshot();
  portEXIT_CRITICAL(&stateMux);
  return result;
}

void setCloudOnline(bool online) {
  portENTER_CRITICAL(&stateMux);
  cloudOnline = online;
  portEXIT_CRITICAL(&stateMux);
}

bool isCloudOnline() {
  portENTER_CRITICAL(&stateMux);
  const bool result = cloudOnline;
  portEXIT_CRITICAL(&stateMux);
  return result;
}

void networkLog(const char* format, ...) {
  NetworkLog entry = {};
  const int prefixLength = snprintf(entry.text, sizeof(entry.text), "[t=%lu ms] ",
                                    static_cast<unsigned long>(millis()));
  va_list args;
  va_start(args, format);
  if (prefixLength > 0 && static_cast<size_t>(prefixLength) < sizeof(entry.text)) {
    vsnprintf(entry.text + prefixLength, sizeof(entry.text) - prefixLength, format, args);
  }
  va_end(args);
  // Chỉ vòng loop in Serial để các dòng không xen vào nhau.
  xQueueSend(networkLogs, &entry, 0);
}

void discardTestRequest() {
  uint32_t requestedAt;
  if (xQueueReceive(testRequests, &requestedAt, 0) == pdTRUE) {
    networkLog("[THỬ] Chưa gọi sự kiện: mất kết nối. Khi online, gõ lại t.");
  }
}

bool networkConfigurationReady() {
  return strncmp(BLYNK_TEMPLATE_ID, "TMPL", 4) == 0 &&
         strcmp(BLYNK_TEMPLATE_ID, "TMPL_REPLACE_ME") != 0 &&
         strlen(BLYNK_TEMPLATE_NAME) > 0 &&
         strlen(BLYNK_AUTH_TOKEN) > 0 &&
         strcmp(BLYNK_AUTH_TOKEN, "REPLACE_WITH_DEVICE_AUTH_TOKEN") != 0 &&
         strlen(WIFI_SSID) > 0 &&
         strcmp(WIFI_SSID, "REPLACE_WITH_WIFI_SSID") != 0 &&
         strcmp(WIFI_PASSWORD, "REPLACE_WITH_WIFI_PASSWORD") != 0;
}

void callPendingWetEvent() {
  if (!Blynk.connected()) return;
  const Snapshot pending = readSnapshot();
  const uint32_t candidate = pending.pendingEpisode();
  if (candidate == 0 || !Blynk.connected()) return;

  // Xác minh lại đợt ngay trước lời gọi; đợt đã khô hoặc đã đổi bị từ chối.
  portENTER_CRITICAL(&stateMux);
  const bool callNow = detector.claimEventCall(candidate);
  portEXIT_CRITICAL(&stateMux);
  if (!callNow) return;

  const uint32_t calledAt = millis();
  Blynk.logEvent(kEventCode, kAlertMessage);
  networkLog("[Blynk] Đã gọi sự kiện %s, đợt %lu, t_gọi=%lu ms, "
             "từ mẫu ướt đầu=%lu ms. Chưa xác nhận Push.",
             kEventCode, static_cast<unsigned long>(candidate),
             static_cast<unsigned long>(calledAt),
             static_cast<unsigned long>(calledAt - pending.firstWetMs));
  // logEvent trả về void. Không tự gọi lại khi reconnect vì có thể gây lặp.
}

void processTestRequest(TestGate& testGate) {
  uint32_t requestedAt;
  if (xQueueReceive(testRequests, &requestedAt, 0) != pdTRUE) return;
  const uint32_t now = millis();
  if (!Blynk.connected() || elapsed(now, requestedAt, 5000)) {
    networkLog("[THỬ] Chưa gọi sự kiện: yêu cầu hết hạn/mất mạng. Khi online, gõ lại t.");
    return;
  }
  if (!testGate.claim(now)) {
    networkLog("[THỬ] Chưa gọi sự kiện: chờ ít nhất 10 giây giữa hai tin thử.");
    return;
  }
  Blynk.logEvent(kEventCode, kTestMessage);
  networkLog("[THỬ] Đã gọi sự kiện %s. Chưa xác nhận Push; bộ đếm cảm biến giữ nguyên.",
             kEventCode);
}

void publishLatest(TelemetrySchedule& telemetry) {
  if (!Blynk.connected()) return;
  const Snapshot data = readSnapshot();
  const uint32_t now = millis();
  if (telemetry.adcDue(now, data)) {
    telemetry.adcCalled(now);
    Blynk.virtualWrite(V0, static_cast<int>(data.adc));
  }
  if (Blynk.connected() && telemetry.statusDue(data)) {
    telemetry.statusCalled(data.state);
    Blynk.virtualWrite(V1, stateText(data.state));
  }
}

void networkTask(void*) {
  // Toàn bộ Wi-Fi/Blynk/TLS chỉ được điều khiển trong tác vụ này.
  TelemetrySchedule telemetry;
  TestGate testGate;
  bool hadWifi = false;
  bool reportedOnline = false;
  uint32_t lastWifiAttempt = millis();
  uint32_t lastCloudAttempt = millis() - kReconnectIntervalMs;
  uint32_t lastTimeWarning = millis() - kReconnectIntervalMs;

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  Blynk.config(BLYNK_AUTH_TOKEN);  // blynk.cloud:443 + CA chính thức.
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  networkLog("[Mạng] Đang kết nối Wi-Fi; đo tại chỗ vẫn chạy.");

  for (;;) {
    const uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED) {
      setCloudOnline(false);
      if (hadWifi) {
        Blynk.disconnect();
        networkLog("[Mạng] Mất Wi-Fi. Đo và cảnh báo Serial vẫn chạy.");
        lastWifiAttempt = now;
      }
      hadWifi = false;
      reportedOnline = false;
      discardTestRequest();
      if (elapsed(now, lastWifiAttempt, kReconnectIntervalMs)) {
        WiFi.reconnect();
        lastWifiAttempt = millis();
        networkLog("[Mạng] Đang thử lại Wi-Fi.");
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    if (!hadWifi) {
      hadWifi = true;
      networkLog("[Mạng] Wi-Fi đã kết nối. Đồng bộ giờ để xác thực TLS.");
      configTime(0, 0, "time.google.com", "pool.ntp.org");
      lastCloudAttempt = now - kReconnectIntervalMs;
    }
    // Không chờ giờ trong vòng đo và không bỏ kiểm tra chứng chỉ khi NTP lỗi.
    if (time(nullptr) < 1704067200) {  // 2024-01-01 UTC.
      setCloudOnline(false);
      discardTestRequest();
      if (elapsed(now, lastTimeWarning, kReconnectIntervalMs)) {
        networkLog("[TLS] Chờ đồng bộ giờ; kiểm tra Internet/NTP. Đo tại chỗ vẫn chạy.");
        lastTimeWarning = now;
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    if (!Blynk.connected()) {
      setCloudOnline(false);
      if (reportedOnline) {
        networkLog("[Blynk] Mất kết nối cloud; đo tại chỗ vẫn chạy.");
        reportedOnline = false;
      }
      discardTestRequest();
      if (elapsed(now, lastCloudAttempt, kReconnectIntervalMs)) {
        networkLog("[Blynk] Đang kết nối bảo mật...");
        // 2000 ms là giới hạn vòng đăng nhập; TLS bên dưới có thể chờ lâu hơn.
        // Vì vậy không được chuyển lời gọi này sang vòng đo.
        const bool connected = Blynk.connect(2000);
        lastCloudAttempt = millis();
        if (!connected) {
          Blynk.disconnect();
          networkLog("[Blynk] Chưa kết nối. Kiểm tra cấu hình/Internet; thử lại sau 15 giây.");
        }
      }
    }

    if (Blynk.connected()) {
      Blynk.run();
      if (Blynk.connected()) {
        if (!reportedOnline) {
          reportedOnline = true;
          telemetry.onConnected();
          networkLog("[Blynk] Online qua TLS. Có thể gõ t để thử thông báo.");
        }
        setCloudOnline(true);
        callPendingWetEvent();
        processTestRequest(testGate);
        publishLatest(telemetry);
      }
    }
    if (!Blynk.connected()) setCloudOnline(false);
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void startNetwork() {
  if (!networkConfigurationReady()) {
    Serial.println("[Cấu hình] Chưa điền đủ secrets.h. Tiếp tục đo và cảnh báo Serial.");
    return;
  }
  networkLogs = xQueueCreate(12, sizeof(NetworkLog));
  testRequests = xQueueCreate(1, sizeof(uint32_t));
  if (networkLogs == nullptr || testRequests == nullptr) {
    if (networkLogs != nullptr) vQueueDelete(networkLogs);
    if (testRequests != nullptr) vQueueDelete(testRequests);
    networkLogs = nullptr;
    testRequests = nullptr;
    Serial.println("[Mạng] Không đủ bộ nhớ cho hàng đợi. Cảnh báo Serial vẫn chạy.");
    return;
  }
  // ESP32 DevKit V1 có hai core: tác vụ mạng core 0, loop Arduino core 1.
  const BaseType_t created = xTaskCreatePinnedToCore(
      networkTask, "RainBlynk", 16384, nullptr, 1, nullptr, 0);
  if (created != pdPASS) {
    vQueueDelete(networkLogs);
    vQueueDelete(testRequests);
    networkLogs = nullptr;
    testRequests = nullptr;
    Serial.println("[Mạng] Không tạo được tác vụ. Cảnh báo Serial vẫn chạy.");
    return;
  }
  networkStarted = true;
}
#endif

void sampleSensor() {
  const uint32_t sampledAt = millis();
  const uint16_t adc = static_cast<uint16_t>(analogRead(kSensorPin));
#if ENABLE_BLYNK
  portENTER_CRITICAL(&stateMux);
#endif
  const bool newAlert = detector.sample(adc, sampledAt);
  const Snapshot data = detector.snapshot();
#if ENABLE_BLYNK
  portEXIT_CRITICAL(&stateMux);
#endif
  ++sampleNumber;
  Serial.printf("[t=%lu ms][Mẫu %lu] ADC=%u | %s | ướt=%u/%u\n",
                static_cast<unsigned long>(sampledAt),
                static_cast<unsigned long>(sampleNumber),
                static_cast<unsigned>(data.adc), stateText(data.state),
                static_cast<unsigned>(data.wetSamples),
                static_cast<unsigned>(kRequiredWetSamples));
  if (newAlert) {
    Serial.printf("[t=%lu ms] CẢNH BÁO: %s (đợt %lu). "
                  "Từ mẫu ướt đầu=%lu ms.\n",
                  static_cast<unsigned long>(sampledAt), kAlertMessage,
                  static_cast<unsigned long>(data.episodeId),
                  static_cast<unsigned long>(sampledAt - data.firstWetMs));
  }
}

void processSerial() {
  // Đọc từng ký tự, không dùng readString/delay chờ kết thúc dòng.
  for (uint8_t count = 0; count < 16 && Serial.available(); ++count) {
    const char command = static_cast<char>(Serial.read());
    if (command != 't' && command != 'T') continue;
#if ENABLE_BLYNK
    if (!networkStarted || !isCloudOnline()) {
      Serial.println("[THỬ] Chưa gửi: Blynk chưa online. Khi online, gõ lại t.");
    } else {
      const uint32_t requestedAt = millis();
      if (xQueueSend(testRequests, &requestedAt, 0) == pdTRUE) {
        Serial.println("[THỬ] Đã nhận lệnh t; chờ log gọi sự kiện từ tác vụ mạng.");
      } else {
        Serial.println("[THỬ] Đã có một yêu cầu chờ. Không xếp thêm.");
      }
    }
#else
    Serial.println("[THỬ] Đang ở chế độ Serial: chưa gửi cloud. Bật ENABLE_BLYNK và điền secrets.h.");
#endif
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(kSensorPin, INPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(kSensorPin, ADC_11db);
  Serial.println("\nRainAlertESP32 - Cảnh báo mưa");
  Serial.printf("GPIO%u | ADC < %u | %u mẫu ướt liên tiếp | %lu ms/mẫu\n",
                static_cast<unsigned>(kSensorPin), static_cast<unsigned>(kWetThreshold),
                static_cast<unsigned>(kRequiredWetSamples),
                static_cast<unsigned long>(kSampleIntervalMs));
#if ENABLE_BLYNK
  Serial.println("Chế độ Blynk TLS + Serial. Lệnh t: gửi thông báo THỬ khi online.");
  startNetwork();
#else
  Serial.println("Chế độ Serial. ENABLE_BLYNK = 0, chưa dùng mạng.");
#endif
  sampleSchedule.reset(millis());
}

void loop() {
  if (sampleSchedule.due(millis())) sampleSensor();
  processSerial();
#if ENABLE_BLYNK
  if (networkStarted) {
    NetworkLog entry;
    for (uint8_t count = 0; count < 4; ++count) {
      if (xQueueReceive(networkLogs, &entry, 0) != pdTRUE) break;
      Serial.println(entry.text);
    }
  }
#endif
  delay(1);  // Nhường CPU giữa các lần kiểm tra lịch lấy mẫu.
}
