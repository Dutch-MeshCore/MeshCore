// From Elektr0Vodka/meshcomod, commit d07ed8d7, MIT license
#pragma once

#include <WiFi.h>
#include <errno.h>

// WiFiClient::connected() decides by errno after a recv() of 0 bytes, but lwIP leaves errno as it is while data waits.
// An error left there by another socket would then end a healthy connection.
inline bool stillConnected(WiFiClient& client) {
  errno = 0;
  return client.connected();
}
