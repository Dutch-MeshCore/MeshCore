#pragma once

#include <helpers/ui/DisplayDriver.h>

// DMC: pages on the screen of a companion that switch one setting on or off. They run the same commands
// as the console, so an app, the web page and the screen always show the same. Bluetooth has a page of
// its own. See examples/companion_radio/CompanionScreen.cpp.
enum ScreenSwitch : uint8_t {
  SCREEN_SWITCH_CAD,
  SCREEN_SWITCH_FILTER,
#ifdef DMC_COMPANION_WEB
  SCREEN_SWITCH_WEB,
#endif
  SCREEN_SWITCHES   // the number of pages
};

void drawScreenSwitch(DisplayDriver& display, uint8_t which, const char* hint);

// Both return what to tell.
const char* toggleScreenSwitch(uint8_t which);
#if defined(DMC_COMPANION_WEB) && defined(BLE_PIN_CODE)
const char* toggleScreenBluetooth();   // elsewhere the choice is not saved
#endif
