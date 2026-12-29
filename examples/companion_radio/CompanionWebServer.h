#pragma once

#ifdef DMC_COMPANION_WEB

// The web client's HTTP server on port 80: login, sessions and the tickets for the WebSocket.
//
// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore),
// branch observer-firmware-dev, commit 28a57bb2, MIT license, by way of Elektr0Vodka/meshcomod.

#include <atomic>
#include <mutex>
#include <WiFi.h>
#include "CompanionWebCommands.h"
#include "CompanionWebLocalName.h"
#include "CompanionWebLogin.h"
#include "CompanionWebPassword.h"
#include "CompanionWebRequestLimit.h"
#include <helpers/esp32/WebPortHandover.h>

#ifndef TCP_PORT
#define TCP_PORT 5000
#endif
#ifndef WS_PORT
#define WS_PORT 8765   // of the WebSocket for the page
#endif

class AsyncClient;
class AsyncServer;
class AsyncWebServer;
class AsyncWebServerRequest;
struct tcp_pcb;

// See CompanionWebGate.h. Its lock guards the CompanionWebAuth.
struct CompanionWebEnv {
  std::mutex mutex;
  void lock() { mutex.lock(); }
  void unlock() { mutex.unlock(); }
  uint32_t now() { return millis(); }
  void ip(char (&buf)[16]) {
    const IPAddress a = setup ? WiFi.softAPIP() : WiFi.localIP();
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
  }
  const char* hostname() { return WiFi.getHostname(); }
  const char* localName() { return local_name; }
  bool setup = false;   // on our own network, set once at the start
  char local_name[CompanionWebLocalName::Size] = {};   // the main loop writes it, others read it with the lock
};

// The library answers requests on its own task. That task only uses the login, the copies below that `_env` guards,
// and the connections. All public functions are for the main loop.
class CompanionWebServer {
public:
  static constexpr uint16_t Port = 80;
  // lwIP has 16 TCP connections, and listeners count too. TCP, WebSocket and this server listen, so 13 are left. Of
  // those, TCP has 1 client, and WebSocket has 2 and 2 handshakes. No proven maximum: connections that wait in the
  // listen queues come on top.
  static constexpr int MaxConnections = 3;
  static constexpr size_t MaxReply = 160;   // the longest reply of handleCommand(), with its end

  CompanionWebServer(CompanionWebAuth& auth, CompanionWebEnv& env) : _env(env), _login(auth, env) {}

  // Loads the password, or makes one at the first start. After SPIFFS and the radios have started.
  void begin(const char* version, bool enabled, bool login);
  void setEnabled(bool on);
  bool enabled() { return _login.enabled(); }
  void setLoginRequired(bool on) { _login.setRequired(on); }
  // `address`: 0 while there is no network. `ws_running`: the WebSocket server has started. `usb_free`: no app uses
  // USB, so text may go there.
  void loop(const char* node_name, uint32_t address, bool ws_running, bool usb_free);
  // For a command that webCommandAllowed() let through, all but SetEnabled and SetLogin. False: none of ours.
  bool handleCommand(const WebCommandParsed& c, char* reply, size_t size);
  // Closes the listener and its connections, and keeps them closed until every reason is resumed. Sessions stay.
  void suspend(WebPortHold::Reason reason);
  void resume(WebPortHold::Reason reason);
  bool listening() const { return _listener != nullptr; }
  void getPassword(char (&password)[CompanionWebAuth::MaxPassword + 1]) { _login.getPassword(password); }

private:
  struct Connection {
    AsyncClient* client = nullptr;   // null: free
    AsyncWebServerRequest* request = nullptr;
    tcp_pcb* pcb;                    // with the next two only to find it again, see resetLeftover()
    uint32_t remote_address;
    uint16_t remote_port;
    size_t received;
    CompanionWebRequestLimit limit;
    bool feeding, gone, refused;
    bool page;   // it is getting the page. Only used by the task of the library
  };
  enum class Closed : uint8_t { NoWifi, LowMemory, PortBusy };

  CompanionWebEnv& _env;
  CompanionWebLogin<CompanionWebEnv> _login;
  CompanionWebPassword _password{"/spiffs/web_auth", "/spiffs/web_auth.tmp", "/spiffs/web_auth.bak"};
  bool _provision = false;    // the first password is still to be made
  WebPasswordNotice _notice;
  char _node[32] = {};        // guarded by _env
  char _hostname[33] = {};    // guarded by _env
  const char* _version = "";

  AsyncWebServer* _routes = nullptr;
  AsyncServer* _listener = nullptr;
  std::atomic<uint32_t> _address{0};
  std::atomic<bool> _ws_running{false};
  Closed _closed = Closed::NoWifi;
  WebPortHold _hold;
  bool _check_now = true;
  bool _opened_before = false;
  bool _name_tried = false, _name_running = false, _name_missed = false;
  uint32_t _last_check = 0;

  std::mutex _connections_mutex;   // which places are taken, and _accepting
  Connection _connections[MaxConnections];
  bool _accepting = false;

  void provision(bool usb_free);
  void showPassword();
  bool changePassword(const char* password, bool announce);
  void useStoredPassword();
  void writeStatus(char* reply, size_t size);

  void open(uint32_t address);
  void close();
  void updateLocalName(const char* node_name);
  bool stopLocalName();
  void endSlowAnswers();
  void resetConnections(const bool (&which)[MaxConnections]);   // with _connections_mutex held

  void accept(AsyncClient* client);
  void release(Connection& c);
  void resetLeftover(const Connection& c);
  void acknowledged(Connection& c, size_t len, uint32_t time);
  void poll(Connection& c);
  void receive(Connection& c, void* data, size_t len);
  void addRoutes();
  void page(AsyncWebServerRequest* request);
  void login(AsyncWebServerRequest* request);
  void logout(AsyncWebServerRequest* request);
  void session(AsyncWebServerRequest* request, bool issue_ticket);
};

extern CompanionWebServer companion_web;

#endif
