// DMC: `tempradio` on a companion, the MyMesh side. What happens when is in CompanionTempRadio.h.

#include "MyMesh.h"

void MyMesh::dmcTempRadioLoop() {
  switch (_temp_radio.step(millis(), isSending())) {
    case CompanionTempRadio::Step::None:
      return;
    case CompanionTempRadio::Step::Apply: {
      const RadioSettings* s = _temp_radio.inUse();
      radio_driver.setParams(s->freq, s->bw, s->sf, s->cr);
      break;
    }
    case CompanionTempRadio::Step::Restore:
      radio_driver.setParams(_prefs.freq, _prefs.bw, _prefs.sf, _prefs.cr);
      break;
  }
  requestNoiseFloorRestart();   // it was measured on another frequency
}

// The frequency in use, for the automatic duty cycle. What apps read and write stays that of the saved
// settings: an app that sends back what it read must not save something temporary.
float MyMesh::dmcRadioFreq() const {
  const RadioSettings* s = _temp_radio.inUse();
  return s ? s->freq : _prefs.freq;
}

// Command 11 allows repeating only on some frequencies. Temporary settings do not get around that.
bool MyMesh::dmcMayRepeat() const {
  const RadioSettings* s = _temp_radio.inUse();
  return !s || isValidClientRepeatFreq((uint32_t)(s->freq * 1000.0f + 0.5f));
}
