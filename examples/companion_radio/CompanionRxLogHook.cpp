// DMC: long packets, reception times and frequency errors for an app that asked, the MyMesh side. The frames are in CompanionRxLog.h.

#include "MyMesh.h"

// False: nobody asked, so logRxRaw() does what it always did.
bool MyMesh::dmcLogRx(float snr, float rssi, const uint8_t* raw, int len) {
  const uint32_t heard = millis();
  int32_t error;
  if (!_radio->getLastFrequencyError(error)) error = CompanionRxLog::NOT_MEASURED;
#ifdef DMC_COMPANION_CLIENTS
  CompanionClientRouter& router = *static_cast<CompanionClientRouter*>(_serial);   // see routerOf()
  const uint8_t longs = _clients.rxLogClients(router, CompanionRxLog::LONG_PACKETS);
  const uint8_t timed = _clients.rxLogClients(router, CompanionRxLog::WITH_TIME);
  const uint8_t measured = _clients.rxLogClients(router, CompanionRxLog::WITH_FREQUENCY);
  auto write = [&](uint8_t mask, const uint8_t* frame, size_t size) { return router.writeTo(mask, frame, size) == size; };
#else
  const uint8_t longs = rx_log_wants & CompanionRxLog::LONG_PACKETS ? 1 : 0;   // one app
  const uint8_t timed = rx_log_wants & CompanionRxLog::WITH_TIME ? 1 : 0;
  const uint8_t measured = rx_log_wants & CompanionRxLog::WITH_FREQUENCY ? 1 : 0;
  auto write = [&](uint8_t mask, const uint8_t* frame, size_t size) {
    return !(mask & 1) || _serial->writeFrame(frame, size) == size;
  };
#endif
  if (!timed && !measured && !(longs && CompanionRxLog::isLong(len))) return false;
  _rx_log.log(longs, timed, measured, heard, error, snr, rssi, raw, len, out_frame, write);
  return true;
}

bool MyMesh::dmcRxLogCommand(size_t len) {
  const size_t size = CompanionRxLog::answer(cmd_frame, len, rx_log_wants, millis(), _radio->measuresFrequencyError(), out_frame);
  if (size == 0) return false;
  _serial->writeFrame(out_frame, size);
  return true;
}
