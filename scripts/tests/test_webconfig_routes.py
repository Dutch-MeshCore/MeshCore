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
        self.assertGreaterEqual(len(paths), 15)
        for path in paths:
            self.assertTrue(path == "/" or path.startswith("/api/"), path)

    def test_every_route_uses_dispatch(self):
        body = function_body("registerRoutes")
        routes = body.count("_server->on(") + 1  # onNotFound
        self.assertEqual(body.count("dispatchRequest(r,"), routes)

    # A route or handler added elsewhere would answer without the check.
    def test_nothing_answers_outside_register_routes(self):
        source = SOURCE.read_text(encoding="utf-8") + SOURCE.with_suffix(".h").read_text(encoding="utf-8")
        source = re.sub(r"(?m)^\s*//.*", "", source)
        body = function_body("registerRoutes")
        for call in (r"(?:->|\.)\s*on\s*\(", r"\bonNotFound\s*\("):
            self.assertEqual(len(re.findall(call, source)), len(re.findall(call, body)), call)
        self.assertEqual(body.count("_server->onNotFound("), 1)
        self.assertEqual(re.findall(r"\b(?:addHandler|serveStatic|\w*[rR]ewrite|onRequestBody|onFileUpload"
                                    r"|AsyncWebSocket|AsyncEventSource|Async\w*Handler)\b", source), [])
        self.assertEqual(re.findall(r"new\s+AsyncWebServer\b.*", source), ["new AsyncWebServer(80);"])

    def test_dispatch_checks_the_request_before_the_handler(self):
        body = function_body("dispatchRequest")
        call = ("  switch (WebConfigRequest::check(req->getHeaders(), req->method() == HTTP_GET, "
                "req->url().c_str())) {\n"
                "    case WebConfigRequest::Outcome::Allow:\n      break;\n")
        self.assertEqual(body.count(call), 1)
        before, after = body.split(call)
        self.assertRegex(before, r"\{\n  wcLogReq\(req\);\n(?:  //.*\n)*\Z")
        self.assertIn("_handler_refs++", after)
        self.assertIn("(target->*handler)(req);", after)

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

    def test_neighbours_answers_after_the_login(self):
        body = function_body("handleNeighbours")
        first_use = body.index("_neighbours")
        for refusal in ("if (_mode == MODE_OFF) { req->send(503); return; }",
                        "req->send(403,", "if (!checkAuth(req)) { req->send(401,"):
            self.assertEqual(body.count(refusal), 1, refusal)
            self.assertLess(body.index(refusal), first_use, refusal)

    # It is still being sent when `stop webconfig` has freed the session.
    def test_the_answer_does_not_need_the_session(self):
        body = function_body("handleNeighbours")
        calls = re.findall(r'beginChunkedResponse\(\s*"application/json",\s*\[([^\]]*)\]', body)
        self.assertEqual(len(calls), 1)
        self.assertEqual([capture.strip() for capture in calls[0].split(",")], ["snapshot", "writer"])


if __name__ == "__main__":
    unittest.main()
