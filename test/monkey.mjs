// Presses the page at random against the simulator: node test/monkey.mjs <port> <seed> <seconds> (PLAYWRIGHT and CHROME as in page.mjs)
import { createRequire } from "node:module"; const { chromium } = createRequire(process.env.PLAYWRIGHT)("playwright-core");
const [port, seed, secs] = process.argv.slice(2).map(Number), base = "http://localhost:" + port;
let x = seed * 7919 + 1; const rnd = (n) => (x = (x * 1103515245 + 12345) & 0x7fffffff, (x >> 8) % n), wait = (ms) => new Promise((r) => setTimeout(r, ms));
const b = await chromium.launch({ executablePath: process.env.CHROME, args: ["--no-sandbox"] }), p = await b.newPage({ viewport: { width: 360, height: 700 } });
const log = [], bad = new Set(); const fail = (t) => { if (!bad.has(t)) bad.add(t), console.log("FAIL", t, "|", log.slice(-9).join(" > ")); };
p.on("pageerror", (e) => fail("page error " + e)); p.on("console", (m) => m.type() === "error" && !/Failed to load/.test(m.text()) && fail("console " + m.text()));
const st = async () => (await fetch(base + "/api/state")).json(), sim = (w) => fetch(base + "/sim/" + w);
await fetch(base + "/api/wifi?name=Living+Room&password=right-password", { method: "POST", headers: { "X-SB": "1" } }); await wait(3000);
await p.goto("about:blank"); await p.goto(base + "/#home"); await wait(500);
const wins = () => p.getByRole("dialog").count(), inside = () => p.url().startsWith(base);
let n = 0, backs = 0, gone = false; const end = Date.now() + secs * 1000;
while (Date.now() < end) {
  const k = rnd(20); n++;
  try {
    if (k < 11) {
      const scope = (await wins()) ? "#over" : "body", all = await p.$$(scope + " button:not([disabled])"), el = all[rnd(all.length || 1)];
      if (el) { const t = (await el.getAttribute("aria-label")) || (await el.innerText()); if (/^Restart/.test(t)) continue; log.push("press " + t.replace(/\n/g, "/")); await el.click({ timeout: 700 }); }
    } else if (k < 14) { log.push("Back"); backs++; await p.goBack({ timeout: 900 }).catch(() => {}); if (!inside()) { log.push("(left the page)"); await p.goto(base + "/#home"); } }
    else if (k === 14) { const f = await p.$("#over input"); if (f) { const t = ["Night", "ليلة", "Flat", "a<b>\"&", "x".repeat(30), "  ", "Movies"][rnd(7)]; log.push("type " + t); await f.fill(t); } }
    else if (k === 15) { const s = await p.$$("[data-drag]"), e = s[rnd(s.length || 1)]; if (e) { const q = await e.boundingBox(); if (q) { log.push("drag"); await p.mouse.move(q.x + q.width / 2, q.y + q.height / 2); await p.mouse.down(); await p.mouse.move(q.x + rnd(360) - 60, q.y + rnd(300) - 60, { steps: 4 }); await p.mouse.up(); } } }
    else if (k === 16) { if (await wins()) { log.push("beside"); await p.mouse.click(180, 4); } }
    else if (k === 17) { const w = ["knob", "button"][rnd(2)]; log.push(w); await sim(w); }
    else if (k === 18 && !rnd(3)) { const w = gone ? "plug" : "unplug"; gone = !gone; log.push(w); await sim(w); }
    else if (k === 19 && !rnd(3)) { log.push("reload"); await p.reload(); }
  } catch (e) { if (!/Timeout|detached|not attached|intercepts|outside of the viewport|not visible/.test(String(e))) fail("step " + String(e).slice(0, 160)); }
  await wait(rnd(4) ? 30 : 250);
  if (!(n % 40)) {  // settle and compare the page with the device; then Back must lead out of every window
    if (gone) await sim("plug"), gone = false, log.push("plug"); await wait(6500);
    const s = await st(), seen = await p.evaluate(() => ({ s: JSON.stringify({ v: S.values, m: S.modes, p: S.presets, a: S.active }), mine: Object.keys(mine).length, sending, h: !!document.querySelector("h1").textContent }));
    if (seen.mine || seen.sending) fail("changes never finished: " + seen.mine);
    if (seen.s !== JSON.stringify({ v: s.values, m: s.modes, p: s.presets, a: s.active })) fail("page and device differ");
    if (s.modes.slice(0, 5).map((m) => m.name).join() !== "Movies,Games,Music,Footsteps,No effects") fail("built-in mode lost");
    const names = s.presets.map((q) => q.name); if (new Set(names).size !== names.length) fail("two presets of one name " + names);
    if (s.card === "ready" && s.values.dolby === null) fail("dolby without a choice");
    let i = 0; for (; i < 4 && (await wins()); i++) { const was = await p.getByRole("dialog").getAttribute("aria-label"); log.push("Back!" + was); await p.goBack({ timeout: 900 }).catch(() => {}); await wait(250); if (!inside()) { fail("Back left the page from " + was); await p.goto(base + "/#home"); } }
    if (await wins()) fail("Back does not get out of " + (await p.getByRole("dialog").getAttribute("aria-label"))), await p.goto("about:blank"), await p.goto(base + "/#home");
  }
}
console.log("seed", seed, n, "steps,", backs, "Backs,", bad.size, "failures"); await b.close();
