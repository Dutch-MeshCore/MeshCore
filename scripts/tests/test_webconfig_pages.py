import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock


ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = ROOT / "scripts"
sys.path.insert(0, str(SCRIPTS))
import webconfig_pages as pages  # noqa: E402

PAGE = """<html>
<style>
a{color:red}
  /* full:begin */
.css-block{color:blue}
  /* full:end */
</style>
<body>
<p>both</p>
<!-- full:begin -->
<p>html-block</p>
<!-- full:end -->
<script>
var both=1;
/* full:begin */
var jsBlock={full:1};
/* full:end */
</script>
</body>
</html>
"""


def real_pages():
    text = (ROOT / "webui" / "index.html").read_text(encoding="utf-8")
    return {page: pages.build_page(text, page) for page in pages.LIMITS}


class SelectionTest(unittest.TestCase):
    def test_flash_size_picks_the_page(self):
        for size in ("4MB", "2MB", "", None):
            self.assertEqual(pages.page_for_flash(size), "lite", size)
        for size in ("8MB", "16MB", "32MB"):
            self.assertEqual(pages.page_for_flash(size), "full", size)

    def test_lite_drops_full_blocks(self):
        lite, full = (pages.build_page(PAGE, page) for page in ("lite", "full"))
        for block in ("css-block", "html-block", "jsBlock"):
            self.assertNotIn(block, lite)
            self.assertIn(block, full)
        for page in (lite, full):
            self.assertIn("<p>both</p>", page)
            self.assertIn("var both=1;", page)
            self.assertNotIn("full:begin", page)
            self.assertNotIn("full:end", page)

    def test_windows_line_ends_give_the_same_page(self):
        for page in pages.LIMITS:
            self.assertEqual(pages.build_page(PAGE.replace("\n", "\r\n"), page),
                             pages.build_page(PAGE, page))

    def test_wrong_markers_stop_the_build(self):
        begin, end = "<!-- full:begin -->", "<!-- full:end -->"
        wrong = {
            "begin without end": [begin, "<p>x</p>"],
            "end without begin": ["<p>x</p>", end],
            "block in a block": [begin, begin, end, end],
            "text on the line": [begin + "<p>x</p>", end],
            "text before the end": [begin, "<p>x</p>" + end],
            "unknown word": ["<!-- full:start -->", "<p>x</p>"],
            "capitals": ["<!-- FULL:begin -->", "<p>x</p>"],
            "inside a longer comment": ["<!-- note", "full:begin", "-->"],
            "script marker in the HTML": ["/* full:begin */", "<p>x</p>", "/* full:end */"],
            "HTML marker in a script": ["<script>", begin, "f()", end, "</script>"],
            "line comment in a script": ["<script>", "// full:begin", "f()", "</script>"],
            "block from style into script": ["<style>", "/* full:begin */", "</style>", "<script>",
                                             "/* full:end */", "</script>"],
        }
        for name, lines in wrong.items():
            for page in pages.LIMITS:
                with self.subTest(name, page=page), self.assertRaises(ValueError):
                    pages.select_blocks("\n".join(lines), page)

    def test_limits(self):
        pages.check_size("lite", 36863)
        pages.check_size("full", 71679)
        for page, size in (("lite", 36864), ("full", 71680)):
            with self.assertRaisesRegex(ValueError, "%s.*%d" % (page, size)):
                pages.check_size(page, size)

    def test_etag_follows_the_policy(self):
        gz = pages.compress("page")
        before = pages.etag(gz)
        self.assertRegex(before, r"\A[0-9a-f]{16}\Z")
        with mock.patch.object(pages, "POLICY", pages.POLICY + "; sandbox"):
            self.assertNotEqual(pages.etag(gz), before)


class RealPageTest(unittest.TestCase):
    def test_real_page_fits(self):
        run = subprocess.run([sys.executable, "-B", "scripts/generate_webconfig_html.py", "--check"],
                             cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        for page in pages.LIMITS:
            self.assertRegex(run.stdout + run.stderr, r"%s\b.*\b\d+ bytes gzipped" % page)

    def test_every_inline_handler_exists(self):
        for page, text in real_pages().items():
            names = set(re.findall(r'\bon[a-z]+="(\w+)\(', text))
            self.assertGreater(len(names), 10)
            for name in names:
                self.assertIn("function %s(" % name, text, page)

    def test_nothing_from_elsewhere(self):
        for page, text in real_pages().items():
            found = re.findall(r"""(?:\b(?:src|href)\s*=|\burl\(|@import)[\s"'\\(url]*(?:https?:|//)|<link""",
                               text, re.IGNORECASE)
            self.assertEqual(found, [], page)


class GeneratorTest(unittest.TestCase):
    def test_two_files(self):
        with tempfile.TemporaryDirectory() as folder:
            shutil.copytree(SCRIPTS, os.path.join(folder, "scripts"),
                            ignore=shutil.ignore_patterns("tests", "__pycache__"))
            os.mkdir(os.path.join(folder, "webui"))
            Path(folder, "webui", "index.html").write_text(PAGE, encoding="utf-8")
            output = Path(folder, "src", "helpers", "esp32")
            full, lite = output / "WebConfigHtmlFull.h", output / "WebConfigHtmlLite.h"

            def generate(page):
                subprocess.run([sys.executable, "-B", "scripts/generate_webconfig_html.py", "--page", page],
                               cwd=folder, check=True, capture_output=True)

            generate("lite")
            self.assertFalse(full.exists())
            before = lite.read_bytes()
            generate("full")
            self.assertEqual(lite.read_bytes(), before)
            self.assertNotEqual(full.read_bytes(), before)
            before = full.read_bytes()
            generate("lite")
            self.assertEqual(full.read_bytes(), before)
            self.assertEqual(sorted(os.listdir(output)), [full.name, lite.name])
            for header in (full, lite):
                self.assertIn('WEBCONFIG_HTML_POLICY[] = "%s";' % pages.POLICY, header.read_text())


class ServerTest(unittest.TestCase):
    def test_page_and_not_modified_carry_the_policy(self):
        source = (ROOT / "src" / "helpers" / "esp32" / "WebConfigServer.cpp").read_text(encoding="utf-8")
        start = source.index("void WebConfigServer::handleRoot(")
        body = source[start:source.index("\n}\n", start)]
        self.assertEqual(body.count('addHeader("Content-Security-Policy", WEBCONFIG_HTML_POLICY)'), 2)


if __name__ == "__main__":
    unittest.main()
