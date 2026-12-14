#pragma once

#include <stdint.h>

// Không phụ thuộc Arduino/Wi-Fi: kiểm thử trên máy dùng đúng logic này.
namespace rainalert {

constexpr uint8_t kSensorPin = 34;
constexpr uint16_t kWetThreshold = 3000;
constexpr uint8_t kRequiredWetSamples = 10;
constexpr uint32_t kSampleIntervalMs = 200;
constexpr uint32_t kAdcPublishIntervalMs = 10000;
constexpr uint32_t kTestIntervalMs = 10000;
constexpr uint32_t kReconnectIntervalMs = 15000;

static const char kEventCode[] = "uot_keo_dai";
static const char kAlertMessage[] = "Trời mưa";
static const char kTestMessage[] =
    "THỬ: Trời mưa (lệnh t, kiểm tra thông báo)";

enum class State : uint8_t { Dry, Confirming, ProlongedWet };

inline const char* stateText(State state) {
  switch (state) {
    case State::Confirming: return "Đang xác nhận";
    case State::ProlongedWet: return kAlertMessage;
    default: return "Khô";
  }
}

inline bool elapsed(uint32_t now, uint32_t since, uint32_t interval) {
  return static_cast<uint32_t>(now - since) >= interval;
}

struct Snapshot {
  bool hasSample = false;
  uint16_t adc = 0;
  uint8_t wetSamples = 0;
  State state = State::Dry;
  uint32_t episodeId = 0;
  uint32_t firstWetMs = 0;
  bool eventCalled = false;

  uint32_t pendingEpisode() const {
    return state == State::ProlongedWet && !eventCalled ? episodeId : 0;
  }
};

class Detector {
 public:
  // Chỉ trả về true khi lần đầu đủ mẫu trong đợt hiện tại.
  bool sample(uint16_t adc, uint32_t sampledAt) {
    data_.hasSample = true;
    data_.adc = adc > 4095 ? 4095 : adc;
    if (data_.adc >= kWetThreshold) {
      data_.wetSamples = 0;
      data_.firstWetMs = 0;
      data_.state = State::Dry;
      data_.eventCalled = false;
      return false;
    }

    if (data_.wetSamples == 0) {
      data_.firstWetMs = sampledAt;
      ++data_.episodeId;
      if (data_.episodeId == 0) ++data_.episodeId;  // 0 = không có đợt chờ.
      data_.eventCalled = false;
    }
    if (data_.wetSamples < kRequiredWetSamples) ++data_.wetSamples;
    const bool newlyConfirmed =
        data_.wetSamples == kRequiredWetSamples &&
        data_.state != State::ProlongedWet;
    data_.state = data_.wetSamples == kRequiredWetSamples
                      ? State::ProlongedWet : State::Confirming;
    return newlyConfirmed;
  }

  Snapshot snapshot() const { return data_; }

  // Phải gọi dưới khóa, sau khi kiểm tra kết nối và NGAY TRƯỚC logEvent.
  // Giữ quyền gọi API một lần, không xác nhận server hay Push đã nhận.
  // expectedEpisode ngăn một snapshot cũ đánh dấu nhầm đợt mới.
  bool claimEventCall(uint32_t expectedEpisode) {
    if (expectedEpisode == 0 || data_.pendingEpisode() != expectedEpisode) {
      return false;
    }
    data_.eventCalled = true;
    return true;
  }

 private:
  Snapshot data_;
};

class SampleSchedule {
 public:
  void reset(uint32_t now) { lastSampleMs_ = now; }
  bool due(uint32_t now) {
    if (!elapsed(now, lastSampleMs_, kSampleIntervalMs)) return false;
    // Không đếm bù nhiều mẫu cùng lúc nếu vòng lặp từng bị trễ.
    lastSampleMs_ = now;
    return true;
  }
 private:
  uint32_t lastSampleMs_ = 0;
};

class TelemetrySchedule {
 public:
  void onConnected() { hasStatus_ = false; }
  bool adcDue(uint32_t now, const Snapshot& data) const {
    return data.hasSample &&
           (!hasAdc_ || elapsed(now, lastAdcMs_, kAdcPublishIntervalMs));
  }
  void adcCalled(uint32_t now) { hasAdc_ = true; lastAdcMs_ = now; }
  bool statusDue(const Snapshot& data) const {
    return data.hasSample && (!hasStatus_ || lastState_ != data.state);
  }
  void statusCalled(State state) { hasStatus_ = true; lastState_ = state; }
 private:
  bool hasAdc_ = false;
  bool hasStatus_ = false;
  uint32_t lastAdcMs_ = 0;
  State lastState_ = State::Dry;
};

class TestGate {
 public:
  bool claim(uint32_t now) {
    if (hasCalled_ && !elapsed(now, lastCallMs_, kTestIntervalMs)) return false;
    hasCalled_ = true;
    lastCallMs_ = now;
    return true;
  }
 private:
  bool hasCalled_ = false;
  uint32_t lastCallMs_ = 0;
};

}  // namespace rainalert
