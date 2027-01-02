"""Offline Sentinel 0.9 preview. Return review signals only."""
from collections import OrderedDict
import hashlib
import re
import secrets


def normalize(value):
    return " ".join(value.casefold().split())


def routine(body):
    """Protect short greetings, directed replies and simple radio checks."""
    words = re.findall(r"\w+", body)
    if body.startswith("@[") or not words:
        return True
    if re.match(r"^(?:goe(?:de|ie)?\s*(?:n?morgen|middag|navond|avond)|goedemorgen)\b", body):
        return True
    return all(w.isdecimal() or w in {
        "test", "testen", "testje", "testbericht", "testing", "radio",
        "check", "radiocheck", "ping", "pong", "hello", "hoi", "hallo",
        "good", "morning", "mc", "radar", "even", "een", "korte", "kort",
    } for w in words)


class ReviewWindow:
    """Track recent distinct (message, sender stem) pairs in arrival order."""

    def __init__(self, capacity=256, seconds=604800, minimum=2):
        if min(capacity, seconds, minimum) < 1:
            raise ValueError("positive limits required")
        self.capacity = capacity
        self.seconds = seconds
        self.minimum = minimum
        self._salt = secrets.token_bytes(16)
        self._seen = OrderedDict()
        self._by_body = {}
        self._last = None

    def _evict(self):
        (body, sender), _ = self._seen.popitem(last=False)
        del self._by_body[body][sender]
        if not self._by_body[body]:
            del self._by_body[body]

    def _tag(self, text):
        return hashlib.blake2b(text.encode(), key=self._salt, digest_size=8).digest()

    def observe(self, timestamp, channel, sender, text):
        """Use trusted channel labels and monotonic receipt seconds."""
        if normalize(channel) != "public":
            return False
        if self._last is not None and timestamp < self._last:
            self._seen.clear()
            self._by_body.clear()
        self._last = timestamp
        while self._seen and timestamp - next(iter(self._seen.values())) > self.seconds:
            self._evict()
        body = normalize(text)
        stem = re.sub(r"[0-9]+$", "", normalize(sender)).rstrip(" _-")
        if not stem or len(body) < 12 or routine(body):
            return False
        key = self._tag(body), self._tag(stem)
        authors = self._by_body.setdefault(key[0], {})
        others = sum(s != key[1] and t < timestamp for s, t in authors.items())
        authors[key[1]] = timestamp
        self._seen[key] = timestamp
        self._seen.move_to_end(key)
        if len(self._seen) > self.capacity:
            self._evict()
        return others >= self.minimum
