import re
import sys
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import webconfig_pages as pages  # noqa: E402

PAGE = pages.load_source(str(ROOT / "webui"))
CSS = re.sub(r"/\*.*?\*/", "", PAGE.split("<style>")[1].split("</style>")[0], flags=re.S)

# shell/tokens.css of the Branding repository, industrial light and dark.
# --knob has no token. --in-line is darker (light) or lighter (dark) than the token
# --border-strong, so that the edge of a control reaches 3:1.
COLOURS = {
    "--bg": ("#f3f5f1", "#0b0f11"),
    "--card": ("#ffffff", "#11171a"),
    "--chip": ("#eef2ec", "#151c1f"),
    "--ink": ("#12171a", "#eef1ef"),
    "--mut": ("#5c6863", "#9aa5a0"),
    "--faint": ("#64706b", "#7a8580"),
    "--line": ("#dde3dc", "#222a2e"),
    "--in-bg": ("#ffffff", "#0e1316"),
    "--in-line": ("#858f89", "#5b6667"),
    "--acc": ("#3e6b1c", "#cfe6a3"),
    "--acc-ink": ("#ffffff", "#0b0f11"),
    "--pri": ("#0b0f11", "#f4f6f6"),
    "--pri-ink": ("#f4f6f6", "#0b0f11"),
    "--ok": ("#2f7d3a", "#9fd49a"),
    "--warn": ("#8a6a12", "#e6c86e"),
    "--err": ("#a8382a", "#f5a99f"),
    "--knob": ("#ffffff", "#eef1ef"),
    "--shadow": ("none", "none"),
}
FONTS = {"--sans", "--mono"}
TERMINAL = {
    "--tbg": "#0b0f11", "--tbar": "#11171a", "--tline": "#222a2e", "--tbtn": "#323c41",
    "--tsel": "#1c2427", "--tf": "#eef1ef", "--tdim": "#9aa5a0", "--tacc": "#cfe6a3",
    "--tgrn": "#9fd49a", "--terr": "#f5a99f", "--twarn": "#e6c86e",
}

DARK_RULE = r"@media\s*\(prefers-color-scheme:\s*dark\)\s*\{\s*:root\s*\{([^}]*)\}\s*\}"
LIGHT_RULE = r":root\s*\{([^}]*)\}"
TERM_RULE = r"\.term\s*\{([^}]*)\}"
VARIABLE = r"(--[\w-]+)\s*:\s*([^;}]+?)\s*(?:;|$)"


def variables(rule, css):
    match = re.search(rule, css)
    return dict(re.findall(VARIABLE, match.group(1))) if match else {}


DARK = variables(DARK_RULE, CSS)
LIGHT = variables(LIGHT_RULE, re.sub(DARK_RULE, "", CSS))
TERM = variables(TERM_RULE, CSS)


def rgb(colour):
    return [int(colour[i:i + 2], 16) for i in (1, 3, 5)]


def mix(colour, base, part):
    return [part * a + (1 - part) * b for a, b in zip(rgb(colour), rgb(base))]


def luminance(channels):
    parts = [c / 255 for c in channels]
    parts = [c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in parts]
    return 0.2126 * parts[0] + 0.7152 * parts[1] + 0.0722 * parts[2]


def ratio(one, two):
    high, low = sorted((luminance(one), luminance(two)), reverse=True)
    return (high + 0.05) / (low + 0.05)


class LookTest(unittest.TestCase):
    def test_colours_are_the_dmc_tokens(self):
        light = {name: value for name, value in LIGHT.items() if name not in FONTS}
        self.assertEqual(light, {name: pair[0] for name, pair in COLOURS.items()})
        self.assertEqual(DARK, {name: pair[1] for name, pair in COLOURS.items()})
        self.assertEqual(TERM, TERMINAL)

    def test_hex_only_in_variable_blocks(self):
        rest = re.sub(LIGHT_RULE, "", re.sub(DARK_RULE, "", CSS))
        rest = re.sub(TERM_RULE, lambda m: re.sub(VARIABLE, "", m.group(1)), rest)
        self.assertEqual(re.findall(r"#[0-9a-fA-F]{3,8}\b", rest), [])

    def test_every_variable_exists(self):
        defined = set(re.findall(r"(?<![\w-])(--[\w-]+)\s*:", CSS))
        used = set(re.findall(r"var\(\s*(--[\w-]+)\s*\)", PAGE))
        self.assertEqual(used - defined, set())

    def test_contrast(self):
        pairs = []
        for mode, colours in (("light", LIGHT), ("dark", DARK)):
            def add(ink, base, name):
                pairs.append(("%s: %s" % (mode, name), rgb(colours[ink]), base))
            for ink in ("--ink", "--mut", "--faint", "--acc", "--err"):
                for base in ("--bg", "--card", "--chip"):
                    add(ink, rgb(colours[base]), "%s on %s" % (ink, base))
            for ink in ("--ok", "--warn"):
                add(ink, rgb(colours["--card"]), "%s on --card" % ink)
            for ink in ("--ok", "--warn", "--err"):
                add(ink, mix(colours[ink], colours["--card"], 0.08), "%s on its own tint" % ink)
            add("--acc-ink", rgb(colours["--acc"]), "--acc-ink on --acc")
            add("--pri-ink", rgb(colours["--pri"]), "--pri-ink on --pri")
        for ink in ("--tf", "--tdim", "--tacc", "--tgrn", "--terr", "--twarn"):
            pairs.append(("terminal: %s" % ink, rgb(TERM[ink]), rgb(TERM["--tbg"])))
        for name, ink, base in pairs:
            with self.subTest(name):
                self.assertGreaterEqual(ratio(ink, base), 4.5)

    def test_input_text_is_at_least_16px(self):
        """Below 16px, iOS zooms in when a field takes focus."""
        rule = re.search(r"input\[type=text\],input\[type=password\],input\[type=number\],"
                         r"input\[type=email\],select\s*\{([^}]*)\}", CSS)
        self.assertIsNotNone(rule)
        sizes = re.findall(r"font-size:\s*([\d.]+)px", rule.group(1))
        self.assertTrue(sizes)
        self.assertGreaterEqual(float(sizes[-1]), 16)

    def test_focus_is_visible(self):
        """Also on a changed field: of two equal rules, the last one wins."""
        self.assertIn("\n:focus-visible{outline:2px solid var(--acc);", CSS)
        focus = "input:focus,select:focus{border-color:var(--acc);box-shadow:0 0 0 1px var(--acc)}"
        self.assertIn(focus, CSS)
        self.assertGreater(CSS.index(focus), CSS.index("input.dirty,select.dirty{"))

    def test_edges_of_controls(self):
        """3:1 for inputs, selects, secondary buttons and switches that are off."""
        self.assertIn("border:1px solid var(--in-line);border-radius:4px;outline:none}", CSS)
        self.assertRegex(CSS, r"button\.btn\.sec\{[^}]*border-color:var\(--in-line\)")
        self.assertRegex(CSS, r"\.tgl u\{[^}]*background:var\(--in-line\)")
        self.assertRegex(CSS, r"\.tgl u:before\{[^}]*background:var\(--knob\)")
        for mode, colours in (("light", LIGHT), ("dark", DARK)):
            for beside in ("--in-bg", "--card", "--bg", "--knob"):
                with self.subTest("%s: --in-line beside %s" % (mode, beside)):
                    self.assertGreaterEqual(ratio(rgb(colours["--in-line"]), rgb(colours[beside])), 3)

    def test_dots_on_the_neighbour_map(self):
        """3:1 for the dots, the node and the rings on the card they are drawn on."""
        self.assertRegex(CSS, r"\.nb-ring\{[^}]*stroke:var\(--in-line\)")
        for mode, colours in (("light", LIGHT), ("dark", DARK)):
            for number, name in enumerate(("--ok", "--warn", "--err", "--ink")):
                self.assertIn(".nb-k%d{color:var(%s)}" % (number, name), CSS)
                with self.subTest("%s: %s" % (mode, name)):
                    self.assertGreaterEqual(ratio(rgb(colours[name]), rgb(colours["--card"])), 3)

    def test_changed_field_differs_by_shape(self):
        """In light, amber and the grey edge differ too little in brightness."""
        bar = r"\{border-color:var\(--warn\);box-shadow:inset 3px 0 0 var\(--warn\)\}"
        self.assertRegex(CSS, r"input\.dirty,select\.dirty" + bar)
        self.assertRegex(CSS, r"\.f\.dirty \.pkg" + bar)

    def test_wordmark(self):
        header = PAGE.split("<header>")[1].split("</header>")[0]
        self.assertIn('<span class="wm" role="img" aria-label="DutchMeshCore"><i>#</i>dmc</span>', header)
        self.assertNotIn("<svg", header)

    def test_no_font_files(self):
        self.assertNotIn("@font-face", PAGE)


if __name__ == "__main__":
    unittest.main()
