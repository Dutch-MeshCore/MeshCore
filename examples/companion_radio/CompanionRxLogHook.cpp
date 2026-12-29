// DMC: long packets for an app that asked, the MyMesh side. The frames are in CompanionRxLog.h.

#include "MyMesh.h"

// False: nobody asked, so logRxRaw() does what it always did.
bool MyMesh::dmcLogRx(float snr, float rssi, const uint8_t* raw, int len) {
  if (!CompanionRxLog::isLong(len)) return false;
#ifdef DMC_COMPANION_CLIENTS
  CompanionClientRouter& router = *static_cast<CompanionClientRouter*>(_serial);   // see routerOf()
  const uint8_t asked = _clients.rxLogClients(router);
  auto write = [&](uint8_t mask, const uint8_t* frame, size_t size) { return router.writeTo(mask, frame, size) == size; };
#else
  const uint8_t asked = rx_log_wants ? 1 : 0;   // one app
  auto write = [&](uint8_t mask, const uint8_t* frame, size_t size) {
    return !(mask & 1) || _serial->writeFrame(frame, size) == size;
  };
#endif
  if (!asked) return false;
  _rx_log.log(asked, snr, rssi, raw, len, out_frame, write);
  return true;
}

bool MyMesh::dmcRxLogCommand(size_t len) {
  const size_t size = CompanionRxLog::answer(cmd_frame, len, rx_log_wants, out_frame);
  if (size == 0) return false;
  _serial->writeFrame(out_frame, size);
  return true;
}
