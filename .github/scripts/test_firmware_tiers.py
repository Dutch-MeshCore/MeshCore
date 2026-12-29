"""Run with: python -m unittest discover -s .github/scripts"""
import pathlib
import unittest

import firmware_tiers as ft

ENVS = ["Core_repeater", "Plain_repeater", "Rare_repeater", "Fresh_repeater"]
TIERS = {"repeater": {"core": ["core_REPEATER"], "on_request": ["Rare_repeater"]}}


def pick(channel, envs=ENVS, firmware="repeater", **kw):
    return ft.select(envs, firmware, channel, TIERS, **kw)


class Select(unittest.TestCase):
    def test_dev_builds_core_only(self):
        self.assertEqual(pick("dev"), ["Core_repeater"])

    def test_release_leaves_out_on_request_only(self):
        # A board that is in no list (a new one) is built for releases.
        self.assertEqual(pick("release"), ["Core_repeater", "Plain_repeater", "Fresh_repeater"])

    def test_check_builds_everything(self):
        self.assertEqual(pick("check"), ENVS)

    def test_all_boards(self):
        for channel in ("dev", "release"):
            self.assertEqual(pick(channel, all_boards=True), ENVS)

    def test_set_without_tiers_builds_everything(self):
        self.assertEqual(pick("dev", firmware="room-server"), ENVS)

    def test_mqtt_sets_share_one_list(self):
        tiers = {"observer-mqtt": {"core": ["A_repeater_observer_mqtt"], "on_request": []}}
        envs = ["A_repeater_observer_mqtt", "B_repeater_observer_mqtt"]
        self.assertEqual(ft.select(envs, "observer-mqtt", "dev", tiers), envs[:1])
        tiers["observer-mqtt"]["on_request"] = envs[1:]
        self.assertEqual(ft.select(envs, "repeater-mqtt", "release", tiers), envs[:1])

    def test_named_boards_ignore_the_tier(self):
        self.assertEqual(pick("dev", boards="Rare_repeater"), ["Rare_repeater"])
        self.assertEqual(pick("release", boards=" rare, Plain "), ["Plain_repeater", "Rare_repeater"])

    def test_board_name_covers_all_its_builds(self):
        envs = ["X_companion_radio_ble", "X_companion_radio_wifi", "X_tft_companion_radio_ble"]
        self.assertEqual(pick("dev", envs=envs, firmware="companion", boards="x"), envs[:2])

    def test_web_companion(self):
        envs = ["X_companion_radio_web", "X_tft_companion_radio_web"]
        self.assertEqual(pick("dev", envs=envs, firmware="companion-web"), envs)
        self.assertEqual(pick("dev", envs=envs, firmware="test-rx8a3-companion-web"), envs)
        self.assertEqual(pick("dev", envs=envs, firmware="companion-web", boards="x"), envs[:1])
        envs = ["Y_repeater_observer_mqtt", "Y_room_server_observer_mqtt", "Z_repeater_observer_mqtt"]
        self.assertEqual(pick("dev", envs=envs, firmware="observer-mqtt", boards="y"), envs[:2])

    def test_test_firmware_uses_the_release_boards_and_its_own(self):
        tiers = {**TIERS, "test-rx8a3-repeater": {"core": ["rare_repeater"], "on_request": []}}
        tiers["repeater"] = {"core": ["Core_repeater"], "on_request": ["Rare_repeater", "Plain_repeater"]}
        run = lambda channel="dev", **kw: ft.select(ENVS, "test-rx8a3-repeater", channel, tiers, **kw)
        self.assertEqual(run(), ["Core_repeater", "Rare_repeater", "Fresh_repeater"])
        self.assertEqual(run(boards="plain"), ["Plain_repeater"])
        self.assertEqual(run(all_boards=True), ENVS)
        self.assertEqual(run("check"), ENVS)

    def test_unknown_board_fails(self):
        with self.assertRaises(ft.TierError) as e:
            pick("dev", boards="Core, nope")
        self.assertIn("nope", str(e.exception))

    def test_separators_only_fails(self):
        with self.assertRaises(ft.TierError):
            pick("dev", boards=" , ")


class Stale(unittest.TestCase):
    OLD = ["A_repeater-v1.0-aaa.bin", "A_repeater-v1.0-aaa-merged.bin", "A_repeater.partsig",
           "A_repeater_x-v1.0-aaa.bin", "B_repeater-v1.0-aaa.uf2"]
    NEW = ["A_repeater-v1.0-bbb.bin", "A_repeater-v1.0-bbb-merged.bin", "A_repeater.partsig"]

    def test_full_build_removes_everything_else(self):
        self.assertEqual(ft.stale(self.OLD + self.NEW, self.NEW),
                         [n for n in self.OLD if n not in self.NEW])

    def test_named_boards_only_touch_their_own_files(self):
        self.assertEqual(ft.stale(self.OLD + self.NEW, self.NEW, envs=["A_repeater"]), self.OLD[:2])

    def test_shared_release_keeps_the_files_of_the_other_set(self):
        old = ["A_Repeater-v1.0-x-aaa.bin", "GONE_repeater-v1.0-x-aaa.zip",
               "A_repeater_observer_mqtt-v1.0-x-aaa.bin", "SHA256SUMS.txt"]
        self.assertEqual(ft.stale(old, self.NEW, own="_repeater$"), old[:2])
        self.assertEqual(ft.stale(old, self.NEW, own="_repeater_observer_mqtt$"), old[2:3])


class TierFile(unittest.TestCase):
    def test_file_is_consistent(self):
        path = pathlib.Path(__file__).parent.parent / "firmware-tiers.json"
        tiers = ft.load(path)
        self.assertEqual(set(tiers), {"repeater", "repeater-packetlog", "companion",
                                      "companion-observer", "observer-mqtt",
                                      "test-rx8a3-repeater", "test-rx8a3-observer"})
        for name, lists in tiers.items():
            self.assertTrue(lists["core"], name)

    def test_env_in_both_lists_is_refused(self):
        with self.assertRaises(ft.TierError):
            ft.validate({"repeater": {"core": ["A"], "on_request": ["a"]}})

    def test_misspelled_list_is_refused(self):
        with self.assertRaises(ft.TierError):
            ft.validate({"repeater": {"core": ["A"], "on-request": []}})


if __name__ == "__main__":
    unittest.main()
