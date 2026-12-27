#!/usr/bin/env python3
"""The full and the lite settings page, made from the one webui/index.html.

Page limit and the ETag over page and policy ported from
scripts/generate_companion_web.py, from agessaman/MeshCore, commit 28a57bb2,
MIT License.

A block between two marker lines is only in the full page:

    <!-- full:begin -->     HTML
    <!-- full:end -->
    /* full:begin */        CSS and JavaScript
    /* full:end */

A line "/* include: name.js */" is replaced by that file of webui/.

Shared by the build-time generator, the mock backend and the tests. Stdlib
only; imported from a PIO extra_script, so it must stay side-effect free.
"""

import gzip
import hashlib
import os
import re

from webconfig_minify import check_stripped, strip_source

# Bytes of the gzipped page, not included. Lite is for boards with 4 MB flash.
LIMITS = {"full": 70 * 1024, "lite": 36 * 1024}

# 'unsafe-inline' stays: the page has inline event handlers and style attributes.
POLICY = ("default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
          "connect-src 'self'; img-src 'self'; base-uri 'none'; form-action 'none'; "
          "frame-ancestors 'none'")

# Marker line -> (is it an HTML marker, does it begin a block)
_MARKERS = {
    "<!-- full:begin -->": (True, True),
    "<!-- full:end -->": (True, False),
    "/* full:begin */": (False, True),
    "/* full:end */": (False, False),
}
# Looks like a marker: a comment that names full:, a comment of the form
# "<word>:begin", or full:begin without the start of a comment.
_NOTE = re.compile(r"(?:<!--|/\*|//)(?:.*full:|\s*\w+\s*[:-]\s*(?:begin|end)\b|\s*full\s+(?:begin|end)\b)"
                   r"|\bfull:(?:begin|end)\b", re.IGNORECASE)


_INCLUDE = re.compile(r"^[ \t]*/\* include: ([\w-]+\.js) \*/[ \t]*$", re.MULTILINE)


def load_source(folder):
    """The index.html of this folder, with the files it includes put in."""
    def read(name):
        with open(os.path.join(folder, name), "r", encoding="utf-8") as f:
            return f.read()

    def included(match):
        try:
            return read(match.group(1))
        except OSError:
            raise ValueError("webui/index.html includes %s, which cannot be read" % match.group(1))

    return _INCLUDE.sub(included, read("index.html"))


def page_for_flash(size):
    """The page for a board's upload.flash_size. Unknown counts as small."""
    match = re.match(r"\s*(\d+)\s*MB", str(size or ""), re.IGNORECASE)
    return "full" if match and int(match.group(1)) >= 8 else "lite"


def select_blocks(text, page):
    """Drop the marker lines, and for lite also what is between them.

    Raises ValueError for anything that looks like a marker and is not one, so
    a typing error cannot ship a block on a board that has no room for it.
    """
    if page not in LIMITS:
        raise ValueError("unknown page %r" % page)

    out, region, closer, block = [], "html", None, None
    for number, line in enumerate(text.split("\n"), 1):
        s = line.strip()

        def wrong(reason):
            return ValueError("webui/index.html line %d: %s" % (number, reason))

        if s in _MARKERS and closer is None:
            html, begin = _MARKERS[s]
            if html != (region == "html"):
                raise wrong("this marker does not belong in %s" % region)
            if begin and block:
                raise wrong("full:begin inside the block of line %d" % block[0])
            if not begin and not block:
                raise wrong("full:end without full:begin")
            if not begin and block[1] != region:
                raise wrong("the block of line %d began in %s" % (block[0], block[1]))
            block = (number, region) if begin else None
            continue
        if _NOTE.search(s) or (closer and "full:" in s.split(closer)[0].lower()):
            raise wrong("%r is not a marker, use a line with only %s" % (s[:60], " or ".join(_MARKERS)))

        # Same line-based view of comments and regions as strip_source.
        opener, close = ("<!--", "-->") if region == "html" else ("/*", "*/")
        if closer is None and s.startswith(opener):
            s, closer = s[len(opener):], close
        if closer:
            _, closed, s = s.partition(closer)
            closer = None if closed else closer

        low = s.lower()
        if region != "html":
            if "</style" in low or "</script" in low:
                region = "html"
        else:
            for tag, name in (("style", "css"), ("script", "js")):
                at = low.find("<" + tag)
                if at >= 0 and "</" + tag not in low[at:]:
                    region = name

        if block is None or page == "full":
            out.append(line)

    if block:
        raise ValueError("webui/index.html line %d: full:begin without full:end" % block[0])
    return "\n".join(out)


def build_page(text, page):
    """The exact text the device serves for this page."""
    selected = select_blocks(text, page)
    stripped = strip_source(selected)
    problem = check_stripped(selected, stripped)
    if problem:
        raise ValueError("comment stripping corrupted the %s page (%s)" % (page, problem))
    return stripped


def compress(page_text):
    # mtime=0 keeps the output, and therefore the ETag, the same on every build
    return gzip.compress(page_text.encode("utf-8"), compresslevel=9, mtime=0)


def check_size(page, size):
    if size >= LIMITS[page]:
        raise ValueError("the %s page is %d bytes gzipped, the limit is %d" % (page, size, LIMITS[page]))


def etag(gz):
    """Follows the policy too: a page kept by the browser keeps its old policy."""
    return hashlib.sha256(gz + b"\0" + POLICY.encode("utf-8")).hexdigest()[:16]
