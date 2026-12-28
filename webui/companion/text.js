"use strict";

// The page in Dutch and German. English is what the code says, and the key of each translation, with {} for each value.
// Names, messages and what the radio itself answers stay as they are.
const T = (parts, ...values) => {
  if (typeof parts === "string") return T.words.get(parts) ?? parts;
  const found = T.words.get(parts.join("{}"));
  return (found ? found.split("{}") : parts).reduce((text, part, i) => text + values[i - 1] + part);
};
T.words = new Map();
T.language = "en";
T.languages = {en:"English", nl:"Nederlands", de:"Deutsch"};

// "3 hops": the key is the plural or the singular.
T.count = (count, noun) => T(["", " " + noun + (count === 1 ? "" : "s")], count);

// A title in the middle of a sentence. German keeps the capitals of its nouns.
T.lower = text => T.language === "de" ? text : text.toLowerCase();

T.use = language => {
  T.language = T.languages[language] ? language : "en";
  const column = ["en", "nl", "de"].indexOf(T.language);
  T.words = new Map(column ? WORDS.map(row => [row[0], row[column]]) : []);
  // Dates as the browser has them, unless the page speaks another language than the browser.
  T.locale = navigator.language.toLowerCase().startsWith(T.language) ? [] : T.language;
};

// The fixed texts of the page.
T.page = root => {
  const walk = document.createTreeWalker(root, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT);
  for (let node = walk.currentNode; node; node = walk.nextNode()) {
    if (node.nodeType === Node.TEXT_NODE) {
      const text = node.data.trim();
      const found = text && T.words.get(text.replace(/\s+/g, " "));
      if (found) node.data = node.data.replace(text, () => found);
      continue;
    }
    for (const name of ["placeholder", "title", "aria-label"]) {
      if (node.hasAttribute(name)) node.setAttribute(name, T(node.getAttribute(name)));
    }
  }
};

if (typeof module !== "undefined") module.exports = T;
else {
  let chosen;
  try { chosen = localStorage.getItem("language"); } catch {}
  T.use(chosen || navigator.language.slice(0, 2).toLowerCase());
  document.documentElement.lang = T.language;
  T.page(document.body);
}
