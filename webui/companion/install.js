"use strict";

// "Add to Home screen": the name, the icon and a window of its own. In the page itself, as the radio serves one file.
// A manifest in a data: address has no address of its own, so everything in it needs a full one. Offline use would
// need a service worker, and browsers only allow that over HTTPS.
function appManifest(origin, vector, picture) {
  return {
    id:origin + "/", start_url:origin + "/", scope:origin + "/", name:"DMC companion", short_name:"DMC",
    display:"standalone", background_color:"#0b0f11", theme_color:"#0b0f11",
    icons:[{src:vector, sizes:"any", type:"image/svg+xml"},
      ...["any", "maskable"].map(purpose => ({src:picture, sizes:"192x192", type:"image/png", purpose}))]
  };
}

if (typeof document !== "undefined") {
  const href = rel => document.querySelector(`link[rel=${rel}]`).href, link = document.createElement("link");
  link.rel = "manifest";
  link.href = "data:application/manifest+json," +
    encodeURIComponent(JSON.stringify(appManifest(location.origin, href("icon"), href("apple-touch-icon"))));
  document.head.append(link);
}
if (typeof module !== "undefined") module.exports = {appManifest};
