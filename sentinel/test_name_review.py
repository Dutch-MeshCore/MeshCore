import unittest

from sentinel.name_review import review


class NameReviewTests(unittest.TestCase):
    def setUp(self):
        self.rows = [(i, i, "Public", name, "Synthetic training example")
                     for i, name in enumerate(("RedFox", "BlueBird", "GoldStar"))]
        self.rows.append((3, 3, "Public", "Other", "Synthetic review example"))

    def check(self, name="BlueFox12", channel="Public", t=4):
        row = (t, 4, channel, name, "Synthetic review example")
        return list(review(self.rows + [row]))

    def test_combinations(self):
        self.assertEqual(self.check(), [4])
        self.assertEqual(self.check("BlueWolf"), [])
        self.assertEqual(self.check("BlueFox123"), [])
        self.assertEqual(self.check("Other"), [])

    def test_scope_and_expiry(self):
        self.assertEqual(self.check(channel="#test"), [])
        self.assertEqual(self.check(t=86402), [])
        self.assertEqual(self.check(t=3), [])
        with self.assertRaises(ValueError):
            self.check(t=1)

    def test_greetings(self):
        rows = self.rows[:3] + [(4, 4, "Public", "Other", "Goedemorgen allemaal"),
                                (5, 5, "Public", "BlueFox", "Goedemorgen allemaal")]
        self.assertEqual(list(review(rows)), [])
