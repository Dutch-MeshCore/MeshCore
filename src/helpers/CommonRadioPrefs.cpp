#include "CommonRadioPrefs.h"
#include "TxtDataHelpers.h"
#include "Utils.h"
#include "target.h"
#include "DutyCycleLimits.h"
#include "radiolib/RxDutyCycle.h"
#include <ctype.h>

namespace {

// strtof() and atof() also read "nan" and "inf". A NaN cannot be refused by a
// range check: no ordered comparison is true for it, and under -ffast-math,
// which nRF52 builds use, the compiler may assume it never occurs and fold any
// test on the parsed value away. So the text is checked before it is parsed:
// after optional white space and sign, a number starts with a digit or a '.'.
bool looksLikeANumber(const char* s) {
  while (isspace((unsigned char)*s)) s++;
  if (*s == '+' || *s == '-') s++;
  return isdigit((unsigned char)*s) || *s == '.';
}

#ifndef DMC_NO_RXPS
// "<level>, listen 41.5% (rx 46 ms, sleep 65 ms)" for the live radio settings
void formatRxPowerSave(char* dest, uint8_t level) {
  if (level == RXPS_LEVEL_OFF) {
    strcpy(dest, "off");
    return;
  }
  RxDutyTiming t;
  RxDutyResult r = radio_driver.getRxPowerSaveTiming(&t);
  if (r == RXPS_OK) {
    sprintf(dest, "%d, listen %d.%d%% (rx %u ms, sleep %u ms)", (int)level,
            (int)(t.listen_permille / 10), (int)(t.listen_permille % 10),
            (unsigned)((t.rx_us + 500) / 1000), (unsigned)((t.sleep_us + 500) / 1000));
  } else {
    sprintf(dest, "%d, inactive: preamble too short at these radio settings", (int)level);
  }
}
#endif

}  // namespace

bool CommonRadioPrefs::getByKey(const char* key, char* value, size_t max_len) {
  if (strcmp(key, "fem_rxgain") == 0) {
    snprintf(value, max_len, "%d", (uint32_t)getFEMRxGain());
    return true;
  }
  if (strcmp(key, "fem_txgain") == 0) {
    snprintf(value, max_len, "%d", (uint32_t)getFEMTxGain());
    return true;
  }
  return false;
}
bool CommonRadioPrefs::setByKey(const char* key, const char* value) {
  if (strcmp(key, "fem_rxgain") == 0) {
    setFEMRxGain(atoi(value));
    markDirty();
    return true;
  }
  if (strcmp(key, "fem_txgain") == 0) {
    setFEMTxGain(atoi(value));
    markDirty();
    return true;
  }
  return false;
}

bool CommonRadioPrefs::handleCommand(const char* command, uint32_t sender_timestamp, char* reply) {
  if (strcmp(command, "get radio") == 0) {
    char freq[16], bw[16];
    strcpy(freq, StrHelper::ftoa(getFreq()));
    strcpy(bw, StrHelper::ftoa3(getBandwidth()));
    sprintf(reply, "> %s,%s,%d,%d", freq, bw, (uint32_t)getSpreadFactor(), (uint32_t)getCodingRate());
    return true;
  }
  if (memcmp(command, "set radio ", 10) == 0) {
    char tmp[132];
    strncpy(tmp, &command[10], sizeof(tmp) - 1);   // CLI lines can exceed tmp
    tmp[sizeof(tmp) - 1] = 0;
    const char *parts[4];
    int num = mesh::Utils::parseTextParts(tmp, parts, 4);
    float freq  = num > 0 ? strtof(parts[0], nullptr) : 0.0f;
    float bw    = num > 1 ? strtof(parts[1], nullptr) : 0.0f;
    uint8_t sf  = num > 2 ? atoi(parts[2]) : 0;
    uint8_t cr  = num > 3 ? atoi(parts[3]) : 0;
    if (freq >= 150.0f && freq <= 2500.0f && sf >= 5 && sf <= 12 && cr >= 5 && cr <= 8 && bw >= 7.0f && bw <= 500.0f) {
      setSpreadFactor(sf);
      setCodingRate(cr);
      setFreq(freq);
      setBandwidth(bw);
      strcpy(reply, "OK - reboot to apply");
    } else {
      strcpy(reply, "Error, invalid radio params");
    }
    return true;
  }

  if (strcmp(command, "get freq") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getFreq()));
    return true;
  }

  if (strcmp(command, "get af") == 0) {
    float af = getEffectiveAirtimeFactor(getDutyCycleAuto(), getAirtimeFactor(), getFreq());
    sprintf(reply, "> %s", StrHelper::ftoa(af));
    return true;
  }
  if (memcmp(command, "set af ", 7) == 0) {
    char* end;
    float af = strtof(&command[7], &end);
    if (end == &command[7] || !looksLikeANumber(&command[7]) || af < 0 || af > 9) {
      strcpy(reply, "ERROR: af must be 0-9");
    } else {
      setAirtimeFactor(af);
      setDutyCycleAuto(0);   // manual af turns off frequency-derived duty cycle
      strcpy(reply, "OK");
    }
    return true;
  }

  if (strcmp(command, "get dutycycle") == 0) {
    float af = getEffectiveAirtimeFactor(getDutyCycleAuto(), getAirtimeFactor(), getFreq());
    float dc = 100.0f / (af + 1.0f);
    int dc_int = (int)dc;
    int dc_frac = (int)((dc - dc_int) * 10.0f + 0.5f);
    sprintf(reply, "> %d.%d%% (%s)", dc_int, dc_frac, getDutyCycleAuto() ? "auto" : "manual");
    return true;
  }
  if (memcmp(command, "set dutycycle ", 14) == 0) {
    if (memcmp(&command[14], "auto", 4) == 0) {
      setDutyCycleAuto(1);
      float actual = getMaxDutyCyclePercent(getFreq());
      int a_int = (int)actual;
      int a_frac = (int)((actual - a_int) * 10.0f + 0.5f);
      sprintf(reply, "OK - auto, %d.%d%%", a_int, a_frac);
    } else {
      float dc = atof(&command[14]);
      if (!looksLikeANumber(&command[14]) || dc < 1 || dc > 100) {
        strcpy(reply, "ERROR: dutycycle must be 1-100, or auto");
      } else {
        setAirtimeFactor(dutyCycleToAirtimeFactor(dc));
        setDutyCycleAuto(0);
        float actual = 100.0f / (getAirtimeFactor() + 1.0f);
        int a_int = (int)actual;
        int a_frac = (int)((actual - a_int) * 10.0f + 0.5f);
        sprintf(reply, "OK - %d.%d%%", a_int, a_frac);
      }
    }
    return true;
  }

  if (strcmp(command, "get int.thresh") == 0) {
    sprintf(reply, "> %d", (uint32_t) getIntThresh());
    return true;
  }
  if (memcmp(command, "set int.thresh ", 15) == 0) {
    setIntThresh(atoi(&command[15]));
    strcpy(reply, "OK");
    return true;
  }

  if (strcmp(command, "get cad") == 0) {
    sprintf(reply, "> %s", isCadEnabled() ? "on" : "off");
    return true;
  }
  if (memcmp(command, "set cad ", 8) == 0) {
    setCadEnabled(memcmp(&command[8], "on", 2) == 0);
    strcpy(reply, "OK");
    return true;
  }

  if (strcmp(command, "get radio.rxgain") == 0) {
    sprintf(reply, "> %s", getRxGain() != 0 ? "on" : "off");
    return true;
  }
  if (memcmp(command, "set radio.rxgain ", 17) == 0) {
    bool enabled = memcmp(&command[17], "on", 2) == 0;
    setRxGain(enabled);
    if (radio_driver.setRxBoostedGainMode(enabled)) {
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error: unsupported");
    }
    return true;
  }

#ifdef DMC_NO_RXPS
  // receive duty cycle compiled out on this build (flash-tight board)
  if (strcmp(command, "get radio.rxps") == 0) {
    strcpy(reply, "> unsupported");
    return true;
  }
  if (memcmp(command, "set radio.rxps ", 15) == 0) {
    strcpy(reply, "Error: unsupported");
    return true;
  }
#else
  if (strcmp(command, "get radio.rxps") == 0) {
    if (!hasRxPowerSave() || !radio_driver.supportsRxPowerSave()) {
      strcpy(reply, "> unsupported");
    } else {
      strcpy(reply, "> ");
      formatRxPowerSave(&reply[2], getRxPowerSave());
    }
    return true;
  }
  if (memcmp(command, "set radio.rxps ", 15) == 0) {
    uint8_t level;
    if (!parseRxDutyLevel(&command[15], &level)) {
      strcpy(reply, "Error, must be off or 1-3");
    } else if (level != RXPS_LEVEL_OFF && (!hasRxPowerSave() || !radio_driver.supportsRxPowerSave())) {
      strcpy(reply, "Error: unsupported");
    } else {
      setRxPowerSave(level);
      radio_driver.setRxPowerSave(level);
      strcpy(reply, "OK - ");
      formatRxPowerSave(&reply[5], level);
    }
    return true;
  }
#endif

  if (memcmp(command, "get tx", 6) == 0 && (command[6] == 0 || command[6] == ' ')) {
    sprintf(reply, "> %d", (int32_t) getTxPower());
    return true;
  }
  if (memcmp(command, "set tx ", 7) == 0) {
    setTxPower(atoi(&command[7]));
    radio_driver.setTxPower(getTxPower());
    strcpy(reply, "OK");
    return true;
  }

  if (strcmp(command, "get rxdelay") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getRxDelay()));
    return true;
  }
  if (memcmp(command, "set rxdelay ", 12) == 0) {
    float db = atof(&command[12]);
    if (db >= 0 && db <= 20.0f) {
      setRxDelay(db);
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be 0-20");
    }
    return true;
  }

  if (strcmp(command, "get agc.reset.interval") == 0) {
    sprintf(reply, "> %d", (uint32_t) getAgcResetInt());
    return true;
  }
  if (memcmp(command, "set agc.reset.interval ", 23) == 0) {
    int secs = atoi(&command[23]);
    secs = constrain(secs, 0, 255 * 4);
    setAgcResetInt((uint16_t) secs);
    sprintf(reply, "OK - interval rounded to %d", (uint32_t) getAgcResetInt());
    return true;
  }

  if (strcmp(command, "get path.hash.mode") == 0) {
    sprintf(reply, "> %d", (uint32_t)getHashMode());
    return true;
  }
  if (memcmp(command, "set path.hash.mode ", 19) == 0) {
    const char* config = command + 19;
    uint8_t mode = atoi(config);
    if (mode < 3) {
      setHashMode(mode);
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be 0,1, or 2");
    }
    return true;
  }

  if (strcmp(command, "get multi.acks") == 0) {
    sprintf(reply, "> %d", (uint32_t) getMultiAcks());
    return true;
  }
  if (memcmp(command, "set multi.acks ", 15) == 0) {
    setMultiAcks(atoi(&command[15]));
    strcpy(reply, "OK");
    return true;
  }

  if (strcmp(command, "get txdelay") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getFloodTxDelay()));
    return true;
  }
  if (memcmp(command, "set txdelay ", 12) == 0) {
    float f = atof(&command[12]);
    if (f >= 0 && f <= 2.0f) {
      setFloodTxDelay(f);
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be 0-2");
    }
    return true;
  }

  if (strcmp(command, "get direct.txdelay") == 0) {
    sprintf(reply, "> %s", StrHelper::ftoa(getDirectTxDelay()));
    return true;
  }
  if (memcmp(command, "set direct.txdelay ", 19) == 0) {
    float f = atof(&command[19]);
    if (f >= 0 && f <= 2.0f) {
      setDirectTxDelay(f);
      strcpy(reply, "OK");
    } else {
      strcpy(reply, "Error, must be 0-2");
    }
    return true;
  }

  return false; // not handled
}
