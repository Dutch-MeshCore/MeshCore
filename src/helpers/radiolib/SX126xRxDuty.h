#pragma once

#include <RadioLib.h>

// Receive duty cycle helpers shared by the SX1262, SX1268 and LLCC68 wrappers.

// Starts duty-cycled receive. Uses the same IRQ flags as the wrappers'
// continuous startReceive(), so PREAMBLE_DETECTED/HEADER_VALID still show up
// in isReceiving(); DIO1 still only fires on RxDone.
static inline int16_t sx126xStartRxDutyCycle(SX126x* radio, uint32_t rx_us, uint32_t sleep_us) {
  // RadioLib's startReceiveDutyCycle() does not switch the RF switch to RX
  // (startReceive() does, via launchMode()); boards whose switch is driven by
  // RXEN/TXEN pins would otherwise listen through the TX path.
  radio->mod->setRfSwitchState(Module::MODE_RX);
  return radio->startReceiveDutyCycle(rx_us, sleep_us,
      RADIOLIB_IRQ_RX_DEFAULT_FLAGS | (1UL << RADIOLIB_IRQ_PREAMBLE_DETECTED), RADIOLIB_IRQ_RX_DEFAULT_MASK);
}

// sleep -> listen overhead RadioLib subtracts from the programmed sleep:
// ~1 ms for the chip plus the TCXO start-up delay.
static inline uint32_t sx126xRxDutyTransitionUs(SX126x* radio) {
  return radio->tcxoDelay + 1000;
}

// While the chip sleeps BUSY is high, and RadioLib waits for BUSY low before
// each SPI transfer, so an access normally lands in the next listen window.
// A transfer that races the window closing wakes the chip into STDBY_RC
// instead, which ends the duty cycle. Tells whether it is still receiving
// (chip mode bits 6:4 of the status byte, 0x5 = RX).
static inline bool sx126xIsInRx(SX126x* radio) {
  return ((radio->getStatus() >> 4) & 0x07) == 0x05;
}
