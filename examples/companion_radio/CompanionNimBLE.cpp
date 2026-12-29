#include "CompanionNimBLE.h"
#if defined(ESP32) && defined(DMC_COMPANION_WEB) && defined(BLE_PIN_CODE)

// The UART service that the apps look for, as in SerialBLEInterface.
#define SERVICE_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define RX_UUID      "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define TX_UUID      "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

#define WRITE_INTERVAL    60     // millis between two frames
#define ADVERTISE_AGAIN   1000   // millis

void CompanionNimBLE::begin(const char* prefix, const char* name, uint32_t pin_code) {
  char shown[48];
  snprintf(shown, sizeof(shown), "%s%s", prefix, name);
  _pin_code = pin_code;

  NimBLEDevice::init(shown);
  NimBLEDevice::setMTU(MAX_FRAME_SIZE);
  // The radio shows a PIN and the phone enters it; they remember each other.
  NimBLEDevice::setSecurityAuth(true, true, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
  NimBLEDevice::setSecurityPasskey(pin_code);

  _server = NimBLEDevice::createServer();
  _server->setCallbacks(this, false);   // not on the heap, so the library may not delete it
  _server->advertiseOnDisconnect(false);

  // Nothing can be read or written without that PIN.
  NimBLEService* service = _server->createService(SERVICE_UUID);
  _tx = service->createCharacteristic(TX_UUID,
      NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN);
  NimBLECharacteristic* rx = service->createCharacteristic(RX_UUID,
      NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN);
  rx->setCallbacks(this);
  service->start();

  NimBLEAdvertising* advertising = NimBLEDevice::getAdvertising();
  advertising->addServiceUUID(SERVICE_UUID);
  advertising->setName(shown);
  advertising->setScanResponse(true);   // the name does not fit beside the service
}

void CompanionNimBLE::onConnect(NimBLEServer* server, ble_gap_conn_desc* desc) {
  _link = desc->conn_handle;
}

void CompanionNimBLE::onDisconnect(NimBLEServer* server) {
  _connected = false;
}

void CompanionNimBLE::onAuthenticationComplete(ble_gap_conn_desc* desc) {
  if (desc->sec_state.encrypted && desc->sec_state.authenticated && _enabled) _connected = true;
  else _server->disconnect(desc->conn_handle);
}

void CompanionNimBLE::onWrite(NimBLECharacteristic* characteristic) {
  NimBLEAttValue value = characteristic->getValue();
  if (value.length() == 0 || value.length() > MAX_FRAME_SIZE) return;
  Frame frame;
  frame.len = (uint8_t)value.length();
  memcpy(frame.buf, value.data(), frame.len);
  xQueueSend(_received, &frame, 0);
}

void CompanionNimBLE::clear() {
  xQueueReset(_received);
  _to_send = 0;
}

void CompanionNimBLE::advertise() {
  NimBLEDevice::getAdvertising()->start();
  _advertised = millis();
}

void CompanionNimBLE::enable() {
  if (_enabled || _server == nullptr) return;
  clear();
  _enabled = true;
  advertise();
}

void CompanionNimBLE::disable() {
  if (_server == nullptr) return;
  _enabled = false;
  NimBLEDevice::getAdvertising()->stop();
  if (_server->getConnectedCount() > 0) _server->disconnect(_link);
  _connected = _was_connected = false;
}

bool CompanionNimBLE::isWriteBusy() const {
  return millis() - _last_write < WRITE_INTERVAL;
}

size_t CompanionNimBLE::writeFrame(const uint8_t src[], size_t len) {
  if (!_connected || len == 0 || len > MAX_FRAME_SIZE || _to_send >= QUEUE_SIZE) return 0;
  _send[_to_send].len = (uint8_t)len;
  memcpy(_send[_to_send].buf, src, len);
  _to_send++;
  return len;
}

size_t CompanionNimBLE::checkRecvFrame(uint8_t dest[]) {
  if (_connected != _was_connected) {
    _was_connected = _connected;
    if (!_was_connected) clear();
  }
  if (_to_send > 0 && !isWriteBusy()) {
    _last_write = millis();
    _tx->setValue(_send[0].buf, _send[0].len);
    _tx->notify();
    _to_send--;
    memmove(&_send[0], &_send[1], _to_send * sizeof(Frame));
  }
  Frame frame;
  if (xQueueReceive(_received, &frame, 0) == pdTRUE) {
    memcpy(dest, frame.buf, frame.len);
    return frame.len;
  }
  // Also when the start of it failed, or when a phone left before it gave the PIN.
  if (_enabled && _server->getConnectedCount() == 0 && millis() - _advertised >= ADVERTISE_AGAIN) {
    if (!NimBLEDevice::getAdvertising()->isAdvertising()) NimBLEDevice::getAdvertising()->start();
    _advertised = millis();
  }
  return 0;
}

#endif
