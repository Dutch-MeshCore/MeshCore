// The manifest inside the page: node scripts/companion_install_test.js
const assert = require("node:assert/strict"), fs = require("node:fs"), path = require("node:path");
const ui = path.join(__dirname, "../webui/companion");
const {appManifest} = require(path.join(ui, "install.js"));

const manifest = appManifest("http://192.168.4.1", "data:image/svg+xml,x", "data:image/png;base64,y");
// A data: address is no base for a relative one, so every address is complete.
for (const key of ["id", "start_url", "scope"]) assert.equal(manifest[key], "http://192.168.4.1/");
assert.equal(manifest.display, "standalone");
assert(manifest.icons.every(icon => icon.src.startsWith("data:")));
assert.deepEqual(manifest.icons.map(icon => icon.purpose), [undefined, "any", "maskable"]);

// The picture for the home screen is a PNG of the size that the manifest gives.
const html = fs.readFileSync(path.join(ui, "index.html"), "utf8");
const png = Buffer.from(html.match(/rel="apple-touch-icon" href="data:image\/png;base64,([^"]+)"/)[1], "base64");
assert.equal(png.subarray(1, 4).toString(), "PNG");
assert.equal(`${png.readUInt32BE(16)}x${png.readUInt32BE(20)}`, manifest.icons[1].sizes);
console.log("Install tests passed.");
