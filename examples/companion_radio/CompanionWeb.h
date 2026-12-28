#pragma once

// DMC web client: a page on the radio itself (port 80), which talks to the companion over a WebSocket
// (port 8765) after a login. Only in builds with DMC_COMPANION_WEB.

#ifdef DMC_COMPANION_WEB

#include "CompanionClients.h"

// Adds the places for browsers. After Wi-Fi was started, before MyMesh::startInterface().
// Without a `ssid` the radio opens its own network, see CompanionSetupNet.h.
void companionWebBegin(CompanionInterfaces& interfaces, const char* version, bool enabled, bool login, bool wifi_enabled, const char* ssid);
// From the main loop. `wifi_on`: Wi-Fi was started in this session.
void companionWebLoop(const char* node_name, bool wifi_on);

// Bluetooth, which starts when it is switched on. Before MyMesh::startInterface().
void companionBluetoothAdd(CompanionInterfaces& interfaces, bool on);

#endif
