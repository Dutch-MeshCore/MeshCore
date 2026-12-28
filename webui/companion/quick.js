"use strict";

// Short texts of your own, kept in this browser. One tap puts one in the message, which is not sent yet.
class QuickMessages {
  // options keeps them, see ChatOptions.
  constructor(options) {
    this.options = options;
    const kept = options.read("quickMessages");
    this.texts = Array.isArray(kept) ? kept.filter(text => text && typeof text === "string") : [];
  }

  // One on each line. False if this browser does not keep them.
  set(lines) {
    this.texts = [...new Set(lines.split("\n").map(line => line.trim()).filter(Boolean))];
    return this.options.write("quickMessages", this.texts);
  }
}

// The row above the message field. insert(text) puts a text in the field.
function setupQuick({$, options, insert, notice}) {
  const quick = new QuickMessages(options), row = $("quick"), open = $("quickOpen");
  function show(on) {
    row.hidden = !on;
    open.setAttribute("aria-expanded", on);
  }
  function fill() {
    $("quickTexts").replaceChildren(...quick.texts.map(text => {
      const button = document.createElement("button");
      button.textContent = text;
      button.onclick = () => {
        show(false);
        insert(text);
      };
      return button;
    }));
  }
  open.onclick = () => {
    fill();
    show(row.hidden);
  };
  row.onkeydown = event => {
    if (event.key !== "Escape") return;
    show(false);
    open.focus();
  };
  $("quickEdit").onclick = () => {
    $("quickLines").value = quick.texts.join("\n");
    $("quickView").showModal();
  };
  $("quickForm").onsubmit = event => {
    event.preventDefault();
    const kept = quick.set($("quickLines").value);
    $("quickView").close();
    fill();
    notice(kept ? "" : T`Browser storage unavailable.`, !kept);
    open.focus();
  };
  return () => show(false);
}

if (typeof module !== "undefined") module.exports = {QuickMessages};
