import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
ROLES = [ROOT / "examples" / role / "MyMesh.cpp" for role in ("simple_repeater", "simple_room_server")]
NAME = "NeighbourPage"


def read(path):
    """The source without comments."""
    text = path.read_text(encoding="utf-8", errors="replace")
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def function_body(source, name):
    start = source.index("void MyMesh::%s(" % name)
    return source[start:source.index("\n}\n", start)]


def code(source, name):
    """The body of a function on one line: no signature, no #if lines, single spaces."""
    body = function_body(source, name)
    return " ".join(re.sub(r"(?m)^\s*#.*$", "", body[body.index("{") + 1:]).split())


# What the host tests of NeighbourPage.h cannot reach: MyMesh needs the firmware.
class NeighbourTableTest(unittest.TestCase):
    # A new neighbour may take the place of an old one, and must not show its name or position.
    def test_a_new_neighbour_starts_empty(self):
        for path in ROLES:
            with self.subTest(path.parent.name):
                body = function_body(read(path), "putNeighbour")
                clear = "if (!neighbour->id.matches(id)) NeighbourPage::clear(neighbour->details);"
                self.assertEqual(body.count(clear), 1)
                self.assertEqual(body.count("neighbour->id = id;"), 1)
                self.assertLess(body.index(clear), body.index("neighbour->id = id;"))

    # Heard directly, not shared, a repeater, and in the repeater not on the second radio preset.
    # The details go to the entry of the sender.
    def test_details_come_from_direct_adverts_only(self):
        for path, preset in zip(ROLES, (" && packet->_preset != RADIO2_ALT", "")):
            with self.subTest(path.parent.name):
                source = read(path)
                self.assertEqual(source.count("NeighbourPage::setDetails("), 1)
                self.assertIn(
                    "if (packet->getPathHashCount() == 0 && !isShare(packet)" + preset + ") { "
                    "AdvertDataParser parser(app_data, app_data_len); "
                    "if (parser.isValid() && parser.getType() == ADV_TYPE_REPEATER) { "
                    "putNeighbour(id, timestamp, packet->getSNR()); "
                    "for (int i = 0; i < MAX_NEIGHBOURS; i++) { "
                    "if (!id.matches(neighbours[i].id)) continue; "
                    "NeighbourPage::setDetails(neighbours[i].details, parser.getName(), parser.hasLatLon(), "
                    "parser.getIntLat(), parser.getIntLon()); "
                    "break; } } }", code(source, "onAdvertRecv"))

    # Written out in full, as no host test can run it: every line decides what the page shows.
    def test_the_snapshot_is_a_copy_of_the_table(self):
        for path in ROLES:
            with self.subTest(path.parent.name):
                self.assertEqual(code(read(path), "fillNeighbours"),
                    "const bool shared = _prefs.advert_loc_policy == ADVERT_LOC_SHARE && "
                    "(sensors.node_lat != 0 || sensors.node_lon != 0); "
                    "const double lat = shared ? sensors.node_lat : _prefs.node_lat; "
                    "const double lon = shared ? sensors.node_lon : _prefs.node_lon; "
                    "NeighbourPage::setPosition(out.self_lat, out.self_lon, "
                    "(int32_t)(lat * 1E6), (int32_t)(lon * 1E6)); "
                    "const uint32_t now = getRTCClock()->getCurrentTime(); "
                    "out.count = 0; "
                    "for (int i = 0; i < MAX_NEIGHBOURS; i++) { "
                    "const NeighbourInfo& neighbour = neighbours[i]; "
                    "if (neighbour.heard_timestamp == 0) continue; "
                    "NeighbourPage::Row& row = out.rows[out.count++]; "
                    "memcpy(row.key, neighbour.id.pub_key, sizeof(row.key)); "
                    "row.snr4 = neighbour.snr; "
                    "row.details = neighbour.details; "
                    "row.age = NeighbourPage::heardAge(neighbour.heard_timestamp, now); }")

    # Not to MQTT, SNMP, the CLI or a file.
    def test_details_stay_on_the_page(self):
        allowed = {"src/helpers/NeighbourPage.h", "src/helpers/esp32/WebConfigServer.h",
                   "src/helpers/esp32/WebConfigServer.cpp"}
        allowed |= {path.relative_to(ROOT).with_suffix(ext).as_posix() for path in ROLES for ext in (".h", ".cpp")}
        users = {path.relative_to(ROOT).as_posix()
                 for folder in ("src", "examples") for path in (ROOT / folder).rglob("*")
                 if path.suffix in (".h", ".hpp", ".c", ".cpp", ".ino") and NAME in read(path)}
        self.assertEqual(users - allowed, set())
        for path in ROLES:
            with self.subTest(path.parent.name):
                source = read(path)
                for name in ("putNeighbour", "onAdvertRecv", "fillNeighbours"):
                    if "void MyMesh::%s(" % name in source:
                        source = source.replace(function_body(source, name), "")
                self.assertNotIn(NAME, source)
                self.assertNotRegex(source, r"(?:\.|->)details\b")


if __name__ == "__main__":
    unittest.main()
