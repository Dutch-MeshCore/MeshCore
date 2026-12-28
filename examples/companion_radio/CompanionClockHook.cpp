// DMC: NTP over Wi-Fi and the time of the mesh for a companion, the MyMesh side. The rules are in CompanionClock.h.

#include "MyMesh.h"

#ifdef DMC_COMPANION_WEB

#include <WiFi.h>
#include <RTClib.h>
#include <esp_sntp.h>

// The network task gives the time here, the main loop sets the clock. This replaces the version of ESP-IDF, which
// would set the clock without a check, and not the RTC of the board.
static volatile uint32_t s_ntp_time = 0;
static volatile bool s_ntp_new = false;

extern "C" void sntp_sync_time(struct timeval* tv) {
  s_ntp_time = (uint32_t)tv->tv_sec + (tv->tv_usec >= 500000 ? 1 : 0);
  s_ntp_new = true;
}

static bool s_ntp_running = false;
static char s_ntp_server[CCLOCK_SERVER_MAX];   // SNTP keeps the pointer

static void ntpStop() {
  if (s_ntp_running) sntp_stop();
  s_ntp_running = s_ntp_new = false;
}

static void ntpStart(const char* server) {
  StrHelper::strncpy(s_ntp_server, server[0] ? server : CCLOCK_SERVER, sizeof(s_ntp_server));
  sntp_setoperatingmode(SNTP_OPMODE_POLL);
  sntp_setservername(0, s_ntp_server);
  sntp_init();   // looks up the name and asks in the network task, and again when there is no answer
  s_ntp_running = true;
}

uint32_t companionClockMinEpoch() {
  return DateTime(__DATE__, __TIME__).unixtime() - 86400;
}

static uint32_t uptimeSecs(const MonotonicMillis& uptime) {
  return (uint32_t)(uptime.getMillis() / 1000);
}

// After the settings are read and the contacts gave the clock its first time.
void MyMesh::dmcClockBegin() {
  if (!_cclock.mesh.setQuorum(_cnet.clock_quorum)) _cnet.clock_quorum = _cclock.mesh.getQuorum();
  if (!_cclock.mesh.setWindow(_cnet.clock_window)) _cnet.clock_window = _cclock.mesh.getWindow();
  if (!_cclock.mesh.setTimeout(_cnet.clock_timeout)) _cnet.clock_timeout = _cclock.mesh.getTimeout();
  _cclock_uptime.update();
  _cclock.begin(getRTCClock()->getCurrentTime(), uptimeSecs(_cclock_uptime));
  _cclock.mesh.setEnabled(_cnet.clock_mesh);
}

void MyMesh::dmcClockCheck() {
  const uint32_t uptime = uptimeSecs(_cclock_uptime);
#if ENV_INCLUDE_GPS == 1
  // Mesh time never competes with a GPS that has a fix.
  LocationProvider* loc = sensors.getLocationProvider();
  if (_prefs.gps_enabled && loc != NULL && loc->hasValidFix()) _cclock.mesh.markExternal(MeshClock::SRC_GPS);
#endif
  uint32_t time;
  if (_cclock.poll(getRTCClock()->getCurrentTime(), uptime, &time)) getRTCClock()->setCurrentTime(time);
}

void MyMesh::dmcClockLoop() {
  _cclock_uptime.update();
  if (_cnet.ntp_on && !s_ntp_running && WiFi.status() == WL_CONNECTED) ntpStart(_cnet.ntp_server);
  if (s_ntp_new) {
    s_ntp_new = false;
    const uint32_t time = s_ntp_time;
    if (_cnet.ntp_on && _cclock.ntpAnswer(time, getRTCClock()->getCurrentTime(), uptimeSecs(_cclock_uptime))) {
      getRTCClock()->setCurrentTime(time);
    }
  }
  if (_cclock_next && !millisHasNowPassed(_cclock_next)) return;
  _cclock_next = futureMillis(5000);
  dmcClockCheck();
}

// A verified advert. Shared contacts carry an old time: their codes { 0, 0 } mean 'send to nowhere'.
void MyMesh::dmcClockAdvert(const mesh::Packet* packet, const mesh::Identity& id, uint32_t timestamp) {
  if (!_cclock.mesh.isEnabled()) return;
  if (packet->hasTransportCodes() && packet->transport_codes[0] == 0 && packet->transport_codes[1] == 0) return;
  if (_cclock.mesh.addSample(id.pub_key, timestamp, uptimeSecs(_cclock_uptime))) dmcClockCheck();
}

// While NTP answers, the phone of an app does not know the time better.
bool MyMesh::dmcKeepsClock() const {
  return _cnet.ntp_on && _cclock.ntpKeeps(uptimeSecs(_cclock_uptime));
}

static bool parseNumber(const char* s, uint32_t* out) {
  uint32_t v = 0;
  if (*s == 0) return false;
  for (; *s; s++) {
    if (*s < '0' || *s > '9' || v > 100000) return false;
    v = v * 10 + (*s - '0');
  }
  *out = v;
  return true;
}

static void formatTime(uint32_t t, char* out, size_t size) {
  DateTime dt(t);
  snprintf(out, size, "%02d:%02d %d/%d/%d", dt.hour(), dt.minute(), dt.day(), dt.month(), dt.year());
}

// The same words as `clock mesh` of a repeater.
static void meshStatus(const MeshClock& mesh, uint32_t now, char* reply) {
  char now_s[24], last[24] = "never", step[16] = "";
  formatTime(now, now_s, sizeof(now_s));
  const MeshClock::State state = mesh.getState();
  if (state == MeshClock::OFF) {
    snprintf(reply, CNET_REPLY_SIZE, "> off, now %s UTC", now_s);
  } else if (state == MeshClock::STANDBY) {
    snprintf(reply, CNET_REPLY_SIZE, "> on, standby (%s), now %s UTC", MeshClock::sourceName(mesh.getSource()), now_s);
  } else {
    if (mesh.getSyncCount() > 0) {
      formatTime(mesh.getLastSyncTime(), last, sizeof(last));
      MeshClock::formatStep(mesh.getLastStep(), step, sizeof(step));
    }
    snprintf(reply, CNET_REPLY_SIZE, "> on, %s, src %d/%d w%us t%um, last %s%s%s, now %s UTC", MeshClock::stateName(state),
             mesh.getSourceCount(), (int)mesh.getQuorum(), (unsigned)mesh.getWindow(), (unsigned)mesh.getTimeout(),
             last, step[0] ? " " : "", step, now_s);
  }
}

// From handleCommand().
bool MyMesh::dmcClockCommand(const char* command, char* reply) {
  const ClockCommandParsed c = CompanionClock::parse(command);
  MeshClock& mesh = _cclock.mesh;
  const CompanionNetPrefs before = _cnet;
  uint32_t v = 0;

  switch (c.cmd) {
    case ClockCommand::None:
      return false;
    case ClockCommand::Invalid:
      strcpy(reply, c.arg);
      return true;
    case ClockCommand::NtpGet:
      strcpy(reply, _cnet.ntp_on ? "> on" : "> off");
      return true;
    case ClockCommand::NtpStatus:
      _cclock.ntpStatus(_cnet.ntp_on, WiFi.status() == WL_CONNECTED, uptimeSecs(_cclock_uptime), reply, CNET_REPLY_SIZE);
      return true;
    case ClockCommand::ServerGet:
      snprintf(reply, CNET_REPLY_SIZE, "> %s", _cnet.ntp_server[0] ? _cnet.ntp_server : CCLOCK_SERVER);
      return true;
    case ClockCommand::NtpSet:
      _cnet.ntp_on = c.on;
      snprintf(reply, CNET_REPLY_SIZE, "> ntp is now %s", c.on ? "on" : "off");
      break;
    case ClockCommand::ServerSet:
      StrHelper::strncpy(_cnet.ntp_server, c.arg, sizeof(_cnet.ntp_server));
      snprintf(reply, CNET_REPLY_SIZE, "> ntp.server is now %s", c.arg[0] ? c.arg : CCLOCK_SERVER);
      break;
    case ClockCommand::Mesh:
      if (c.arg[0] == 0) {
        meshStatus(mesh, getRTCClock()->getCurrentTime(), reply);
        return true;
      }
      strcpy(reply, "OK");
      if (strcmp(c.arg, "on") == 0 || strcmp(c.arg, "off") == 0) {
        _cnet.clock_mesh = c.arg[1] == 'n';
      } else if (strncmp(c.arg, "quorum ", 7) == 0) {
        if (!parseNumber(&c.arg[7], &v) || !mesh.setQuorum(v)) {
          sprintf(reply, "Err - quorum %d-%d", (int)MeshClock::QUORUM_MIN, (int)MeshClock::QUORUM_MAX);
          return true;
        }
        _cnet.clock_quorum = (uint8_t)v;
      } else if (strncmp(c.arg, "window ", 7) == 0) {
        if (!parseNumber(&c.arg[7], &v) || !mesh.setWindow(v)) {
          sprintf(reply, "Err - window %u-%u secs", (unsigned)MeshClock::WINDOW_MIN, (unsigned)MeshClock::WINDOW_MAX);
          return true;
        }
        _cnet.clock_window = (uint16_t)v;
      } else if (strncmp(c.arg, "timeout ", 8) == 0) {
        if (!parseNumber(&c.arg[8], &v) || !mesh.setTimeout(v)) {
          sprintf(reply, "Err - timeout %u-%u mins", (unsigned)MeshClock::TIMEOUT_MIN, (unsigned)MeshClock::TIMEOUT_MAX);
          return true;
        }
        _cnet.clock_timeout = (uint16_t)v;
      } else {
        strcpy(reply, "Err - clock mesh [on|off|quorum N|window secs|timeout mins]");
        return true;
      }
      break;
  }

  if (!saveCompanionNet(_cnet, *_store)) {
    _cnet = before;
    mesh.setQuorum(_cnet.clock_quorum);
    mesh.setWindow(_cnet.clock_window);
    mesh.setTimeout(_cnet.clock_timeout);
    strcpy(reply, "Error: could not be saved");
    return true;
  }
  if (c.cmd == ClockCommand::Mesh) {
    mesh.setEnabled(_cnet.clock_mesh);
    dmcClockCheck();   // decides right away who has the clock
  } else {
    ntpStop();         // the loop starts it again
    _cclock.ntpRestart();
  }
  return true;
}

#endif
