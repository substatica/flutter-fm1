// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 flutter contributors
// flutter's part of the browser emulator's page (docs/DESIGN.md §8.3; fm1-base's web/emu/index.html loads it): the USB
// stick under the panel. The stick is in the FM-1 or out of it, as a real one is: files go on it while it is out (the
// page takes it out and puts it back for that), and can be listed and downloaded at any time from the page's copy.
// The other side is app_worklet.js.
import { Disk, SECTOR } from "./stick/disk.js";
import { Volume, fatName, wav16 } from "./stick/volume.js";
import * as keep from "./stick/keep.js";

const MIB = 512, SECTORS = MIB * 2048;    // FAT32, 4 KiB clusters, as our test sticks
const SOUNDS = /\.(wav|wave|mp3|m4a|aac|ogg|oga|opus|flac|aif|aiff|webm)$/i, WAV = /\.(wav|wave)$/i;

let disk = null, vol = null, wasm = null, post = () => {}, ready = null;
let inPort = false, port = 0, up = 0, busy = false, outWait = null, kept = true, reread = 0;

// ---------------------------------------------------------------- the panel
const CSS = `
.stick { margin: 1.4rem 0 0; padding: 1rem 1.2rem; background: var(--card); border: 1px solid var(--rule); border-radius: 14px; }
.stick.over { outline: 3px dashed var(--accent); outline-offset: 3px; }
.stick h2 { font: 600 1.1rem "Barlow Semi Condensed", "Barlow", sans-serif; margin: 0 0 .3rem; }
.stick p { margin: .2rem 0 .6rem; max-width: 70ch; }
.stick .note { color: var(--muted); font-size: .92rem; }
.stick .row { display: flex; flex-wrap: wrap; gap: .5rem .7rem; align-items: center; margin: 0 0 .7rem; }
.stick button { font: inherit; color: var(--ink); background: var(--ground); border: 1px solid var(--muted); border-radius: 8px; padding: .3em .8em; cursor: pointer; min-height: 2.2em; }
.stick button.next { background: #f28a5a; color: #2a140a; border-color: #f28a5a; font-weight: 600; }
.stick button:disabled { opacity: .5; cursor: default; }
.stick ul { list-style: none; margin: 0; padding: 0; max-height: 24rem; overflow-y: auto; border-top: 1px solid var(--rule); }
.stick li { display: flex; gap: .7rem; align-items: center; padding: .25rem .2rem; border-bottom: 1px solid var(--rule); }
.stick li .n { flex: 1; min-width: 0; overflow-wrap: anywhere; }
.stick li .s { color: var(--muted); font-size: .92rem; font-variant-numeric: tabular-nums; white-space: nowrap; }
.stick li button { min-height: 1.9em; padding: .1em .6em; font-size: .92rem; }
.stick li.dir .n { font-weight: 600; }
.stick .bad { color: var(--bad); }
.bar [hidden], .stick [hidden] { display: none; }
`;
const ui = {};
function el(tag, attrs = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) if (k.startsWith("on")) e.addEventListener(k.slice(2), v); else e.setAttribute(k, v);
  e.append(...kids);
  return e;
}
function build() {
  document.head.append(el("style", {}, CSS));
  ui.state = el("p", { role: "status" });
  ui.said = el("p", { class: "note", role: "status" });
  ui.port = el("button", { type: "button", onclick: () => post({ cmd: "port" }) }, "Set USB PORT to STICK");
  ui.plug = el("button", { type: "button", onclick: () => run(() => (inPort ? pull() : plug())) });
  ui.pick = el("input", { type: "file", multiple: "", hidden: "", accept: ".wav,audio/*" });
  ui.pick.addEventListener("change", () => { const f = [...ui.pick.files].map((file) => ({ file, dir: "" })); ui.pick.value = ""; run(() => add(f)); });
  ui.add = el("button", { type: "button", onclick: () => ui.pick.click() }, "Add your own loops…");
  ui.fresh = el("button", { type: "button", onclick: fresh }, "New stick");
  ui.list = el("ul", { "aria-label": "What is on the stick" });
  ui.box = el("section", { class: "stick", "aria-labelledby": "stick-h" },
    el("h2", { id: "stick-h" }, "USB stick"), ui.state,
    el("div", { class: "row" }, ui.port, ui.plug, ui.add, ui.pick, ui.fresh), ui.said, ui.list);
  (document.querySelector(".bar") || document.querySelector("main")).after(ui.box);
  // files and folders dropped anywhere on the page
  let depth = 0;
  const files = (e) => e.dataTransfer && [...e.dataTransfer.types].includes("Files");
  addEventListener("dragenter", (e) => { if (files(e)) { e.preventDefault(); depth++; ui.box.classList.add("over"); } });
  addEventListener("dragleave", (e) => { if (files(e) && --depth <= 0) { depth = 0; ui.box.classList.remove("over"); } });
  addEventListener("dragover", (e) => { if (files(e)) e.preventDefault(); });
  addEventListener("drop", (e) => {
    if (!files(e)) return;
    e.preventDefault();
    depth = 0;
    ui.box.classList.remove("over");
    const entries = [...e.dataTransfer.items].map((i) => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean);
    const plain = [...e.dataTransfer.files].map((file) => ({ file, dir: "" }));
    run(async () => add(entries.length ? await walk(entries) : plain));
  });
  // the built-in voice is fm1-reader's, which flutter's site does not have
  const voice = document.querySelector('input[name="speak"][value="voice"]');
  if (voice) {
    if (voice.checked) { voice.checked = false; document.querySelector('input[name="speak"][value="sr"]').checked = true; }
    voice.closest("label").remove();
  }
}
function say(t, bad = false) { ui.said.textContent = t; ui.said.classList.toggle("bad", bad); }
const size = (n) => (n >= 1 << 20 ? `${(n / (1 << 20)).toFixed(1)} MB` : `${Math.max(1, Math.round(n / 1024))} KB`);
function show() {
  ui.state.textContent = !disk ? "Getting the stick ready…"
    : !inPort ? "The stick is out of the FM-1."
    : !port ? "The stick is in, but the FM-1's USB port is set for a computer, as at every start. Set it to STICK here, or on the FM-1: GLO, turn SELECT to USB PORT, then turn KNOB1."
    : !up ? "The FM-1 is looking at the stick…"
    : "The FM-1 has the stick. Turn SELECT to a deck and press PLAY, or hold SHIFT (the first white key: Shift-click keeps it down) and press PLAY for all four. SAVE opens the stick's library: SELECT to a loop, PLAY to hear it, REC to put it on the rack. Back on the decks (SAVE again), KNOB1 chooses a deck's tape.";
  ui.port.hidden = !(inPort && !port);
  ui.port.classList.toggle("next", inPort && !port);
  ui.plug.textContent = inPort ? "Pull the stick out" : "Plug the stick in";
  ui.plug.classList.toggle("next", !!disk && !inPort);
  for (const b of [ui.port, ui.plug, ui.add, ui.fresh]) b.disabled = !disk || busy;
  for (const b of ui.list.querySelectorAll("button")) b.disabled = busy;
}
function list() {
  let all;
  try { vol.mount(); all = vol.list(); } catch (e) { say(e.message, true); return; }
  ui.list.replaceChildren(...all.map((f) => {
    const name = f.path.slice(f.path.lastIndexOf("/") + 1), deep = f.path.split("/").length - 2;
    const li = el("li", f.dir ? { class: "dir" } : {}, el("span", { class: "n", style: `padding-left:${deep * 1.2}rem` }, name + (f.dir ? "/" : "")));
    if (!f.dir) li.append(el("span", { class: "s" }, size(f.size)), el("button", { type: "button", "aria-label": `Download ${name}`, onclick: () => run(async () => download(f.path)) }, "Download"));
    li.append(el("button", { type: "button", "aria-label": `Delete ${name}`, onclick: (e) => sure(e.currentTarget, () => run(() => remove(f))) }, "Delete"));
    return li;
  }));
  show();
}
/* a button that asks once more: the second press within 4 s does it */
function sure(b, go, ask = "Delete it?") {
  if (b.dataset.sure) { b.textContent = b.dataset.was; b.dataset.sure = ""; go(); return; }
  const was = b.dataset.was = b.textContent;
  b.dataset.sure = "1";
  b.textContent = ask;
  setTimeout(() => { if (b.isConnected) { b.dataset.sure = ""; b.textContent = was; } }, 4000);
}
/* one thing at a time with the stick; what goes wrong is said */
async function run(fn) {
  if (busy || !disk) return;
  busy = true;
  show();
  try { await fn(); } catch (e) { say(e && e.message || String(e), true); }
  busy = false;
  show();
}

// ---------------------------------------------------------------- the stick in and out
function plug() {
  post({ cmd: "plug", sectors: disk.sectors, pieces: disk.copy() });
  inPort = true;
}
/* pulled out: done once the worklet has sent all the firmware wrote */
function pull() {
  if (!inPort) return undefined;
  return new Promise((res) => { outWait = res; post({ cmd: "unplug" }); }).then(() => { inPort = false; up = 0; list(); });
}
async function atComputer(fn) {           // out, changed, kept, and back in if it was
  const was = inPort;
  await pull();
  vol.mount();
  try { await fn(); } finally {
    await store(disk.take());
    if (was) plug();
    list();
  }
}
async function store(pieces, all = false) {
  if (!pieces.length && !all) return;
  try { await keep.save(disk.sectors, pieces, all); } catch (e) {
    kept = false;
    say("This browser would not keep the stick (" + (e && e.message || e) + "): what is on it is lost when the page closes. Download the dubs you want.", true);
  }
}

// ---------------------------------------------------------------- files
async function walk(entries, dir = "", deep = 0) {
  const out = [];
  for (const en of entries) {
    if (en.name.startsWith(".")) continue;
    if (en.isFile) out.push({ file: await new Promise((res, rej) => en.file(res, rej)), dir });
    else if (deep < 3) {
      const r = en.createReader(), kids = [];
      for (let got; (got = await new Promise((res, rej) => r.readEntries(res, rej))).length;) kids.push(...got);
      out.push(...await walk(kids, `${dir}/${fatName(en.name)}`, deep + 1));
    }
  }
  return out;
}
/* a WAV goes on as it is (the FM-1 says what it will not play); another sound file is made a 16-bit WAV */
async function bytesOf(file) {
  const raw = await file.arrayBuffer();
  if (WAV.test(file.name)) return { name: file.name, data: new Uint8Array(raw) };
  const a = await new OfflineAudioContext(2, 1, 44100).decodeAudioData(raw);
  const ch = Array.from({ length: Math.min(2, a.numberOfChannels) }, (_, c) => a.getChannelData(c));
  return { name: file.name.replace(/\.[^.]*$/, "") + ".wav", data: wav16(ch, a.sampleRate), made: true };
}
async function add(files) {
  const sounds = files.filter((f) => SOUNDS.test(f.file.name) || f.file.type.startsWith("audio/"));
  const bad = files.length > sounds.length ? [`${files.length - sounds.length} not sound files`] : [];
  if (!sounds.length) { say(files.length ? "None of those are sound files." : "Nothing to add.", true); return; }
  say(`Adding ${sounds.length === 1 ? sounds[0].file.name : sounds.length + " files"}…`);
  if (navigator.storage && navigator.storage.persist) navigator.storage.persist().catch(() => {});
  let n = 0, made = 0;
  await atComputer(async () => {
    for (const { file, dir } of sounds) {
      try {
        const f = await bytesOf(file);
        vol.add(`/LOOPS${dir}/${fatName(f.name)}`, f.data);
        n++;
        made += f.made ? 1 : 0;
      } catch (e) {
        bad.push(e && e.name === "EncodingError" ? `${file.name}: this browser can't read it` : e && e.message || `${file.name} failed`);
      }
    }
  });
  say(`${n} added, in LOOPS${made ? ` (${made} made into WAVs)` : ""}.` + (bad.length ? ` Not added: ${bad.slice(0, 4).join("; ")}${bad.length > 4 ? "…" : ""}.` : ""), !n);
}
async function remove(f) {
  await atComputer(() => {
    const all = f.dir ? vol.list(f.path) : [];
    for (const x of all.reverse()) vol.remove(x.path);          // what is in a folder before the folder
    vol.remove(f.path);
  });
  say(`${f.path.slice(f.path.lastIndexOf("/") + 1)} deleted.`);
}
function download(path) {
  vol.mount();
  const url = URL.createObjectURL(new Blob(vol.read(path), { type: WAV.test(path) ? "audio/wav" : "application/octet-stream" }));
  const a = el("a", { href: url, download: path.slice(path.lastIndexOf("/") + 1) });
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 60000);
}

// ---------------------------------------------------------------- a new stick
async function make() {                   // the stick as it comes: the demo loops on it
  disk = new Disk(SECTORS);
  vol = await Volume.open(wasm, disk);
  vol.format();
  vol.demo();
  await demoSession();
  disk.changed.clear();
  await store(disk.copy(), true);
}
async function demoSession() {            // four of them on the decks already (made by tests/emu_test.mjs --session)
  const r = await fetch("stick/session.txt").catch(() => null);
  if (r && r.ok) vol.add("/SESSIONS/LAST A.TXT", new Uint8Array(await r.arrayBuffer()));
}
function fresh() {
  sure(ui.fresh, () => run(async () => {
    const was = inPort;
    await pull();
    await make();
    if (was) plug();
    list();
    say("A new stick, with the demo loops on it.");
  }), "Erase it all, dubs too?");
}

async function start() {
  const r = await fetch("stick/stick.wasm");
  if (!r.ok) throw new Error(`stick.wasm: ${r.status}`);
  wasm = await r.arrayBuffer();
  const mine = await keep.claim();
  let was = null;
  try { was = await keep.load(); } catch { kept = false; }
  if (was) {
    disk = new Disk(was.sectors);
    disk.put(was.pieces);
    vol = await Volume.open(wasm, disk);
  } else {
    await make();
  }
  list();
  if (!mine) say("The emulator is open in another tab too. The stick here is a copy: what you change on it isn't kept.", true);
}

// ---------------------------------------------------------------- fm1-base's hooks
export function attach(ctx) {
  post = (m) => ctx.node.port.postMessage({ ...m, type: "app" });
  build();
  show();
  ready = start().catch((e) => { ctx.status("The USB stick could not be made: " + (e && e.message || e)); throw e; });
  addEventListener("visibilitychange", () => { if (document.visibilityState === "hidden") post({ cmd: "flush" }); });
  window.emuStick = { get disk() { return disk; }, get vol() { return vol; }, get inPort() { return inPort; }, get busy() { return busy; },
                      add, run, ready };  // (the tests' way in)
}
export function message(m) {
  if (m.cmd === "hello") {                // the FM-1 is on: the stick goes in
    ready.then(() => { plug(); show(); }, () => {});
  } else if (m.cmd === "wrote") {
    disk.put(m.pieces);
    store(m.pieces);
    clearTimeout(reread);
    reread = setTimeout(() => { if (!busy) list(); }, 700);
  } else if (m.cmd === "out") {
    if (outWait) outWait();
    outWait = null;
  } else if (m.cmd === "state") {
    port = m.port;
    up = m.up;
    show();
  } else if (window.emuStick) {
    window.emuStick.last = m;             // "value", "log": the tests'
  }
}
