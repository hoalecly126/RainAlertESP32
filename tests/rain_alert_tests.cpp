#include "../RainAlertESP32/RainAlertLogic.h"

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace rainalert;

#define CHECK(condition) do { \
  if (!(condition)) throw std::runtime_error( \
      std::string("line ") + std::to_string(__LINE__) + ": " #condition); \
} while (false)

// MÔ PHỎNG: clock, ADC, mạng và API cloud là giả. Detector và các lịch gọi
// được include trực tiếp từ file mà firmware thật sử dụng.
struct Rig {
  Detector detector;
  SampleSchedule sampling;
  TelemetrySchedule telemetry;
  TestGate tests;
  uint32_t now = 0;
  bool wifi = true;
  bool cloud = true;
  bool tlsReady = true;
  bool networkTaskBlocked = false;
  bool session = false;
  unsigned localAlerts = 0;
  unsigned samples = 0;
  unsigned testCalls = 0;
  std::vector<uint32_t> eventCalls;
  std::vector<uint32_t> adcCallTimes;
  std::vector<uint16_t> adcValues;
  std::vector<State> statusCalls;

  bool online() const { return wifi && cloud && tlsReady; }

  void serviceCloud() {
    if (networkTaskBlocked) return;
    if (!online()) { session = false; return; }
    if (!session) { telemetry.onConnected(); session = true; }
    const uint32_t candidate = detector.snapshot().pendingEpisode();
    if (detector.claimEventCall(candidate)) eventCalls.push_back(candidate);
    const Snapshot data = detector.snapshot();
    if (telemetry.adcDue(now, data)) {
      telemetry.adcCalled(now);
      adcCallTimes.push_back(now);
      adcValues.push_back(data.adc);
    }
    if (telemetry.statusDue(data)) {
      telemetry.statusCalled(data.state);
      statusCalls.push_back(data.state);
    }
  }

  void advance(uint16_t adc, uint32_t delta = kSampleIntervalMs) {
    now += delta;
    if (sampling.due(now)) {
      ++samples;
      if (detector.sample(adc, now)) ++localAlerts;
    }
    serviceCloud();
  }

  void repeat(uint16_t adc, unsigned count) {
    for (unsigned i = 0; i < count; ++i) advance(adc);
  }

  bool typeTest() {
    if (networkTaskBlocked || !online() || !tests.claim(now)) return false;
    ++testCalls;
    return true;
  }
};

void dry_and_boundary() {
  Rig r;
  r.repeat(4095, 10);
  r.repeat(3000, 10);
  CHECK(r.localAlerts == 0 && r.eventCalls.empty());
  CHECK(r.detector.snapshot().wetSamples == 0);
  CHECK(r.detector.snapshot().state == State::Dry);
  CHECK(r.statusCalls.size() == 1 && r.statusCalls[0] == State::Dry);
}

void nine_not_confirmed() {
  Rig r;
  r.repeat(2999, 9);
  CHECK(r.detector.snapshot().wetSamples == 9);
  CHECK(r.detector.snapshot().state == State::Confirming);
  CHECK(r.localAlerts == 0 && r.eventCalls.empty());
}

void tenth_sample_alerts_once() {
  Rig r;
  r.repeat(2000, 9);
  r.advance(2000);
  CHECK(r.localAlerts == 1 && r.eventCalls.size() == 1);
  CHECK(r.detector.snapshot().state == State::ProlongedWet);
  CHECK(r.detector.snapshot().wetSamples == 10);
  CHECK(r.detector.snapshot().eventCalled);
  CHECK(r.statusCalls.back() == State::ProlongedWet);
}

void continuous_wet_does_not_repeat() {
  Rig r;
  r.repeat(1500, 530);
  CHECK(r.localAlerts == 1 && r.eventCalls.size() == 1);
  CHECK(r.detector.snapshot().wetSamples == 10);
}

void dry_then_new_wet_episode() {
  Rig r;
  r.repeat(2000, 10);
  const uint32_t first = r.eventCalls[0];
  r.advance(3000);
  CHECK(r.detector.snapshot().state == State::Dry);
  CHECK(r.detector.snapshot().wetSamples == 0);
  r.repeat(2000, 9);
  CHECK(r.eventCalls.size() == 1);
  r.advance(2000);
  CHECK(r.localAlerts == 2 && r.eventCalls.size() == 2);
  CHECK(r.eventCalls[1] != first);
}

void one_dry_sample_resets_confirmation() {
  Rig r;
  r.repeat(2000, 9);
  r.advance(3000);
  r.repeat(2000, 9);
  CHECK(r.localAlerts == 0 && r.eventCalls.empty());
  r.advance(2000);
  CHECK(r.localAlerts == 1 && r.eventCalls.size() == 1);
}

void boot_offline_reconnect_while_wet() {
  Rig r;
  r.wifi = false;
  r.repeat(2000, 60);
  CHECK(r.samples == 60 && r.localAlerts == 1 && r.eventCalls.empty());
  CHECK(r.detector.snapshot().pendingEpisode() != 0);
  r.wifi = true;
  r.serviceCloud();
  r.serviceCloud();
  CHECK(r.eventCalls.size() == 1 && r.detector.snapshot().eventCalled);
}

void ended_episode_is_not_replayed() {
  Rig r;
  r.wifi = false;
  r.repeat(2000, 10);
  r.advance(3000);
  r.wifi = true;
  r.serviceCloud();
  CHECK(r.localAlerts == 1 && r.eventCalls.empty());
  CHECK(r.detector.snapshot().pendingEpisode() == 0);
  CHECK(r.statusCalls.back() == State::Dry);
}

void already_called_event_not_repeated_after_reconnect() {
  Rig r;
  r.repeat(2000, 10);
  for (unsigned reconnect = 0; reconnect < 5; ++reconnect) {
    r.wifi = false;
    r.repeat(2000, 2);
    r.wifi = true;
    r.serviceCloud();
  }
  CHECK(r.localAlerts == 1 && r.eventCalls.size() == 1);
}

void cloud_outage_with_wifi_still_up() {
  Rig r;
  r.cloud = false;
  r.repeat(2000, 10);
  CHECK(r.localAlerts == 1 && r.eventCalls.empty());
  r.cloud = true;
  r.serviceCloud();
  CHECK(r.eventCalls.size() == 1);
}

void old_episode_does_not_replace_new_confirmation() {
  Rig r;
  r.wifi = false;
  r.repeat(2000, 10);
  const uint32_t oldEpisode = r.detector.snapshot().episodeId;
  r.advance(4000);
  r.repeat(2000, 9);
  r.wifi = true;
  r.serviceCloud();
  CHECK(r.eventCalls.empty());
  r.advance(2000);
  CHECK(r.localAlerts == 2 && r.eventCalls.size() == 1);
  CHECK(r.eventCalls[0] != oldEpisode);
}

void stale_snapshot_cannot_claim_ended_or_new_episode() {
  Detector d;
  for (unsigned i = 0; i < 10; ++i) d.sample(2000, (i + 1) * kSampleIntervalMs);
  const uint32_t oldCandidate = d.snapshot().pendingEpisode();
  d.sample(3000, 2200);  // Khô sau khi tác vụ mạng lấy snapshot.
  CHECK(!d.claimEventCall(oldCandidate));
  for (unsigned i = 0; i < 10; ++i) d.sample(2000, 2400 + i * kSampleIntervalMs);
  CHECK(!d.claimEventCall(oldCandidate));
  CHECK(d.claimEventCall(d.snapshot().pendingEpisode()));
  CHECK(!d.claimEventCall(d.snapshot().episodeId));
}

void network_not_serviced_does_not_stop_local_model() {
  Rig r;
  r.networkTaskBlocked = true;  // Giả lập TLS/cloud đang chờ; không chạy service.
  r.repeat(2000, 225);
  CHECK(r.now == 45000 && r.samples == 225 && r.localAlerts == 1 && r.eventCalls.empty());
  CHECK(r.adcValues.empty());
  r.networkTaskBlocked = false;
  r.serviceCloud();
  CHECK(r.eventCalls.size() == 1 && r.adcValues.size() == 1);
  CHECK(r.adcValues[0] == 2000);  // Chỉ giá trị hiện tại, không gửi bù 225 mẫu.
}

void schedule_no_catchup_and_millis_wrap() {
  SampleSchedule s;
  s.reset(UINT32_MAX - 100);
  CHECK(!s.due(98));
  CHECK(s.due(99));  // 200 ms qua thời điểm millis tràn.
  CHECK(!s.due(99));
  CHECK(s.due(100499));
  CHECK(!s.due(100499));  // Bị trễ vẫn chỉ có một lần đọc, không bù mẫu.
}

void telemetry_rate_and_reconnect_latest_status() {
  Rig r;
  r.advance(4000);
  CHECK(r.adcCallTimes.size() == 1);
  for (unsigned i = 0; i < 199; ++i) {
    r.cloud = false;
    r.serviceCloud();
    r.now += 50;
    r.cloud = true;
    r.serviceCloud();
  }
  CHECK(r.adcCallTimes.size() == 1);  // Reconnect không phá giới hạn V0.
  r.now += 50;
  r.serviceCloud();
  CHECK(r.adcCallTimes.size() == 2);
  r.wifi = false;
  r.repeat(2000, 10);
  r.advance(4000);
  r.wifi = true;
  r.serviceCloud();
  CHECK(r.statusCalls.back() == State::Dry);
  for (std::size_t i = 1; i < r.adcCallTimes.size(); ++i) {
    CHECK(elapsed(r.adcCallTimes[i], r.adcCallTimes[i - 1], 10000));
  }
}

void test_command_does_not_consume_real_episode() {
  Rig r;
  r.wifi = false;
  CHECK(!r.typeTest());
  r.repeat(2000, 9);
  const Snapshot before = r.detector.snapshot();
  r.wifi = true;
  CHECK(r.typeTest());
  CHECK(!r.typeTest());
  CHECK(r.detector.snapshot().wetSamples == before.wetSamples);
  CHECK(r.detector.snapshot().episodeId == before.episodeId);
  CHECK(!r.detector.snapshot().eventCalled);
  r.advance(2000);
  CHECK(r.localAlerts == 1 && r.eventCalls.size() == 1 && r.testCalls == 1);
  r.now += 9799;
  CHECK(!r.typeTest());
  ++r.now;
  CHECK(r.typeTest());
  CHECK(r.eventCalls.size() == 1 && r.testCalls == 2);
}

void tls_time_unavailable_keeps_local_alert() {
  Rig r;
  r.tlsReady = false;
  r.repeat(2000, 10);
  CHECK(r.localAlerts == 1 && r.eventCalls.empty() && r.adcValues.empty());
  r.tlsReady = true;
  r.serviceCloud();
  CHECK(r.eventCalls.size() == 1);
}

void public_values_and_utf8_messages() {
  CHECK(std::strcmp(stateText(State::Dry), "Khô") == 0);
  CHECK(std::strcmp(stateText(State::Confirming), "Đang xác nhận") == 0);
  CHECK(std::strcmp(stateText(State::ProlongedWet), "Trời mưa") == 0);
  CHECK(std::strcmp(kAlertMessage, "Trời mưa") == 0);
  CHECK(std::strcmp(kEventCode, "uot_keo_dai") == 0);
  CHECK(std::strncmp(kTestMessage, "THỬ:", std::strlen("THỬ:")) == 0);
  CHECK(std::strlen(kEventCode) + std::strlen(kTestMessage) + 2 < 256);
  Detector d;
  d.sample(65535, 200);
  CHECK(d.snapshot().adc == 4095 && d.snapshot().state == State::Dry);
}

void response_for_each_millisecond_of_sample_phase() {
  CHECK(kSampleIntervalMs == 200 && kRequiredWetSamples == 10);
  uint32_t shortest = UINT32_MAX;
  uint32_t longest = 0;
  // Một bước tín hiệu từ khô sang ướt, thay đổi pha mỗi lượt 1 ms.
  for (uint32_t onset = 201; onset <= 400; ++onset) {
    Rig r;
    while (!r.localAlerts && r.now < 2400) {
      r.advance(r.now + 1 >= onset ? 2000 : 4095, 1);
    }
    CHECK(r.localAlerts == 1 && r.eventCalls.size() == 1);
    CHECK(r.adcCallTimes.size() == 1);  // Event không chờ lượt V0 kế tiếp.
    CHECK(r.detector.snapshot().firstWetMs == 400);
    CHECK(r.now - r.detector.snapshot().firstWetMs == 1800);
    const uint32_t latency = r.now - onset;
    if (latency < shortest) shortest = latency;
    if (latency > longest) longest = latency;
  }
  CHECK(shortest == 1800 && longest == 1999);
  std::cout << "SIMULATION: 200 onset phases, local detection "
            << shortest << ".." << longest << " ms (ideal clock, no Push).\n";
}

void delayed_loop_and_new_episode_timing() {
  Rig r;
  r.repeat(2000, 9);
  r.advance(3000);
  CHECK(r.detector.snapshot().firstWetMs == 0);
  r.advance(2000);
  CHECK(r.detector.snapshot().firstWetMs == 2200);
  r.advance(2000, 800);
  CHECK(r.detector.snapshot().wetSamples == 2);
  r.repeat(2000, 8);
  CHECK(r.localAlerts == 1 && r.now - r.detector.snapshot().firstWetMs == 2400);
}

void timing_across_rollover() {
  Rig r;
  r.now = UINT32_MAX - 999;
  r.sampling.reset(r.now);
  r.wifi = false;
  r.repeat(2000, 10);
  CHECK(r.localAlerts == 1 && r.eventCalls.empty());
  CHECK(r.now - r.detector.snapshot().firstWetMs == 1800);
  r.repeat(2000, 10);
  r.wifi = true;
  r.serviceCloud();
  CHECK(r.eventCalls.size() == 1);
  CHECK(r.now - r.detector.snapshot().firstWetMs == 3800);
}

int main() {
  const struct { const char* name; void (*run)(); } cases[] = {
    {"dry and ADC=3000 boundary", dry_and_boundary},
    {"9 samples: no alert", nine_not_confirmed},
    {"sample 10: one local alert and Event call", tenth_sample_alerts_once},
    {"530 wet samples: no repeat", continuous_wet_does_not_repeat},
    {"dry then wet again: new episode", dry_then_new_wet_episode},
    {"one dry sample resets 9-sample count", one_dry_sample_resets_confirmation},
    {"boot offline, reconnect while wet", boot_offline_reconnect_while_wet},
    {"ended offline episode is discarded", ended_episode_is_not_replayed},
    {"five reconnects do not repeat called Event", already_called_event_not_repeated_after_reconnect},
    {"Blynk down while Wi-Fi is up", cloud_outage_with_wifi_still_up},
    {"old offline episode cannot replace new episode", old_episode_does_not_replace_new_confirmation},
    {"stale snapshot rejected after dry/new episode", stale_snapshot_cannot_claim_ended_or_new_episode},
    {"network service paused 45 simulated seconds", network_not_serviced_does_not_stop_local_model},
    {"no catch-up samples and millis rollover", schedule_no_catchup_and_millis_wrap},
    {"V0 10-second limit and V1 refresh on reconnect", telemetry_rate_and_reconnect_latest_status},
    {"t command, cooldown, and real episode independence", test_command_does_not_consume_real_episode},
    {"no TLS time: local alert still works", tls_time_unavailable_keeps_local_alert},
    {"V0 range, V1 strings, and UTF-8 Event payload", public_values_and_utf8_messages},
    {"all 200 onset phases, independent of V0 schedule", response_for_each_millisecond_of_sample_phase},
    {"new episode timestamp and delayed loop", delayed_loop_and_new_episode_timing},
    {"detection and reconnect timestamps across millis wrap", timing_across_rollover},
  };
  unsigned failed = 0;
  std::cout << "SIMULATION ONLY - no ESP32, network or phone is used.\n";
  for (const auto& test : cases) {
    try {
      test.run();
      std::cout << "PASS " << test.name << '\n';
    } catch (const std::exception& error) {
      ++failed;
      std::cout << "FAIL " << test.name << ": " << error.what() << '\n';
    }
  }
  const unsigned total = sizeof(cases) / sizeof(cases[0]);
  std::cout << (total - failed) << '/' << total << " simulation tests passed.\n";
  return failed == 0 ? 0 : 1;
}
