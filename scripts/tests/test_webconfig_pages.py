import os
import random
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
    text = pages.load_source(str(ROOT / "webui"))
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
            "misspelt word": ["<!-- ful:begin -->", "<p>x</p>", "<!-- ful:end -->"],
            "misspelt word in a script": ["<script>", "/* fulll:begin */", "f()", "/* fulll:end */", "</script>"],
            "space before the colon": ["<!-- full :begin -->", "<p>x</p>", "<!-- full :end -->"],
            "dash for the colon": ["<!-- full-begin -->", "<p>x</p>", "<!-- full-end -->"],
            "no colon": ["<!-- full begin -->", "<p>x</p>", "<!-- full end -->"],
            "comment not closed": ["<!-- full:begin", "<p>x</p>", "<!-- full:end"],
            "misspelt and not closed": ["<!-- ful:begin", "<p>x</p>", "<!-- ful:end"],
            "comment not opened": ["full:begin -->", "<p>x</p>", "full:end -->"],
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

    def test_wrong_marker_message(self):
        with self.assertRaisesRegex(ValueError, r"line 2: '<!-- ful:begin -->' is not a marker.*<!-- full:begin -->"):
            pages.select_blocks("<p>x</p>\n  <!-- ful:begin -->", "lite")

    def test_other_comments_are_no_markers(self):
        text = "\n".join(["<!-- begin -->", "<script>", "/* ---- begin: the table ---- */",
                          "// where rows begin and end", "var a={full:1};", "</script>"])
        self.assertEqual(pages.select_blocks(text, "lite"), text)

    def test_limits(self):
        pages.check_size("lite", 36863)
        pages.check_size("full", 71679)
        for page, size in (("lite", 36864), ("full", 71680)):
            with self.assertRaisesRegex(ValueError, "%s.*%d" % (page, size)):
                pages.check_size(page, size)

    def test_etag_follows_the_page_and_the_policy(self):
        gz = pages.compress("page")
        before = pages.etag(gz)
        self.assertRegex(before, r"\A[0-9a-f]{16}\Z")
        self.assertNotEqual(pages.etag(pages.compress("other page")), before)
        with mock.patch.object(pages, "POLICY", pages.POLICY + "; sandbox"):
            self.assertNotEqual(pages.etag(gz), before)

    def test_policy(self):
        self.assertEqual(pages.POLICY.split("; "), [
            "default-src 'none'", "script-src 'unsafe-inline'", "style-src 'unsafe-inline'",
            "connect-src 'self'", "img-src 'self'", "base-uri 'none'", "form-action 'none'",
            "frame-ancestors 'none'"])

    def test_same_page_same_bytes(self):
        self.assertEqual(pages.compress("page")[4:8], bytes(4))  # no time stamp


class IncludeTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        (self.folder / "index.html").write_text(
            PAGE.replace("var both=1;", "var both=1;\n/* include: extra.js */\nboot();"), encoding="utf-8")

    def test_include(self):
        (self.folder / "extra.js").write_text("var extra='\u00e9';\n", encoding="utf-8")
        text = pages.load_source(str(self.folder))
        self.assertNotIn("include:", text)
        for page in pages.LIMITS:
            self.assertIn("var both=1;\nvar extra='\u00e9';\nboot();", pages.build_page(text, page))

    def test_include_missing_file(self):
        with self.assertRaisesRegex(ValueError, r"extra\.js"):
            pages.load_source(str(self.folder))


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


class FakeEnv:
    """The two calls the generator makes on the PlatformIO environment."""

    def __init__(self, flash):
        self.board = {} if flash is None else {"upload.flash_size": flash}
        self.defines = []

    def BoardConfig(self):
        return self.board

    def Append(self, CPPDEFINES):
        self.defines += CPPDEFINES


class GeneratorTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        shutil.copytree(SCRIPTS, self.folder / "scripts",
                        ignore=shutil.ignore_patterns("tests", "__pycache__"))
        (self.folder / "webui").mkdir()
        self.write_page(PAGE)
        self.output = self.folder / "src" / "helpers" / "esp32"
        self.full = self.output / "WebConfigHtmlFull.h"
        self.lite = self.output / "WebConfigHtmlLite.h"

    def write_page(self, text):
        (self.folder / "webui" / "index.html").write_text(text, encoding="utf-8")

    def write_large_page(self, kilobytes):
        # Two hex digits of noise compress to a little over one byte.
        noise = random.Random(1).randbytes(kilobytes * 1024).hex()
        self.write_page(PAGE.replace("<p>both</p>", "<p>%s</p>" % noise))

    def by_hand(self, *arguments):
        return subprocess.run([sys.executable, "-B", "scripts/generate_webconfig_html.py", *arguments],
                              cwd=self.folder, capture_output=True, text=True)

    def generate(self, page):
        run = self.by_hand("--page", page)
        self.assertEqual(run.returncode, 0, run.stderr)

    def build(self, flash):
        """Run the generator the way PlatformIO does. Returns the added defines."""
        env = FakeEnv(flash)
        script = self.folder / "scripts" / "generate_webconfig_html.py"
        before = os.getcwd()
        os.chdir(self.folder)
        try:
            with mock.patch.object(sys, "path", list(sys.path)), mock.patch("sys.stderr"):
                exec(compile(script.read_text(encoding="utf-8"), str(script), "exec"),
                     {"Import": lambda name: None, "env": env})
        finally:
            os.chdir(before)
        return env.defines

    def test_two_files(self):
        self.generate("lite")
        self.assertFalse(self.full.exists())
        before = self.lite.read_bytes()
        self.generate("full")
        self.assertEqual(self.lite.read_bytes(), before)
        self.assertNotEqual(self.full.read_bytes(), before)
        before = self.full.read_bytes()
        self.generate("lite")
        self.assertEqual(self.full.read_bytes(), before)
        self.assertEqual(sorted(os.listdir(self.output)), [self.full.name, self.lite.name])
        for header in (self.full, self.lite):
            self.assertIn('WEBCONFIG_HTML_POLICY[] = "%s";' % pages.POLICY, header.read_text())

    def test_build_for_small_flash(self):
        for flash in ("4MB", None):
            self.assertEqual(self.build(flash), ["DMC_WEBUI_LITE"], flash)
            self.assertEqual(os.listdir(self.output), [self.lite.name])

    def test_build_for_large_flash(self):
        self.assertEqual(self.build("16MB"), [])
        self.assertEqual(os.listdir(self.output), [self.full.name])

    def test_build_stops_at_the_limit(self):
        for flash, kilobytes in (("4MB", 40), ("16MB", 75)):
            self.write_large_page(kilobytes)
            with self.subTest(flash), self.assertRaises(SystemExit) as stop:
                self.build(flash)
            self.assertEqual(stop.exception.code, 2)
            self.assertFalse(self.output.exists())

    def test_check_stops_at_the_limit(self):
        self.write_large_page(40)
        run = self.by_hand("--check")
        self.assertEqual(run.returncode, 2)
        self.assertRegex(run.stderr, r"ERROR: the lite page is \d+ bytes gzipped, the limit is 36864")

    def test_header_in_use_is_tried_again(self):
        replace, tries = os.replace, []

        def in_use_once(source, target):
            tries.append(target)
            if len(tries) == 1:
                raise PermissionError(13, "in use")
            replace(source, target)

        with mock.patch("os.replace", in_use_once), mock.patch("time.sleep"):
            self.build("4MB")
        self.assertEqual(os.listdir(self.output), [self.lite.name])

    def test_header_written_by_another_build_is_enough(self):
        def other_was_first(source, target):
            shutil.copyfile(source, target)
            raise PermissionError(13, "in use")

        with mock.patch("os.replace", other_was_first), mock.patch("time.sleep") as sleep:
            self.build("4MB")
        sleep.assert_not_called()
        self.assertEqual(os.listdir(self.output), [self.lite.name])

    def test_header_that_stays_in_use_stops_the_build(self):
        with mock.patch("os.replace", side_effect=PermissionError(13, "in use")), \
                mock.patch("time.sleep"), self.assertRaises(SystemExit) as stop:
            self.build("4MB")
        self.assertEqual(stop.exception.code, 2)
        self.assertEqual(os.listdir(self.output), [])

    def test_changed_include_is_written(self):
        self.write_page(PAGE.replace("var both=1;", "/* include: neighbours.js */"))
        script = self.folder / "webui" / "neighbours.js"
        script.write_text("var one=1;\n", encoding="utf-8")
        self.generate("lite")
        before = self.lite.read_bytes()
        script.write_text("var two=2;\n", encoding="utf-8")
        self.generate("lite")
        self.assertNotEqual(self.lite.read_bytes(), before)

    def test_changed_policy_is_written(self):
        self.generate("full")
        module = self.folder / "scripts" / "webconfig_pages.py"
        module.write_text(module.read_text(encoding="utf-8").replace("img-src 'self'", "img-src 'none'"),
                          encoding="utf-8")
        self.generate("full")
        self.assertIn("img-src 'none'", self.full.read_text())


class ServerTest(unittest.TestCase):
    def test_page_and_not_modified_carry_the_policy(self):
        source = (ROOT / "src" / "helpers" / "esp32" / "WebConfigServer.cpp").read_text(encoding="utf-8")
        start = source.index("void WebConfigServer::handleRoot(")
        body = source[start:source.index("\n}\n", start)]
        self.assertEqual(body.count('addHeader("Content-Security-Policy", WEBCONFIG_HTML_POLICY)'), 2)

    def test_each_variant_includes_its_own_page(self):
        source = (ROOT / "src" / "helpers" / "esp32" / "WebConfigServer.cpp").read_text(encoding="utf-8")
        self.assertRegex(source, r"#ifdef DMC_WEBUI_LITE\b.*\n"
                                 r'#include "WebConfigHtmlLite\.h"\n'
                                 r"#else\n"
                                 r'#include "WebConfigHtmlFull\.h"\n'
                                 r"#endif\n")


class MockServerTest(unittest.TestCase):
    def test_listens_on_this_computer_only(self):
        source = (SCRIPTS / "webconfig_mock_server.py").read_text(encoding="utf-8")
        self.assertIn('"--bind", default="127.0.0.1"', source)


if __name__ == "__main__":
    unittest.main()
