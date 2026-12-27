import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "src" / "helpers" / "esp32" / "WebConfigServer.cpp"


def function_body(name):
    source = SOURCE.read_text(encoding="utf-8")
    start = source.index("void WebConfigServer::%s(" % name)
    return source[start:source.index("\n}\n", start)]


def code(name):
    """The body of a function on one line: no signature, no comments, single spaces."""
    text = re.sub(r"//[^\n]*", "", function_body(name))
    return " ".join(text[text.index("{") + 1:].split())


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

    # Without its `return` a refusal is replaced by the list: send() keeps the last answer.
    def test_neighbours_answers_after_the_login(self):
        self.assertTrue(code("handleNeighbours").startswith(
            'if (_mode == MODE_OFF) { req->send(503); return; } '
            'if (_mode == MODE_SETUP) { '
            'req->send(403, "application/json", "{\\"error\\":\\"available after setup\\"}"); return; } '
            'if (!checkAuth(req)) { req->send(401, "application/json", "{\\"error\\":\\"auth\\"}"); return; } '
            'if (!_cb->hasNeighbours()) { '
            'req->send(501, "application/json", "{\\"error\\":\\"not supported\\"}"); return; } '
            'std::shared_ptr<const NeighbourPage::Snapshot> snapshot;'), code("handleNeighbours"))

    # It is still being sent when tick() lets go of the snapshot, or `stop webconfig` has freed the session.
    def test_the_answer_does_not_need_the_session(self):
        body = code("handleNeighbours")
        calls = re.findall(r'beginChunkedResponse\( ?"application/json", \[([^\]]*)\]', body)
        self.assertEqual(calls, ["snapshot, writer"])
        # The captured name must be an owner, copied while _mux is held.
        self.assertIn("std::shared_ptr<const NeighbourPage::Snapshot> snapshot; { WCLock lock(_mux);", body)
        self.assertEqual(re.findall(r"\bsnapshot = [^;]*;", body), ["snapshot = _neighbours;"])
        self.assertLess(body.index("WCLock lock(_mux);"), body.index("snapshot = _neighbours;"))
        self.assertLess(body.index("snapshot = _neighbours;"), body.index("} if (!snapshot) {"))
        self.assertIn("NeighbourPage::Writer writer(snapshot.get());", body)

    # The web task reads the rows without _mux, so they may only change when no answer holds them.
    def test_the_snapshot_changes_only_when_nobody_reads_it(self):
        body = code("refreshNeighbours")
        self.assertTrue(body.startswith(
            "WCLock lock(_mux); switch (NeighbourPage::nextStep(_neighbours != nullptr, "
            "_neighbours.use_count() > 1, _neighbours_wanted_until, _neighbours_built_at, now)) {"), body)
        build = body.split("case NeighbourPage::Refresh::Build:")[1].split("case NeighbourPage::Refresh::")[0]
        self.assertTrue(build.startswith(" std::atomic_thread_fence(std::memory_order_acquire); "), build)
        self.assertEqual(build.count("_cb->fillNeighbours(*_neighbours);"), 1)
        source = SOURCE.read_text(encoding="utf-8")
        self.assertEqual(source.count("fillNeighbours("), 1)

    def test_the_snapshot_is_let_go(self):
        let_go = r"_neighbours\.reset\(\); _neighbours_wanted_until = 0;"
        self.assertRegex(code("refreshNeighbours"), r"case NeighbourPage::Refresh::Free: " + let_go)
        self.assertRegex(code("finalizeTeardown"), let_go)


if __name__ == "__main__":
    unittest.main()
