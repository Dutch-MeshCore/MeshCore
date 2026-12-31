#pragma once

#include <Mesh.h>
#include <RadioLib.h>
#include "RxDutyCycle.h"

#ifdef USE_CC310_HW_CRYPTO
#include <Adafruit_nRFCrypto.h>
#endif
struct PacketMillis {
  uint32_t preambleMillis;  // preamble-detect -> header-valid deadline
  uint32_t payloadMillis;   // header-valid   -> rx-done deadline
};

class RadioLibWrapper : public mesh::Radio {
protected:
  PhysicalLayer* _radio;
  mesh::MainBoard* _board;
  uint32_t n_recv, n_sent, n_recv_errors;
  int16_t _noise_floor, _threshold;
  bool _cad_enabled;
  uint16_t _num_floor_samples;
  int32_t _floor_sample_sum;
  unsigned long last_recv_millis;
  unsigned long last_radio_interrupt_millis;  // updated on any ISR event, even CRC errors
  uint8_t _preamble_sf;

  // rx power save (receive duty cycle); level 0 = off, behaviour unchanged
  uint8_t _rxps_level;
  bool _rx_duty;          // the current receive was started duty-cycled
  bool _rxps_rearm;       // left duty cycle for a noise floor burst, go back when idle
  bool _rxps_cal_due;
  bool _rxps_cached;      // last packet's RSSI/SNR were read before re-arming
  uint32_t _rxps_next_cal;
  float _rxps_rssi, _rxps_snr;

  void idle() override;
  void startRecv() override;
  bool tryStartRxDuty();
  void rxpsNoiseFloorBurst();
  // radio-specific hooks for rx power save; defaults = unsupported
  virtual bool rxDutyInputs(uint8_t& sf, float& bw_khz, uint32_t& transition_us) { return false; }
  virtual int16_t startRxDutyCycle(uint32_t rx_us, uint32_t sleep_us) { return RADIOLIB_ERR_UNSUPPORTED; }
  virtual bool radioIsInRx() { return false; }
  float packetScoreInt(float snr, int sf, int packet_len);
  virtual bool isReceivingPacket() =0;
  virtual bool lastRxHadCRC() { return true; }
  float _freq_error = 0;        // DMC: of the last packet, in Hz
  bool _freq_error_ok = false;
  virtual bool readFrequencyError(float& hz) { return false; }
  virtual void doResetAGC();

public:
  RadioLibWrapper(PhysicalLayer& radio, mesh::MainBoard& board)
    : _radio(&radio), _board(&board), _preamble_sf(0),
      _rxps_level(0), _rx_duty(false), _rxps_rearm(false), _rxps_cal_due(false), _rxps_cached(false),
      _rxps_next_cal(0), _rxps_rssi(0), _rxps_snr(0) {
    n_recv = n_sent = n_recv_errors = 0;
    last_recv_millis = 0;
    last_radio_interrupt_millis = 0;
    _cad_enabled = false;
  }

  void begin() override;
  virtual void powerOff() { _radio->sleep(); }
  int recvRaw(uint8_t* bytes, int sz) override;
  uint32_t getEstAirtimeFor(int len_bytes) override;
  bool startSendRaw(const uint8_t* bytes, int len) override;
  bool isSendComplete() override;
  void onSendFinished() override;
  bool isInRecvMode() const override;
  bool isChannelActive();

  bool isReceiving() override;

  virtual void setParams(float freq, float bw, uint8_t sf, uint8_t cr) = 0;
  // Switch presets cleanly: standby, apply params, restart receive, and
  // start a fresh noise-floor estimate for the new channel (radio2).
  void retune(float freq, float bw, uint8_t sf, uint8_t cr);
  // true while a packet is being received or has arrived but not been read yet
  bool isMidReceive();
  uint32_t getRngSeed();
  void setTxPower(int8_t dbm);

  virtual float getCurrentRSSI() =0;
  virtual uint8_t getSpreadingFactor() const { return LORA_SF; }
  static uint16_t preambleLengthForSF(uint8_t sf) { return sf <= 8 ? 32 : 16; }
  void updatePreamble(uint8_t sf) { _preamble_sf = sf; _radio->setPreambleLength(preambleLengthForSF(sf)); }
  PacketMillis calcMaxPacketMillis(uint8_t sf, float bw, uint8_t cr, uint8_t preambleSymbols);
  virtual int16_t performChannelScan();

  int getNoiseFloor() const override { return _noise_floor; }
  void triggerNoiseFloorCalibrate(int threshold) override;
  void setCADEnabled(bool enable) override { _cad_enabled = enable; }
  void resetAGC() override;

  void loop() override;

  uint32_t getPacketsRecv() const { return n_recv; }
  uint32_t getPacketsRecvErrors() const override { return n_recv_errors; }
  uint32_t getPacketsSent() const { return n_sent; }
  void resetStats() { n_recv = n_sent = n_recv_errors = 0; }

  uint8_t getRadioState() const override;
  unsigned long getLastRecvMillis() const override { return last_recv_millis; }
  unsigned long getLastRadioInterruptMillis() const override { return last_radio_interrupt_millis; }

  virtual float getLastRSSI() const override;
  virtual float getLastSNR() const override;
  bool getLastFrequencyError(int32_t& hz) const override {
    if (_freq_error_ok) hz = lroundf(_freq_error);
    return _freq_error_ok;
  }

  float packetScore(float snr, int packet_len) override { return packetScoreInt(snr, 10, packet_len); }  // assume sf=10

  virtual bool supportsRxBoostedGain() const { return false; }
  virtual bool setRxBoostedGainMode(bool) { return false; }
  virtual bool getRxBoostedGainMode() const { return false; }
  
  // rx power save: SX126x receive duty cycle. Level 0 = off.
  virtual bool supportsRxPowerSave() const { return false; }
  bool setRxPowerSave(uint8_t level);   // false if unsupported or level out of range
  uint8_t getRxPowerSave() const { return _rxps_level; }
  RxDutyResult getRxPowerSaveTiming(RxDutyTiming* t);   // for the current radio params
  bool isRxDutyActive() const { return _rx_duty; }

  virtual bool configSideDetectors(const uint8_t sideDetSFs[], uint8_t num, float bw) { return false; }
};

/**
 * \brief  an RNG impl using the noise from the LoRa radio as entropy.
 *         NOTE: this is VERY SLOW!  Use only for things like creating new LocalIdentity
*/
class RadioNoiseListener : public mesh::RNG {
  PhysicalLayer* _radio;
public:
  RadioNoiseListener(PhysicalLayer& radio): _radio(&radio) { }

  void random(uint8_t* dest, size_t sz) override {
#ifdef USE_CC310_HW_CRYPTO
    nRFCrypto.Random.generate(dest, (uint16_t)sz);
    for (int i = 0; i < sz; i++) {
      dest[i] ^= _radio->randomByte() ^ (::random(0, 256) & 0xFF); // combine with Radio's entropy
    }
#else
    for (int i = 0; i < sz; i++) {
      dest[i] = _radio->randomByte() ^ (::random(0, 256) & 0xFF);
    }
#endif
  }
};
