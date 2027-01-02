# Sentinel 0.9 offline preview

This standalone Python module evaluates a bounded review window. It does not
change any firmware, radio settings, configuration defaults or forwarding decisions.

Pass received messages to `ReviewWindow.observe` in chronological order. Supply
integer receipt seconds, a trusted channel label, the displayed sender and the
message text. A true result requests human review. Keep one instance per stream.
Only the Public label is eligible. A hashtag channel is a separate channel.

The default window retains up to 256 distinct pairs for at most seven days.
The model compares normalized messages against earlier observations with other
sender stems. A repeated pair refreshes its retention time. Equal timestamps do
not establish order. A backward clock jump clears the window. Short greetings,
directed replies and simple radio checks bypass this signal.

The cache stores keyed 64-bit tags with a random per-instance key. Collisions
are possible. A sender stem does not authenticate a device. The Python memory
footprint is not an embedded RAM estimate.

Run the synthetic tests from the repository root with Python 3.10 or later.

```sh
python -B -m unittest discover -s sentinel/lab09
```
