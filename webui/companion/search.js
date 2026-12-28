"use strict";

// Messages with this text, the newest first. messages is in the order of arrival. hidden(message) leaves one out.
function findMessages(messages, text, hidden = () => false, limit = 50) {
  const wanted = text.trim().toLowerCase(), found = [];
  // One letter is in nearly every message.
  if (wanted.length < 2) return {found, more:false};
  for (const message of [...messages].reverse()) {
    if (!message.body.toLowerCase().includes(wanted) || hidden(message)) continue;
    if (found.length === limit) return {found, more:true};
    found.push(message);
  }
  return {found, more:false};
}

// The part of a text around what was found: [before, match, after].
function excerpt(body, text) {
  const line = body.replace(/\s+/g, " "), wanted = text.trim().replace(/\s+/g, " ");
  const at = line.toLowerCase().indexOf(wanted.toLowerCase());
  if (at < 0) return [line, "", ""];
  const start = at > 24 ? line.lastIndexOf(" ", at - 12) + 1 || at - 12 : 0;
  return [(start ? "…" : "") + line.slice(start, at), line.slice(at, at + wanted.length), line.slice(at + wanted.length)];
}

if (typeof module !== "undefined") module.exports = {findMessages, excerpt};
