"use strict";

// An eye beside every password and key: shows what is in the field. Sending a form, closing a dialog or
// going to another part of the page hides it again.
function setupSecrets(icon) {
  const hide = [];
  for (const input of document.querySelectorAll("input[type=password]")) {
    const field = input.closest("label") || input, box = document.createElement("span");
    const eye = document.createElement("button");
    const show = on => {
      input.type = on ? "text" : "password";
      eye.title = on ? T`Hide` : T`Show`;
      eye.setAttribute("aria-label", eye.title);
      eye.classList.toggle("on", on);
    };
    box.className = "secret";
    eye.type = "button";
    eye.className = "eye";
    eye.append(icon("eye"));
    eye.onclick = () => show(input.type === "password");
    // Outside the label, so the name of the field stays its own.
    field.replaceWith(box);
    box.append(field, eye);
    show(false);
    hide.push(() => show(false));
  }
  const all = () => hide.forEach(one => one());
  document.addEventListener("submit", all, true);
  document.addEventListener("close", all, true);
  document.addEventListener("click", event => event.target.closest?.("[data-view]") && all());
}
