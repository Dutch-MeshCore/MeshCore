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


def block_around(source, index):
    """The innermost { } around index."""
    depth, start = 0, index
    while depth >= 0:
        start -= 1
        depth += {"}": 1, "{": -1}.get(source[start], 0)
    depth, end = 0, index
    while depth >= 0:
        depth += {"{": 1, "}": -1}.get(source[end], 0)
        end += 1
    return source[start:end]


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

    def test_details_come_from_direct_adverts_only(self):
        for path in ROLES:
            with self.subTest(path.parent.name):
                source = read(path)
                self.assertEqual(source.count("NeighbourPage::setDetails("), 1)
                body = function_body(source, "onAdvertRecv")
                self.assertEqual(body.count("putNeighbour("), 1)
                block = block_around(body, body.index("putNeighbour("))
                self.assertIn("NeighbourPage::setDetails(", block)
                self.assertLess(block.index("putNeighbour("), block.index("NeighbourPage::setDetails("))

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
