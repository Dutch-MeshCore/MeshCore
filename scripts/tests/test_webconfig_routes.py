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
    # WebConfigRequest::check knows these two shapes of path only, and takes
    # "//..." as "/" because the library hands those to the "/" route.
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

    def refusal(self):
        body = function_body("dispatchRequest")
        return body[body.index("WebConfigRequest::check("):body.index("WebConfigServer* target")]

    def case(self, outcome):
        return self.refusal().split("case WebConfigRequest::Outcome::%s" % outcome)[1].split(
            "case WebConfigRequest::Outcome::")[0]

    def test_every_refusal_answers_and_returns(self):
        for outcome, status in (("WrongHost", 421), ("WrongOrigin", 403)):
            self.assertRegex(self.case(outcome),
                             r'^:\s*req->send\(%d, "application/json",\s*"[^\n]*"\);\s*return;' % status)
        redirect = self.case("RedirectHome")
        self.assertRegex(redirect, r"req->redirect\([^\n]*\);\s*return;")
        self.assertNotIn("break;", redirect)

    # localIP() and getLocalAddress() return part of an IPv6 address.
    def test_redirect_uses_the_type_checked_address(self):
        redirect = self.case("RedirectHome")
        self.assertIn("IPAddress ip(req->client()->getLocalAddress4().addr);", redirect)
        self.assertEqual(redirect.count("req->client()"), 1)


if __name__ == "__main__":
    unittest.main()
