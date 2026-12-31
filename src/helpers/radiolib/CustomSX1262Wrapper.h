#pragma once

#include "CustomSX1262.h"
#include "RadioLibWrappers.h"
#include "SX126xReset.h"
#include "SX126xRxDuty.h"

#ifndef USE_SX1262
#define USE_SX1262
#endif

class CustomSX1262Wrapper : public RadioLibWrapper {
public:
  CustomSX1262Wrapper(CustomSX1262& radio, mesh::MainBoard& board) : RadioLibWrapper(radio, board) { }

  void setParams(float freq, float bw, uint8_t sf, uint8_t cr) override {
    idle();  // standby while reconfiguring; the next recvRaw() restarts Rx
    ((CustomSX1262 *)_radio)->setFrequency(freq);
    ((CustomSX1262 *)_radio)->setSpreadingFactor(sf);
    ((CustomSX1262 *)_radio)->setBandwidth(bw);
    ((CustomSX1262 *)_radio)->setCodingRate(cr);
    updatePreamble(sf);
    PacketMillis pm = calcMaxPacketMillis(sf, bw, cr, preambleLengthForSF(sf));
    ((CustomSX1262 *)_radio)->setPreambleMillis(pm.preambleMillis);
    ((CustomSX1262 *)_radio)->setMaxPayloadMillis(pm.payloadMillis);
  }

  bool lastRxHadCRC() override {
    bool crc = true;
    ((CustomSX1262 *)_radio)->getLoRaRxHeaderInfo(NULL, &crc);
    return crc;
  }
  // DMC: a register that Semtech does not describe for this chip
  bool measuresFrequencyError() const override { return true; }
  bool readFrequencyError(float& hz) override {
    hz = ((CustomSX1262 *)_radio)->getFrequencyError();
    return true;
  }
  bool isReceivingPacket() override { 
    return ((CustomSX1262 *)_radio)->isReceiving();
  }
  float getCurrentRSSI() override {
    return ((CustomSX1262 *)_radio)->getRSSI(false);
  }
  float getLastRSSI() const override { return _rxps_cached ? _rxps_rssi : ((CustomSX1262 *)_radio)->getRSSI(); }
  float getLastSNR() const override { return _rxps_cached ? _rxps_snr : ((CustomSX1262 *)_radio)->getSNR(); }

  float packetScore(float snr, int packet_len) override {
    int sf = ((CustomSX1262 *)_radio)->spreadingFactor;
    return packetScoreInt(snr, sf, packet_len);
  }
  uint8_t getSpreadingFactor() const override { return ((CustomSX1262 *)_radio)->spreadingFactor; }
  virtual void powerOff() override {
    ((CustomSX1262 *)_radio)->sleep(false);
  }

  bool supportsRxBoostedGain() const override { return true; }
  bool setRxBoostedGainMode(bool en) override {
    bool ok = ((CustomSX1262 *)_radio)->setRxBoostedGainMode(en) == RADIOLIB_ERR_NONE;
    ((CustomSX1262 *)_radio)->applyAgcLockupFix();   // RadioLib just reset the retention list to the RX gain only
    return ok;
  }
  bool getRxBoostedGainMode() const override {
    return ((CustomSX1262 *)_radio)->getRxBoostedGainMode();
  }

  void doResetAGC() override { sx126xResetAGC((SX126x *)_radio, getRxBoostedGainMode()); ((CustomSX1262 *)_radio)->applyAgcLockupFix(); }

  // rx power save (receive duty cycle)
  bool supportsRxPowerSave() const override { return true; }
  bool rxDutyInputs(uint8_t& sf, float& bw_khz, uint32_t& transition_us) override {
    sf = ((CustomSX1262 *)_radio)->spreadingFactor;
    bw_khz = ((CustomSX1262 *)_radio)->bandwidthKhz;
    transition_us = sx126xRxDutyTransitionUs((SX126x *)_radio);
    return true;
  }
  int16_t startRxDutyCycle(uint32_t rx_us, uint32_t sleep_us) override {
    return sx126xStartRxDutyCycle((SX126x *)_radio, rx_us, sleep_us);
  }
  bool radioIsInRx() override { return sx126xIsInRx((SX126x *)_radio); }
};
