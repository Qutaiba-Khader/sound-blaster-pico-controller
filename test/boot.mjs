// Runs the real first-install file on an emulated RP2040 (rp2040js): does the bootloader start the application, does it
// install an update, and does it take a bad one back? The emulator has no radio, so the application stops after its
// first line on the serial port; that line is what is checked.
//   RP2040JS=/folder/with/node_modules BOOTROM=/path/to/rp2040js/demo/bootrom.ts node test/boot.mjs build/pico VERSION
import { createRequire } from "node:module";
import { readFileSync } from "node:fs";
import { crc32 } from "node:zlib";
const { Simulator } = createRequire(process.env.RP2040JS + "/")("rp2040js");
const [dir, version] = process.argv.slice(2);
const rom = new Uint32Array(readFileSync(process.env.BOOTROM, "utf8").match(/0x[0-9a-f]{1,8}/gi).map(Number));
const name = `${dir}/sound-blaster-pico-controller-${version}`;
const APP = 0x4000, STAGING = 0xa4000, STATE = 0x1e4000;

let bad = 0;
const check = (what, ok, more) => { if (!ok) bad++; console.log(ok ? "ok  " : "FAIL", what, ok ? "" : more); };

// The flash as the boot ROM leaves it after the file was copied to the RPI-RP2 drive.
function install(flash) {
  const f = readFileSync(name + ".uf2");
  const erased = new Set(), written = new Map();
  for (let i = 0; i < f.length; i += 512) {
    const at = f.readUInt32LE(i + 12) - 0x10000000, sector = at >> 12;
    if (!erased.has(sector)) erased.add(sector), flash.fill(0xff, sector << 12, (sector + 1) << 12);
    flash.set(f.subarray(i + 32, i + 32 + 256), at);
    written.set(sector, (written.get(sector) || 0) + 1);
  }
  check("only whole sectors in the file (erratum E14)", [...written.values()].every((n) => n === 16));
}

function run(flash, seconds) {
  const sim = new Simulator(), mcu = sim.rp2040, core = mcu.core;
  mcu.logger = { debug() {}, info() {}, warn() {}, error() {} };  // it names every register it does not emulate
  mcu.loadBootrom(rom);
  mcu.flash.set(flash);
  // The emulator has no flash chip behind the ROM's functions: do their work here.
  const half = (a) => mcu.bootrom[a >> 2] >> (a & 2 ? 16 : 0) & 0xffff;
  const hooks = {}, stops = { erased: 0, programmed: 0 };
  for (let t = half(0x14); half(t); t += 4) {
    const code = String.fromCharCode(half(t) & 255, half(t) >> 8), at = half(t + 2) & ~1;
    if (["IF", "EX", "FC", "CX", "RE", "RP"].includes(code)) hooks[at] = code;
  }
  for (const a in hooks) {  // a breakpoint instruction in place of the function
    const w = a >> 2, v = mcu.bootrom[w];
    mcu.bootrom[w] = a & 2 ? (v & 0xffff) | 0xbe000000 : ((v & 0xffff0000) | 0xbe00) >>> 0;
  }
  mcu.onBreak = () => {
    const pc = core.PC & ~1, code = hooks[pc] || hooks[pc - 2], [r0, r1, r2] = core.registers;
    if (!code) throw new Error("stopped at " + pc.toString(16));
    if (code === "RE") mcu.flash.fill(0xff, r0, r0 + r1), stops.erased += r1;
    if (code === "RP") for (let i = 0; i < r2; i++) mcu.flash[r0 + i] &= mcu.readUint8(r1 + i), stops.programmed++;
    core.PC = core.LR & ~1;
    core.stopped = false;
  };
  let text = "";
  mcu.uart[0].onByte = (b) => (text += String.fromCharCode(b));
  core.PC = 0x10000000;
  const until = Date.now() + seconds * 1000;
  while (!/controller \S+\r?\n/.test(text) && Date.now() < until)
    for (let i = 0; i < 20000; i++) {
      const cycles = core.waiting ? 100 : core.executeInstruction();
      sim.clock.tick ? sim.clock.tick(cycles * 8) : 0;
    }
  return { text: text.trim(), flash: mcu.flash.slice(), pc: core.PC.toString(16), ...stops };
}

function state(flash, phase, starts) {
  const p = Buffer.alloc(16);
  p.writeUInt32LE(0x54504253, 0), p.writeUInt32LE(7, 4), p[8] = phase, p[9] = starts;
  p.writeUInt32LE(crc32(p.subarray(0, 12)), 12);
  flash.fill(0xff, STATE, STATE + 8192);
  flash.set(p, STATE);
}
function renamed(file, to) {  // the same application under another version number
  const f = Buffer.from(file);
  f.fill(0, 16, 48), f.write(to, 16);
  f.writeUInt32LE(crc32(f.subarray(0, 48)), 48);
  return f;
}
const installed = (flash) => Buffer.from(flash.subarray(APP + 16, APP + 48)).toString().replace(/\0.*/s, "");

const update = readFileSync(name + "-update.bin");
let flash = new Uint8Array(2 << 20).fill(0x5a);  // full of something else
install(flash);
let r = run(flash, 25);
check("first start", r.text.endsWith(version), r);
check("nothing was written on the way", r.erased === 0 && r.programmed === 0, r);

flash = r.flash;
flash.fill(0xff, STAGING, STAGING + 0xa0000), flash.set(renamed(update, "new"), STAGING), state(flash, 1, 0);
r = run(flash, 40);
check("update installed and started", r.text.endsWith(version) && installed(r.flash) === "new", r);

flash = r.flash;
state(flash, 2, 3);
r = run(flash, 40);
check("three failed starts: the old one is back", r.text.endsWith(version) && installed(r.flash) === version, r);
process.exit(bad ? 1 : 0);
