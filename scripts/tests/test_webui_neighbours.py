import os
import re
import shutil
import subprocess
import sys
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import webconfig_pages as pages  # noqa: E402

NODE = shutil.which("node")


class NeighboursTest(unittest.TestCase):
    @unittest.skipUnless(NODE or os.environ.get("CI"), "needs Node.js")
    def test_script(self):
        """The map, the list and the requests, in Node.js."""
        self.assertTrue(NODE, "no Node.js on this CI machine")
        run = subprocess.run([NODE, "--test", "scripts/tests/webui_neighbours.test.js"],
                             cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_only_text(self):
        """Names come from other people's radios."""
        script = (ROOT / "webui" / "neighbours.js").read_text(encoding="utf-8")
        for way in ("innerHTML", "outerHTML", "insertAdjacentHTML", "document.write"):
            self.assertNotIn(way, script)
        addresses = set(re.findall(r"""(?:\w+:|["'])//[^\s"']*""", script))
        self.assertLessEqual(addresses, {"http://www.w3.org/2000/svg"})

    def test_a_name_cannot_turn_other_text(self):
        """A name can hold characters that turn the writing direction."""
        style = (ROOT / "webui" / "index.html").read_text(encoding="utf-8").split("</style>")[0]
        self.assertRegex(style, r"\.nb-name\{[^}]*direction:ltr;unicode-bidi:isolate[;}]")
        self.assertIn('"bdi"', (ROOT / "webui" / "neighbours.js").read_text(encoding="utf-8"))

    def test_both_pages_have_the_map(self):
        source = pages.load_source(str(ROOT / "webui"))
        for page in pages.LIMITS:
            text = pages.build_page(source, page)
            self.assertIn("function nbRender(", text, page)
            self.assertIn('id="t-neighbours"', text, page)


if __name__ == "__main__":
    unittest.main()
