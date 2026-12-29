"""Which boards a DMC firmware release builds. Used by dmc-firmware-release.yml.

.github/firmware-tiers.json has two lists of PlatformIO envs per firmware set:

  core         built for the dev channel and for releases
  on_request   built only when named in the "boards" field of the release button

An env in neither list is built for releases, not for dev. That is where a new board
starts, so an upstream sync never drops one silently. A set without an entry
(room-server, observer-mqtt-poll, companion-web) always builds every env.
"""
import json
import re

# The two per-role MQTT sets are halves of observer-mqtt.
SHARED = {"repeater-mqtt": "observer-mqtt", "room-server-mqtt": "observer-mqtt"}

# What follows the board name in an env.
ROLE = re.compile(r"_(repeater|room_server|companion_radio_(ble|wifi|web)|companion_observer_wifi)"
                  r"(_observer_mqtt)?$", re.I)


class TierError(Exception):
    pass


def validate(tiers):
    for name, lists in tiers.items():
        if set(lists) != {"core", "on_request"}:
            raise TierError(f"{name}: expected the lists core and on_request, got {sorted(lists)}")
        seen = [e.lower() for e in lists["core"] + lists["on_request"]]
        twice = sorted({e for e in seen if seen.count(e) > 1})
        if twice:
            raise TierError(f"{name}: listed more than once: {' '.join(twice)}")
    return tiers


def load(path):
    with open(path, encoding="utf-8") as f:
        return validate(json.load(f))


def select(envs, firmware, channel, tiers, boards="", all_boards=False):
    """The envs to build, in the order given.

    boards      names from the release button, separated by commas or spaces: an env, or
                a board (the env without its role suffix), which covers all its builds
    all_boards  build every env, whatever its tier
    """
    if boards:
        names = [b.lower() for b in re.split(r"[,\s]+", boards) if b]
        if not names:
            raise TierError("the boards field holds no board names")
        short = {e: ROLE.sub("", e).lower() for e in envs}
        unknown = [n for n in names if not any(n in (e.lower(), short[e]) for e in envs)]
        if unknown:
            raise TierError(f"not a board of {firmware}: {' '.join(unknown)}. "
                            f"Boards: {' '.join(sorted(set(short.values())))}")
        return [e for e in envs if e.lower() in names or short[e] in names]
    lists = tiers.get(SHARED.get(firmware, firmware))
    if all_boards or channel == "check" or lists is None:
        return list(envs)
    if channel == "dev":
        core = {e.lower() for e in lists["core"]}
        return [e for e in envs if e.lower() in core]
    on_request = {e.lower() for e in lists["on_request"]}
    return [e for e in envs if e.lower() not in on_request]


def stale(existing, new, envs=None):
    """Release assets to delete after `new` was uploaded.

    A tier build owns the whole rolling release, so everything else goes. A build of named
    boards passes their envs and only replaces the older files of those.
    """
    old = [n for n in existing if n not in set(new)]
    if envs is None:
        return old
    return [n for n in old if any(re.match(re.escape(e) + r"-v\d", n) for e in envs)]
