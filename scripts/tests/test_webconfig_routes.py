import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src" / "helpers" / "esp32" / "WebConfigServer.cpp"


def function_body(name):
    source = SOURCE.read_text(encoding="utf-8")
    start = source.index("void WebConfigServer::%s(" % name)
    return source[start:source.index("\n}\n", start)]


class WebConfigRoutesTest(unittest.TestCase):
    # WebConfigRequest::check knows these two shapes of path only.
    def test_every_route_is_the_page_or_api(self):
        paths = re.findall(r'_server->on\("([^"]*)"', function_body("registerRoutes"))
        self.assertGreaterEqual(len(paths), 14)
        for path in paths:
            self.assertTrue(path == "/" or path.startswith("/api/"), path)

    def test_every_route_uses_dispatch(self):
        body = function_body("registerRoutes")
        routes = body.count("_server->on(") + 1  # onNotFound
        self.assertEqual(body.count("dispatchRequest(r,"), routes)

    def test_dispatch_checks_the_request_before_the_handler(self):
        body = function_body("dispatchRequest")
        self.assertIn("WebConfigRequest::check(", body)
        self.assertLess(body.index("WebConfigRequest::check("), body.index("_handler_refs++"))


if __name__ == "__main__":
    unittest.main()
