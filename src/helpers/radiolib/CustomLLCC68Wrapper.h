#pragma once

#include "CustomLLCC68.h"
#include "RadioLibWrappers.h"
#include "SX126xReset.h"
#include "SX126xRxDuty.h"

class CustomLLCC68Wrapper : public RadioLibWrapper {
public:
  CustomLLCC68Wrapper(CustomLLCC68& radio, mesh::MainBoard& board) : RadioLibWrapper(radio, board) { }

  void setParams(float freq, float bw, uint8_t sf, uint8_t cr) override {
    idle();  // standby while reconfiguring; the next recvRaw() restarts Rx
    ((CustomLLCC68 *)_radio)->setFrequency(freq);
    ((CustomLLCC68 *)_radio)->setSpreadingFactor(sf);
    ((CustomLLCC68 *)_radio)->setBandwidth(bw);
    ((CustomLLCC68 *)_radio)->setCodingRate(cr);
    updatePreamble(sf);
    PacketMillis pm = calcMaxPacketMillis(sf, bw, cr, preambleLengthForSF(sf));
    ((CustomLLCC68 *)_radio)->setPreambleMillis(pm.preambleMillis);
    ((CustomLLCC68 *)_radio)->setMaxPayloadMillis(pm.payloadMillis);

  }

  bool lastRxHadCRC() override {
    bool crc = true;
    ((CustomLLCC68 *)_radio)->getLoRaRxHeaderInfo(NULL, &crc);
    return crc;
  }
  bool isReceivingPacket() override { 
    return ((CustomLLCC68 *)_radio)->isReceiving();
  }
  float getCurrentRSSI() override {
    return ((CustomLLCC68 *)_radio)->getRSSI(false);
  }
  float getLastRSSI() const override { return _rxps_cached ? _rxps_rssi : ((CustomLLCC68 *)_radio)->getRSSI(); }
  float getLastSNR() const override { return _rxps_cached ? _rxps_snr : ((CustomLLCC68 *)_radio)->getSNR(); }

  bool measuresFrequencyError() const override { return true; }   // DMC
  bool readFrequencyError(float& hz) override {
    hz = ((CustomLLCC68 *)_radio)->getFrequencyError();
    return true;
  }

  float packetScore(float snr, int packet_len) override {
    int sf = ((CustomLLCC68 *)_radio)->spreadingFactor;
    return packetScoreInt(snr, sf, packet_len);
  }
  uint8_t getSpreadingFactor() const override { return ((CustomLLCC68 *)_radio)->spreadingFactor; }

  void doResetAGC() override { sx126xResetAGC((SX126x *)_radio, getRxBoostedGainMode()); }

  bool supportsRxBoostedGain() const override { return true; }
  bool setRxBoostedGainMode(bool en) override {
    return ((CustomLLCC68 *)_radio)->setRxBoostedGainMode(en) == RADIOLIB_ERR_NONE;
  }
  bool getRxBoostedGainMode() const override {
    return ((CustomLLCC68 *)_radio)->getRxBoostedGainMode();
  }

  // rx power save (receive duty cycle)
  bool supportsRxPowerSave() const override { return true; }
  bool rxDutyInputs(uint8_t& sf, float& bw_khz, uint32_t& transition_us) override {
    sf = ((CustomLLCC68 *)_radio)->spreadingFactor;
    bw_khz = ((CustomLLCC68 *)_radio)->bandwidthKhz;
    transition_us = sx126xRxDutyTransitionUs((SX126x *)_radio);
    return true;
  }
  int16_t startRxDutyCycle(uint32_t rx_us, uint32_t sleep_us) override {
    return sx126xStartRxDutyCycle((SX126x *)_radio, rx_us, sleep_us);
  }
  bool radioIsInRx() override { return sx126xIsInRx((SX126x *)_radio); }
};
