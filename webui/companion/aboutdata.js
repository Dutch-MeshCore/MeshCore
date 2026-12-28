"use strict";

// Tells what stays on the radio and what this browser keeps: at every visit until somebody chooses not to see it again.
function setupAboutData($) {
  const NAME = "aboutData", dialog = $("aboutData"), hide = $("aboutDataHide");
  const read = store => { try { return store().getItem(NAME) === "read"; } catch { return false; } };
  const write = (store, on) => { try { on ? store().setItem(NAME, "read") : store().removeItem(NAME); } catch {} };
  const lasting = () => localStorage, visit = () => sessionStorage;
  const open = () => {
    hide.checked = read(lasting);
    dialog.showModal();
  };
  dialog.addEventListener("close", () => {
    write(lasting, hide.checked);
    write(visit, true);
  });
  $("aboutDataShow").onclick = open;
  if (!read(lasting) && !read(visit)) open();
}
