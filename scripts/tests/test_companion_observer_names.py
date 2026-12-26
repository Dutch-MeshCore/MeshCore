"""Companion observer envs keep DMC's names, so no sync can hide them from releases.

The release workflow, the board tiers, the Toolbox and the OTA server all look for
*_companion_observer_wifi. The project these envs come from calls them
*_companion_observer_mqtt; with that name the release finds no boards.
"""
from pathlib import Path
import re
import unittest

VARIANTS = Path(__file__).resolve().parents[2] / "variants"


class CompanionObserverNamesTest(unittest.TestCase):
    def test_every_env_ends_in_wifi(self):
        envs = [env for ini in sorted(VARIANTS.glob("*/platformio.ini"))
                for env in re.findall(r"^\[env:([^\]]*companion_observer[^\]]*)\]",
                                      ini.read_text(encoding="utf-8"), re.M)]
        self.assertTrue(envs)
        self.assertEqual([e for e in envs if not e.endswith("_companion_observer_wifi")], [])


if __name__ == "__main__":
    unittest.main()
