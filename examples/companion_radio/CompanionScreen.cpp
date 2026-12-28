#include "MyMesh.h"
#include <helpers/ui/ScreenSwitches.h>

// DMC: what the switch pages of the screen show and do, see ScreenSwitches.h.

extern MyMesh the_mesh;

struct ScreenSwitchText {
  const char* title;
  const char* on;    // what to tell afterwards
  const char* off;
  const char* command_on;
  const char* command_off;
};
static const ScreenSwitchText TEXTS[SCREEN_SWITCHES] = {
  { "CAD: listen first", "CAD on", "CAD off", "set cad on", "set cad off" },
  { "Packet filter", "Filter on", "Filter off", "filter on", "filter off" },
#ifdef DMC_COMPANION_WEB
  { "Web page", "Web page on", "Web page off", "set web.enabled 1", "set web.enabled 0" },
#endif
};

bool MyMesh::dmcSwitchOn(uint8_t which) const {
  switch (which) {
    case SCREEN_SWITCH_CAD:    return _prefs.cad_enabled;
    case SCREEN_SWITCH_FILTER: return _cfilter.isEnabled();
#ifdef DMC_COMPANION_WEB
    case SCREEN_SWITCH_WEB:    return _cnet.web_on;
#endif
    default:                   return false;
  }
}

// As typed on the console of the radio.
void MyMesh::dmcRunLocal(const char* command) {
  char reply[176] = "";
  handleCommand(command, 0, reply);
}

void drawScreenSwitch(DisplayDriver& display, uint8_t which, const char* hint) {
  if (which >= SCREEN_SWITCHES) return;
  const int x = display.width() / 2;
  display.setColor(UIColor::primary_txt);
  display.setTextSize(1);
  display.drawTextCentered(x, 20, TEXTS[which].title);
  display.setTextSize(2);
  display.drawTextCentered(x, 32, the_mesh.dmcSwitchOn(which) ? "ON" : "OFF");
  display.setColor(UIColor::secondary_txt);
  display.setTextSize(1);
  display.drawTextCentered(x, 64 - 11, hint);
}

const char* toggleScreenSwitch(uint8_t which) {
  if (which >= SCREEN_SWITCHES) return "";
  const bool on = !the_mesh.dmcSwitchOn(which);
  the_mesh.dmcRunLocal(on ? TEXTS[which].command_on : TEXTS[which].command_off);
  if (the_mesh.dmcSwitchOn(which) != on) return "Not changed";
  return on ? TEXTS[which].on : TEXTS[which].off;
}
