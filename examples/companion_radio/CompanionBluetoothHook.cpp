#include "MyMesh.h"
#if defined(DMC_COMPANION_WEB) && defined(BLE_PIN_CODE)

#include "CompanionBluetooth.h"
#include <helpers/esp32/SerialBLEInterface.h>
#include <helpers/ui/ScreenSwitches.h>

// DMC: Bluetooth next to the web client, see CompanionBluetooth.h.

extern MyMesh the_mesh;
extern SerialBLEInterface bluetooth_interface;

static bool startBluetooth() {
  if (!CompanionBluetooth::fits(ESP.getFreeHeap(), ESP.getMaxAllocHeap())) {
    Serial.println("Bluetooth: not enough free memory. Restart the radio and try again.");
    return false;
  }
  NodePrefs* prefs = the_mesh.getNodePrefs();
  char* name = prefs->ble_name[0] ? prefs->ble_name : prefs->node_name;
  bluetooth_interface.begin(prefs->ble_name[0] ? "" : BLE_NAME_PREFIX, name, the_mesh.getBLEPin());
  return true;
}
static CompanionBluetooth s_bluetooth(bluetooth_interface, startBluetooth);

void companionBluetoothAdd(CompanionInterfaces& interfaces, bool on) {
  s_bluetooth.setWanted(on);
  interfaces.addInterface(InterfaceType::Bluetooth, &s_bluetooth);
}

// From handleCommand(). The reply says how it is now.
bool MyMesh::dmcBluetoothCommand(const char* command, char* reply) {
  typedef CompanionBluetooth::Command Command;
  const Command c = CompanionBluetooth::parse(command);
  if (c == Command::None) return false;
  if (c == Command::Get) {
    strcpy(reply, _cnet.ble_on ? "> 1" : "> 0");
    return true;
  }
  if (c == Command::Invalid) {
    strcpy(reply, "Error: use set ble.enabled 0|1");
    return true;
  }
  const bool on = c == Command::On;
  if (!s_bluetooth.turn(on)) {
    strcpy(reply, "Error: not enough free memory, reboot and try again");
    return true;
  }
  const bool before = _cnet.ble_on;
  _cnet.ble_on = on;
  if (on != before && !saveCompanionNet(_cnet, *_store)) {
    _cnet.ble_on = before;
    s_bluetooth.turn(before);
    strcpy(reply, "Error: could not be saved");
    return true;
  }
  sprintf(reply, "> ble.enabled is now %d", on ? 1 : 0);
  return true;
}

const char* toggleScreenBluetooth() {
  const bool on = !s_bluetooth.isEnabled();
  the_mesh.dmcRunLocal(on ? "set ble.enabled 1" : "set ble.enabled 0");
  if (s_bluetooth.isEnabled() != on) return "Reboot, try again";
  return on ? "Bluetooth on" : "Bluetooth off";
}

#endif
