// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 flutter contributors
// The browser emulator (docs/DESIGN.md §8.3) under node: app.wasm and its worklet as an AudioWorklet runs them
// (fm1-base's tests/emu_harness.mjs), this script the page and the player. No browser, no sound card.
//   sh tools/build.sh --web && node tests/emu_test.mjs       (Node 22 or later; in WSL or on Windows)
//   node tests/emu_test.mjs --session                        makes app/web/emu/stick/session.txt, the new stick's
//                                                            session (four of the demo loops on the decks)
import { readFileSync, writeFileSync, existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { dirname, resolve } from "node:path";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), ".."), EMU = `${ROOT}/app/build/emu`;
const { startEmu, check, done } = await import("../platform/fm1-base/tests/emu_harness.mjs");
const { Disk } = await import("../app/web/emu/stick/disk.js");
const { Volume, wav16, fatName } = await import("../app/web/emu/stick/volume.js");
const SESSION = `${ROOT}/app/web/emu/stick/session.txt`, MAKE = process.argv.includes("--session");
const fswasm = readFileSync(`${EMU}/stick/stick.wasm`), SECTORS = 512 * 2048;
const BTN = { SEL: 1, EDIT: 4, GLO: 5, HOME: 6, SAVE: 7, SEQ: 9, PLAY: 10, REC: 11 }, ENC = { SELECT: 0, PRESET: 2, K1: 3 };

async function newStick(session) {
  const disk = new Disk(SECTORS), vol = await Volume.open(fswasm, disk);
  vol.format();
  vol.demo();
  if (session) vol.add("/SESSIONS/LAST A.TXT", session);
  disk.changed.clear();
  return { disk, vol };
}

// ---- the page's side: its copy of the stick, and the player's hands
let emu, page;
function listen() {                       // what the worklet said, taken as the page takes it
  for (const m of emu.msgs.splice(0)) {
    if (m.type !== "app") continue;
    if (m.cmd === "hello") plug();
    else if (m.cmd === "wrote") { page.disk.put(m.pieces); page.saves++; page.moved += m.pieces.length; }
    else if (m.cmd === "out") page.out++;
    else if (m.cmd === "state") page.state = m;
    else if (m.cmd === "value") page.value = m.value;
    else if (m.cmd === "log") page.log = m.log;
  }
}
const send = (cmd, more = {}) => emu.send({ type: "app", cmd, ...more });
const run = (ms) => { const peak = emu.run(ms); listen(); return peak; };
function plug() { send("plug", { sectors: page.disk.sectors, pieces: page.disk.copy() }); }
function value(name) { send("value", { name }); listen(); return page.value; }
function until(name, want, ms = 4000) {
  for (let t = 0; t < ms; t += 50) { if (value(name) === want) return t; run(50); }
  return -1;
}
function tap(b, ms = 60) { emu.send({ type: "buttons", mask: 1 << BTN[b] }); run(ms); emu.send({ type: "buttons", mask: 0 }); run(150); }
function turn(e, n) { for (let i = 0; i < Math.abs(n); i++) { emu.send({ type: "enc", role: ENC[e], n: Math.sign(n) }); run(40); } run(100); }
async function on(stick) {
  page = { ...stick, saves: 0, moved: 0, out: 0, state: {}, value: 0, log: "" };
  const app = readFileSync(`${EMU}/app.wasm`);  // (the restart part has the wasm's bytes from the page)
  emu = await startEmu(EMU, { parts: { reboot: { wasm: app.buffer.slice(app.byteOffset, app.byteOffset + app.length) } } });
  listen();
  run(2700);
}

// ---- the stick's files
console.log("the stick's files");
let s = await newStick();
const names = s.vol.list().map((f) => f.path);
check(names.join() === "/Drums,/Drums/Beat 90.wav,/Drums/Beat 120.wav,/Field,/Field/Waves.wav,/Bells.wav,/Drone.wav,/Pad.wav,/Pulse.wav", "a new stick has the demo loops: " + names.length + " entries");
check(s.disk.pieces.size * 65536 < 16 << 20, `it takes ${(s.disk.pieces.size / 16).toFixed(1)} MiB of memory, of ${SECTORS / 2048}`);
const tone = wav16([Float32Array.from({ length: 44100 * 2 }, (_, i) => 0.5 * Math.sin(i * 2 * Math.PI * 441 / 44100))], 44100);
const free = s.vol.free(), held = s.disk.pieces.size;
check(s.vol.add("/LOOPS/Näive ♥/Tone.wav", tone) === "/LOOPS/Näive ♥/Tone.wav", "a file added in a new folder, its name in Unicode");
check(s.vol.add("/LOOPS/Näive ♥/Tone.wav", tone) === "/LOOPS/Näive ♥/Tone 2.wav", "a second of the same name: \"Tone 2.wav\"");
check(Buffer.compare(Buffer.concat(s.vol.read("/LOOPS/Näive ♥/Tone.wav")), Buffer.from(tone)) === 0, "it reads back byte for byte");
for (const p of ["/LOOPS/Näive ♥/Tone 2.wav", "/LOOPS/Näive ♥/Tone.wav", "/LOOPS/Näive ♥", "/LOOPS"]) s.vol.remove(p);
check(s.vol.free() === free && s.disk.pieces.size <= held + 1, "deleted: its room and its memory free again");
let threw = "";
try { s.vol.add("/Huge.wav", { length: 600 << 20 }); } catch (e) { threw = e.message; }
check(/room/.test(threw) && !s.vol.has("/Huge.wav"), "a file too big is refused");
check(fatName('a/b:c*"?.wav') === "a_b_c___.wav" && fatName("...") === "Untitled", "names made fit for FAT");

// ---- the new stick's session, made by playing (--session)
if (MAKE) {
  s = await newStick();
  await on(s);
  send("port");
  until("rack_stick", 1);
  tap("SAVE");
  turn("SELECT", 2);                      // past the two folders: Bells, Drone, Pad, Pulse
  for (const _ of [0, 1, 2, 3]) { tap("REC"); turn("SELECT", 1); }
  check(value("rack") === 4, "four demo loops on the rack");
  turn("SELECT", -9);
  tap("REC");                             // Drums: "..", Beat 120, Beat 90 (as the FM-1 sorts them)
  until("lib_rows", 3);
  turn("SELECT", 1); tap("REC"); turn("SELECT", 1); tap("REC");
  check(value("rack") === 6, "and the two beats");
  tap("SAVE");
  // the mix, by MIDI: a channel a deck. Program n: the rack's tape n + 1. CC 7 level, 10 pan, 24 wow, 26 age,
  // 91 reverb, 94 echo, 20 speed (64: as it is)
  const midi = (...b) => { emu.send({ type: "app", part: "midi", data: Uint8Array.from(b) }); run(60); };
  const MIX = [{ tape: 3, 7: 100, 24: 40, 91: 70 }, { tape: 1, 7: 70, 10: 40, 91: 50, 94: 60 },
               { tape: 6, 7: 90, 26: 50, 91: 15 }, { tape: 2, 7: 75, 10: 80, 91: 40 }];
  MIX.forEach((m, ch) => {
    midi(0xc0 | ch, m.tape - 1);
    for (const [cc, v] of Object.entries(m)) if (cc !== "tape") midi(0xb0 | ch, +cc, v);
  });
  run(500);
  check(MIX.every((m, k) => value(`deck${k + 1}_tape`) === m.tape), "Pad, Bells, Beat 90 and Drone on the decks");
  run(4000);
  page.vol.mount();
  writeFileSync(SESSION, Buffer.concat(page.vol.read("/SESSIONS/LAST A.TXT")));
  console.log(`  ${SESSION} made`);
  done();
}

// ---- a player's first visit
console.log("the first start, a stick with the demo session");
const session = existsSync(SESSION) ? new Uint8Array(readFileSync(SESSION)) : null;
check(!!session, "there is a demo session (--session makes it)");
await on(await newStick(session));
check(value("rack_stick") === 0 && page.state.port === 0 && page.state.in === 1, "on: the stick in, the port still a computer's");
check(value("no_such_thing") === -2147483648, "a name not there is said so");
send("port");
check(until("rack_stick", 1) >= 0, "USB PORT to STICK: the stick found and mounted");
check(until("ses_back", 6) >= 0 && value("ses_missing") === 0, "the demo session put back: six tapes on the rack, none missing");
run(600);
check(page.state.port === 1 && page.state.up === 1, "the page knows the port and the stick are up");
check(run(500) < 1e-4, "silent till PLAY");
emu.send({ type: "keys", mask: 1 }); run(60); tap("PLAY"); emu.send({ type: "keys", mask: 0 });   // SHIFT + PLAY
check(run(3000) > 0.02, "SHIFT + PLAY: the decks heard");
run(12000);
const under = [1, 2, 3, 4].map((k) => value(`deck${k}_under`));
check([1, 2, 3, 4].every((k) => value(`deck${k}_play`) === 1) && under.every((u) => u === 0), `all four play 15 s from the stick, ${under.join(" ")} dropouts`);
check(value("sk_errors") === 0 && value("io_errors") === 0, "no read failed");

console.log("MIDI from the page");
emu.send({ type: "app", part: "midi", data: Uint8Array.of(0xb0, 7, 64) });
run(100);
check(value("deck1_level") === 50, "CC 7 on channel 1: tape 1's level at 50");
emu.send({ type: "app", part: "midi", data: Uint8Array.of(0xfc) });
run(100);
check([1, 2, 3, 4].every((k) => value(`deck${k}_play`) === 0), "Stop: all four paused");

console.log("a dub");
tap("SAVE");
run(300);
turn("SELECT", -9);
turn("SELECT", 3);                        // past Drums, Field and SESSIONS: Bells
emu.send({ type: "buttons", mask: 1 << BTN.REC }); run(700); emu.send({ type: "buttons", mask: 0 }); run(100);
check(value("dub_state") === 1, "REC held: Make dub asks");
tap("REC");
check(until("dub_made", 1, 20000) >= 0, "the dub made");
run(4000);
page.vol.mount();
const dubs = page.vol.list().filter((f) => f.path.startsWith("/TAPES/") && !f.dir);
check(dubs.length === 1 && dubs[0].size > 100000, `on the page's copy of the stick: ${dubs.map((f) => f.path).join()}`);
const wav = Buffer.concat(page.vol.read(dubs[0].path));
check(wav.toString("latin1", 0, 4) === "RIFF" && wav.length === dubs[0].size, "it downloads whole, a WAV");
check(page.vol.has("/SESSIONS/LAST B.TXT") === 1, "the session saved beside the first");

console.log("pulled out, changed at the computer, put back");
tap("SAVE");
send("unplug");
listen();
check(page.out === 1, "pulled out");
run(500);
check(value("rack_stick") === 0, "its tapes are off the rack");
page.vol.mount();
page.vol.add("/LOOPS/Tone.wav", tone);
plug();
check(until("rack_stick", 1) >= 0 && until("ses_back", 7) >= 0, "put back: the session too, with the dub (seven tapes)");
check(value("deck1_level") === 50, "and tape 1's level");

console.log("restarted");
emu.send({ type: "app", part: "reboot", cmd: "restart" });
await new Promise((r) => setTimeout(r, 300));
run(2700);
check(value("rack_stick") === 0 && page.state.port === 0, "a start: the port is the computer's again");
send("port");
check(until("rack_stick", 1) >= 0 && until("ses_back", 7) >= 0, "to STICK: the stick was still in, the session back");
send("log");
listen();
check(/flutter .*built/.test(page.log), "the debug log reads");

console.log("speed");
emu.send({ type: "keys", mask: 1 }); run(60); tap("PLAY"); emu.send({ type: "keys", mask: 0 });
const t0 = performance.now();
let worst = 0;
for (let i = 0; i < 44100 * 10 / 128; i++) { const t = performance.now(); emu.quantum(); worst = Math.max(worst, performance.now() - t); }
const took = performance.now() - t0;
check(took < 5000, `10 s of four decks in ${(took / 1000).toFixed(2)} s; the longest quantum ${worst.toFixed(1)} ms`);
done();
