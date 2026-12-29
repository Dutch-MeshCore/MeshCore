#ifdef DMC_COMPANION_WEB

// Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore),
// branch observer-firmware-dev, commit 28a57bb2, MIT license, by way of Elektr0Vodka/meshcomod.

#include "CompanionWebServer.h"
#include "CompanionWebRequest.h"
#include "CompanionWebUiAsset.h"   // made by scripts/generate_companion_web.py
#include "CompanionWebMemory.h"
#include "CompanionWebText.h"
#include "MyMesh.h"   // FIRMWARE_VER_CODE
#include <algorithm>
#include <ESPAsyncWebServer.h>
#include <esp_random.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/priv/tcpip_priv.h>
#include <lwip/tcp.h>
#include <mdns.h>
#include <new>

using Token = CompanionWebAuth::Token;
using CompanionWebRequest::uniqueHeader;

static const char WS_PATH[] = "/companion";
static const char OK_JSON[] = "{\"ok\":true}";
static const size_t MAX_BODY = 512;
static const size_t MAX_REQUEST = 3072;   // all of it, see also CompanionWebRequestLimit
static const uint32_t CHECK_MS = 1000;

// The library calls its private AsyncWebServerRequest::_onData() from a handler that it installs. To count the bytes
// before that, receive() takes the place of the handler. An explicit instantiation may name a private member.
using RequestData = void (AsyncWebServerRequest::*)(void*, size_t);
RequestData requestData();
template <RequestData Member>
struct RevealRequestData {
  friend RequestData requestData() { return Member; }
};
template struct RevealRequestData<&AsyncWebServerRequest::_onData>;

// esp_random() is only random while a radio is on.
static bool canGenerate() { return WiFi.getMode() != WIFI_MODE_NULL; }

// --- Password and commands, main loop ---

void CompanionWebServer::showPassword() { Serial.printf("Web password: %s\n", _password.value()); }

void CompanionWebServer::begin(const char* version, bool enabled, bool login) {
  _version = version;
  _login.setEnabled(enabled);
  _login.setRequired(login);
  _provision = _password.load() == CompanionWebPassword::Load::Missing;
  _login.setPassword(_password.value());
  if (_provision) provision(true);
  else if (!_password.value()[0]) Serial.println("Web password cannot be read. Use web.password reset.");
  else if (_password.announce()) {
    showPassword();
    _notice.shown(millis());
  }
  addRoutes();
}

// If an app uses USB, the password shows at the next start.
void CompanionWebServer::provision(bool usb_free) {
  if (!canGenerate()) return;   // loop() tries again
  _provision = false;
  char generated[13];
  CompanionWebPassword::generate(generated, esp_random);
  if (!_password.save(generated, true)) {
    if (usb_free) Serial.println("Web password could not be saved. Use web.password reset.");
    return;
  }
  _login.setPassword(_password.value());
  if (!usb_free) return;
  showPassword();
  _notice.shown(millis());
}

// After a failed save. The login always goes by what the file holds, so that a restart changes nothing.
void CompanionWebServer::useStoredPassword() {
  _password.load();
  char current[CompanionWebAuth::MaxPassword + 1];
  _login.getPassword(current);
  if (strcmp(current, _password.value())) _login.setPassword(_password.value());
}

// Until the new password is saved, the old one works. Then all sessions end, also one opened meanwhile.
bool CompanionWebServer::changePassword(const char* password, bool announce) {
  _provision = false;
  _notice.cancel();
  if (!_password.save(password, announce, true)) {
    useStoredPassword();
    return false;
  }
  _login.setPassword(_password.value());
  return true;
}

bool CompanionWebServer::handleCommand(const WebCommandParsed& c, char* reply, size_t size) {
  switch (c.cmd) {
    case WebCommand::GetPassword: {
      char password[CompanionWebAuth::MaxPassword + 1];
      _login.getPassword(password);
      if (password[0]) snprintf(reply, size, "> %s", password);
      else strlcpy(reply, _provision ? "ERR: none yet, turn Wi-Fi on first" : "ERR: none, use web.password reset", size);
      return true;
    }
    case WebCommand::SetPassword:
      strlcpy(reply, changePassword(c.arg, false) ? "> web.password updated" : "ERR: could not be saved", size);
      return true;
    case WebCommand::ResetPassword: {
      if (!canGenerate()) {
        strlcpy(reply, "ERR: turn Wi-Fi on first", size);
        return true;
      }
      char generated[13];
      CompanionWebPassword::generate(generated, esp_random);
      strlcpy(reply, changePassword(generated, true) ? "> web.password updated" : "ERR: could not be saved", size);
      return true;
    }
    case WebCommand::GetEnabled:
      strlcpy(reply, _login.enabled() ? "> 1" : "> 0", size);
      return true;
    case WebCommand::GetLogin:
      strlcpy(reply, _login.required() ? "> 1" : "> 0", size);
      return true;
    case WebCommand::GetStatus:
      writeStatus(reply, size);
      return true;
    default:
      return false;
  }
}

void CompanionWebServer::setEnabled(bool on) {
  _login.setEnabled(on);   // the WebSocket server closes the browsers, see CompanionWebGate::revoked()
  if (!on) close();
  _check_now = true;
}

void CompanionWebServer::writeStatus(char* reply, size_t size) {
  char where[56] = "";
  char name[sizeof(" name=") + CompanionWebLocalName::Size] = "";
  if (!_login.enabled()) {
    // nothing to add
  } else if (_hold.any()) {
    snprintf(where, sizeof(where), " (%s)", _hold.text());
  } else if (_listener != nullptr) {
    snprintf(where, sizeof(where), " http://%s", IPAddress(_address.load()).toString().c_str());
    if (_env.local_name[0]) snprintf(name, sizeof(name), " name=%s", _env.local_name);
  } else {
    strlcpy(where, _closed == Closed::LowMemory  ? " (closed, not enough memory)"
                   : _closed == Closed::PortBusy ? " (closed, port 80 is busy)"
                                                 : " (closed, no Wi-Fi)", sizeof(where));
  }
  snprintf(reply, size, "> web=%s%s%s browsers=%d free=%u block=%u lowest=%u", _login.enabled() ? "on" : "off", where,
           name, _login.browsers(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), (unsigned)ESP.getMinFreeHeap());
}

// --- Listener, main loop ---

void CompanionWebServer::loop(const char* node_name, uint32_t address, bool ws_running, bool usb_free) {
  _ws_running = ws_running;
  const uint32_t now = millis();
  if (!_check_now && now - _last_check < CHECK_MS) return;
  _check_now = false;
  _last_check = now;

  if (_provision) provision(usb_free);
  // The first login with a generated password: it needs no showing any more.
  if (_login.takeLoggedIn()) {
    _notice.cancel();
    if (_password.announce() && !_password.save(_password.value(), false)) useStoredPassword();
  }
  // Not `now`: provision() may have shown the password after that.
  if (_notice.due(millis(), usb_free)) showPassword();

  const char* hostname = WiFi.getHostname();
  {
    std::lock_guard<CompanionWebEnv> guard(_env);
    strlcpy(_node, node_name, sizeof(_node));
    strlcpy(_hostname, hostname ? hostname : "", sizeof(_hostname));
  }

  endSlowAnswers();
  if (_hold.any() || !_login.enabled()) return;   // closed already
  if (!address) {
    // A short drop changes nothing. When Wi-Fi is switched off or starts anew, the WebSocket server stops too.
    if (!ws_running) close();
    if (_listener == nullptr) _closed = Closed::NoWifi;
    return;
  }
  if (_listener != nullptr && _address != address) close();
  if (_listener == nullptr) open(address);
  if (_listener != nullptr) updateLocalName(node_name);
}

void CompanionWebServer::suspend(WebPortHold::Reason reason) {
  _hold.add(reason);
  close();
}

void CompanionWebServer::resume(WebPortHold::Reason reason) {
  _hold.remove(reason);
  _check_now = true;
}

// A new AsyncServer each time, because it takes its address only when it is made.
void CompanionWebServer::open(uint32_t address) {
  const auto fits = [this] {
    return CompanionWebMemory::serverFits(ESP.getFreeHeap(), ESP.getMaxAllocHeap(), _opened_before);
  };
  if (!fits() && !(stopLocalName() && fits())) {   // the page matters more than its name
    _closed = Closed::LowMemory;
    return;
  }
  AsyncServer* listener = new (std::nothrow) AsyncServer(IPAddress(address), Port);
  if (listener == nullptr) {
    _closed = Closed::LowMemory;
    return;
  }
  listener->onClient([](void* self, AsyncClient* client) { static_cast<CompanionWebServer*>(self)->accept(client); }, this);
  listener->setNoDelay(true);
  _address = address;
  {
    std::lock_guard<std::mutex> guard(_connections_mutex);
    _accepting = true;
  }
  _opened_before = true;   // the task of the library stays
  listener->begin();
  _listener = listener;
  if (listener->status() != LISTEN) {
    close();
    _closed = Closed::PortBusy;
  }
}

// The library follows Wi-Fi by itself. Without it, the IP address still works.
void CompanionWebServer::updateLocalName(const char* node_name) {
  if (!_name_running) {
    if (_name_tried) return;
    if (!CompanionWebMemory::nameFits(ESP.getFreeHeap(), ESP.getMaxAllocHeap())) return;
    _name_tried = true;
    if (mdns_init() != ESP_OK) return;
    if (mdns_hostname_set(CompanionWebLocalName::Base) != ESP_OK) {   // waits until the name is set
      mdns_free();
      return;
    }
    // So that apps find the radio, as in the other Wi-Fi builds.
    char node[sizeof(_node)];
    CompanionWebText::plain(node_name, node);
    mdns_instance_name_set(node);
    char code[8];
    snprintf(code, sizeof(code), "%d", (int)FIRMWARE_VER_CODE);
    mdns_txt_item_t texts[] = {{(char*)"node-name", node}, {(char*)"firmware-version", (char*)_version},
                               {(char*)"protocol-version", code}};
    mdns_service_add(nullptr, "_meshcore", "_tcp", TCP_PORT, texts, 3);
    mdns_service_add(nullptr, "_http", "_tcp", Port, nullptr, 0);
    _name_running = true;
  }
  char name[CompanionWebLocalName::Size];
  CompanionWebLocalName::find(mdns_hostname_exists, name);
  // During a rename the library has no name for a moment. So only the second miss counts.
  const bool missed = !name[0] && !_name_missed;
  _name_missed = !name[0];
  if (missed) return;
  std::lock_guard<CompanionWebEnv> guard(_env);
  memcpy(_env.local_name, name, sizeof(name));
}

bool CompanionWebServer::stopLocalName() {
  if (!_name_running) return false;
  mdns_free();
  _name_running = _name_tried = false;   // it starts again when there is room
  std::lock_guard<CompanionWebEnv> guard(_env);
  _env.local_name[0] = 0;
  return true;
}

void CompanionWebServer::close() {
  if (_listener == nullptr) return;
  std::lock_guard<std::mutex> guard(_connections_mutex);
  _accepting = false;   // for a connection that the library is just handing over
  delete _listener;
  _listener = nullptr;
  bool all[MaxConnections];
  std::fill_n(all, MaxConnections, true);
  resetConnections(all);
}

// For a client that takes the page byte by byte: it confirms something now and then, so nothing else ends it.
void CompanionWebServer::endSlowAnswers() {
  std::lock_guard<std::mutex> guard(_connections_mutex);
  const uint32_t now = millis();   // with the lock held: an older value would wrap and end a new connection
  bool over[MaxConnections];
  bool any = false;
  for (int i = 0; i < MaxConnections; i++) {
    over[i] = _connections[i].client != nullptr && _connections[i].limit.over(now);
    any |= over[i];
  }
  if (any) resetConnections(over);
}

// Only the task of the library may use or delete its objects. So this resets the connections below it, in lwIP. The
// library then hears of an error and cleans up on its own task, in release(). That waits for the mutex that the caller
// holds, so no client disappears here. lwIP itself never takes the mutex.
void CompanionWebServer::resetConnections(const bool (&which)[MaxConnections]) {
  struct Call {
    tcpip_api_call_data call;   // first
    Connection* connections;
    const bool* which;
  } data;
  data.connections = _connections;
  data.which = which;
  tcpip_api_call([](tcpip_api_call_data* call) -> err_t {
    const Call* data = reinterpret_cast<Call*>(call);
    for (int i = 0; i < MaxConnections; i++) {
      AsyncClient* client = data->which[i] ? data->connections[i].client : nullptr;
      tcp_pcb* pcb = client ? client->pcb() : nullptr;
      if (pcb != nullptr) tcp_abort(pcb);
    }
    return ERR_OK;
  }, &data.call);
}

// --- Connections, task of the library ---

void CompanionWebServer::accept(AsyncClient* client) {
  Connection* place = nullptr;
  {
    std::lock_guard<std::mutex> guard(_connections_mutex);
    for (Connection& c : _connections) {
      if (!_accepting || c.client != nullptr) continue;
      place = &c;
      c.client = client;
      c.limit.begin(millis());   // here, because endSlowAnswers() reads it
      break;
    }
  }
  if (place != nullptr) {
    place->request = new (std::nothrow) AsyncWebServerRequest(_routes, client);
    if (place->request == nullptr) {
      std::lock_guard<std::mutex> guard(_connections_mutex);
      place->client = nullptr;
      place = nullptr;
    }
  }
  if (place == nullptr) {
    client->abort();   // a reset, so the browser knows at once and lwIP keeps nothing
    delete client;
    return;
  }
  place->pcb = client->pcb();
  place->remote_address = client->getRemoteAddress();
  place->remote_port = client->getRemotePort();
  place->received = 0;
  place->feeding = place->gone = place->refused = place->page = false;
  // All in place of the handlers that the request has just installed. Those close a connection as soon as the last
  // piece of the answer is queued, or when the client confirms nothing for a while. The place is then free, but lwIP
  // keeps the connection and up to 5760 bytes: for ever, if the client takes nothing and still answers the probes. A
  // few of those take all TCP connections of the radio. So here the client closes first, and a connection that this
  // side ends is reset, which leaves nothing. Chrome, Edge, Firefox and curl do close after "Connection: close". Safari
  // was not tried: a client that does not is reset by poll().
  client->setAckTimeout(CompanionWebRequestLimit::MaxSilentAfterMillis);
  client->onAck([](void* c, AsyncClient*, size_t len, uint32_t time) {
    companion_web.acknowledged(*static_cast<Connection*>(c), len, time);
  }, place);
  client->onPoll([](void* c, AsyncClient*) { companion_web.poll(*static_cast<Connection*>(c)); }, place);
  client->onTimeout([](void*, AsyncClient* client, uint32_t) { client->abort(); }, nullptr);
  client->onData([](void* c, AsyncClient*, void* data, size_t len) {
    companion_web.receive(*static_cast<Connection*>(c), data, len);
  }, place);
  client->onDisconnect([](void* c, AsyncClient*) {
    Connection& connection = *static_cast<Connection*>(c);
    // The parser of the library goes on after an abort(), so the request has to stay until it returns.
    companion_web.resetLeftover(connection);
    if (connection.feeding) connection.gone = true;
    else companion_web.release(connection);
  }, place);
}

// The client confirmed `len` bytes. Never closes: see accept().
void CompanionWebServer::acknowledged(Connection& c, size_t len, uint32_t time) {
  c.limit.heard(millis());
  AsyncWebServerResponse* response = c.request->getResponse();
  if (response != nullptr && !response->_finished()) response->_ack(c.request, len, time);
}

// About twice a second.
void CompanionWebServer::poll(Connection& c) {
  const bool sent = c.request->isSent();
  if (c.limit.silent(millis(), sent)) {
    c.client->abort();   // calls release()
    return;
  }
  AsyncWebServerResponse* response = c.request->getResponse();
  if (sent && response != nullptr && !response->_finished() && c.client->canSend()) response->_ack(c.request, 0, 0);
}

// When the client closes its side, the library closes ours at once and leaves the unconfirmed rest to lwIP, for up to
// 2 minutes. The client does not want that rest, so reset the connection. Not if all is confirmed: then only our own
// goodbye is on its way. A client that closes only its sending side and still reads gets the reset too, and loses the
// rest of the answer. After a reset lwIP does not have the connection any more, and this finds nothing.
void CompanionWebServer::resetLeftover(const Connection& c) {
  struct Call {
    tcpip_api_call_data call;   // first
    const Connection* c;
  } data;
  data.c = &c;
  tcpip_api_call([](tcpip_api_call_data* call) -> err_t {
    const Connection& c = *reinterpret_cast<Call*>(call)->c;
    for (tcp_pcb* pcb = tcp_active_pcbs; pcb != nullptr; pcb = pcb->next) {
      if (pcb != c.pcb) continue;
      // The same memory can hold a new connection by now. One with a callback_arg belongs to somebody.
      if (pcb->local_port == Port && pcb->remote_port == c.remote_port && pcb->callback_arg == nullptr &&
          ip_2_ip4(&pcb->remote_ip)->addr == c.remote_address && pcb->snd_buf < TCP_SND_BUF) {
        tcp_abort(pcb);
      }
      break;
    }
    return ERR_OK;
  }, &data.call);
}

void CompanionWebServer::release(Connection& c) {
  AsyncWebServerRequest* request = c.request;
  {
    std::lock_guard<std::mutex> guard(_connections_mutex);
    c.request = nullptr;
    c.client = nullptr;
  }
  delete request;   // and the client with it
}

static void addSafetyHeaders(AsyncWebServerResponse* response) {
  response->addHeader("X-Content-Type-Options", "nosniff");
  response->addHeader("X-Frame-Options", "DENY");
  response->addHeader("Referrer-Policy", "no-referrer");
}

// Every answer except the page goes through here.
static void sendText(AsyncWebServerRequest* request, int status, const char* type, const String& text,
                     const String& cookie = "") {
  // The library runs our handlers also after it gave up on a broken request. send() would then keep nothing, and the
  // response would never be deleted.
  if (request->isSent()) return;
  auto* response = request->beginResponse(status, type, text);
  response->addHeader("Cache-Control", "no-store");
  addSafetyHeaders(response);
  if (cookie.length()) response->addHeader("Set-Cookie", cookie);
  request->send(response);
}

static void sendJson(AsyncWebServerRequest* request, int status, const String& json, const String& cookie = "") {
  sendText(request, status, "application/json", json, cookie);
}

// With the port, because the policy has it too. A 304 may leave the browser with its stored policy.
#define PAGE_TEXT_(x) #x
#define PAGE_TEXT(x) PAGE_TEXT_(x)
static const char PAGE_ETAG[] = "\"" COMPANION_WEB_UI_HASH "-" PAGE_TEXT(WS_PORT) "\"";

// Straight from flash. The library copies it in pieces of at most 2872 bytes, and lwIP keeps at most 5760 bytes that
// the browser has not confirmed. So a download holds about 6 KB, by estimate up to 9 KB with its request. It gives
// that back when it ends, however it ends, see accept().
static void sendPage(AsyncWebServerRequest* request) {
  if (request->isSent()) return;   // see sendText()
  if (!CompanionWebRequest::acceptsGzip(request->header("Accept-Encoding").c_str())) {
    return sendText(request, 406, "text/plain", "This page needs a browser that accepts gzip.\n");
  }
  const bool cached = CompanionWebRequest::matchesTag(request->header("If-None-Match").c_str(), PAGE_ETAG);
  auto* response = cached ? request->beginResponse(304)
                          : request->beginResponse(200, "text/html; charset=utf-8", COMPANION_WEB_UI_GZ,
                                                   COMPANION_WEB_UI_GZ_LEN);
  if (!cached) response->addHeader("Content-Encoding", "gzip");
  response->addHeader("ETag", PAGE_ETAG);
  response->addHeader("Cache-Control", "no-cache");
  addSafetyHeaders(response);
  // The Host is our address or our name here, the middleware has checked it.
  const String& host = request->header("Host");
  String policy;
  policy.reserve(sizeof(COMPANION_WEB_UI_POLICY) + host.length() + 6);
  policy = COMPANION_WEB_UI_POLICY;
  policy += host;
  policy += ':';
  policy += WS_PORT;
  response->addHeader("Content-Security-Policy", policy);
  request->send(response);
}

void CompanionWebServer::page(AsyncWebServerRequest* request) {
  if (request->isSent()) return;   // see sendText()
  Connection* own = nullptr;
  uint32_t sending = 0;
  for (Connection& c : _connections) {
    if (c.request == request) own = &c;
    else if (c.request != nullptr && c.page) sending++;
  }
  if (!CompanionWebMemory::pageFits(ESP.getFreeHeap(), sending)) {
    auto* wait = request->beginResponse(503, "text/plain", "The radio is busy. This page tries again by itself.\n");
    wait->addHeader("Refresh", "2");
    wait->addHeader("Cache-Control", "no-store");
    addSafetyHeaders(wait);
    return request->send(wait);
  }
  if (own != nullptr) own->page = true;
  sendPage(request);
}

// The length is known before the first byte of the body is kept. A chunked body has none, and no page sends one.
static bool bodyTooLarge(AsyncWebServerRequest* request) {
  return request->contentLength() > MAX_BODY || request->hasHeader("Transfer-Encoding");
}

static void sendTooLarge(AsyncWebServerRequest* request) {
  sendJson(request, 413, "{\"ok\":false,\"error\":\"too_large\"}");
}

static void sendNotFound(AsyncWebServerRequest* request) {
  sendJson(request, 404, "{\"ok\":false,\"error\":\"not_found\"}");
}

// Takes every request with a body away from the other handlers, except a login of the right size. The library picks
// the handler when the headers end, and parses no body for a handler like this one. That matters: its multipart
// parser writes to a null pointer on some bodies, before any of our checks.
class BodyLimit : public AsyncWebHandler {
public:
  bool canHandle(AsyncWebServerRequest* request) const override {
    return bodyTooLarge(request) ||
           (request->contentLength() > 0 &&
            !CompanionWebRequest::isLoginForm(request->method() == HTTP_POST, request->url().c_str(),
                                              request->contentType().c_str(), request->multipart()));
  }
  void handleRequest(AsyncWebServerRequest* request) override {
    if (bodyTooLarge(request)) sendTooLarge(request);
    else sendNotFound(request);
  }
};

void CompanionWebServer::receive(Connection& c, void* data, size_t len) {
  if (c.refused) return;   // answered, and the connection closes when the browser has the answer
  if (len == 0) return;    // the library would write before the buffer
  c.limit.heard(millis());
  c.received += len;
  // silent() starts again with every packet, so it does not end a request that comes in byte by byte.
  if (c.received > MAX_REQUEST || !c.limit.take(static_cast<const char*>(data), len) ||
      (!c.request->isSent() && c.limit.late(millis()))) {
    c.client->abort();     // calls release()
    return;
  }
  c.feeding = true;
  (c.request->*requestData())(data, len);
  if (!c.gone && bodyTooLarge(c.request)) {
    c.refused = true;
    if (!c.request->isSent()) {
      c.request->pause();  // so that the answer goes out now and not after the whole body
      sendTooLarge(c.request);
    }
  }
  c.feeding = false;
  if (c.gone) release(c);
}

// --- Requests, task of the library ---

void CompanionWebServer::login(AsyncWebServerRequest* request) {
  const auto* param = request->contentType() == CompanionWebRequest::FormType
                      ? request->getParam("password", true) : nullptr;
  Token id;
  unsigned retry = 0;
  using Reply = CompanionWebLogin<CompanionWebEnv>::Reply;
  switch (_login.login(param ? param->value().c_str() : "", param ? param->value().length() : 0, id, retry)) {
    case Reply::Ok:
      return sendJson(request, 200, OK_JSON, String("mc_session=") + id + "; Path=/; HttpOnly; SameSite=Strict");
    case Reply::Unavailable:
      return sendJson(request, 503, "{\"ok\":false,\"error\":\"password_unavailable\"}");
    case Reply::Locked:
      return sendJson(request, 429, String("{\"ok\":false,\"error\":\"locked\",\"retry_s\":") + retry + "}");
    case Reply::BadPassword:
      return sendJson(request, 401, "{\"ok\":false,\"error\":\"bad_password\"}");
  }
}

void CompanionWebServer::logout(AsyncWebServerRequest* request) {
  Token id;
  if (CompanionWebAuth::cookie(request->header("Cookie").c_str(), id)) _login.logout(id);
  sendJson(request, 200, OK_JSON, "mc_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
}

void CompanionWebServer::session(AsyncWebServerRequest* request, bool issue_ticket) {
  if (!_ws_running) return sendJson(request, 503, "{\"ok\":false,\"error\":\"ws_unavailable\"}");
  using Result = CompanionWebAuth::Result;
  Token id, ticket;
  Result result = Result::Denied;
  if (CompanionWebAuth::cookie(request->header("Cookie").c_str(), id)) {
    result = _login.session(id, issue_ticket ? &ticket : nullptr);
  }
  if (result == Result::Full) return sendJson(request, 429, "{\"ok\":false,\"error\":\"tickets_full\"}");
  // The page then knows if it has to ask for the password.
  const char* login = _login.required() ? "true" : "false";
  if (result != Result::Ok) {
    return sendJson(request, 401, String("{\"ok\":false,\"error\":\"unauthorized\",\"login\":") + login + "}");
  }

  String json;
  if (issue_ticket) {
    json = String("{\"ok\":true,\"ticket\":\"") + ticket + "\",\"ttl_s\":" + CompanionWebAuth::TicketSeconds + "}";
  } else {
    char node[sizeof(_node)];
    {
      std::lock_guard<CompanionWebEnv> guard(_env);
      memcpy(node, _node, sizeof(node));
    }
    json = String("{\"ok\":true,\"ws_port\":") + WS_PORT + ",\"ws_path\":\"" + WS_PATH + "\",\"fw\":";
    CompanionWebText::appendJson(json, _version);
    json += ",\"node\":";
    CompanionWebText::appendJson(json, node);
    json += String(",\"login\":") + login + "}";
  }
  sendJson(request, 200, json);
}

void CompanionWebServer::addRoutes() {
  _routes = new AsyncWebServer(Port);   // never begun: it only has the routes, _listener takes the connections
  _routes->addMiddleware([this](AsyncWebServerRequest* request, ArMiddlewareNext next) {
    const uint32_t address = _address;
    char hostname[sizeof(_hostname)];
    char local_name[CompanionWebLocalName::Size];
    {
      std::lock_guard<CompanionWebEnv> guard(_env);
      memcpy(hostname, _hostname, sizeof(hostname));
      memcpy(local_name, _env.local_name, sizeof(local_name));
    }
    const auto& headers = request->getHeaders();
    int status = 421;
    if (request->client()->getLocalAddress() == address) {
      status = CompanionWebRequest::check(uniqueHeader(headers, "Host"), IPAddress(address).toString().c_str(),
                                          hostname, Port, Port, request->method() == HTTP_POST, false,
                                          uniqueHeader(headers, "Origin"), nullptr, local_name);
    }
    if (status) return sendJson(request, status, "{\"ok\":false,\"error\":\"invalid_request\"}");
    next();
  });
  _routes->addHandler(new BodyLimit());   // before the others
  _routes->on("/", HTTP_GET, [this](AsyncWebServerRequest* r) { page(r); });
  _routes->on(CompanionWebRequest::LoginPath, HTTP_POST, [this](AsyncWebServerRequest* r) { login(r); });
  _routes->on("/api/logout", HTTP_POST, [this](AsyncWebServerRequest* r) { logout(r); });
  _routes->on(CompanionWebRequest::SessionPath, HTTP_GET, [this](AsyncWebServerRequest* r) { session(r, false); });
  _routes->on(CompanionWebRequest::TicketPath, HTTP_POST, [this](AsyncWebServerRequest* r) { session(r, true); });
  _routes->onNotFound(sendNotFound);
}

#endif
