
#define RADIOLIB_STATIC_ONLY 1
#include "RadioLibWrappers.h"

#define STATE_IDLE       0
#define STATE_RX         1
#define STATE_TX_WAIT    3
#define STATE_TX_DONE    4
#define STATE_INT_READY 16

#define NUM_NOISE_FLOOR_SAMPLES  64
#define SAMPLING_THRESHOLD  14

// With rx power save on, the noise floor is sampled in one short burst of
// continuous receive at this interval, instead of every loop.
#ifndef RXPS_NOISE_FLOOR_INTERVAL_MS
  #define RXPS_NOISE_FLOOR_INTERVAL_MS  60000
#endif

static volatile uint8_t state = STATE_IDLE;

// this function is called when a complete packet
// is transmitted by the module
static
#if defined(ESP8266) || defined(ESP32)
  ICACHE_RAM_ATTR
#endif
void setFlag(void) {
  // we sent a packet, set the flag
  state |= STATE_INT_READY;
}

void RadioLibWrapper::begin() {
  _radio->setPacketReceivedAction(setFlag);  // this is also SentComplete interrupt
  _preamble_sf = getSpreadingFactor();
  _radio->setPreambleLength(preambleLengthForSF(_preamble_sf)); // longer preamble for lower SF improves reliability
  state = STATE_IDLE;

  if (_board->getStartupReason() == BD_STARTUP_RX_PACKET) {  // received a LoRa packet (while in deep sleep)
    setFlag(); // LoRa packet is already received
  }

  _noise_floor = 0;
  _threshold = 0;
  _cad_enabled = false;

  // start average out some samples
  _num_floor_samples = 0;
  _floor_sample_sum = 0;
}

uint32_t RadioLibWrapper::getRngSeed() {
  return _radio->random(0x7FFFFFFF);
}

void RadioLibWrapper::setTxPower(int8_t dbm) {
#if defined(USE_LR2021)
  idle();
#endif
  _radio->setOutputPower(dbm);
}

void RadioLibWrapper::idle() {
  _radio->standby();
  state = STATE_IDLE;   // need another startReceive()
}

void RadioLibWrapper::triggerNoiseFloorCalibrate(int threshold) {
  _threshold = threshold;
  if (_rx_duty) {
    // per-loop RSSI reads would each stall on BUSY until the next listen window
    if ((int32_t)(millis() - _rxps_next_cal) >= 0) {
      _rxps_cal_due = true;
      _rxps_next_cal = millis() + RXPS_NOISE_FLOOR_INTERVAL_MS;
    }
    return;
  }
  if (_num_floor_samples >= NUM_NOISE_FLOOR_SAMPLES) {  // ignore trigger if currently sampling
    _num_floor_samples = 0;
    _floor_sample_sum = 0;
  }
}

void RadioLibWrapper::doResetAGC() {
  _radio->sleep();  // warm sleep to reset analog frontend
}

void RadioLibWrapper::resetAGC() {
  // make sure we're not mid-receive of packet!
  if ((state & STATE_INT_READY) != 0 || isReceivingPacket()) return;

  doResetAGC();
  state = STATE_IDLE;   // trigger a startReceive()

  // Reset noise floor sampling so it reconverges from scratch.
  // Without this, a stuck _noise_floor of -120 makes the sampling threshold
  // too low (-106) to accept normal samples (~-105), self-reinforcing the
  // stuck value even after the receiver has recovered.
  _noise_floor = 0;
  _num_floor_samples = 0;
  _floor_sample_sum = 0;
}

void RadioLibWrapper::loop() {
  if (_rxps_rearm && state == STATE_RX && !isReceivingPacket()) {
    _rxps_rearm = false;
    tryStartRxDuty();   // stays in continuous receive if this fails
  }
  if (_rx_duty) {
    if (_rxps_cal_due && state == STATE_RX) rxpsNoiseFloorBurst();
    return;
  }
  if (state == STATE_RX && _num_floor_samples < NUM_NOISE_FLOOR_SAMPLES) {
    if (!isReceivingPacket()) {
      int rssi = getCurrentRSSI();
      if (rssi < _noise_floor + SAMPLING_THRESHOLD) {  // only consider samples below current floor + sampling THRESHOLD
        _num_floor_samples++;
        _floor_sample_sum += rssi;
      }
    }
  } else if (_num_floor_samples >= NUM_NOISE_FLOOR_SAMPLES && _floor_sample_sum != 0) {
    _noise_floor = _floor_sample_sum / NUM_NOISE_FLOOR_SAMPLES;
    if (_noise_floor < -120) {
      _noise_floor = -120;    // clamp to lower bound of -120dBi
    }
    _floor_sample_sum = 0;

    #ifdef MESH_DEBUG_NOISE_FLOOR
    MESH_DEBUG_PRINTLN("RadioLibWrapper: noise_floor = %d", (int)_noise_floor);
    #endif
  }
}

bool RadioLibWrapper::tryStartRxDuty() {
  _rx_duty = false;
#ifdef DMC_NO_RXPS
  return false;   // receive duty cycle compiled out (flash-tight builds)
#endif
  if (_rxps_level == RXPS_LEVEL_OFF) return false;

  RxDutyTiming t;
  if (getRxPowerSaveTiming(&t) != RXPS_OK) return false;   // no room at these radio params: continuous receive
  int err = startRxDutyCycle(t.rx_us, t.sleep_us);
  if (err != RADIOLIB_ERR_NONE) {
    MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startRxDutyCycle(%d)", err);
    return false;
  }
  _rx_duty = true;
  state = STATE_RX;
  return true;
}

RxDutyResult RadioLibWrapper::getRxPowerSaveTiming(RxDutyTiming* t) {
#ifdef DMC_NO_RXPS
  return RXPS_ERR_PARAMS;
#endif
  uint8_t sf; float bw; uint32_t transition_us;
  if (_rxps_level == RXPS_LEVEL_OFF || !rxDutyInputs(sf, bw, transition_us)) return RXPS_ERR_PARAMS;
  // the preamble every MeshCore node sends at this SF
  return calcRxDutyTiming(sf, bw, preambleLengthForSF(sf), _rxps_level, transition_us, t);
}

bool RadioLibWrapper::setRxPowerSave(uint8_t level) {
#ifdef DMC_NO_RXPS
  return level == RXPS_LEVEL_OFF;
#endif
  if (level > RXPS_LEVEL_MAX) return false;
  if (level != RXPS_LEVEL_OFF && !supportsRxPowerSave()) return false;
  _rxps_level = level;
  if (level == RXPS_LEVEL_OFF) {
    _rxps_rearm = false;
    _rxps_cal_due = false;
    if (_rx_duty) {
      _rx_duty = false;
      if (state == STATE_RX) state = STATE_IDLE;   // recvRaw() restarts continuous receive
      _num_floor_samples = 0;                      // and the normal noise floor sampling
      _floor_sample_sum = 0;
    }
  } else {
    if (_num_floor_samples < NUM_NOISE_FLOOR_SAMPLES) {   // drop a half-done per-loop sampling run
      _num_floor_samples = NUM_NOISE_FLOOR_SAMPLES;
      _floor_sample_sum = 0;
    }
    _rxps_next_cal = millis();
    if (state == STATE_RX) {
      if (_rx_duty) state = STATE_IDLE;   // new level: re-arm with new timing
      else _rxps_rearm = true;            // switch over once nothing is being received
    }
  }
  return true;
}

// Samples the noise floor in one burst of continuous receive, then goes back
// to duty-cycled receive. If a packet starts during the burst the radio stays
// in continuous receive until it is done (recvRaw() re-arms afterwards).
void RadioLibWrapper::rxpsNoiseFloorBurst() {
  _rxps_cal_due = false;
#ifdef DMC_NO_RXPS
  return;
#endif
  if (_radio->startReceive() != RADIOLIB_ERR_NONE) {
    _rx_duty = false;
    state = STATE_IDLE;   // recvRaw() retries
    return;
  }
  _rx_duty = false;
  state = STATE_RX;
  delayMicroseconds(500);   // let the RSSI settle

  int32_t sum = 0;
  int n = 0;
  for (int i = 0; i < NUM_NOISE_FLOOR_SAMPLES * 2 && n < NUM_NOISE_FLOOR_SAMPLES; i++) {
    if (isReceivingPacket()) {
      _rxps_rearm = true;
      return;
    }
    int rssi = getCurrentRSSI();
    if (rssi < _noise_floor + SAMPLING_THRESHOLD) {
      sum += rssi;
      n++;
    }
    delayMicroseconds(250);
  }
  if (n >= NUM_NOISE_FLOOR_SAMPLES / 4) {
    _noise_floor = sum / n;
    if (_noise_floor < -120) _noise_floor = -120;
    #ifdef MESH_DEBUG_NOISE_FLOOR
    MESH_DEBUG_PRINTLN("RadioLibWrapper: noise_floor = %d (rx power save burst)", (int)_noise_floor);
    #endif
  }
  if (!tryStartRxDuty()) _rxps_rearm = true;
}

bool RadioLibWrapper::isReceiving() {
  // In duty-cycled receive an SPI access can wake the chip into standby (see
  // SX126xRxDuty.h), leaving it deaf. Then nothing was being received: start a
  // fresh listen window before checking.
  if (_rx_duty && state == STATE_RX && !radioIsInRx()) {
    tryStartRxDuty();
  }
  if (isReceivingPacket()) return true;

  return isChannelActive();
}

void RadioLibWrapper::startRecv() {
  if (tryStartRxDuty()) return;
  #if defined(USE_LR2021)
  _radio->standby(); // without this LR2021 can throw -706 when calling startReceive after hardware CAD when side detectors are enabled
  #endif
  int err = _radio->startReceive();
  if (err == RADIOLIB_ERR_NONE) {
    state = STATE_RX;
  } else {
    MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startReceive(%d)", err);
  }
}

bool RadioLibWrapper::isInRecvMode() const {
  return (state & ~STATE_INT_READY) == STATE_RX;
}

int RadioLibWrapper::recvRaw(uint8_t* bytes, int sz) {
  int len = 0;
  if (state & STATE_INT_READY) {
    last_radio_interrupt_millis = millis();   // ISR fired → radio hardware is alive
    len = _radio->getPacketLength();
    if (len > 0) {
      if (len > sz) { len = sz; }
      int err = _radio->readData(bytes, len);
      if (err == RADIOLIB_ERR_NONE && !lastRxHadCRC()) {
        err = RADIOLIB_ERR_LORA_HEADER_DAMAGED;  // header says no CRC, so the payload was never checked
      }
      _rxps_cached = _rx_duty;
      if (_rx_duty) {
        // read now: after the re-arm below each read would stall until the next listen window
        _rxps_rssi = _radio->getRSSI();
        _rxps_snr = _radio->getSNR();
      }
      _freq_error_ok = err == RADIOLIB_ERR_NONE && readFrequencyError(_freq_error);   // DMC: before the re-arm too
      if (err != RADIOLIB_ERR_NONE) {
        MESH_DEBUG_PRINTLN("RadioLibWrapper: error: readData(%d)", err);
        len = 0;
        n_recv_errors++;
      } else {
      //  Serial.print("  readData() -> "); Serial.println(len);
        n_recv++;
        last_recv_millis = millis();
      }
    }
    #if defined(USE_LR2021)
    state = STATE_RX;     // LR2021 stays in Rx after readData, calling startReceive while still in Rx throws -706 errors
    #else
    state = STATE_IDLE;   // need another startReceive()
    #endif
  }

  if (state != STATE_RX && !tryStartRxDuty()) {
    int err = _radio->startReceive();
    if (err == RADIOLIB_ERR_NONE) {
      state = STATE_RX;
    } else {
      MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startReceive(%d)", err);
    }
  }
  return len;
}

void RadioLibWrapper::retune(float freq, float bw, uint8_t sf, uint8_t cr) {
  idle();
  setParams(freq, bw, sf, cr);
  _noise_floor = 0;
  _num_floor_samples = 0;
  _floor_sample_sum = 0;
  startRecv();
}

bool RadioLibWrapper::isMidReceive() {
  if ((state & STATE_INT_READY) != 0 && (state & ~STATE_INT_READY) == STATE_RX) return true;   // packet waiting to be read
  return isReceivingPacket();
}

uint32_t RadioLibWrapper::getEstAirtimeFor(int len_bytes) {
  return _radio->getTimeOnAir(len_bytes) / 1000;
}

bool RadioLibWrapper::startSendRaw(const uint8_t* bytes, int len) {
  _board->onBeforeTransmit();
  int err = _radio->startTransmit((uint8_t *) bytes, len);
  if (err == RADIOLIB_ERR_NONE) {
    state = STATE_TX_WAIT;
    return true;
  }
  MESH_DEBUG_PRINTLN("RadioLibWrapper: error: startTransmit(%d)", err);
  idle();   // trigger another startRecv()
  _board->onAfterTransmit();
  return false;
}

bool RadioLibWrapper::isSendComplete() {
  if (state & STATE_INT_READY) {
    state = STATE_IDLE;
    n_sent++;
    return true;
  }
  return false;
}

void RadioLibWrapper::onSendFinished() {
  _radio->finishTransmit();
  _board->onAfterTransmit();
  state = STATE_IDLE;
}

int16_t RadioLibWrapper::performChannelScan() {
  return _radio->scanChannel();
}

bool RadioLibWrapper::isChannelActive() {
  // int.thresh: RSSI-based interference detection (relative to noise floor)
  if (_threshold != 0 && getCurrentRSSI() > _noise_floor + _threshold) return true;

  // cad: hardware channel activity detection
  if (_cad_enabled) {
    int16_t result = performChannelScan();
    // scanChannel() triggers DIO interrupt (CAD done) which sets STATE_INT_READY
    // via setFlag() ISR. Clear it before restarting RX so recvRaw() doesn't
    // try to read a non-existent packet and count a spurious recv error.
    state = STATE_IDLE;
    startRecv();
    if (result != RADIOLIB_CHANNEL_FREE) return true;
  }

  return false;
}

uint8_t RadioLibWrapper::getRadioState() const {
  return state;
}

float RadioLibWrapper::getLastRSSI() const {
  return _rxps_cached ? _rxps_rssi : _radio->getRSSI();
}
float RadioLibWrapper::getLastSNR() const {
  return _rxps_cached ? _rxps_snr : _radio->getSNR();
}

// Approximate SNR threshold per SF for successful reception (based on Semtech datasheets)
static float snr_threshold[] = {
    -7.5,  // SF7 needs at least -7.5 dB SNR
    -10,   // SF8 needs at least -10 dB SNR
    -12.5, // SF9 needs at least -12.5 dB SNR
    -15,  // SF10 needs at least -15 dB SNR
    -17.5,// SF11 needs at least -17.5 dB SNR
    -20   // SF12 needs at least -20 dB SNR
};

float RadioLibWrapper::packetScoreInt(float snr, int sf, int packet_len) {
  if (sf < 7) return 0.0f;

  if (snr < snr_threshold[sf - 7]) return 0.0f;    // Below threshold, no chance of success

  auto success_rate_based_on_snr = (snr - snr_threshold[sf - 7]) / 10.0;
  auto collision_penalty = 1 - (packet_len / 256.0);   // Assuming max packet of 256 bytes

  return max(0.0, min(1.0, success_rate_based_on_snr * collision_penalty));
}

PacketMillis RadioLibWrapper::calcMaxPacketMillis(uint8_t sf, float bw, uint8_t cr, uint8_t preambleSymbols) {
  // based on RadioLib's calculateTimeOnAir()
  uint32_t tsym_us = ((uint32_t)10000 << sf) / (bw * 10);
  uint32_t sfCoeff1_x4 = (sf == 5 || sf == 6) ? 25 : 17; // 6.25 : 4.25, semtech magic numbers to account for sync word + sfd

  // preamble + syncword + sfd + header
  uint32_t preamble_us = (((preambleSymbols + 8) * 4 + sfCoeff1_x4) * tsym_us) / 4;

  // airtime for max packet at current radio settings
  uint32_t total_us   = _radio->getTimeOnAir(MAX_TRANS_UNIT);
  // airtime for payload only (no preamble, header or SOF)
  uint32_t payload_us = total_us > preamble_us ? total_us - preamble_us : 4000 - preamble_us; // fallback to 4 secs at worst case
  // rescale payload_us for max possible CR
  if (cr >= 5 && cr < 8) { payload_us = (payload_us * 8) / cr; }

  return PacketMillis {(preamble_us + 999) / 1000, (payload_us + 999) / 1000};
}
