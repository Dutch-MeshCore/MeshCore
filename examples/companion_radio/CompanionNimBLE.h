#pragma once
#if defined(ESP32) && defined(DMC_COMPANION_WEB) && defined(BLE_PIN_CODE)

#include <atomic>
#include <helpers/BaseSerialInterface.h>
#include <NimBLEDevice.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

// DMC: the Bluetooth link of a companion with the web client. The same service, PIN and behaviour as
// SerialBLEInterface, on the NimBLE library: that takes much less memory, so that Bluetooth and Wi-Fi fit
// together on a board without PSRAM.
class CompanionNimBLE : public BaseSerialInterface, NimBLEServerCallbacks, NimBLECharacteristicCallbacks {
public:
  CompanionNimBLE() : _received(xQueueCreateStatic(QUEUE_SIZE, sizeof(Frame), _received_storage, &_received_state)) { }

  // Once. Shows up as prefix + name.
  void begin(const char* prefix, const char* name, uint32_t pin_code);

  void enable() override;
  void disable() override;
  bool isEnabled() const override { return _enabled; }
  bool isConnected() const override { return _connected; }
  bool isWriteBusy() const override;
  size_t writeFrame(const uint8_t src[], size_t len) override;
  size_t checkRecvFrame(uint8_t dest[]) override;

private:
  static const int QUEUE_SIZE = 4;
  struct Frame {
    uint8_t len;
    uint8_t buf[MAX_FRAME_SIZE];
  };

  NimBLEServer* _server = nullptr;
  NimBLECharacteristic* _tx = nullptr;
  uint32_t _pin_code = 0;
  bool _enabled = false, _was_connected = false;
  unsigned long _last_write = 0, _advertised = 0;
  int _to_send = 0;
  Frame _send[QUEUE_SIZE];
  // Set by the task of the library, read by the loop.
  std::atomic<bool> _connected{false};
  std::atomic<uint16_t> _link{0};
  uint8_t _received_storage[QUEUE_SIZE * sizeof(Frame)];
  StaticQueue_t _received_state;
  QueueHandle_t _received;

  void clear();
  void advertise();

  void onConnect(NimBLEServer* server, ble_gap_conn_desc* desc) override;
  void onDisconnect(NimBLEServer* server) override;
  uint32_t onPassKeyRequest() override { return _pin_code; }
  bool onConfirmPIN(uint32_t) override { return true; }
  void onAuthenticationComplete(ble_gap_conn_desc* desc) override;
  void onWrite(NimBLECharacteristic* characteristic) override;
};

#endif
