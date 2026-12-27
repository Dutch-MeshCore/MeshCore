import os
import shutil
import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
NODE = shutil.which("node")


class NeighboursTest(unittest.TestCase):
    @unittest.skipUnless(NODE or os.environ.get("CI"), "needs Node.js")
    def test_script(self):
        """The map, the list and the requests, in Node.js."""
        self.assertTrue(NODE, "no Node.js on this CI machine")
        run = subprocess.run([NODE, "--test", "scripts/tests/webui_neighbours.test.js"],
                             cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
