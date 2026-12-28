"use strict";

// Contacts and channels as a link and a QR code, the way docs/qr_codes.md describes them for the MeshCore app.

function shareLink(kind, values) {
  const query = new URLSearchParams(Object.entries(values).filter(([, value]) => value));
  return "meshcore://" + kind + "/add?" + query;
}
// region: the name that this chat has of its own, or nothing. A region has a name here and never a key.
const channelLink = ({name, secret}, region) =>
  shareLink("channel", {name, secret, region_scope:region?.replace(/^#/, "")});
const contactLink = ({name, key, type}) => shareLink("contact", {name, public_key:key, type});

// The older form: the whole advert of a node in hex, the "biz card" of docs/faq.md.
function readAdvert(hex) {
  const data = Uint8Array.from(hex.match(/../g), pair => parseInt(pair, 16));
  const route = data[0] & 3, at = route === 0 || route === 3 ? 5 : 1;
  const start = at + 1 + (data[at] & 63) * (1 + (data[at] >> 6)), flags = data[start + 100];
  if ((data[0] >> 2 & 15) !== 4 || flags === undefined) return;
  const name = start + 101 + (flags & 16 ? 8 : 0) + (flags & 32 ? 2 : 0) + (flags & 64 ? 2 : 0);
  return {key:hex.slice(start * 2, start * 2 + 64), type:flags & 15,
    name:flags & 128 ? new TextDecoder().decode(data.subarray(name)).split("\0")[0] : ""};
}

// What a link holds, checked: {kind, name, secret, region} or {kind, name, key, type}. Throws what is wrong with it.
function readLink(text) {
  const [, kind, query, advert] = text.trim().match(/^meshcore:\/\/(?:([a-z]+)\/add\/?\?(.*)|((?:[0-9a-f]{2})+))$/i) || [];
  const channel = /^channel$/i.test(kind), values = new URLSearchParams(query);
  const card = advert ? readAdvert(advert.toLowerCase()) : /^contact$/i.test(kind) && {name:values.get("name") || "",
    key:(values.get("public_key") || "").trim().toLowerCase(), type:Number(values.get("type"))};
  if (!channel && !card) throw Error(T`This is no link to a contact or channel.`);
  const {name} = channel ? {name:values.get("name") || ""} : card;
  if (!name.trim() || /[\x00-\x1f\x7f\ufffd]/.test(name)) throw Error(T`This link has no usable name.`);
  if (Companion.byteLength(name) > 31) throw Error(T`The name in this link is longer than 31 bytes.`);
  const bad = (key, size) => !RegExp("^[0-9a-f]{" + size + "}$").test(key) || /^0+$/.test(key);
  if (!channel) {
    if (bad(card.key, 64)) throw Error(T`The public key in this link is not right.`);
    if (![1, 2, 3, 4].includes(card.type)) throw Error(T`This link has an unknown type of contact.`);
    return {kind:"contact", ...card};
  }
  const secret = (values.get("secret") || "").trim().toLowerCase(), region = (values.get("region_scope") || "").trim().replace(/^#/, "");
  if (bad(secret, 32)) throw Error(T`The channel key in this link is not right.`);
  // Says what is wrong with the name.
  if (region) Companion.regionKey(region);
  return {kind:"channel", name, secret, ...(region && {region})};
}

// The dialog that shows a link, and the one that adds what is in one.
// check(link): what the radio says about it: {rows, note, label, go}, or throws why it cannot be added.
function setupShare({$, readings, check}) {
  const field = $("shareLink"), done = $("shareCopied"), text = $("linkText"), save = $("linkSave"), error = $("linkError");
  $("copyLink").onclick = async () => {
    done.className = "";
    try {
      // Most browsers have no clipboard for a page over HTTP.
      if (navigator.clipboard) await navigator.clipboard.writeText(field.value);
      else {
        field.select();
        if (!document.execCommand("copy")) throw Error();
      }
      done.textContent = T`Link copied.`;
    } catch {
      field.focus();
      field.select();
      done.textContent = T`Automatic copy is unavailable. Copy the selected text manually.`;
    }
  };
  function share(title, link, note) {
    $("shareTitle").textContent = title;
    $("shareCode").replaceChildren(qrPicture(link, T`QR code of ${title}`));
    $("shareNote").textContent = note;
    field.value = link;
    done.textContent = "";
    $("shareView").showModal();
  }

  let plan;
  text.oninput = () => {
    plan = undefined;
    error.textContent = "";
    try {
      if (text.value.trim()) plan = check(readLink(text.value));
    } catch (problem) {
      error.textContent = problem.message;
    }
    readings($("linkRows"), plan?.rows || []);
    $("linkNote").textContent = plan?.note || "";
    save.textContent = plan?.label || T`Add`;
    save.disabled = !plan;
  };
  $("linkForm").onsubmit = async event => {
    event.preventDefault();
    if (save.disabled) return;
    const chosen = plan;
    text.disabled = save.disabled = true;
    error.textContent = "";
    try {
      const show = await chosen.go();
      $("linkAdd").close();
      show();
    } catch (problem) {
      error.textContent = problem.message;
    } finally {
      text.disabled = false;
      save.disabled = plan !== chosen;
    }
  };
  function paste() {
    text.value = "";
    text.oninput();
    $("linkAdd").showModal();
    text.focus();
  }
  return {share, paste};
}

if (typeof module !== "undefined") module.exports = {channelLink, contactLink, readLink};
