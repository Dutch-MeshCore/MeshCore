#ifdef DMC_COMPANION_WEB

#include "MyMesh.h"
#include "CompanionWeb.h"
#include "CompanionWebGate.h"
#include "CompanionWebServer.h"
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

void companionWebBegin(CompanionInterfaces& interfaces, const char* version, bool enabled) {
  s_sockets.setBrowserGate(&s_gate);
  interfaces.addInterface(InterfaceType::Browser, &s_browser0);
  interfaces.addInterface(InterfaceType::Browser, &s_browser1);
  companion_web.begin(version, enabled);
}

void companionWebLoop(const char* node_name, bool wifi_on) {
  // Nothing of the network may run before Wi-Fi was started.
  const uint32_t address = wifi_on && WiFi.status() == WL_CONNECTED ? (uint32_t)WiFi.localIP() : 0;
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
  return companion_web.handleCommand(c, reply, CompanionWebServer::MaxReply);
}

#endif
