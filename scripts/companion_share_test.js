"use strict";

// Links to share contacts and channels, and their QR codes.
const assert = require("node:assert/strict");
globalThis.T = require("../webui/companion/text.js");
globalThis.Companion = require("../webui/companion/protocol.js");
const {qrCode} = require("../webui/companion/qr.js");
const {channelLink, contactLink, readLink} = require("../webui/companion/share.js");

// The examples of docs/qr_codes.md.
const publicKey = "8b3387e9c5cdea6ac9e5edbaa115cd72";
const key = "9cd8fcf22a47333b591d96a2b848b73f457b1bb1a3ea2453a885f9e5787765b1";
assert.equal(channelLink({name:"Public", secret:publicKey}), "meshcore://channel/add?name=Public&secret=" + publicKey);
assert.equal(contactLink({name:"Example Contact", key, type:1}),
  "meshcore://contact/add?name=Example+Contact&public_key=" + key + "&type=1");
const accents = "\u00e9".repeat(15);
const longest = channelLink({name:accents + "!", secret:"a1".repeat(16)}, "#" + accents);
assert.equal(longest.length, 265);

// Made with another library, each row as hex with a 1 in front. Versions 1, 5, 8 and 12.
const codes = [
  ["MeshCore",
    "3fca7f 304541 37535d 375d5d 375f5d 305541 3fd57f 201300 37cd7c 3905bd 3b5e8e 25883e 2f422b 201bd4 3fcd4a 3053dc " +
    "375511 375130 375e84 304c1c 3fdaa6"],
  [channelLink({name:"Public", secret:publicKey}),
    "3fcae0f97f 3045ed8f41 3757d0d25d 37566c5e5d 375c3fa15d 3059699a41 3fd555557f 2015cce500 37ca52387c 268ea5658a " +
    "376c7ac637 392ae7d50b 29ff3a5e77 330903a90a 25c2a483e5 3e0ef1e6e0 39db663fdd 320330e828 36760cd7a7 24b192f29b " +
    "3fcd580a56 258c1ff12c 225478d65b 3a317ec681 2ac0f158fc 3837662d0c 33e531dfab 3418e3c7a8 31d3a8dff4 201c97e31a " +
    "3fc7a51555 305ac1c513 3753e55ffe 3759b2a1f1 37550c8227 30415187f1 3fdb995c7f"],
  [contactLink({name:"Example Contact", key, type:1}),
    "3fccef306b97f 3044c56ac1f41 37531fbfda35d 37521e586125d 375788fd7085d 3055d2468d441 3fd555555557f 201f3045ded00 " +
    "37c6bffe2317c 2430b038cbad2 3278dcd2174af 278b1189d80b0 2d611072e3d8e 332d7b70c1ac0 29db31fc2f59f 2e204f6285cdb " +
    "33f34b993eb06 209b00a3940c2 3078479d7afa1 25baca0db8ed2 2d79e9f687f67 2d0196bce2a72 27f29a7c077f9 3318f0c774513 " +
    "2357fcd483b5c 231342c7ca918 33fff37e247f3 2abf9d535a98a 2a4d2298ef6d6 35a350e860240 26f3ea498efe3 391ba0ac6b080 " +
    "28d467aac1a7e 3dafc0dc6b00a 35743a92c12d5 3a116a4d92102 31665fe629f7f 299b0492ebb6a 28fe9e600f7f1 2e244d9ddc081 " +
    "3c41c17e23fff 201524c772918 3fcb06568eb5f 30591ec758912 3750bcfc2f3fd 37513f407a11a 375b213ab6c6f 3043271285cc9 " +
    "3fdaeb893e717"],
  [longest,
    "3fd55460e4f941a7f 305305b6b17a10141 374f5eb3892e5655d 3756f1e2c1261ee5d 374382cefc7b8715d 304046ebc5541dc41 " +
    "3fd5555555555557f 20109a9ec739b3a00 36e6dca97c1cc1d4b 2ea5b98ce316314aa 32d46a161707307ee 26855383bfc3dc243 " +
    "29ef2e71438838870 2922d878a97b86b85 2c523d7ba7fe4dc23 3284e19ad03705690 35758184d8ef6c588 341b7f271eb9eb06d " +
    "397cf20049d056a78 243564be233137b1e 30c8ddf14c14c1bcf 3f362b14fa8ea06b2 2fc4beb62e07e87ea 31039df795a2da24b " +
    "29e74a2245ee1ec3c 210f449a396b96b04 33d49a3ba0dc4dca7 3218ee4cd03503690 3ce0aa7498a38818a 2704c3c6ce90c80e9 " +
    "2bfc50c3fd4a87bfe 2112502bc46b2fd16 3751b618d41ac1955 3b12c94ec706b9512 2dfc2c9afec1b4dfe 2210827c375fb532b " +
    "2152005fd1c8dc19c 3e237334d8e28e0c5 36c0af7b8cf60f661 3bb6188f1aa5aa771 2beb5e3502e5ae418 2137ee1d6e31630a8 " +
    "2e689360e900500ba 339425ffe8da1f8c7 3669c918ae3ec1f45 321e14083086b8575 35477a56016de4d0c 36b6f6dd5bab7102b " +
    "296b3a9b79ae589c6 3692684cd8c3b6b29 3ce508be94fc076e1 358a355e06e5a26c8 2f633ca5e2adae071 2a17c5396f38f38c8 " +
    "26d8bf75f941d41be 322379c8ddcc1cf76 2d56c4c87c3a83bfc 201b70c24686a8713 3fdccbff566ce6d58 3055731145075271b " +
    "374680a07f8e7adf7 375abe9c43e81e874 375f5efb0f958b6e5 3040b122f1e862eb2 3fdca4f3953e6e062"]
];
for (const [text, rows] of codes) {
  assert.equal(qrCode(text).map(row => BigInt("0b1" + row.join("")).toString(16)).join(" "), rows, text);
}
assert.equal(qrCode("x".repeat(287)).length, 65);
assert.throws(() => qrCode("x".repeat(288)));

// What goes into a link comes out again.
const back = (link, value) => assert.deepEqual(readLink(link), value);
back(channelLink({name:"#ridge & co + 1%", secret:publicKey}), {kind:"channel", name:"#ridge & co + 1%", secret:publicKey});
back(longest, {kind:"channel", name:accents + "!", secret:"a1".repeat(16), region:accents});
back(channelLink({name:"Crew", secret:publicKey}, ""), {kind:"channel", name:"Crew", secret:publicKey});
for (const type of [1, 2, 3, 4]) back(contactLink({name:"Caf\u00e9", key, type}), {kind:"contact", name:"Caf\u00e9", key, type});
// As other apps write it: %20, capitals, spaces around it and values that this page does not know.
back("  MeshCore://channel/add?secret=" + publicKey.toUpperCase() + "&name=The%20crew&region_scope=%23nl-ut&new=1\n",
  {kind:"channel", name:"The crew", secret:publicKey, region:"nl-ut"});

// The older form: a whole advert.
const advert = (flags, rest, header = "11 00") => "meshcore://" + (header + key + "01020304" + "ab".repeat(64) + flags + rest).replace(/ /g, "");
const hex = text => Buffer.from(text).toString("hex");
back(advert("81", hex("River")), {kind:"contact", name:"River", key, type:1});
back(advert("92", "00000000" + "00000000" + hex("Summit")), {kind:"contact", name:"Summit", key, type:2});
back(advert("f3", "00".repeat(12) + hex("Camp") + "00", "10 01020304 42 a1b2c3d4"), {kind:"contact", name:"Camp", key, type:3});

const refused = (link, message) => assert.throws(() => readLink(link), {message}, link);
const noLink = "This is no link to a contact or channel.";
for (const wrong of ["", "hello", "https://example.org/channel/add?name=x&secret=" + publicKey, "meshcore://region/add?name=x",
  "meshcore://channel?name=x", "meshcore://abc", "meshcore://1100", advert("81", hex("River"), "15 00")]) refused(wrong, noLink);
const channel = (name, secret, more = "") => "meshcore://channel/add?name=" + name + "&secret=" + secret + more;
const contact = (name, key, type) => "meshcore://contact/add?name=" + name + "&public_key=" + key + "&type=" + type;
for (const secret of ["", "00".repeat(16), "ab", publicKey + "00", "zz" + publicKey.slice(2)]) refused(channel("x", secret), "The channel key in this link is not right.");
for (const wrong of ["", "00".repeat(32), key.slice(2), "zz" + key.slice(2)]) refused(contact("x", wrong, 1), "The public key in this link is not right.");
for (const type of ["", 0, 5, "x", 1.5]) refused(contact("x", key, type), "This link has an unknown type of contact.");
for (const name of ["", "+", "a%00b", "a%0Ab", "%ff"]) {
  refused(channel(name, publicKey), "This link has no usable name.");
  refused(contact(name, key, 1), "This link has no usable name.");
}
refused(channel("%C3%A9".repeat(16), publicKey), "The name in this link is longer than 31 bytes.");
refused(channel("x", publicKey, "&region_scope=$club"), "Regions that start with $ do not work yet. No repeater can store their key.");
refused(channel("x", publicKey, "&region_scope=" + "x".repeat(31)), "Text exceeds 31 UTF-8 bytes.");
refused(advert("85", hex("River")), "This link has an unknown type of contact.");
refused(advert("01", ""), "This link has no usable name.");

console.log("Links and QR codes passed.");
