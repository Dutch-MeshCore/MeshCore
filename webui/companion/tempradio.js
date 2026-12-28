"use strict";

// Other radio settings for a while. The radio itself goes back when the time is over, and after a restart.

// "869.618,62.5,8,8 42" with the minutes left. null when it is off, undefined for firmware that does not have it.
function tempState(text) {
  if (text === "off") return null;
  const match = text?.match(/^([\d.]+),([\d.]+),(\d+),(\d+) (\d+)$/);
  if (!match) return;
  const [freq, bw, sf, cr, minutes] = match.slice(1).map(Number);
  return {freq, bw, sf, cr, minutes};
}

// Fills the panel under Settings and the notice above every view. Another app can start and stop it too, so the page
// keeps asking.
async function setupTempRadio({link, read, bind, $, self, notice, isCurrent}) {
  const {localCli} = Companion.cmd;
  const cli = async line => cliReply((await link.request(localCli(line), 29)).body);
  let timer;

  function show(state) {
    $("tempNotice").hidden = $("tempStop").hidden = !state;
    if (!state) return;
    const radio = state.freq + " MHz · " + state.bw + " kHz · SF" + state.sf + " · 4/" + state.cr;
    const texts = [T`Temporary radio · ${duration(state.minutes * 60)} left`, T`${radio}. Messages on the normal settings are missed.`];
    // Only a change, or a screen reader reads it again every time.
    texts.forEach((text, i) => {
      const place = $("tempNotice").children[i];
      if (place.textContent !== text) place.textContent = text;
    });
  }
  async function check(wait = 15000) {
    clearTimeout(timer);
    const reply = await read(localCli("get tempradio"), 29);
    let text;
    try { text = reply && cliReply(reply.body); } catch {}
    const state = tempState(text);
    if (!isCurrent()) return;
    show(state);
    $("tempRadio").hidden = state === undefined;
    if (state !== undefined) later(wait);
  }
  function later(wait) {
    clearTimeout(timer);
    timer = setTimeout(() => {
      if (!isCurrent()) return;
      if (document.hidden || link.updating) later(15000);
      // A connection that ended says so itself.
      else check().catch(() => {});
    }, wait);
  }
  async function stop() {
    await cli("tempradio off");
    await check();
    return T`Back on the normal settings.`;
  }

  const fields = {tempFreq:"freq", tempBw:"bw", tempSf:"sf", tempCr:"cr"};
  for (const id in fields) $(id).value = self[fields[id]];
  $("tempMinutes").value = 60;
  $("tempPreset").replaceChildren(...[...$("preset").options].filter(option => option.value !== "current").map(option => option.cloneNode(true)));
  $("tempPreset").onchange = () => {
    const values = radioPreset($("tempPreset").value);
    for (const id in fields) if (values) $(id).value = values[fields[id]];
  };
  bind("tempRadio", async () => {
    const [freq, bw, sf, cr, minutes] = [...Object.keys(fields), "tempMinutes"].map(id => Number($(id).value));
    await cli("tempradio " + [freq, bw, sf, cr, minutes].join());
    if (!isCurrent()) return;
    show({freq, bw, sf, cr, minutes});
    // The radio changes 2 seconds after its answer.
    later(3000);
    return T`Temporary radio started.`;
  });
  bind("tempStop", stop);
  $("tempBack").onclick = async () => {
    $("tempBack").disabled = true;
    try {
      notice(await stop());
    } catch (error) {
      if (isCurrent()) notice(error.message, true);
    } finally {
      $("tempBack").disabled = false;
    }
  };
  // Saving the normal settings ends it.
  link.checkTempRadio = check;
  await check();
}

if (typeof module !== "undefined") module.exports = {tempState};
