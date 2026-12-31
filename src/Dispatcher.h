#pragma once

#include <MeshCore.h>
#include <Identity.h>
#include <Packet.h>
#include <Utils.h>
#include <string.h>
#include "helpers/TxDutyWindow.h"
#ifdef WITH_MQTT_BRIDGE
  #include "helpers/RadioWatchdog.h"
#endif
#include "helpers/TxBudget.h"

namespace mesh {

/**
 * \brief  Abstraction of local/volatile clock with Millisecond granularity.
*/
class MillisecondClock {
public:
  virtual unsigned long getMillis() = 0;
};

/**
 * \brief  Abstraction of this device's packet radio.
*/
class Radio {
public:
  virtual void begin() { }

  /**
   * \brief  polls for incoming raw packet.
   * \param  bytes  destination to store incoming raw packet.
   * \param  sz   maximum packet size allowed.
   * \returns 0 if no incoming data, otherwise length of complete packet received.
  */
  virtual int recvRaw(uint8_t* bytes, int sz) = 0;

  /**
   * \returns  estimated transmit air-time needed for packet of 'len_bytes', in milliseconds.
  */
  virtual uint32_t getEstAirtimeFor(int len_bytes) = 0;

  virtual float packetScore(float snr, int packet_len) = 0;

  /**
   * \brief  starts the raw packet send. (no wait)
   * \param  bytes   the raw packet data
   * \param  len  the length in bytes
   * \returns true if successfully started
  */
  virtual bool startSendRaw(const uint8_t* bytes, int len) = 0;

  /**
   * \returns true if the previous 'startSendRaw()' completed successfully.
  */
  virtual bool isSendComplete() = 0;

  /**
   * \brief  a hook for doing any necessary clean up after transmit.
  */
  virtual void onSendFinished() = 0;

  /**
   * \brief  do any processing needed on each loop cycle
   */
  virtual void loop() { }

  virtual void idle() { }
  virtual void startRecv() { }

  virtual int getNoiseFloor() const { return 0; }

  virtual void triggerNoiseFloorCalibrate(int threshold) { }

  virtual void setCADEnabled(bool enable) { }

  virtual void resetAGC() { }

  virtual uint8_t getRadioState() const { return 0; }
  virtual unsigned long getLastRecvMillis() const { return 0; }
  virtual unsigned long getLastRadioInterruptMillis() const { return 0; }

  virtual bool isInRecvMode() const = 0;

  /**
   * \returns  true if the radio is currently mid-receive of a packet.
  */
  virtual bool isReceiving() { return false; }

  virtual float getLastRSSI() const { return 0; }
  virtual float getLastSNR() const { return 0; }

  // DMC: how far the sender of the last packet was beside our own frequency, in Hz. False: not measured.
  virtual bool measuresFrequencyError() const { return false; }
  virtual bool getLastFrequencyError(int32_t& hz) const { return false; }

  /**
   * \returns  number of receive errors (e.g. CRC failures) since last reset; 0 if not tracked.
  */
  virtual uint32_t getPacketsRecvErrors() const { return 0; }
};

/**
 * \brief  An abstraction for managing instances of Packets (eg. in a static pool),
 *        and for managing the outbound packet queue.
*/
class PacketManager {
public:
  virtual Packet* allocNew() = 0;
  virtual void free(Packet* packet) = 0;

  virtual void queueOutbound(Packet* packet, uint8_t priority, uint32_t scheduled_for) = 0;
  virtual Packet* getNextOutbound(uint32_t now) = 0;    // by priority
  virtual int getOutboundCount(uint32_t now) const = 0;
  virtual int getOutboundTotal() const = 0;
  virtual int getFreeCount() const = 0;
  virtual Packet* getOutboundByIdx(int i) = 0;
  virtual Packet* removeOutboundByIdx(int i) = 0;
  virtual void queueInbound(Packet* packet, uint32_t scheduled_for) = 0;
  virtual Packet* getNextInbound(uint32_t now) = 0;
};

typedef uint32_t  DispatcherAction;

#define ACTION_RELEASE           (0)
#define ACTION_MANUAL_HOLD       (1)
#define ACTION_RETRANSMIT(pri)   (((uint32_t)1 + (pri))<<24)
#define ACTION_RETRANSMIT_DELAYED(pri, _delay)  ((((uint32_t)1 + (pri))<<24) | (_delay))

#define ERR_EVENT_FULL              (1 << 0)
#define ERR_EVENT_CAD_TIMEOUT       (1 << 1)
#define ERR_EVENT_STARTRX_TIMEOUT   (1 << 2)
#define ERR_EVENT_WATCHDOG_RESET    (1 << 3)
#define ERR_EVENT_RADIO_WATCHDOG    (1 << 4)
#define ERR_EVENT_DIAG1             (1 << 8)    // role-specific error flag

#ifndef RADIO_WATCHDOG_MS
  #define RADIO_WATCHDOG_MS  300000   // 5 minutes
#endif

/**
 * \brief  The low-level task that manages detecting incoming Packets, and the queueing
 *      and scheduling of outbound Packets.
*/
class Dispatcher {
  Packet* outbound;  // current outbound packet
  unsigned long outbound_expiry, outbound_start, total_air_time, rx_air_time;
  unsigned long last_radio_active_ms;   // updated on any TX or RX event; used by watchdog
#ifdef WITH_MQTT_BRIDGE
  RadioWatchdog radio_watchdog;
#endif
  unsigned long next_tx_time;
  unsigned long cad_busy_start;
  unsigned long radio_nonrx_start;
  unsigned long next_floor_calib_time, next_agc_reset_time;
  bool  prev_isrecv_mode;
  bool  nf_restart_pending;  // see requestNoiseFloorRestart()
  bool  loop_started;
  uint32_t n_sent_flood, n_sent_direct;
  uint32_t n_recv_flood, n_recv_direct;
  TxBudget _budget[2];     // airtime budget per radio preset (0 = home; 1 only used by radio2)
  unsigned long duty_cycle_window_ms;
  uint8_t _active_preset;  // preset the radio is tuned to (0 = home)
  uint8_t _ctx_preset;     // preset of the packet being processed: new packets inherit it
  unsigned long _preset_air_time[2];
  TxDutyWindow _tx_duty;   // rolling-window true TX duty cycle (metric + gate)

  void processRecvPacket(Packet* pkt);
  void updateTxBudget();

protected:
  PacketManager* _mgr;
  Radio* _radio;
  MillisecondClock* _ms;
  uint16_t _err_flags;

  Dispatcher(Radio& radio, MillisecondClock& ms, PacketManager& mgr)
    : _radio(&radio), _ms(&ms), _mgr(&mgr)
  {
    outbound = NULL;
    total_air_time = rx_air_time = 0;
    next_tx_time = ms.getMillis();
    cad_busy_start = 0;
    next_floor_calib_time = next_agc_reset_time = 0;
    _err_flags = 0;
    radio_nonrx_start = 0;
    prev_isrecv_mode = true;
    nf_restart_pending = false;
    loop_started = false;
    duty_cycle_window_ms = 3600000;
    last_radio_active_ms = 0;
    _active_preset = _ctx_preset = 0;
    _preset_air_time[0] = _preset_air_time[1] = 0;
    _tx_duty.reset(ms.getMillis());
  }

  virtual DispatcherAction onRecvPacket(Packet* pkt) = 0;

  virtual void logRxRaw(float snr, float rssi, const uint8_t raw[], int len) { }   // custom hook

  virtual void logRx(Packet* packet, int len, float score) { }   // hooks for custom logging
  virtual void logTx(Packet* packet, int len) { }
  virtual void logTxFail(Packet* packet, int len) { }
  virtual const char* getLogDateTime() { return ""; }

  virtual float getAirtimeBudgetFactor() const;
  // airtime budget factor for a preset; preset 0 (home) is getAirtimeBudgetFactor()
  virtual float getAirtimeBudgetFactorFor(uint8_t preset) const { return getAirtimeBudgetFactor(); }
  virtual int calcRxDelay(float score, uint32_t air_time) const;
  virtual uint32_t getCADFailRetryDelay() const;
  virtual uint32_t getCADFailMaxDuration() const;
  virtual int getInterferenceThreshold() const { return 0; }    // disabled by default
  virtual bool getCADEnabled() const { return false; }    // hardware CAD disabled by default
  virtual int getAGCResetInterval() const { return 0; }    // disabled by default
  virtual unsigned long getDutyCycleWindowMs() const { return 3600000; }
#ifdef WITH_MQTT_BRIDGE
  virtual uint32_t getRadioWatchdogMillis() const;  // observer-only radio recovery
#endif

  // Outbound queue hooks. The defaults are the plain packet manager queue;
  // radio2 overrides them to keep a separate queue for the alt preset.
  virtual void enqueueOutbound(Packet* packet, uint8_t priority, uint32_t scheduled_for) {
    _mgr->queueOutbound(packet, priority, scheduled_for);
  }
  // a received packet the mesh layer wants retransmitted
  virtual void routeRetransmit(Packet* packet, uint8_t priority, uint32_t delay_millis) {
    enqueueOutbound(packet, priority, futureMillis(delay_millis));
  }
  virtual int outboundCount(uint32_t now) { return _mgr->getOutboundCount(now); }
  virtual Packet* nextOutbound(uint32_t now) { return _mgr->getNextOutbound(now); }

  // the radio has been retuned to 'preset' (0 = home)
  void setActivePreset(uint8_t preset);

public:
  void begin();
  void loop();

  Packet* obtainNewPacket();
  void releasePacket(Packet* packet);
  void sendPacket(Packet* packet, uint8_t priority, uint32_t delay_millis=0);

  unsigned long getTotalAirTime() const { return total_air_time; }
  unsigned long getReceiveAirTime() const {return rx_air_time; }
  unsigned long getRemainingTxBudget() const { return _budget[_active_preset].budget_ms; }
  unsigned long getRemainingTxBudgetFor(uint8_t preset) const { return _budget[preset & 1].budget_ms; }
  unsigned long getPresetAirTime(uint8_t preset) const { return _preset_air_time[preset & 1]; }
  uint8_t getActivePreset() const { return _active_preset; }
  bool isSending() const { return outbound != NULL; }

  // Start the noise floor estimate over (via resetAGC) as soon as the radio is
  // neither sending nor receiving. Needed after an RX gain change such as the
  // FEM LNA: the estimate only takes samples up to 14 dB above itself, so it
  // follows a drop but cannot follow a ~20 dB rise.
  void requestNoiseFloorRestart() { nf_restart_pending = true; }

  // true for a `set radio.fem.rxgain ...` command that the board accepted
  static bool isRxGainChange(const char* command, const char* reply) {
    return strncmp(command, "set radio.fem.rxgain ", 21) == 0 && strncmp(reply, "OK", 2) == 0;
  }
  uint8_t getTxDutyCyclePercent();   // true TX duty cycle, 0..100 (% of wall-clock spent transmitting, ~60s window)
  uint32_t getNumSentFlood() const { return n_sent_flood; }
  uint32_t getNumSentDirect() const { return n_sent_direct; }
  uint32_t getNumRecvFlood() const { return n_recv_flood; }
  uint32_t getNumRecvDirect() const { return n_recv_direct; }
  uint16_t getErrFlags() const { return _err_flags; }  // Get error flags
  bool hasOutbound() const { return outbound != NULL; }
  bool isCurrentOutbound(const Packet* packet) const { return outbound == packet; }
  void resetStats() {
    n_sent_flood = n_sent_direct = n_recv_flood = n_recv_direct = 0;
    _err_flags = 0;
  }

  // helper methods
  bool millisHasNowPassed(unsigned long timestamp) const;
  unsigned long futureMillis(int millis_from_now) const;

  bool tryParsePacket(Packet* pkt, const uint8_t* raw, int len);

private:
  void checkRecv();
  void checkSend();
};

}
