// DMC: the last 24 hours for the web page, the MyMesh side. The samples are in CompanionSamples.h.

#include "MyMesh.h"

#ifdef DMC_COMPANION_WEB

void MyMesh::dmcSampleLoop() {
  const uint32_t now = millis();
  if (!_samples.due(now)) return;

  CompanionReading r;
  r.battery_mv = board.getBattMilliVolts();
  r.noise_floor = _radio->getNoiseFloor();
  r.last_rssi = radio_driver.getLastRSSI();
  r.last_snr = radio_driver.getLastSNR();
  r.sending_ms = getTotalAirTime();
  r.receiving_ms = getReceiveAirTime();
  r.received = radio_driver.getPacketsRecv();
  r.sent = radio_driver.getPacketsSent();
  r.errors = radio_driver.getPacketsRecvErrors();
  r.free_bytes = ESP.getFreeHeap();   // as `get web.status`
  _samples.add(now, r);
}

void MyMesh::dmcHeard(const uint8_t* raw, int len) {
  if (len > 0) _samples.heard(raw[0]);
}

bool MyMesh::dmcSendSamples(size_t len) {
  size_t size = _samples.answer(cmd_frame, len, millis(), out_frame, MAX_FRAME_SIZE);
  if (size == 0) return false;
  _serial->writeFrame(out_frame, size);
  return true;
}

#endif
