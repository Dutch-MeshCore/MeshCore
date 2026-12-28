#ifdef DMC_COMPANION_WEB

#include "MyMesh.h"
#include "CompanionWeb.h"
#include "CompanionWebGate.h"
#include "CompanionWebServer.h"
#include "CompanionSetupNet.h"
#include <helpers/ui/DisplayDriver.h>
#include "target.h"
#include <helpers/esp32/WebBrowserInterface.h>

#ifndef ESP32
  #error "The web client needs an ESP32"
#endif

static_assert(WS_BROWSER_MAX_CLIENTS <= CompanionWebAuth::MaxSockets, "every browser place needs a login place");
static_assert(WS_BROWSER_MAX_CLIENTS == 2, "one interface for every browser place");

static CompanionWebEnv s_env;   // its lock guards s_auth
static CompanionWebAuth s_auth(esp_random);
static CompanionWebGate<CompanionWebEnv> s_gate(s_auth, s_env, WS_PORT, CompanionWebServer::Port);
CompanionWebServer companion_web(s_auth, s_env);

static WebSocketCompanionServer s_sockets;
static WebBrowserInterface s_browser0(s_sockets, 0), s_browser1(s_sockets, 1);

// The setup network, empty when there is none. It keeps its password until the restart.
static char s_setup_name[CompanionSetupNet::NameSize];
static char s_setup_password[CompanionWebAuth::MaxPassword + 1];

static void startSetupNet() {
  companion_web.getPassword(s_setup_password);
  uint8_t mac[6];
  WiFi.macAddress(mac);
  CompanionSetupNet::name(mac, s_setup_name);
  s_env.setup = CompanionSetupNet::passwordFits(s_setup_password) && WiFi.softAP(s_setup_name, s_setup_password, 1, 0, 2);
  if (!s_env.setup) {
    s_setup_name[0] = 0;
    WiFi.mode(WIFI_OFF);
    Serial.println("Setup network could not start. Use set wifi.ssid and set wifi.pwd.");
    return;
  }
  WiFi.mode(WIFI_AP);
  board.setInhibitSleep(true);
  Serial.printf("Setup network: %s, with the web password. Page: http://%s\n", s_setup_name, WiFi.softAPIP().toString().c_str());
}

// On the first page of the screen, see companion-new/UITask.cpp. False: no setup network, so the normal page.
bool companionSetupDraw(DisplayDriver& display) {
  if (!s_setup_name[0]) return false;
  char line[22];
  const int x = display.width() / 2;
  display.setColor(UIColor::primary_txt);
  display.setTextSize(1);
  snprintf(line, sizeof(line), "Wi-Fi: %s", s_setup_name);
  display.drawTextCentered(x, 20, line);
  CompanionSetupNet::passwordLine(s_setup_password, line);
  display.drawTextCentered(x, 32, line);
  snprintf(line, sizeof(line), "http://%s", WiFi.softAPIP().toString().c_str());
  display.drawTextCentered(x, 44, line);
  return true;
}

void companionWebBegin(CompanionInterfaces& interfaces, const char* version, bool enabled, bool login, bool wifi_enabled, const char* ssid) {
  const bool setup = CompanionSetupNet::wanted(wifi_enabled, enabled, ssid);
  if (setup) WiFi.mode(WIFI_STA);   // the first password needs a radio that is on
  s_sockets.setBrowserGate(&s_gate);
  interfaces.addInterface(InterfaceType::Browser, &s_browser0);
  interfaces.addInterface(InterfaceType::Browser, &s_browser1);
  companion_web.begin(version, enabled, login);
  if (setup) startSetupNet();
}

void companionWebLoop(const char* node_name, bool wifi_on) {
  // Nothing of the network may run before Wi-Fi was started.
  const uint32_t address = s_env.setup ? (uint32_t)WiFi.softAPIP()
                         : wifi_on && WiFi.status() == WL_CONNECTED ? (uint32_t)WiFi.localIP() : 0;
  if (address != 0 && !s_sockets.listening()) s_sockets.begin(WS_PORT);
  if (s_sockets.listening()) s_sockets.tick();
#ifdef ENABLE_USB_INTERFACE
  const bool usb_free = false;   // an app can use it
#else
  const bool usb_free = true;
#endif
  companion_web.loop(node_name, address, s_sockets.listening(), usb_free);
}

// ---- MyMesh ------------------------------------------------------------------

// The page server makes room for an update over Wi-Fi.
void MyMesh::dmcWebHold(bool on) {
  if (on) companion_web.suspend(WebPortHold::Download);
  else companion_web.resume(WebPortHold::Download);
}

static CliOrigin originOf(InterfaceType type) {
  switch (type) {
    case InterfaceType::NONE:             // no client: the console on USB
    case InterfaceType::USB:
    case InterfaceType::HardwareSerial:
      return CliOrigin::Usb;
    case InterfaceType::Bluetooth:
      return CliOrigin::Ble;
    case InterfaceType::Browser:
      return CliOrigin::Browser;
    default:
      return CliOrigin::Tcp;
  }
}

bool MyMesh::dmcSetWebLogin(bool on) {
  const bool before = _cnet.web_login;
  _cnet.web_login = on;
  if (on != before && !saveCompanionNet(_cnet, *_store)) {
    _cnet.web_login = before;
    return false;
  }
  companion_web.setLoginRequired(on);
  return true;
}

// From handleCommand(), before the other commands. A command from the mesh gets none of these.
bool MyMesh::dmcWebCommand(const char* command, uint32_t sender_timestamp, char* reply) {
  if (sender_timestamp != 0) return false;
  const CliOrigin origin = originOf(static_cast<CompanionClientRouter*>(_serial)->askerType());

  // Passwords can be set from a page, not read.
  if (origin == CliOrigin::Browser) {
    const char* p = command;
    if (takeCliWord(p, "get") && (takeCliWord(p, "wifi.pwd") || takeCliWord(p, "snmp.community"))) {
      strcpy(reply, "Error: not shown in the web client");
      return true;
    }
  }

#ifdef BLE_PIN_CODE
  if (dmcBluetoothCommand(command, reply)) return true;
#endif
  const WebCommandParsed c = parseWebCommand(command);
  if (c.cmd == WebCommand::None) return false;
  if (!webCommandAllowed(c.cmd, origin)) {
    strcpy(reply, "ERR: only over USB or Bluetooth");
    return true;
  }
  if (c.cmd == WebCommand::Invalid || c.cmd == WebCommand::InvalidPassword) {
    StrHelper::strncpy(reply, c.arg, CompanionWebServer::MaxReply);
    return true;
  }
  if (c.cmd == WebCommand::SetEnabled) {
    _cnet.web_on = c.on;
    if (!saveCompanionNet(_cnet, *_store)) {
      strcpy(reply, "Error: could not be saved");
      return true;
    }
    companion_web.setEnabled(c.on);
    sprintf(reply, "> web.enabled is now %d", c.on ? 1 : 0);
    return true;
  }
  if (c.cmd == WebCommand::SetLogin) {
    strcpy(reply, dmcSetWebLogin(c.on) ? "> web.login is now " : "Error: could not be saved");
    if (reply[0] == '>') strcat(reply, c.on ? "1" : "0");
    return true;
  }
  const bool handled = companion_web.handleCommand(c, reply, CompanionWebServer::MaxReply);
  // Whoever sets a password wants it to be asked for.
  if (c.cmd == WebCommand::SetPassword && reply[0] == '>' && !dmcSetWebLogin(true)) strcpy(reply, "Error: could not be saved");
  return handled;
}

#endif
