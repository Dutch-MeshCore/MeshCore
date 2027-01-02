import unittest

from review_window import ReviewWindow


class WindowTests(unittest.TestCase):
    def setUp(self):
        self.window = ReviewWindow(seconds=10)
        self.body = "A synthetic sample sentence."

    def feed(self, t, name, text=None, channel="Public"):
        return self.window.observe(t, channel, name, text or self.body)

    def test_normalization_and_distinct_stems(self):
        self.assertFalse(self.feed(0, "One1"))
        self.assertFalse(self.feed(1, "one-22"))
        self.assertFalse(self.feed(2, "Two"))
        self.assertTrue(self.feed(3, "Three", " A  SYNTHETIC sample sentence. "))

    def test_expiry(self):
        for i, name in enumerate(("One", "Two")):
            self.feed(i, name)
        self.assertTrue(self.feed(10, "Three"))
        self.assertFalse(self.feed(12, "Four"))

    def test_channel_isolation(self):
        for ch in ("#test", "test", "#mc-radar", "MC Radar", "#public", ""):
            for i, name in enumerate(("One", "Two", "Three")):
                self.assertFalse(self.feed(i, name, channel=ch))
        self.assertFalse(self.feed(4, "Four"))

    def test_ignore_routine(self):
        for body in ("Goedemorgen allemaal", "Goede morgen", "Test 123 test", "@[ABC] a long reply"):
            for name in ("One", "Two", "Three"):
                self.assertFalse(self.feed(1, name, body))
            self.assertFalse(self.feed(2, "Four", body))

    def test_clock_and_ties(self):
        for name in ("One", "Two", "Three"):
            self.assertFalse(self.feed(5, name))
        self.assertFalse(self.feed(4, "Four"))

    def test_eviction(self):
        self.window = ReviewWindow(capacity=2)
        self.feed(0, "One")
        self.feed(1, "Two")
        self.feed(2, "Other", "An unrelated synthetic sample")
        self.assertFalse(self.feed(3, "Three"))

    def test_invalid_limits(self):
        with self.assertRaises(ValueError):
            ReviewWindow(capacity=0)


if __name__ == "__main__":
    unittest.main()
