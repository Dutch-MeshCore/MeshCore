"""Sentinel 1.0 offline review helper. No forwarding or device operations."""
import re
from collections import defaultdict
from itertools import groupby

from .lab09.review_window import normalize, routine


def components(sender):
    local = re.sub(r"^nl-[a-z]{2,3}-", "", sender, flags=re.I)
    stem = re.sub(r"[0-9]+$", "", local)
    words = re.sub(r"([a-z])([A-Z])", r"\1 \2", stem).lower()
    return tuple(filter(None, re.split("[-_ ]", words))), len(local) - len(stem)


def review(records):
    """Yield IDs for review from sorted (seconds, id, channel, sender, text)."""
    history = defaultdict(dict)
    learned = {}
    last = None
    for now, batch in groupby(records, key=lambda row: row[0]):
        if last is not None and now < last:
            raise ValueError("input must be sorted by receipt time")
        last = now
        pending = []
        for _, uid, channel, sender, text in batch:
            if normalize(channel) != "public":
                continue
            sender = sender.rstrip()
            parts, digits = components(sender)
            stem = re.sub(r"[0-9]+$", "", sender.casefold())
            body = normalize(text)
            if not stem or not parts or not 12 <= len(body) <= 90 or body.startswith("@["):
                continue
            others = [tokens for key, (stamp, tokens) in history[body].items()
                      if key != stem and now - stamp <= 604800]
            known = all(k in learned and now - learned[k] < 86400 for k in parts)
            if others and known and digits in (0, 2) and not routine(body):
                yield uid
            pending.append((body, stem, parts, others))

        # A timestamp batch cannot train itself.
        for body, stem, parts, others in pending:
            history[body][stem] = (now, parts)
            if len(others) >= 2:
                for tokens in [parts] + others:
                    for part in tokens:
                        learned[part] = now
