#pragma once

// Asks for the admin login on the web server that `start ota` opens. The check itself is in OtaPageLogin.h.

#include <ESPAsyncWebServer.h>
#include <esp_rom_md5.h>
#include <esp_system.h>
#include <helpers/esp32/OtaPageLogin.h>

struct RomMd5 {
  md5_context_t ctx;
  RomMd5() { esp_rom_md5_init(&ctx); }
  void update(const char* data, size_t len) { esp_rom_md5_update(&ctx, data, len); }
  void hex(char (&out)[33]) {
    uint8_t digest[ESP_ROM_MD5_DIGEST_LEN];
    esp_rom_md5_final(digest, &ctx);
    for (int i = 0; i < 16; ++i) snprintf(out + 2 * i, 3, "%02x", digest[i]);
  }
};

// Add it before all other handlers: it takes every request without the login. isRequestHandlerTrivial() must stay true,
// as in the base class: the library then skips the body, so a refused upload is never parsed. A check in the other
// handlers or a middleware would come after that.
class OtaPageGate : public AsyncWebHandler {
public:
  // The web task may read this while the main loop writes it. The last byte is never written and stays 0, so at worst
  // one login fails.
  static void setPassword(const char* password) { strncpy(passwordBuf(), password, OtaPageLogin::PasswordSize - 1); }
  static bool hasPassword() { return passwordBuf()[0] != 0; }

  // Ends all earlier logins. Call it while Wi-Fi runs: only then is esp_random() truly random. Nobody can log in before
  // the first call.
  static void newSession() { OtaPageLogin::makeNonce(nonceBuf(), esp_random); }
  // Nobody can log in until the next newSession().
  static void clearSession() { memset(nonceBuf(), 0, OtaPageLogin::NonceSize); }

  bool canHandle(AsyncWebServerRequest* request) const override {
    return request->authType() != AsyncAuthType::AUTH_DIGEST ||
           !OtaPageLogin::digestOk<RomMd5>(request->authChallenge().c_str(), request->methodToString(),
                                           request->url().c_str(), nonceBuf(), passwordBuf());
  }

  // Not requestAuthentication(): that sends a nonce of its own, which canHandle() refuses.
  void handleRequest(AsyncWebServerRequest* request) override {
    if (!OtaPageLogin::isPagePath(request->url().c_str())) {
      request->send(404, "text/plain", "Not found");
      return;
    }
    char value[OtaPageLogin::ChallengeSize];
    OtaPageLogin::challenge(value, nonceBuf());
    AsyncWebServerResponse* response = request->beginResponse(401, "text/plain", "Login required");
    response->addHeader("WWW-Authenticate", value);
    request->send(response);
  }

private:
  static char (&passwordBuf())[OtaPageLogin::PasswordSize] {
    static char buf[OtaPageLogin::PasswordSize];
    return buf;
  }
  static char (&nonceBuf())[OtaPageLogin::NonceSize] {
    static char buf[OtaPageLogin::NonceSize];
    return buf;
  }
};
