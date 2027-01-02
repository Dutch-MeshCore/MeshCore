# DMC devsync — `dmc-dev` @ v1.17.1.01

> **Historical.** These notes are from September 2026 and describe v1.17.1.01. Versions, defaults
> (such as the `dc.gate` threshold) and board lists have changed since. For the current state see
> the [DMC docs](../dmc-docs/index.en.md).

Handoff notes for whoever (agent or human) continues from the 2026-09-11 consolidation of
`dmc-dev`. Durable, fork-specific context that isn't obvious from the diff. See also
[`AGENTS.md`](../AGENTS.md) (contributor rules) and `docs/packet_filter_reference.md`.

## State after this work

`dmc-dev` was synced to `upstream/dev` (meshcore-dev) and every scattered DMC feature was folded onto
one branch, stamped **`FIRMWARE_VERSION v1.17.1.01`** (branding still applied at build time by
`build.sh` → `v1.17.1.01-dutchmeshcore.nl-<hash>`; upstream itself is still `v1.17.1`, so this is the
DMC patch revision on top). Delta vs the previous `dmc-dev`: **122 files, ~+5350/−650**, one merge
commit (`upstream/dev`) plus the feature commits below.

Consolidated onto `dmc-dev`:

| Feature | Origin | Notes |
| --- | --- | --- |
| Repeater packet filter | already on `dmc-dev` | `examples/simple_repeater/Filter.{cpp,h}` |
| Filter drop **stats** + probabilistic **soft cutoff** | ex-`dmc-dev-1172`; **closes PR #2** | `FilterStats.h`, `Limiter.h`, `test_filterstats`, `test_soft_limiter` |
| **Region gating** (`dc.gate.*`, #2960) | ex-`claude/pr-2960-*` | `RegionMap.*`, `Dispatcher.*`, `test_region_gating` (own env) |
| **Duty-cycle-from-frequency** default (`set dutycycle auto`) | **PR #5**, `Fixes #4` | `src/helpers/DutyCycleLimits.{cpp,h}`, `test_duty_cycle_limits` |
| `simple_secure_chat` prefs → ConfigSerializer | **issue #6** | `/node_prefs` (binary) → `/node_prefs.json` (text), migrated |
| `AGENTS.md` | **PR #3** | reconciled to this state |

**`dmc-dev-1172` and `claude/pr-2960-dmc-dev-1172-d8e58d` are now subsumed** by `dmc-dev` and can be
retired once the consolidation is confirmed good.

## Verification at consolidation

- Native: `pio test -e native` **112/112**, `pio test -e native_region_gating` **20/20**.
- Builds: `heltec_v4_repeater`, `Heltec_E290_repeater` (nRF52), `Heltec_Wireless_Tracker_repeater`,
  `heltec_v4_room_server`, `Heltec_v3_terminal_chat` all **SUCCESS**.
- **Known pre-existing failure:** `pio test -e native_kiss_modem` crashes at process init
  (`0xC0000409`, no gtest output) on **Windows/MinGW** — reproduced identically on the pristine base
  `dmc-dev` (`bb96c850`), so it is *not* from this work. That env compiles only `KissModem.cpp`. It
  passes on Linux CI (`run-unit-tests.yml`). Fixing it is a separate Windows-toolchain task.

## Gotchas for the next agent

- **Region-gating & duty-cycle CLI handlers live in `src/helpers/CommonRadioPrefs.cpp`, not
  `CommonCLI.cpp`.** Upstream (`41588d80`) moved the radio-pref handlers (`af`, `dutycycle`,
  `int.thresh`, `cad`, …) into `CommonRadioPrefs`, which uses an **accessor abstraction**
  (`getAirtimeFactor()`/`setDutyCycleAuto()`/…), not direct `_prefs->`. Any new radio/duty pref needs
  a `virtual` accessor pair on `CommonRadioPrefs` **and an impl in every subclass** — the repeater/room
  `RadioPrefs` in `src/helpers/CommonCLI.h` *and* the companion's in
  `examples/companion_radio/NodePrefs.h`. Missing the companion impl makes its `RadioPrefs` abstract
  and breaks `test_companion_node_prefs`.
- **Prefs persistence goes through `ConfigSerializer def()`**, never byte-offset append and never the
  legacy `loadPrefsInt` path (that is `/com_prefs`→`/prefs.json` migration only). `dc_gate*` is
  `def()`'d in the `RepeatPrefs` group; `dc_auto` in the `RadioPrefs` group.
- **Never `memset` a `ConfigSerializer`** (it's polymorphic — vtable + nested serializers). This now
  includes `simple_secure_chat`'s `NodePrefs`; defaults live in in-class initializers.
- **Every native gtest suite must define its own `main()`** (`::testing::InitGoogleTest` +
  `RUN_ALL_TESTS`). PlatformIO does not auto-inject one on this Windows/MinGW setup — a suite without
  it fails to link with `undefined reference to WinMain` (this bit PR #5's `test_duty_cycle_limits`).
- **Version-tag parsing takes the text after the last `-`** (`setup-build-environment/action.yml`), so
  `v1.17.1.01` is safe precisely because it has no hyphens. Keep it that way.
- **Windows native tests show `ERRORED` on any nonzero exit**; run the built `program.exe` under pio's
  environment (not bare Git Bash — that gives a spurious exit 127 from missing MinGW DLLs on PATH).

## Follow-up sync 2026-09-25 (`upstream/dev` @ `aa1c46e1`)

Plain merge of 52 upstream commits; version stays `v1.17.1.01` (upstream is still `v1.17.1`).
Only textual conflict: `simple_sensor/SensorMesh.cpp` includes (keep `DutyCycleLimits.h` + upstream's
two). Semantic checks that were clean, for the next sync to re-check:

- `CommonRadioPrefs::get/setAgcResetInt` widened `uint8_t`→`uint16_t` (pure virtual). Only subclasses
  are repeater/room `RadioPrefs` (`CommonCLI.h`) and companion's (`NodePrefs.h`); upstream fixed both.
  A DMC-only subclass with the old signature would silently become abstract.
- `simple_sensor` now owns a `RegionMap` (region load/save, `temp_map` copy-assign). Safe with the
  gating overlay because every `RegionEntry` path zeroes `rt_flags`; only the repeater calls
  `applyDutyGate`.
- New `Board::loop()` hook is called once per main loop; no DMC board overrides it.
- `RAK_4631_companion_radio_ble` flash −13.7 KB is upstream's companion UI refactor: pure upstream
  shows the same delta (475,940 → 462,244); DMC overhead unchanged at ~1 KB.

Verified: native 112/112, `native_region_gating` 20/20 (identical to pre-merge baseline); builds green
for heltec_v4 repeater/room/companion ble+wifi/sensor/kiss_modem, Heltec_v3_terminal_chat,
RAK_4631 repeater/companion_ble/sensor, Heltec_E290_repeater, and the new ThinkNode_M4_repeater,
WioTrackerL1-1W repeater/companion_ble, muzi_base_duo repeater/companion_ble.

## Follow-up sync 2026-11-01 (`upstream/dev` @ `5533c24f`)

Plain merge of 66 upstream commits; version stays `v1.18.0.01` (upstream is still `v1.18.0`). RadioLib
moves from a July commit pin to the `7.8.1` release. Conflicts:

- `RegionMap::findMatch()` code 0: keep ours. Upstream's `bd882a2a` is the same fix as DMC's
  `e3d029b2` but tests `wildcard.flags`; ours tests `effectiveFlags()`, so the runtime duty gate holds.
- `RoutingPolicy.h`: keep ours, `isUnscopedFlood()` covers upstream's added line.
- `test_routing_policy.cpp` `makeFlood()`: keep ours, its `code0` parameter is a superset.
- `CommonRadioPrefs.cpp`: keep both. Upstream's `looksLikeANumber()` guard goes on the manual branch of
  `set dutycycle`; the `auto` branch and our reply text stay. `set af` took the guard automatically.

Semantic checks that were clean, for the next sync to re-check:

- `CommonRadioPrefs::get/setTxPower` went `uint8_t`→`int8_t` (pure virtual); no DMC-only subclass keeps
  the old signature.
- Companion `tz_offset` is now a `float`; it is only read and written through `NodePrefs` and the JSON
  prefs, with no byte-offset legacy read.

Verified: native 262/262, `native_region_gating` 31/31, `test_kiss_modem` 8/8 (run directly with the
toolchain on `PATH`; `pio test` fails to start it here with `0xC0000139`). Builds green for
Heltec_v3 repeater/companion_ble, heltec_v4 repeater, T_Beam_S3_Supreme companion_wifi/kiss_modem,
Waveshare_S3_LR1121 repeater, Station_G2 repeater, RAK_4631 repeater/companion_ble, SenseCap_Solar
repeater/room, ThinkNode_M8 repeater/room (fixed by upstream `f99ea79b`), ThinkNode_M1 and T-Echo
companion_ble, RAK_11310 repeater, wio-e5 repeater, wio-e5-mini sensor, meshnology_w12 repeater (LR2021).
Not hardware-tested. Tightest flash: Station_G2 repeater 93.5%, wio-e5 repeater 92.3%.

## Propagation TODO (not done here — scope was `dmc-dev`)

The whole point of consolidating onto `dmc-dev` was to make these clean. Each deserves its own branch
and plan:

- **`dmc-dev-packetlog`**: recreate as `dmc-dev` + the 2 packet-logging `platformio.ini` toggle
  commits. Invariant: `MESH_PACKET_LOGGING` must **never** be enabled on companion USB/BLE/WiFi envs
  (it writes to `Serial`, which the companion protocol also uses) — repeaters/room-servers only.
- **`dmc-observer-dev` (MQTT)**: merge the **new `dmc-dev`** into it (never `upstream` directly —
  `dmc-dev` already resolved the DMC-vs-upstream conflicts). ⚠️ The observer branch **already carries
  region gating**, so expect overlap in the region-gating files and its `filter` MQTT `region_gate`
  block; keep the observer's MQTT superset. Also **re-drop** the non-MQTT build workflows that a
  `dmc-dev`→observer merge re-introduces (observer is MQTT-only: keep `firmware-builder.yml`, drop the
  generic `build-{companion,repeater,room-server}` + `build-dmc-repeater` workflows).

## Toolbox coupling (Dutch-Meshcore-Toolbox)

Firmware CLI/pref changes need matching updates in the sibling `Dutch-Meshcore-Toolbox` repo
(`src/` only — its `docs/` is Vite build output, never commit it). **Deferred to a separate session
(user decision, 2026-09-11).** Concrete TODO, from investigating the toolbox against v1.17.1.01:

- **Region gating already works on non-observer firmware — no code change needed for that.** The UI
  is feature-detected: `useSerialDevice.ts` (~line 189) probes `get dc.gate` and sets `dcGateSupported`,
  and `ConfigForm.tsx` (~line 544/549) gates the panel on `device.dcGateSupported`. A v1.17.1.01
  repeater answers `get dc.gate`, so the panel shows automatically. Only **stale comments** claim
  "observer-only" (`ConfigForm.tsx:543`, `useSerialDevice.ts:179-181`) — cosmetic.
- **BUG to fix (user-facing, nl/en/de):** `src/components/config/panelHelpContent.ts` `regionGating`
  intros/fields describe `dc.gate` as **neighbour-count** based ("aantal buren" / "number of
  neighbours"). The firmware is **TX-duty-cycle** based: `dc.gate.thresh` = TX duty-cycle % above
  which outer regions get gated (true TX duty over 60 s, default 35), `dc.gate.hyst` = recovery margin % (default 10); it
  sheds airtime, not neighbours. The CLI `descriptions.{nl,de}.ts` already describe it correctly as
  duty %, so the help panel contradicts them. Rewrite the three-language help to the duty-cycle model.
- Register `v1.17.1.01` in `src/lib/cli/firmwareRegistry.ts`; add an en/nl changelog entry
  (`ChangelogPage.tsx` + its i18n source). The `set dutycycle auto` mode + frequency-derived default
  may warrant help-text and an optional `getMaxDutyCyclePercent(freq)` mirror in
  `src/utils/configUtils.ts` (table lives in firmware `src/helpers/DutyCycleLimits.cpp`).
- Verify `dc.gate.*` round-trips in backup/restore (`useSerialDevice.ts:~476` keeps dc.gate "from the
  connected device"); then `npm test` + `npm run build` (do **not** commit the regenerated `docs/`).

## Open items on GitHub

Nothing was pushed. After `dmc-dev` is fast-forwarded (user-gated) and pushed, close:
`Dutch-MeshCore/MeshCore#2` (filter stats — subsumed), `#3` (AGENTS.md), `#5` (duty-cycle-from-freq),
and issues `#4` (fixed by #5) and `#6` (secure_chat prefs migrated — resolved via **full
ConfigSerializer migration**, the chosen option).
