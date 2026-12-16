// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 flutter contributors
// The browser emulator's page in a real browser (docs/DESIGN.md §8.3): Chrome or Edge, headless, with a profile of its
// own that is deleted after, driven over the DevTools protocol. The firmware and the stick are tests/emu_test.mjs's;
// here the page: the sound running, the buttons, the stick kept across a reload, a file added, a second tab.
//   sh tools/build.sh --web && node tests/emu_browser.mjs [SHOTS_DIR]     (Node 22 or later; CHROME: the browser;
//   SITE: a site made by tools/make_site.sh, to look at its emulator instead)
import { spawn } from "node:child_process";
import { createServer } from "node:http";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, extname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { wav16 } from "../app/web/emu/stick/volume.js";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), ".."), SITE = process.env.SITE || `${ROOT}/app/build`, SHOTS = process.argv[2];
const CHROME = [process.env.CHROME, "C:/Program Files/Google/Chrome/Application/chrome.exe", "/usr/bin/google-chrome", "/usr/bin/chromium",
                "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"].find((p) => p && existsSync(p));
if (!CHROME) { console.log("no Chrome or Edge found: set CHROME"); process.exit(1); }
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let fails = 0;
const check = (ok, what) => { console.log(`  ${ok ? "ok" : "FAIL"} ${what}`); if (!ok) fails++; };

const TYPE = { ".html": "text/html", ".js": "text/javascript", ".wasm": "application/wasm", ".css": "text/css", ".json": "application/json", ".txt": "text/plain" };
const missing = [];
const server = createServer((q, a) => {
  let p = decodeURIComponent(new URL(q.url, "http://x").pathname);
  if (p.endsWith("/")) p += "index.html";
  const f = join(SITE, p);
  if (p.includes("..") || !existsSync(f)) { missing.push(p); a.writeHead(404).end(); return; }
  a.writeHead(200, { "content-type": TYPE[extname(f)] || "application/octet-stream", "cache-control": "no-store" }).end(readFileSync(f));
});
await new Promise((r) => server.listen(0, "127.0.0.1", r));
const URL_ = `http://127.0.0.1:${server.address().port}/emu/`;

const profile = mkdtempSync(join(tmpdir(), "flutter-emu-"));
const chrome = spawn(CHROME, ["--headless=new", "--remote-debugging-port=0", `--user-data-dir=${profile}`, "--no-first-run",
                              "--no-default-browser-check", "--mute-audio", "--window-size=1100,1500", "about:blank"], { stdio: "ignore" });
let port = 0;
for (let i = 0; i < 100 && !port; i++) { await sleep(100); try { port = +readFileSync(join(profile, "DevToolsActivePort"), "utf8").split("\n")[0]; } catch { /* not yet */ } }

async function tab() {
  const t = await (await fetch(`http://127.0.0.1:${port}/json/new?${encodeURIComponent(URL_)}`, { method: "PUT" })).json();
  const ws = new WebSocket(t.webSocketDebuggerUrl), wait = new Map(), errors = [];
  let id = 0;
  await new Promise((r) => { ws.onopen = r; });
  ws.onmessage = (e) => {
    const m = JSON.parse(e.data);
    if (m.id) { const w = wait.get(m.id); wait.delete(m.id); if (m.error) w[1](new Error(m.error.message)); else w[0](m.result); }
    else if (m.method === "Runtime.exceptionThrown") errors.push(m.params.exceptionDetails.exception?.description || m.params.exceptionDetails.text);
  };
  const cdp = (method, params = {}) => new Promise((res, rej) => { wait.set(++id, [res, rej]); ws.send(JSON.stringify({ id, method, params })); });
  await cdp("Runtime.enable");
  await cdp("Page.enable");
  const js = async (expression) => {
    const r = await cdp("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true, userGesture: true });
    if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description || r.exceptionDetails.text);
    return r.result.value;
  };
  const until = async (expression, ms = 15000) => { for (const t0 = Date.now(); Date.now() - t0 < ms;) { if (await js(expression)) return true; await sleep(100); } return false; };
  const click = async (sel, holdMs = 60) => {       // a real press at its middle
    const [x, y] = await js(`(() => { const e = ${sel}; e.scrollIntoView({ block: "center" }); const r = e.getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()`);
    await cdp("Input.dispatchMouseEvent", { type: "mousePressed", x, y, button: "left", clickCount: 1 });
    await sleep(holdMs);
    await cdp("Input.dispatchMouseEvent", { type: "mouseReleased", x, y, button: "left", clickCount: 1 });
    await sleep(150);
  };
  const shot = async (name) => {
    if (!SHOTS) return;
    mkdirSync(SHOTS, { recursive: true });
    writeFileSync(join(SHOTS, name), Buffer.from((await cdp("Page.captureScreenshot", { format: "png", captureBeyondViewport: true })).data, "base64"));
  };
  return { cdp, js, until, click, shot, errors, close: () => cdp("Page.close").catch(() => {}) };
}
const btn = (text) => `[...document.querySelectorAll(".stick button")].find((b) => b.textContent.startsWith(${JSON.stringify(text)}))`;
const said = `document.querySelector(".stick .note").textContent`, state = `document.querySelector(".stick [role=status]").textContent`;
const rows = `[...document.querySelectorAll(".stick li .n")].map((e) => e.textContent).join()`;
const on = async (p) => { await p.until(`document.readyState === "complete" && !!document.getElementById("go")`); await p.click(`document.getElementById("go")`); return p.until(`document.getElementById("start").hidden && !!window.emuStick && window.emuStick.inPort`); };

try {
  console.log(`the page in ${CHROME.split("/").pop()}`);
  const p = await tab();
  check(await on(p), "switched on, the stick plugged in");
  check(await p.until(`${rows}.includes("Bells.wav")`), "the demo loops listed");
  await sleep(2500);
  check((await p.js(state)).includes("set for a computer") && await p.js(`!${btn("Set USB")}.hidden`), "it says the port is a computer's, and offers STICK");
  await p.shot("emu-1-on.png");
  await p.click(btn("Set USB"));
  check(await p.until(`${state}.startsWith("The FM-1 has the stick")`), "the port to STICK: the FM-1 has the stick");
  await sleep(1500);
  await p.js(`(() => { const d = [...document.querySelectorAll(".hit")].filter((e) => e.getAttribute("aria-label").startsWith("PLAY"))[0]; window.playHit = d; })()`);
  await p.click("window.playHit");
  await sleep(1500);
  await p.shot("emu-2-playing.png");
  check(/lit|blinking/.test(await p.js(`window.playHit.getAttribute("aria-label")`)), "PLAY pressed on the panel: lit");
  const load = await p.js(`document.getElementById("cpu").textContent`);
  check(/uses \d+%/.test(load) && +load.match(/(\d+)%/)[1] < 60, `it keeps up: "${load}"`);

  const tone = wav16([Float32Array.from({ length: 44100 }, (_, i) => 0.5 * Math.sin(i / 16))], 44100);
  await p.js(`(async () => { const b = Uint8Array.from(atob("${Buffer.from(tone).toString("base64")}"), (c) => c.charCodeAt(0));
    await window.emuStick.run(() => window.emuStick.add([{ file: new File([b], "My tone.wav", { type: "audio/wav" }), dir: "/Mine" }, { file: new File(["x"], "notes.txt"), dir: "" }])); })()`);
  check((await p.js(said)).startsWith("1 added") && (await p.js(said)).includes("1 not sound files"), `a WAV and a text file added: "${await p.js(said)}"`);
  check((await p.js(rows)).includes("My tone.wav"), "the WAV is listed, in LOOPS/Mine");
  check(await p.until(`${state}.startsWith("The FM-1 has the stick")`), "and the stick is back in the FM-1");
  await p.js(`(async () => { const b = Uint8Array.from(atob("${Buffer.from(tone).toString("base64")}"), (c) => c.charCodeAt(0));
    await window.emuStick.run(() => window.emuStick.add([{ file: new File([b], "Other.ogg"), dir: "" }, { file: new File(["junk"], "Broken.mp3"), dir: "" }])); })()`);
  check((await p.js(rows)).includes("Other.wav") && /1 made into WAVs.*Broken.mp3: this browser can't read it/.test(await p.js(said)), `another sound file made a WAV, a broken one refused: "${await p.js(said)}"`);
  check(await p.until(`${state}.startsWith("The FM-1 has the stick")`), "the stick back in again");
  await p.click(btn("Pull"));
  check(await p.until(`${state}.includes("out of the FM-1")`), "pulled out with the button");
  await p.click(btn("Plug"));
  check(await p.until(`${state}.startsWith("The FM-1 has the stick")`), "and plugged in again");
  await sleep(3500);

  console.log("reloaded");
  await p.cdp("Page.reload");
  await sleep(500);
  check(await on(p) && await p.until(`${rows}.includes("My tone.wav")`), "the stick was kept, with the WAV added");
  await sleep(2500);
  await p.click(btn("Set USB"));
  check(await p.until(`${state}.startsWith("The FM-1 has the stick")`), "and it mounts");

  console.log("a second tab");
  const q = await tab();
  check(await on(q) && (await q.until(`${said}.includes("another tab")`)), `it says its stick is a copy`);
  check(q.errors.length === 0, "no script errors there" + q.errors.join("; "));
  await q.close();

  console.log("a new stick");
  await p.click(btn("New stick"));
  check(await p.js(`!!${btn("Erase")}`) && (await p.js(rows)).includes("My tone.wav"), "asked once more first");
  await p.click(btn("Erase"));
  check(await p.until(`${said}.startsWith("A new stick")`) && !(await p.js(rows)).includes("My tone.wav"), "the demo loops alone again");
  await p.cdp("Emulation.setDeviceMetricsOverride", { width: 390, height: 844, deviceScaleFactor: 2, mobile: true });
  await sleep(400);
  check(await p.js(`document.documentElement.scrollWidth <= 390`), "it fits a phone's width");
  await p.shot("emu-3-phone.png");
  check(p.errors.length === 0, "no script errors " + p.errors.join("; "));
  const odd = [...new Set(missing)].filter((m) => !/favicon|reader\/|words\//.test(m));
  check(odd.length === 0, "no file missing " + odd.join(" "));
} catch (e) {
  check(false, e.stack);
}
const gone = new Promise((r) => chrome.once("exit", r));
chrome.kill();
await Promise.race([gone, sleep(5000)]);
server.close();
for (let i = 0; i < 10; i++) { try { rmSync(profile, { recursive: true, force: true }); break; } catch { await sleep(300); } }
console.log(fails ? `${fails} failed` : "all passed");
process.exit(fails ? 1 : 0);
