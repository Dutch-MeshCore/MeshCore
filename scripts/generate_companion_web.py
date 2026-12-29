#!/usr/bin/env python3
# Ported from agessaman/MeshCore (https://github.com/agessaman/MeshCore), observer-firmware-dev 28a57bb2, MIT License.
"""Embed the companion UI or inspect it with --emit PATH and --check."""

import base64
import gzip
import hashlib
import json
import io
import os
from pathlib import Path
import re
import sys
import tempfile

if "Import" in globals():
    Import("env")
    ROOT = Path(env.subst("$PROJECT_DIR"))
else:
    ROOT = Path(__file__).resolve().parents[1]

SOURCE = ROOT / "webui" / "companion"
OUTPUT = ROOT / "examples" / "companion_radio" / "CompanionWebUiAsset.h"
MARKER = "// build-inputs-sha256: "
FLAG = "DMC_COMPANION_WEB"
ASSETS = {
    '<link rel="stylesheet" href="style.css">': ("style.css", "style"),
    '<script src="words.js"></script>': ("words.js", "script"),
    '<script src="text.js"></script>': ("text.js", "script"),
    '<script src="install.js"></script>': ("install.js", "script"),
    '<script src="protocol.js"></script>': ("protocol.js", "script"),
    '<script src="history.js"></script>': ("history.js", "script"),
    '<script src="session.js"></script>': ("session.js", "script"),
    '<script src="settings.js"></script>': ("settings.js", "script"),
    '<script src="dmc.js"></script>': ("dmc.js", "script"),
    '<script src="templates.js"></script>': ("templates.js", "script"),
    '<script src="samples.js"></script>': ("samples.js", "script"),
    '<script src="graphs.js"></script>': ("graphs.js", "script"),
    '<script src="overview.js"></script>': ("overview.js", "script"),
    '<script src="rail.js"></script>': ("rail.js", "script"),
    '<script src="secrets.js"></script>': ("secrets.js", "script"),
    '<script src="quick.js"></script>': ("quick.js", "script"),
    '<script src="search.js"></script>': ("search.js", "script"),
    '<script src="chatlist.js"></script>': ("chatlist.js", "script"),
    '<script src="tempradio.js"></script>': ("tempradio.js", "script"),
    '<script src="regions.js"></script>': ("regions.js", "script"),
    '<script src="chatoptions.js"></script>': ("chatoptions.js", "script"),
    '<script src="backup.js"></script>': ("backup.js", "script"),
    '<script src="hardware.js"></script>': ("hardware.js", "script"),
    '<script src="qr.js"></script>': ("qr.js", "script"),
    '<script src="share.js"></script>': ("share.js", "script"),
    '<script src="console.js"></script>': ("console.js", "script"),
    '<script src="admin.js"></script>': ("admin.js", "script"),
    '<script src="map.js"></script>': ("map.js", "script"),
    '<script src="path.js"></script>': ("path.js", "script"),
    '<script src="trace.js"></script>': ("trace.js", "script"),
    '<script src="packetlog.js"></script>': ("packetlog.js", "script"),
    '<script src="kept.js"></script>': ("kept.js", "script"),
    '<script src="aboutdata.js"></script>': ("aboutdata.js", "script"),
    '<script src="reports.js"></script>': ("reports.js", "script"),
    '<script src="app.js"></script>': ("app.js", "script"),
}


def enabled(env):
    def defined(values):
        if isinstance(values, str):
            return bool(re.search(r"(?:^|\s)(?:-D\s*)?" + FLAG + r"(?==|\s|$)", values))
        if isinstance(values, dict):
            return FLAG in values
        if not values:
            return False
        return any(defined(v) for v in values if isinstance(v, (str, list, tuple, dict)))

    return defined(env.get("CPPDEFINES", [])) or defined(env.get("BUILD_FLAGS", []))


def inputs_hash():
    digest = hashlib.sha256()
    for file in [ROOT / "scripts" / "generate_companion_web.py", ROOT / "scripts" / "web_asset_strip.py",
                 SOURCE / "index.html", *(SOURCE / name for name, tag in ASSETS.values())]:
        digest.update(file.read_bytes() + b"\0")
    return digest.hexdigest()


def by_language(source):
    """words.js with a list for each language instead of a row for each text, which packs 2 KB smaller."""
    start, end = source.index("[\n"), source.rindex("];") + 1
    columns = json.dumps(list(zip(*json.loads(source[start:end]))), ensure_ascii=False, separators=(",", ":"))
    return source[:start] + "(all => all[0].map((_, i) => all.map(one => one[i])))(" + columns + ")" + source[end:]


def shipped_page():
    sys.path.insert(0, str(ROOT / "scripts"))
    try:
        from web_asset_strip import check_stripped, strip_source
    finally:
        sys.path.pop(0)
    page = (SOURCE / "index.html").read_text(encoding="utf8")
    for marker, (name, tag) in ASSETS.items():
        content = (SOURCE / name).read_text(encoding="utf8")
        if name == "words.js":
            content = by_language(content)
        if page.count(marker) != 1 or "</" + tag in content.lower():
            raise ValueError("Cannot inline " + name)
        page = page.replace(marker, f"<{tag}>\n{content}\n</{tag}>")
    stripped = strip_source(page)
    problem = check_stripped(page, stripped)
    if problem or re.search(r"<(?:script|link|img)\b[^>]*\b(?:src|href)=(?![\"']?data:)", stripped, re.I):
        raise ValueError(problem or "External asset in companion UI")
    return stripped.encode("utf8")


# Zopfli writes standard gzip about 5% smaller than zlib level 9. Pin the
# version: the header is regenerated on each build and must be reproducible.
ZOPFLI = "0.4.3"
ZOPFLI_ITERATIONS = 15


def load_zopfli():
    try:
        import zopfli.gzip
        return zopfli
    except ImportError:
        # Only builds with the web client get here. They do not install packages by themselves.
        raise SystemExit("The companion web page needs the Python package zopfli. Install it with:\n"
                         f'  "{sys.executable}" -m pip install zopfli=={ZOPFLI}')


def compress(page):
    zopfli = load_zopfli()
    # 0.4.x releases bundle the same compressor and produce identical output.
    if not getattr(zopfli, "__version__", "").startswith("0.4."):
        raise SystemExit(f"Companion UI needs zopfli 0.4.x, found {getattr(zopfli, '__version__', '?')}")
    return zopfli.gzip.compress(page, numiterations=ZOPFLI_ITERATIONS)


def page_hash(gz, page):
    """Of the page and its policy, so that a browser never keeps an old policy with a page that did not change."""
    return hashlib.sha256(gz + b"\0" + policy(page).encode()).hexdigest()


def etag(gz, page, ws_port):
    """As PAGE_ETAG in CompanionWebServer.cpp."""
    return f'"{page_hash(gz, page)}-{ws_port}"'


def policy(page):
    """The Content-Security-Policy of the page, up to the host of the WebSocket: the server adds <host>:<port>.

    Only the scripts and the style of this very page run. It can reach its own server and that WebSocket. From elsewhere
    come the background of the map, as pictures, and the filter templates of the Toolbox, as values. The page asks for
    those when the user wants them.
    """
    def hashes(tag):
        found = re.findall(rf"<{tag}>(.*?)</{tag}>", page.decode("utf8"), re.S)
        if len(found) != page.count(b"<" + tag.encode()):
            raise ValueError(f"Cannot hash every {tag} of the companion UI")
        digests = (base64.b64encode(hashlib.sha256(text.encode("utf8")).digest()).decode() for text in found)
        return " ".join(f"'sha256-{digest}'" for digest in digests)

    return ("default-src 'none'; "
            f"script-src {hashes('script')}; style-src {hashes('style')}; img-src data: https://tile.openstreetmap.org; manifest-src data:; "
            "base-uri 'none'; form-action 'none'; frame-ancestors 'none'; connect-src 'self' https://toolbox.dutchmeshcore.nl/filter-templates/ ws://")


def header(digest, gz, page, symbol="COMPANION_WEB_UI"):
    lines = [
        MARKER + digest,
        "// Generated by scripts/generate_companion_web.py from webui/companion.",
        "#pragma once",
        "#include <stdint.h>",
        "#include <pgmspace.h>",
        f"const uint32_t {symbol}_GZ_LEN = {len(gz)};",
        f'#define {symbol}_HASH "{page_hash(gz, page)}"',
        "// The server adds the host and port of the WebSocket.",
        f'const char {symbol}_POLICY[] = "{policy(page)}";',
        f"const uint8_t {symbol}_GZ[] PROGMEM = {{",
    ]
    for i in range(0, len(gz), 16):
        lines.append("  " + "".join(f"0x{b:02x}," for b in gz[i:i+16]))
    return "\n".join(lines + ["};", ""])


# Flash budget for the gzipped page; served from flash, so it costs no RAM.
BUDGET = 160 * 1024


def generate_asset(output, digest, source, symbol, label, budget, check, emit):
    if not check and not emit and output.exists():
        with output.open() as stream:
            if stream.readline().strip() == MARKER + digest:
                return
    page = source()
    gz = compress(page)
    print(f"{label}: {len(page)} bytes, {len(gz)} gzipped", file=sys.stderr)
    if len(gz) >= budget:
        raise ValueError(f"{label} is {len(gz)} bytes gzipped, over the {budget // 1024} KiB budget")
    if check:
        if gzip.decompress(gz) != page or compress(page) != gz:
            raise ValueError(f"{label} gzip output is not reproducible")
        if output.exists() and output.read_text() != header(digest, gz, page, symbol):
            raise ValueError("Stale asset header. Run scripts/generate_companion_web.py")
    if emit:
        Path(emit).write_bytes(page)
    elif not check:
        with tempfile.NamedTemporaryFile("w", dir=output.parent, delete=False, newline="\n") as stream:
            stream.write(header(digest, gz, page, symbol))
        os.replace(stream.name, output)


def generate(check=False, emit=None):
    generate_asset(OUTPUT, inputs_hash(), shipped_page, "COMPANION_WEB_UI", "Companion UI", BUDGET, check, emit)


if "env" in globals():
    if enabled(env):
        generate()
elif __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    generate(args.check, args.emit)
