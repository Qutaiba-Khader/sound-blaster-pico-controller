// Presses the real page against the simulator in a headless browser. Needs playwright-core and a Chromium:
//   test/sim.sh 8081 &   CHROME=/path/to/chromium node test/page.mjs http://localhost:8081 [folder for pictures]
import { createRequire } from "node:module";
const { chromium } = createRequire(process.env.PLAYWRIGHT || import.meta.url)("playwright-core");
const [base, out] = process.argv.slice(2);
const browser = await chromium.launch({ executablePath: process.env.CHROME, args: ["--no-sandbox"] });
const page = await browser.newPage({ viewport: { width: 390, height: 780 }, hasTouch: true });
const errors = [];
let bad = 0, done = 0;
page.on("pageerror", (e) => errors.push(String(e)));
page.on("console", (m) => m.type() === "error" && !/Failed to load resource/.test(m.text()) && errors.push(m.text()));
const state = async () => (await fetch(base + "/api/state")).json();
const outside = (w) => fetch(base + "/sim/" + w);
const wait = (ms) => new Promise((r) => setTimeout(r, ms));
async function check(what, test) {
  for (let i = 0; i < 50; i++) {
    if (await test().catch(() => false)) return void done++;
    await wait(100);
  }
  bad++;
  console.log("FAIL", what);
}
const text = (t) => page.getByText(t, { exact: false }).first();
const press = (name) => page.getByRole("button", { name, exact: true }).first().click({ timeout: 4000 });
const flip = (name) => page.getByRole("switch", { name, exact: true }).first().click({ timeout: 4000 });
async function shot(name, width = 390) {
  await page.setViewportSize({ width, height: 780 });
  await wait(150);
  const wide = await page.evaluate(() => {
    const over = [...document.querySelectorAll("body *")].filter((e) => e.getBoundingClientRect().right > innerWidth + 1);
    const small = [...document.querySelectorAll("button, a.wide")].filter((e) => { const r = e.getBoundingClientRect(); return r.width && (r.height < 43.5 || r.width < 40); });
    return [...over.map((e) => "wide " + e.outerHTML.slice(0, 80)), ...small.map((e) => "small " + e.outerHTML.slice(0, 80))];
  });
  if (wide.length) bad++, console.log("FAIL layout", name, width, wide.slice(0, 3));
  else done++;
  if (out && width === 390) await page.screenshot({ path: `${out}/${name}.png`, fullPage: true });
}
const both = async (name) => { await shot(name, 320); await shot(name); };
const go = async (v) => { await page.goto(base + "/#" + v); await wait(200); };

// a new controller opens its Wi-Fi page by itself
await page.goto(base);
await check("first start shows Wi-Fi", () => text("Touch a network").isVisible());
await check("networks are listed", () => text('Neighbour "5" <b>').isVisible());
await both("wifi");
await page.getByRole("button", { name: /Living Room/ }).click();
await page.fill("#pass", "wrong-password");
await wait(2500);  // the page refreshes underneath
await check("typing survives a refresh", async () => (await page.inputValue("#pass")) === "wrong-password");
await both("wifi-password");
await press("Show the password");
await check("the password can be read", async () => (await page.getAttribute("#pass", "type")) === "text");
await press("Connect");
await check("connecting is shown", () => text("Connecting").isVisible());
await check("a wrong password is said", () => text("The password is not right").isVisible());
await page.getByRole("button", { name: /Living Room/ }).click();
await page.fill("#pass", "short");
await press("Connect");
await check("a short password is said in the window", () => page.getByRole("dialog").getByText("8 to 63").isVisible());
await page.fill("#pass", "right-password");
await press("Connect");
await check("online", () => text("http://192.168.1.50/").isVisible());
await both("wifi-online");

await go("home");
await both("home");
const pick = (name) => page.getByRole("radio", { name, exact: true }).click({ timeout: 4000 });
const open = (name) => page.getByRole("button", { name }).first().click({ timeout: 4000 });
const same = (v, l) => l.every((x, i) => v["band" + i] === x);
const MOVIE = [30, 30, 10, 0, -10, 10, 20, 10, 0, 0], BASS = [40, 40, 30, 10, 0, 0, 0, 0, 0, 0];
await press("Speakers");
await check("speakers", async () => (await state()).values.output === 0);
await check("a built-in mode cannot be deleted", async () => (await page.getByRole("button", { name: /^Delete/ }).count()) === 0);
await press("Games");
await check("games", async () => { const s = await state(); return s.active === 1 && !s.changed && s.values.band0 === -40 && s.values.surround === 25; });
for (let i = 0; i < 5; i++) await press("Louder");
await check("volume", async () => (await state()).values.volume === 77);
const more = page.getByRole("button", { name: "Quieter" });
const box = await more.boundingBox();
await page.mouse.move(box.x + 20, box.y + 20);
await page.mouse.down();
await wait(1500);
await page.mouse.up();
await check("holding repeats", async () => (await state()).values.volume < 65);
await outside("knob");
await check("the knob on the card shows", async () => text("75").isVisible());
await outside("button");
await check("the button on the card shows", async () => (await page.getByRole("button", { name: "Headphones", exact: true }).getAttribute("aria-pressed")) === "true");
await flip("Scout Mode");
await check("scout", async () => (await state()).values.scout === 1);
await flip("Scout Mode");
await check("scout off", async () => (await state()).values.scout === 0);

// the equalizer: pick, pull, name, undo
await go("eq");
await both("eq");
await open(/^Presets/);
await pick("Movie");
await check("a preset is heard before OK", async () => same((await state()).values, MOVIE));
await press("Cancel");
await check("the curve before is back", async () => { const s = await state(); return s.values.band0 === -40 && !s.changed; });
await open(/^Presets/);
await pick("Movie");
await press("OK");
await check("preset", async () => same((await state()).values, MOVIE) && await text("Movie").isVisible());
await press("Change the curve");
const touch = await page.context().newCDPSession(page);  // real touch events
async function swipe(name, dx, dy) {
  const b = await page.getByRole("slider", { name, exact: true }).boundingBox(), x = b.x + b.width / 2, y = b.y + b.height / 2;
  const send = (type, px, py) => touch.send("Input.dispatchTouchEvent", { type, touchPoints: type === "touchEnd" ? [] : [{ x: px, y: py }] });
  await send("touchStart", x, y);
  for (let i = 1; i <= 8; i++) await send("touchMove", x + (dx * i) / 8, y + (dy * i) / 8), await wait(40);
  await send("touchEnd");
}
await page.getByRole("slider", { name: "2k hertz", exact: true }).tap();
await wait(400);
await check("touching a band only picks it", async () => (await state()).values.band6 === 20 && (await page.getByRole("slider", { name: "2k hertz", exact: true }).getAttribute("aria-current")) === "true");
await swipe("2k hertz", 0, 55);  // 220 pixels are 24 decibels
await check("a band is pulled, and heard at once", async () => (await state()).values.band6 === -40);
await press("More");
await check("half a decibel", async () => (await state()).values.band6 === -35);
await both("curve");
await press("Cancel");
await check("Cancel brings the preset back", async () => same((await state()).values, MOVIE));
await press("Change the curve");
await press("OK");
await check("nothing changed, no name asked", async () => (await page.getByRole("dialog").count()) === 0);
await press("Change the curve");
await swipe("31 hertz", 0, -55);
await wait(200);
await page.mouse.click(195, 8);  // beside the window
await check("leaving asks for a name", () => page.getByRole("dialog", { name: "New preset" }).isVisible());
await check("no name, no Save", async () => page.getByRole("button", { name: "Save", exact: true }).isDisabled());
await both("name");
await page.fill("#text", "movie");
await press("Save");
await check("never the name of another one", async () => { const s = await state(); return s.presets.length === 1 && s.presets[0].name === "movie 2" && s.presets[0].bands[0] === 90 && s.values.band0 === 90; });
await check("its name shows", () => text("movie 2").isVisible());
await open(/^Presets/);
await check("only the own one has a bin", async () => (await page.getByRole("button", { name: /^Delete/ }).count()) === 1);
await both("presets");
await pick("Bass");
await press("OK");
await check("bass curve", async () => same((await state()).values, BASS));
await open(/^Presets/);
await press("Delete movie 2");
await check("it asks first", async () => (await state()).presets.length === 1 && await page.getByRole("dialog", { name: "Delete" }).isVisible());
await both("delete");
await press("Cancel");
await check("back in the list, nothing deleted", async () => (await state()).presets.length === 1 && await page.getByRole("dialog", { name: "Presets" }).isVisible());
await press("Delete movie 2");
await page.getByRole("dialog").getByRole("button", { name: "Delete", exact: true }).click();
await check("deleted", async () => (await state()).presets.length === 0 && await page.getByRole("dialog", { name: "Presets" }).isVisible());
await pick("Movie");
await press("OK");
await press("Change the curve");
await swipe("125 hertz", 0, 30);
await press("OK");
await page.fill("#text", "ليلة <b>");
await press("Save");
await check("arabic name", async () => (await state()).presets[0].name === "ليلة <b>");
await flip("Equalizer");
await check("eq off", async () => (await state()).values.eq_on === 0);
await flip("Equalizer");
await check("eq on again", async () => (await state()).values.eq_on === 1);

// the phone's Back button: one window or one page at a time
const windows = () => page.getByRole("dialog").count(), on = (t) => page.getByRole("heading", { name: t, level: 1 }).isVisible();
const backTo = async (what, title, n) => { await page.goBack({ timeout: 1500 }).catch(() => {}); await check("Back: " + what, async () => (await on(title)) && (await windows()) === n); await wait(150); };
await page.goto("about:blank");
await go("home");
await press("New");
await backTo("closes the name", "Sound Blaster G8", 0);
await press("Equalizer");
await press("Home");
await check("the tabs", () => on("Sound Blaster G8"));
await backTo("the tab before", "Equalizer", 0);
await press("Home");
await press("Equalizer");
await open(/^Presets/);
await press("Cancel");
await wait(150);
await open(/^Presets/);
await backTo("closes the presets", "Equalizer", 0);
await press("Change the curve");
await backTo("closes an unchanged curve", "Equalizer", 0);
await press("Change the curve");
await swipe("31 hertz", 0, -55);
await wait(200);
await backTo("a changed curve asks for its name", "Equalizer", 1);
await check("it is the name", () => page.getByRole("dialog", { name: "New preset" }).isVisible());
await backTo("from the name out, and the sound stays", "Equalizer", 0);
await check("it has no name", () => text("Not saved").isVisible());
await press("Change the curve");
await backTo("closes an unchanged curve that has no name", "Equalizer", 0);
await open(/^Presets/);
await pick("Movie");
await press("OK");
await check("a preset again", async () => !(await text("Not saved").isVisible()));
await press("Home");
await press("Settings");
await open(/^Wi-Fi/);
await backTo("one page", "Settings", 0);
await backTo("home", "Sound Blaster G8", 0);
await press("New");
await page.reload();
await wait(500);
await check("loaded again with a window open", async () => (await on("Sound Blaster G8")) && (await windows()) === 0);
await press("New");
await backTo("still closes only the window", "Sound Blaster G8", 0);
await page.goto("about:blank");
await go("links");
await press("Back");
await check("the arrow never leaves the page", () => on("Settings"));

await go("fx");
if (!(await state()).values.bass_on) await flip("Bass");
const bass = (await state()).values.bass;
await page.getByRole("button", { name: "Bass: more", exact: true }).click();
await check("bass", async () => { const v = (await state()).values; return v.bass === bass + 5 && v.bass_on === 1; });
await wait(1600);
await swipe("Bass", 60, 0);
await check("a level is pulled", async () => (await state()).values.bass > bass + 20);
if (!(await state()).values.smart_on) await flip("Smart Volume");
await press("Loud");
await check("smart volume mode", async () => (await state()).values.smart_mode === 1);
await check("dolby always has a choice", async () => (await state()).values.dolby === 0 && (await page.getByRole("button", { name: "Normal", exact: true }).last().getAttribute("aria-pressed")) === "true");
await press("Full");
await check("dolby", async () => (await state()).values.dolby === 1);
await both("fx");

await go("home");
await press("New");
await page.fill("#text", "Games");
await press("Save");
await check("a new mode, never over another", async () => { const s = await state(); return s.modes.length === 6 && s.active === 5 && s.modes[5].name === "Games 2"; });
await both("own-mode");
await press("Delete");
await check("it asks first", async () => (await windows()) === 1 && (await state()).modes.length === 6);
await page.getByRole("dialog").getByRole("button", { name: "Delete", exact: true }).click();
await check("mode deleted", async () => (await state()).modes.length === 5 && (await windows()) === 0);
await press("New");
await page.fill("#text", "Games");
await press("Save");
await check("made again", async () => (await state()).modes.length === 6);
await press("Movies");
await check("movies", async () => (await state()).active === 0);
await go("set");
await both("settings");
await go("fx");
await flip("Direct Mode");
await check("direct", async () => { const s = await state(); return s.card === "ready" && s.values.direct === 1; });
await go("eq");
await check("direct notice", () => text("Direct Mode is on").isVisible());
await both("direct");
await press("Switch it off");
await check("direct off", async () => { const s = await state(); return s.card === "ready" && s.values.direct === 0; });
await go("links");
await both("links");
await press("Copy: Games 2");
await check("copied", () => text("Copied").isVisible());
await wait(3500);  // the card leaves for a moment after Direct Mode; what comes next must not fall into that
const report = await (await fetch(base + "/api/report")).text();
if (!/out 5a120701/.test(report) || /password|Living/.test(report)) bad++, console.log("FAIL report");

// the lists from outside: another phone changes them while a window asks
const api = (q) => fetch(base + q, { method: "POST", headers: { "X-SB": "1" } });
const flat = (i) => `/api/preset?op=new&name=p${i}&bands=${i},0,0,0,0,0,0,0,0,0`;
await api(flat(1)), await api(flat(2)), await api(flat(3));
await go("eq");
await open(/^Presets/);
await press("Delete p2");
await api("/api/preset?op=delete&i=1");  // p1
await wait(1500);
await page.getByRole("dialog").getByRole("button", { name: "Delete", exact: true }).click();
await check("what was named is deleted, not its neighbour", async () => (await state()).presets.map((p) => p.name).slice(1).join() === "p3");
await press("Cancel");
// a full list: the changed curve stays, nameless, and Back gets out
for (let i = 4; i < 14; i++) await api(flat(i));
await check("the list is full", async () => (await state()).presets.length === 12);
await press("Change the curve");
await press("More");
await press("OK");
await check("full is said", () => text("The list is full").isVisible());
await wait(200);
await backTo("out of a full list", "Equalizer", 0);
await check("and the sound stays", () => text("Not saved").isVisible());
for (let i = 0; i < 11; i++) await api("/api/preset?op=delete&i=1");
// a window opened before the card has said anything must not write zeros
const before = (await state()).values;
await outside("unplug");
await check("no values", async () => (await state()).values.band0 === null);
await wait(1200);
await press("Change the curve");
await outside("plug");
await check("the card is back", async () => (await state()).card === "ready");
await wait(1500);
await press("Cancel");
await wait(800);
await check("the curve is untouched", async () => { const v = (await state()).values; return v.eq_on === before.eq_on && v.band5 === before.band5 && v.band6 === before.band6; });
// every link that is shown works
await api("/api/mode?op=new&name=%C3%89t%C3%A9");
await go("links");
await wait(1200);
for (const l of (await page.getByText(/^\/profile\//).allInnerTexts()).slice(0, -1)) await check("link " + l, async () => (await fetch(base + l)).status === 200);
await api("/api/mode?op=delete&i=6");

// trouble
await go("home");
await outside("unplug");
await check("absent is said", () => text("The sound card is not connected").isVisible());
await both("absent");
await outside("plug");
await outside("wedge");
await check("silent is said", () => text("does not answer").isVisible());
await outside("heal");
await check("well again", async () => (await state()).card === "ready");

// an update, from a file made like the real one
const size = 50000, head = Buffer.alloc(256), body = Buffer.alloc(size, 7);
const table = Array.from({ length: 256 }, (_, n) => { for (let k = 0; k < 8; k++) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1; return n >>> 0; });
const crc = (b) => { let c = ~0; for (const x of b) c = table[(c ^ x) & 255] ^ (c >>> 8); return ~c >>> 0; };
body.writeUInt32LE(0x20042000, 0), body.writeUInt32LE(0x10004101, 4);
head.writeUInt32LE(0x49504253, 0), head.writeUInt32LE(0x77303231, 4), head.writeUInt32LE(size, 8), head.writeUInt32LE(crc(body), 12), head.write("9.9.9", 16);
head.writeUInt32LE(crc(head.subarray(0, 48)), 48);
const good = Buffer.concat([head, body]), broken = Buffer.from(good);
broken[30000] ^= 1;
await go("update");
await both("update");
await page.setInputFiles("#file", { name: "x-update.bin", mimeType: "application/octet-stream", buffer: Buffer.from("hello") });
await check("a wrong file is refused", () => text("not an update file").isVisible());
await press("OK");
await page.setInputFiles("#file", { name: "x-update.bin", mimeType: "application/octet-stream", buffer: broken });
await check("a damaged file is refused", () => text("arrived damaged").isVisible());
await press("OK");
await page.setInputFiles("#file", { name: "x-update.bin", mimeType: "application/octet-stream", buffer: good });
for (let i = 0; i < 2; i++) await check("updated", async () => (await state()).build === "9.9.9");
await wait(4500);
await check("the page comes back", () => text("9.9.9").isVisible());
await check("what was saved stayed", async () => { const s = await state(); return s.presets.length === 1 && s.modes.length === 6; });

if (errors.length) bad++, console.log("FAIL errors on the page", errors.slice(0, 5));
console.log(`${done} checks passed, ${bad} failed`);
await browser.close();
process.exit(bad ? 1 : 0);
